/* -*- Mode: C++; tab-width: 2; c-basic-offset: 2 -*- */
/*
	PDFtk, the PDF Toolkit
	Copyright (c) 2003-2013 Steward and Lee, LLC
	QPDF port, 2026

	This program is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 3 of the License, or
	(at your option) any later version.  See LICENSE.txt.

	Creating output: cat, shuffle, burst, filter (fill_form, stamp,
	background, attach_files, update_info, rotate ...), the dump_data
	reports, generate_fdf and unpack_files.  This replaces the iText
	code of pdftk 2.02 with QPDF.
*/

#include <iostream>
#include <sstream>
#include <cstring>
#include <cstdio>
#include <map>
#include <set>

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFExc.hh>
#include <qpdf/QPDFObjectHandle.hh>
#include <qpdf/QPDFWriter.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>
#include <qpdf/QPDFAcroFormDocumentHelper.hh>
#include <qpdf/PDFVersion.hh>
#include <qpdf/QUtil.hh>
#include <qpdf/DLL.h>

#include "pdftk.h"
#include "report.h"
#include "forms.h"
#include "util.h"

using namespace std;
using namespace pdftk;

static const char g_page_marker[]= "/pdftk_PageNum";

static string
creator_string()
{
	return string( "pdftk " )+ PDFTK_VER+ " (QPDF port)";
}

static string
producer_string()
{
	return string( "pdftk " )+ PDFTK_VER+ " with QPDF "+ QPDF::QPDFVersion();
}

static string
now_pdf_date()
{
	return QUtil::qpdf_time_to_pdf_time( QUtil::get_current_qpdf_time() );
}

// set or create the Info dictionary of a new document
static void
stamp_new_info( QPDF& pdf )
{
	QPDFObjectHandle info= pdf.getTrailer().getKey( "/Info" );
	if( !info.isDictionary() ) {
		info= pdf.makeIndirectObject( QPDFObjectHandle::newDictionary() );
		pdf.getTrailer().replaceKey( "/Info", info );
	}
	string now= now_pdf_date();
	if( !info.hasKey( "/Creator" ) )
		info.replaceKey( "/Creator", QPDFObjectHandle::newUnicodeString( creator_string() ) );
	info.replaceKey( "/Producer", QPDFObjectHandle::newUnicodeString( producer_string() ) );
	if( !info.hasKey( "/CreationDate" ) )
		info.replaceKey( "/CreationDate", QPDFObjectHandle::newString( now ) );
	info.replaceKey( "/ModDate", QPDFObjectHandle::newString( now ) );
}

static void
apply_rotation_to_page( QPDFPageObjectHelper& page, int rotation, bool absolute )
{
	// DF rotate
	if( absolute || rotation!= 0 ) {
		page.rotatePage( rotation % 360, !absolute );
	}
}

////
// output files

bool
TK_Session::get_output_filename( string& output_filename ) const
{
	for( ;; ) {
		if( output_filename.empty() || output_filename== "PROMPT" ) {
			prompt_for_filename( "Please enter a name for the output:", output_filename );
			continue; // try again
		}
		if( output_filename== "-" ) { // stdout
			return true;
		}
		if( m_ask_about_warnings_b && file_exists( output_filename ) ) {
			cout << "Warning: the output file: " << output_filename << " already exists.  Overwrite? (y/n)" << endl;
			string buff;
			getline( cin, buff );
			if( buff.empty() || ( buff[0]!= 'y' && buff[0]!= 'Y' ) ) {
				output_filename= "PROMPT";
				continue; // try again
			}
		}
		return true;
	}
}

void
TK_Session::configure_writer( QPDFWriter& writer, QPDF& pdf,
															const string& owner_pw, const string& user_pw ) const
{
	// un/compress output streams?
	if( m_output_uncompress_b ) {
		writer.setCompressStreams( false );
		writer.setDecodeLevel( qpdf_dl_generalized );
		writer.setObjectStreamMode( qpdf_o_disable ); // keep every object readable
	}
	else if( m_output_compress_b ) {
		writer.setCompressStreams( true );
		writer.setDecodeLevel( qpdf_dl_generalized );
		writer.setObjectStreamMode( qpdf_o_generate );
	}
	else {
		writer.setStreamDataMode( qpdf_s_preserve );
	}

	// encrypt output?
	if( output_encrypted() ) {
		using namespace perm;
		const int pp= m_output_user_perms;

		qpdf_r3_print_e print= qpdf_r3p_none;
		if( ( pp & AllowPrinting )== AllowPrinting )
			print= qpdf_r3p_full;
		else if( pp & AllowDegradedPrinting )
			print= qpdf_r3p_low;

		const bool accessibility= ( pp & AllowScreenReaders )!= 0;
		const bool extract= ( pp & AllowCopy )!= 0;
		const bool assemble= ( pp & AllowAssembly )!= 0;
		const bool annotate_and_form= ( pp & AllowModifyAnnotations )!= 0;
		const bool form_filling= ( pp & AllowFillIn )!= 0;
		const bool modify_other= ( pp & AllowModifyContents )!= 0;

		encryption_strength strength= m_output_encryption_strength;
		if( strength== none_enc )
			strength= default_encryption;

		switch( strength ) {
		case bits40_enc:
			writer.setR2EncryptionParametersInsecure( user_pw.c_str(), owner_pw.c_str(),
																								print!= qpdf_r3p_none, modify_other,
																								extract, annotate_and_form );
			break;
		case bits128_enc:
			writer.setR3EncryptionParametersInsecure( user_pw.c_str(), owner_pw.c_str(),
																								accessibility, extract, assemble,
																								annotate_and_form, form_filling,
																								modify_other, print );
			break;
		case aes128_enc:
			writer.setR4EncryptionParametersInsecure( user_pw.c_str(), owner_pw.c_str(),
																								accessibility, extract, assemble,
																								annotate_and_form, form_filling,
																								modify_other, print,
																								true, // encrypt metadata
																								true ); // AES
			break;
		case aes256_enc:
		default:
			writer.setR6EncryptionParameters( user_pw.c_str(), owner_pw.c_str(),
																				accessibility, extract, assemble,
																				annotate_and_form, form_filling,
																				modify_other, print,
																				true ); // encrypt metadata
			break;
		}
	}
	else {
		writer.setPreserveEncryption( false ); // output is never encrypted unless asked
	}
	(void)pdf;
}

bool
TK_Session::write_pdf( QPDF& pdf, const string& filename,
											 const string& owner_pw, const string& user_pw ) const
{
	FILE* fp= nullptr;
	bool close_b= true;
	if( filename== "-" ) {
		set_binary_stdout();
		fp= stdout;
		close_b= false;
	}
	else {
		fp= fopen_utf8( filename, "wb" );
	}
	if( !fp ) {
		cerr << "Error: Failed to open output file: " << endl;
		cerr << "   " << filename << endl;
		cerr << "   No output created." << endl;
		return false;
	}

	QPDFWriter writer( pdf, filename== "-" ? "stdout" : filename.c_str(), fp, close_b );
	configure_writer( writer, pdf, owner_pw, user_pw );
	writer.write();
	if( !close_b )
		fflush( stdout );
	return true;
}

static PDFVersion
catalog_version( QPDF& pdf )
{
	// the catalog may override the header version, if greater, per the PDF spec
	PDFVersion vv= pdf.getVersionAsPDFVersion();
	QPDFObjectHandle cat_v= pdf.getRoot().getKey( "/Version" );
	if( cat_v.isName() ) {
		string ss= cat_v.getName().substr( 1 ); // e.g. 1.7
		int major= 0, minor= 0;
		if( sscanf( ss.c_str(), "%d.%d", &major, &minor )== 2 ) {
			PDFVersion cv( major, minor, 0 );
			if( vv< cv ) vv= cv;
		}
	}
	return vv;
}

////
// cat and shuffle

int
TK_Session::create_output_cat( const string& owner_pw, const string& user_pw )
{
	string output_filename= m_output_filename;
	if( !get_output_filename( output_filename ) )
		return 1;

	QPDF out;
	out.emptyPDF();
	QPDFPageDocumentHelper out_pages( out );
	QPDFAcroFormDocumentHelper out_afdh( out );

	// per-input helpers and bookkeeping
	map< InputPdfIndex, vector<QPDFPageObjectHelper> > in_pages;
	map< InputPdfIndex, unique_ptr<QPDFAcroFormDocumentHelper> > in_afdh;
	map< InputPdfIndex, set<QPDFObjGen> > in_used; // pages already copied once

	auto pages_of= [&]( InputPdfIndex ii ) -> vector<QPDFPageObjectHelper>& {
		auto it= in_pages.find( ii );
		if( it== in_pages.end() ) {
			it= in_pages.emplace( ii, QPDFPageDocumentHelper( *m_input_pdf[ii].m_qpdf ).getAllPages() ).first;
		}
		return it->second;
	};

	// order the output pages
	vector< const PageRef* > order;
	if( m_operation== shuffle_k ) {
		size_t max_seq_length= 0;
		for( auto& seq : m_page_seq )
			max_seq_length= max( max_seq_length, seq.size() );
		// iterate over ranges
		for( size_t ii= 0; ii< max_seq_length; ++ii ) {
			for( auto& seq : m_page_seq ) {
				if( ii< seq.size() )
					order.push_back( &seq[ii] );
			}
		}
	}
	else { // cat_k
		for( auto& seq : m_page_seq )
			for( auto& ref : seq )
				order.push_back( &ref );
	}

	vector< QPDFObjectHandle > output_page_objs;
	int output_page_count= 0;
	for( const PageRef* ref : order ) {
		if( m_input_pdf.size()<= ref->m_input_pdf_index ) {
			cerr << "Internal Error: Unable to find handle in m_input_pdf." << endl;
			return 2;
		}
		InputPdf& page_pdf= m_input_pdf[ ref->m_input_pdf_index ];
		vector<QPDFPageObjectHelper>& src_pages= pages_of( ref->m_input_pdf_index );
		if( ref->m_page_num< 1 || src_pages.size()< ref->m_page_num ) {
			cerr << "Internal Error: no reader found for page: ";
			cerr << ref->m_page_num << " in file: " << page_pdf.m_filename << endl;
			return 2;
		}

		if( m_verbose_reporting_b ) {
			cout << "   Adding page " << ref->m_page_num << " X" << ref->m_page_rot << "X "; // DF rotate
			cout << " from " << page_pdf.m_filename << endl;
		}

		QPDFPageObjectHelper src_page= src_pages[ ref->m_page_num- 1 ];
		QPDFPageObjectHelper to_copy= src_page;
		// one page may be output more than once; each must be a distinct page object
		set<QPDFObjGen>& used= in_used[ ref->m_input_pdf_index ];
		if( used.count( src_page.getObjectHandle().getObjGen() ) ) {
			to_copy= src_page.shallowCopyPage();
		}
		else {
			used.insert( src_page.getObjectHandle().getObjGen() );
		}

		out_pages.addPage( to_copy, false );
		QPDFPageObjectHelper new_page= out_pages.getAllPages().back();

		// carry form fields and annotations along with the page
		{
			auto& afdh_p= in_afdh[ ref->m_input_pdf_index ];
			if( !afdh_p )
				afdh_p= make_unique<QPDFAcroFormDocumentHelper>( *page_pdf.m_qpdf );
			if( afdh_p->hasAcroForm() ) {
				out_afdh.fixCopiedAnnotations( new_page.getObjectHandle(), to_copy.getObjectHandle(), *afdh_p );
			}
		}

		//
		if( m_output_uncompress_b ) {
			new_page.getObjectHandle().replaceKey( g_page_marker, QPDFObjectHandle::newInteger( output_page_count+ 1 ) );
		}
		else if( m_output_compress_b ) {
			new_page.getObjectHandle().removeKey( g_page_marker );
		}

		// DF rotate
		apply_rotation_to_page( new_page, ref->m_page_rot, ref->m_page_abs );

		output_page_objs.push_back( new_page.getObjectHandle() );
		++output_page_count;
	}

	// copy the form's document-level settings (default resources, appearance)
	for( auto& [ii, afdh_p] : in_afdh ) {
		if( !afdh_p || !afdh_p->hasAcroForm() ) continue;
		QPDFObjectHandle in_form= m_input_pdf[ii].m_qpdf->getRoot().getKey( "/AcroForm" );
		QPDFObjectHandle out_form= out.getRoot().getKey( "/AcroForm" );
		if( in_form.isDictionary() && out_form.isDictionary() ) {
			for( const char* key : { "/DA", "/Q", "/NeedAppearances" } ) {
				if( !out_form.hasKey( key ) && in_form.hasKey( key ) )
					out_form.replaceKey( key, out.copyForeignObject( in_form.getKey( key ).isIndirect() ?
																														 in_form.getKey( key ) :
																														 m_input_pdf[ii].m_qpdf->makeIndirectObject( in_form.getKey( key ) ) ) );
			}
			if( !out_form.hasKey( "/DR" ) && in_form.getKey( "/DR" ).isDictionary() ) {
				QPDFObjectHandle dr= in_form.getKey( "/DR" );
				if( !dr.isIndirect() ) dr= m_input_pdf[ii].m_qpdf->makeIndirectObject( dr );
				out_form.replaceKey( "/DR", out.copyForeignObject( dr ) );
			}
		}
	}

	// first impl added a bookmark for each input PDF and then
	// added any of that PDFs bookmarks under that; now it
	// appends input PDF bookmarks, which is more attractive;
	if( m_operation== cat_k && m_cat_full_pdfs_b ) { // add bookmark info
		vector<PdfBookmark> all_bookmarks;
		int page_offset= 0;
		for( auto& seq : m_page_seq ) {
			if( seq.empty() ) continue;
			InputPdf& in= m_input_pdf[ seq.front().m_input_pdf_index ];
			vector<PdfBookmark> bookmark_data;
			ReadOutlines( bookmark_data, *in.m_qpdf, true );
			for( PdfBookmark bb : bookmark_data ) {
				if( 0< bb.m_page_num ) bb.m_page_num+= page_offset;
				all_bookmarks.push_back( bb );
			}
			page_offset+= (int)in.m_num_pages;
		}
		if( !all_bookmarks.empty() ) {
			QPDFObjectHandle outlines= out.makeIndirectObject( QPDFObjectHandle::newDictionary() );
			outlines.replaceKey( "/Type", QPDFObjectHandle::newName( "/Outlines" ) );
			if( BuildBookmarks( out, all_bookmarks, output_page_objs, 0, true, outlines ) ) {
				out.getRoot().replaceKey( "/Outlines", outlines );
			}
		}
	}

	// copy file ID?
	if( m_output_keep_first_id_b || m_output_keep_final_id_b ) {
		InputPdf& in= m_output_keep_first_id_b ? m_input_pdf.front() : m_input_pdf.back();
		QPDFObjectHandle file_id= in.m_qpdf->getTrailer().getKey( "/ID" );
		if( file_id.isArray() ) {
			QPDFObjectHandle id_copy= QPDFObjectHandle::newArray();
			for( auto item : file_id.aitems() ) {
				if( item.isString() )
					id_copy.appendItem( QPDFObjectHandle::newString( item.getStringValue() ) );
			}
			out.getTrailer().replaceKey( "/ID", id_copy );
		}
	}

	stamp_new_info( out );

	// set output PDF version to the max PDF ver of all the input PDFs
	// (QPDFWriter also raises it as needed for encryption, and merges
	// extension levels)
	PDFVersion max_version( 1, 2, 0 );
	for( auto& in : m_input_pdf ) {
		PDFVersion vv= catalog_version( *in.m_qpdf );
		if( max_version< vv ) max_version= vv;
	}

	FILE* fp= nullptr;
	bool close_b= true;
	if( output_filename== "-" ) {
		set_binary_stdout();
		fp= stdout;
		close_b= false;
	}
	else {
		fp= fopen_utf8( output_filename, "wb" );
	}
	if( !fp ) {
		cerr << "Error: Failed to open output file: " << endl;
		cerr << "   " << output_filename << endl;
		cerr << "   No output created." << endl;
		return 1;
	}
	QPDFWriter writer( out, output_filename== "-" ? "stdout" : output_filename.c_str(), fp, close_b );
	configure_writer( writer, out, owner_pw, user_pw );
	writer.setMinimumPDFVersion( max_version );
	writer.write();
	if( !close_b ) fflush( stdout );

	return 0;
}

////
// burst

static bool
valid_burst_pattern( const string& pattern )
{
	// allow at most one integer conversion (e.g. %04d); everything else must be %%
	int conversions= 0;
	for( size_t ii= 0; ii< pattern.size(); ++ii ) {
		if( pattern[ii]!= '%' ) continue;
		if( ii+ 1< pattern.size() && pattern[ii+ 1]== '%' ) { ++ii; continue; }
		size_t jj= ii+ 1;
		while( jj< pattern.size() && strchr( "-+ #0", pattern[jj] ) ) ++jj;
		while( jj< pattern.size() && isdigit( (unsigned char)pattern[jj] ) ) ++jj;
		if( jj< pattern.size() && strchr( "diuxXo", pattern[jj] ) ) {
			++conversions;
			ii= jj;
		}
		else
			return false;
	}
	return conversions<= 1;
}

int
TK_Session::create_output_burst( const string& owner_pw, const string& user_pw )
{
	// we should have been given only a single, input file
	if( 1< m_input_pdf.size() ) { // error
		cerr << "Error: Only one input PDF file may be given for \"burst\" op." << endl;
		cerr << "   No output created." << endl;
		return 1;
	}

	InputPdf& in= m_input_pdf.front();
	QPDF& in_pdf= *in.m_qpdf;

	string pattern= m_output_filename;
	if( pattern== "PROMPT" ) {
		prompt_for_filename( "Please enter a filename pattern for the PDF pages (e.g. pg_%04d.pdf):",
												 pattern );
	}
	if( pattern.empty() ) {
		pattern= "pg_%04d.pdf";
	}
	if( !valid_burst_pattern( pattern ) ) {
		cerr << "Error: the burst output filename pattern may contain only one" << endl;
		cerr << "   number placeholder, like %04d (use %% for a percent sign): " << pattern << endl;
		cerr << "   No output created." << endl;
		return 1;
	}

	vector<QPDFPageObjectHelper> pages= QPDFPageDocumentHelper( in_pdf ).getAllPages();
	QPDFAcroFormDocumentHelper in_afdh( in_pdf );

	// locate the input PDF Info dictionary that holds metadata
	QPDFObjectHandle input_info_p= in_pdf.getTrailer().getKey( "/Info" );
	QPDFObjectHandle input_xmp_p= in_pdf.getRoot().getKey( "/Metadata" );

	for( size_t ii= 0; ii< pages.size(); ++ii ) {

		// the filename
		char buff[4096]= "";
		snprintf( buff, sizeof(buff), pattern.c_str(), (int)( ii+ 1 ) );

		QPDF out;
		out.emptyPDF();
		QPDFPageDocumentHelper out_pages( out );
		out_pages.addPage( pages[ii], false );
		QPDFPageObjectHelper new_page= out_pages.getAllPages().back();

		if( in_afdh.hasAcroForm() ) {
			QPDFAcroFormDocumentHelper out_afdh( out );
			out_afdh.fixCopiedAnnotations( new_page.getObjectHandle(), pages[ii].getObjectHandle(), in_afdh );
		}
		if( m_output_uncompress_b ) {
			new_page.getObjectHandle().replaceKey( g_page_marker, QPDFObjectHandle::newInteger( 1 ) );
		}
		else if( m_output_compress_b ) {
			new_page.getObjectHandle().removeKey( g_page_marker );
		}

		{ // copy the Info dictionary metadata
			if( input_info_p.isDictionary() ) {
				QPDFObjectHandle info= input_info_p.isIndirect() ? input_info_p : in_pdf.makeIndirectObject( input_info_p );
				out.getTrailer().replaceKey( "/Info", out.copyForeignObject( info ) );
			}
			if( input_xmp_p.isStream() ) {
				out.getRoot().replaceKey( "/Metadata", out.copyForeignObject( input_xmp_p ) );
			}
		}
		stamp_new_info( out );

		PDFVersion version= catalog_version( in_pdf );

		string out_fn( buff );
		FILE* fp= fopen_utf8( out_fn, "wb" );
		if( !fp ) {
			cerr << "Error: Failed to open output file: " << endl;
			cerr << "   " << out_fn << endl;
			cerr << "   No output created." << endl;
			return 1;
		}
		QPDFWriter writer( out, out_fn.c_str(), fp, true );
		configure_writer( writer, out, owner_pw, user_pw );
		writer.setMinimumPDFVersion( version );
		writer.write();
	}

	////
	// dump document data

	string doc_data_fn= "doc_data.txt";
	{
		string::size_type loc= pattern.find_last_of( "\\/" );
		if( loc!= string::npos ) {
			doc_data_fn= pattern.substr( 0, loc+ 1 )+ doc_data_fn;
		}
	}
	auto ofs_p= open_text_ostream( doc_data_fn );
	if( ofs_p ) {
		ReportOnPdf( *ofs_p, in_pdf, m_output_utf8_b );
	}
	else { // error
		cerr << "Error: unable to open file for output: doc_data.txt" << endl;
		return 1;
	}

	return 0;
}

////
// filter: apply operations to a single PDF

static bool
open_mark_pdf( const string& filename, QPDF& mark )
{
	try {
		mark.setSuppressWarnings( true );
		mark.processFile( filename.c_str() );
		return true;
	}
	catch( std::exception& ) {
		return false;
	}
}

static void
apply_mark( QPDF& pdf, QPDF& mark, bool background_b, bool multi_b )
{
	vector<QPDFPageObjectHelper> mark_pages= QPDFPageDocumentHelper( mark ).getAllPages();
	if( mark_pages.empty() )
		return;

	size_t mark_num_pages= multi_b ? mark_pages.size() : 1; // default: use only the first page of mark

	// the mark information; updated inside loop
	QPDFObjectHandle mark_fo;
	size_t mark_fo_index= (size_t)-1;

	// iterate over document's pages, adding mark_page as
	// a layer above (stamp) or below (watermark) the page content;
	// scale mark_page and move it so it fits within the document's page;
	vector<QPDFPageObjectHelper> pages= QPDFPageDocumentHelper( pdf ).getAllPages();
	for( size_t ii= 0; ii< pages.size(); ++ii ) {
		QPDFPageObjectHelper& page= pages[ii];

		// the mark page; when the mark has fewer pages, the last one repeats
		size_t want= min( ii, mark_num_pages- 1 );
		if( want!= mark_fo_index ) {
			mark_fo= pdf.copyForeignObject( mark_pages[want].getFormXObjectForPage( true ) );
			mark_fo_index= want;
		}

		QPDFObjectHandle resources= page.getAttribute( "/Resources", true );
		if( !resources.isDictionary() ) {
			resources= QPDFObjectHandle::newDictionary();
			page.getObjectHandle().replaceKey( "/Resources", resources );
		}
		QPDFObjectHandle xobjects= resources.getKey( "/XObject" );
		if( !xobjects.isDictionary() ) {
			xobjects= QPDFObjectHandle::newDictionary();
			resources.replaceKey( "/XObject", xobjects );
		}
		int min_suffix= 1;
		string name= resources.getUniqueResourceName( "/Fx", min_suffix );
		xobjects.replaceKey( name, mark_fo );

		QPDFObjectHandle::Rectangle rect= page.getCropBox( false, false ).getArrayAsRectangle();
		QPDFObjectHandle::Rectangle norm( min( rect.llx, rect.urx ), min( rect.lly, rect.ury ),
																			max( rect.llx, rect.urx ), max( rect.lly, rect.ury ) );

		// fit the mark to the page, shrinking or expanding, centered
		string content= page.placeFormXObject( mark_fo, name, norm, true, true, true );
		if( content.empty() )
			continue;

		if( background_b ) {
			page.addPageContents( pdf.newStream( content ), true );
		}
		else {
			page.addPageContents( pdf.newStream( "q\n" ), true );
			page.addPageContents( pdf.newStream( "\nQ\n"+ content ), false );
		}
	}
}

int
TK_Session::create_output_filter( const string& owner_pw, const string& user_pw )
{
	int ret_val= 0;

	// we should have been given only a single, input file
	if( 1< m_input_pdf.size() ) { // error
		cerr << "Error: Only one input PDF file may be given for this" << endl;
		cerr << "   operation.  Maybe you meant to use the \"cat\" operator?" << endl;
		cerr << "   No output created." << endl;
		return 1;
	}

	// try opening the FDF file before we get too involved
	FormData form_data;
	bool have_form_data_b= false;
	string form_data_filename= m_form_data_filename;
	if( form_data_filename== "PROMPT" ) { // handle case where user enters '-' or (empty) at the prompt
		prompt_for_filename( "Please enter a filename for the form data:", form_data_filename );
	}
	if( !form_data_filename.empty() ) { // we have form data to process
		if( !LoadFormData( form_data_filename, form_data ) ) {
			if( form_data_filename== "-" ) {
				cerr << "Error: Failed read form data on stdin." << endl;
			}
			else {
				cerr << "Error: Failed to open form data file: " << endl;
				cerr << "   " << form_data_filename << endl;
			}
			cerr << "   No output created." << endl;
			return 1;
		}
		have_form_data_b= true;
	}

	// try opening the PDF background or stamp before we get too involved
	QPDF mark;
	bool have_mark_b= false;
	bool background_b= true; // set false for stamp
	//
	// background
	string background_filename= m_background_filename;
	if( background_filename== "PROMPT" ) {
		prompt_for_filename( "Please enter a filename for the background PDF:", background_filename );
	}
	if( !background_filename.empty() ) {
		if( !open_mark_pdf( background_filename, mark ) ) {
			cerr << "Error: Failed to open background PDF file: " << endl;
			cerr << "   " << background_filename << endl;
			cerr << "   No output created." << endl;
			return 1;
		}
		have_mark_b= true;
	}
	//
	// stamp
	if( !have_mark_b ) {
		string stamp_filename= m_stamp_filename;
		if( stamp_filename== "PROMPT" ) {
			prompt_for_filename( "Please enter a filename for the stamp PDF:", stamp_filename );
		}
		if( !stamp_filename.empty() ) {
			background_b= false;
			if( !open_mark_pdf( stamp_filename, mark ) ) {
				cerr << "Error: Failed to open stamp PDF file: " << endl;
				cerr << "   " << stamp_filename << endl;
				cerr << "   No output created." << endl;
				return 1;
			}
			have_mark_b= true;
		}
	}

	//
	string output_filename= m_output_filename;
	if( !get_output_filename( output_filename ) ) {
		cerr << "Error: unable to open file for output: " << m_output_filename << endl;
		return 1;
	}

	//
	QPDF& pdf= *m_input_pdf.front().m_qpdf;
	QPDFObjectHandle catalog_p= pdf.getRoot();

	// drop the xfa?
	if( m_output_drop_xfa_b ) {
		QPDFObjectHandle acro_form_p= catalog_p.getKey( "/AcroForm" );
		if( acro_form_p.isDictionary() ) {
			acro_form_p.removeKey( "/XFA" );
		}
	}

	// drop the xmp?
	if( m_output_drop_xmp_b ) {
		catalog_p.removeKey( "/Metadata" );
	}

	// update the info?
	string update_info_filename= m_update_info_filename;
	if( update_info_filename== "PROMPT" ) {
		prompt_for_filename( "Please enter an Info file filename:", update_info_filename );
	}
	if( !update_info_filename.empty() ) {
		if( update_info_filename== "-" ) {
			if( !UpdateInfo( pdf, cin, m_update_info_utf8_b ) ) {
				cerr << "Warning: no Info added to output PDF." << endl;
				ret_val= 3;
			}
		}
		else {
			auto ifs_p= open_text_istream( update_info_filename );
			if( ifs_p ) {
				if( !UpdateInfo( pdf, *ifs_p, m_update_info_utf8_b ) ) {
					cerr << "Warning: no Info added to output PDF." << endl;
					ret_val= 3;
				}
			}
			else { // error
				cerr << "Error: unable to open FDF file for input: " << update_info_filename << endl;
				return 1;
			}
		}
	}

	vector<QPDFPageObjectHelper> pages= QPDFPageDocumentHelper( pdf ).getAllPages();

	// rotate pages?
	for( auto& seq : m_page_seq ) {
		for( auto& ref : seq ) {
			if( 0< ref.m_page_num && ref.m_page_num<= pages.size() )
				apply_rotation_to_page( pages[ ref.m_page_num- 1 ], ref.m_page_rot, ref.m_page_abs );
		}
	}

	// un/compress output streams?
	if( m_output_uncompress_b ) {
		for( size_t ii= 0; ii< pages.size(); ++ii )
			pages[ii].getObjectHandle().replaceKey( g_page_marker, QPDFObjectHandle::newInteger( (long long)ii+ 1 ) );
	}
	else if( m_output_compress_b ) {
		for( auto& page : pages )
			page.getObjectHandle().removeKey( g_page_marker );
	}

	// fill form fields?
	if( have_form_data_b ) {
		bool rich_text_b= false;
		if( FillForm( pdf, form_data, rich_text_b ) ) { // we really have a form to fill
			if( rich_text_b ) { // Rich Text input found
				// set the PDF so that Acrobat will create appearances; this allows
				// us to keep the generated appearances, in case the PDF is opened
				// somewhere besides Acrobat; yet, Acrobat/Reader will create the
				// Rich Text appearance if it has a chance
				m_output_need_appearances_b= true;
			}
		}
		else { // warning
			cerr << "Warning: input PDF is not an acroform, so its fields were not filled." << endl;
			ret_val= 3;
		}
	}

	// flatten form fields?
	if( m_output_flatten_b ) {
		FlattenForm( pdf );
	}

	// cue viewer to render form field appearances?
	if( m_output_need_appearances_b ) {
		QPDFObjectHandle acro_form_p= catalog_p.getKey( "/AcroForm" );
		if( acro_form_p.isDictionary() ) {
			acro_form_p.replaceKey( "/NeedAppearances", QPDFObjectHandle::newBool( true ) );
		}
	}

	// add background/watermark?
	if( have_mark_b ) {
		apply_mark( pdf, mark, background_b, m_multistamp_b || m_multibackground_b );
	}

	// attach file to document?
	if( !m_input_attach_file_filename.empty() ) {
		this->attach_files( pdf );
	}

	// update the producer and modification date, as iText's stamper did
	{
		QPDFObjectHandle info= pdf.getTrailer().getKey( "/Info" );
		if( info.isDictionary() ) {
			info.replaceKey( "/Producer", QPDFObjectHandle::newUnicodeString( producer_string() ) );
			info.replaceKey( "/ModDate", QPDFObjectHandle::newString( now_pdf_date() ) );
		}
	}

	// done; write output
	if( !write_pdf( pdf, output_filename, owner_pw, user_pw ) )
		return 1;

	return ret_val;
}

////
// the driver

int
TK_Session::create_output()
{
	int ret_val= 0; // default: no error

	if( !is_valid() )
		return 1;

	if( m_verbose_reporting_b ) {
		cout << endl << "Creating Output ..." << endl;
	}

	string owner_pw= m_output_owner_pw;
	string user_pw= m_output_user_pw;
	if( owner_pw== "PROMPT" ) {
		prompt_for_password( "owner", "the output PDF", owner_pw );
	}
	if( user_pw== "PROMPT" ) {
		prompt_for_password( "user", "the output PDF", user_pw );
	}

	// no owner password: use a random one, as iText (pdftk 2.02) and
	// pdftk-java do. Otherwise, under AES-256 an empty owner password
	// would open the PDF with no password at all, and the permissions
	// would mean nothing.
	//
	// The exception: a user password with every permission allowed. Nothing
	// is left to restrict, so the user password also serves as the owner
	// password (as the PDF spec has it for the older methods). This matters
	// because page extraction and template pages have no permission bit;
	// Acrobat allows them only with owner access.
	if( output_encrypted() && owner_pw.empty() ) {
		using namespace perm;
		const int all_perms= AllowPrinting | AllowModifyContents | AllowCopy |
			AllowModifyAnnotations | AllowFillIn | AllowScreenReaders | AllowAssembly;
		if( !user_pw.empty() && ( m_output_user_perms & all_perms )== all_perms ) {
			owner_pw= user_pw;
		}
		else {
			unsigned char random_bytes[16];
			QUtil::initializeWithRandomBytes( random_bytes, sizeof(random_bytes) );
			owner_pw= QUtil::hex_encode( string( (const char*)random_bytes, sizeof(random_bytes) ) );
		}
	}

	// AES-256 (revision 6) passwords are UTF-8; the older security handlers
	// need PDFDocEncoding, which cannot represent every character
	encryption_strength strength= ( m_output_encryption_strength== none_enc ) ? default_encryption : m_output_encryption_strength;
	if( output_encrypted() && strength!= aes256_enc ) {
		string converted;
		if( !owner_pw.empty() ) {
			if( utf8_password_to_pdfdoc( owner_pw, converted ) ) {
				owner_pw= converted;
			}
			else { // error
				cerr << "Error: Owner password used to encrypt output PDF includes" << endl;
				cerr << "   invalid characters." << endl;
				cerr << "   No output created." << endl;
				ret_val= 1;
			}
		}
		if( !user_pw.empty() ) {
			if( utf8_password_to_pdfdoc( user_pw, converted ) ) {
				user_pw= converted;
			}
			else { // error
				cerr << "Error: User password used to encrypt output PDF includes" << endl;
				cerr << "   invalid characters." << endl;
				cerr << "   No output created." << endl;
				ret_val= 1;
			}
		}
		if( 32< owner_pw.size() || 32< user_pw.size() ) {
			cerr << "Warning: passwords longer than 32 characters are truncated by" << endl;
			cerr << "   RC4 and AES-128 encryption; use encrypt_aes256 for longer passwords." << endl;
		}
	}
	if( ret_val )
		return ret_val; // <--- exit

	try {
		switch( m_operation ) {

		case cat_k :
		case shuffle_k : // catenate pages or shuffle pages
			ret_val= create_output_cat( owner_pw, user_pw );
			break;

		case burst_k : // burst input into pages
			ret_val= create_output_burst( owner_pw, user_pw );
			break;

		case filter_k: // apply operations to given PDF file
			ret_val= create_output_filter( owner_pw, user_pw );
			break;

		case dump_data_fields_k :
		case dump_data_annots_k :
		case dump_data_k: { // report on input document

			// we should have been given only a single, input file
			if( 1< m_input_pdf.size() ) { // error
				cerr << "Error: Only one input PDF file may be used for the dump_data operation" << endl;
				cerr << "   No output created." << endl;
				ret_val= 1;
				break;
			}

			QPDF& pdf= *m_input_pdf.front().m_qpdf;

			auto report= [&]( ostream& os ) {
				if( m_operation== dump_data_k ) {
					ReportOnPdf( os, pdf, m_output_utf8_b );
				}
				else if( m_operation== dump_data_fields_k ) {
					ReportAcroFormFields( os, pdf, m_output_utf8_b );
				}
				else if( m_operation== dump_data_annots_k ) {
					ReportAnnots( os, pdf, m_output_utf8_b );
				}
			};

			if( m_output_filename.empty() || m_output_filename== "-" ) {
				report( cout );
			}
			else {
				auto ofs_p= open_text_ostream( m_output_filename );
				if( ofs_p ) {
					report( *ofs_p );
				}
				else { // error
					cerr << "Error: unable to open file for output: " << m_output_filename << endl;
					ret_val= 1;
				}
			}
		}
			break;

		case generate_fdf_k : { // create a dummy FDF file that would work with the input PDF form

			// we should have been given only a single, input file
			if( 1< m_input_pdf.size() ) { // error
				cerr << "Error: Only one input PDF file may be used for the generate_fdf operation" << endl;
				cerr << "   No output created." << endl;
				ret_val= 1;
				break;
			}

			string output_filename= m_output_filename;
			if( output_filename.empty() )
				output_filename= "-";
			if( !get_output_filename( output_filename ) ) {
				ret_val= 1;
				break;
			}
			string fdf= GenerateFdf( *m_input_pdf.front().m_qpdf );
			if( !write_file( output_filename, fdf ) ) {
				cerr << "Error: Failed to open output file: " << endl;
				cerr << "   " << output_filename << endl;
				cerr << "   No output created." << endl;
				ret_val= 1;
			}
		}
			break;

		case unpack_files_k: { // copy PDF file attachments into current directory

			// we should have been given only a single, input file
			if( 1< m_input_pdf.size() ) { // error
				cerr << "Error: Only one input PDF file may be given for \"unpack_files\" op." << endl;
				cerr << "   No output created." << endl;
				ret_val= 1;
				break;
			}

			this->unpack_files( *m_input_pdf.front().m_qpdf );
		}
			break;

		default:
			// error
			cerr << "Unexpected pdftk Error in create_output()" << endl;
			ret_val= 2;
			break;
		}
	}
	catch( QPDFExc& e ) {
		cerr << "Error: " << e.what() << endl;
		cerr << "   No output created." << endl;
		ret_val= 2;
	}
	catch( std::exception& e ) {
		cerr << "Unhandled Exception in create_output():" << endl;
		cerr << "   " << e.what() << endl;
		ret_val= 2;
	}

	return ret_val;
}
