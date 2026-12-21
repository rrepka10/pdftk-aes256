/* -*- Mode: C++; tab-width: 2; c-basic-offset: 2 -*- */
/*
	PDFtk, the PDF Toolkit
	Copyright (c) 2003-2013 Steward and Lee, LLC
	QPDF port, 2026

	This program is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 3 of the License, or
	(at your option) any later version.  See LICENSE.txt.

	attach_files and unpack_files
*/

#include <iostream>
#include <cstring>
#include <ctime>

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFObjectHandle.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>
#include <qpdf/QPDFEmbeddedFileDocumentHelper.hh>
#include <qpdf/QPDFFileSpecObjectHelper.hh>
#include <qpdf/QPDFEFStreamObjectHelper.hh>
#include <qpdf/QUtil.hh>
#include <qpdf/Buffer.hh>

#include "pdftk.h"
#include "util.h"

using namespace std;
using namespace pdftk;

static QPDFFileSpecObjectHelper
make_file_spec( QPDF& pdf, const string& path, const string& display_name, bool& ok_b )
{
	ok_b= false;
	string data;
	if( !read_file( path, data ) ) {
		return QPDFFileSpecObjectHelper( QPDFObjectHandle::newNull() );
	}
	QPDFEFStreamObjectHelper efs= QPDFEFStreamObjectHelper::createEFStream( pdf, data );
	string now= QUtil::qpdf_time_to_pdf_time( QUtil::get_current_qpdf_time() );
	efs.setCreationDate( now ).setModDate( now );
	QPDFFileSpecObjectHelper fs= QPDFFileSpecObjectHelper::createFileSpec( pdf, display_name, efs );
	ok_b= true;
	return fs;
}

void
TK_Session::attach_files( QPDF& pdf )
{
	if( m_input_attach_file_filename.empty() )
		return;

	vector<QPDFPageObjectHelper> pages= QPDFPageDocumentHelper( pdf ).getAllPages();
	long num_pages= (long)pages.size();

	if( m_input_attach_file_pagenum== -1 ) { // our signal to prompt the user for a pagenum
		cout << "Please enter the page number you want to attach these files to." << endl;
		cout << "   The first page is 1.  The final page is \"end\"." << endl;
		cout << "   To attach files at the document level, just press Enter." << endl;
		string buff;
		getline( cin, buff );
		if( !buff.empty() && buff.back()== '\r' ) buff.pop_back();
		if( buff.empty() ) { // attach to document
			m_input_attach_file_pagenum= 0;
		}
		else if( buff== "end" ) { // the final page
			m_input_attach_file_pagenum= num_pages;
		}
		else {
			m_input_attach_file_pagenum= 0;
			for( size_t ii= 0; ii< buff.size() && isdigit( (unsigned char)buff[ii] ); ++ii ) {
				m_input_attach_file_pagenum= m_input_attach_file_pagenum* 10+ buff[ii]- '0';
			}
		}
	}
	else if( m_input_attach_file_pagenum== -2 ) { // the final page ("end")
		m_input_attach_file_pagenum= num_pages;
	}

	if( m_input_attach_file_pagenum ) { // attach to a page using annotations
		static const double trans= 27;
		static const double margin= 18;

		if( 0< m_input_attach_file_pagenum &&
				m_input_attach_file_pagenum<= num_pages ) {

			QPDFPageObjectHelper& page= pages[ m_input_attach_file_pagenum- 1 ];
			QPDFObjectHandle page_p= page.getObjectHandle();

			QPDFObjectHandle::Rectangle crop_box= page.getCropBox( false, false ).getArrayAsRectangle();
			double crop_left= min( crop_box.llx, crop_box.urx ), crop_right= max( crop_box.llx, crop_box.urx );
			double crop_bottom= min( crop_box.lly, crop_box.ury ), crop_top= max( crop_box.lly, crop_box.ury );
			double corner_top= crop_top- margin;
			double corner_left= crop_left+ margin;

			QPDFObjectHandle annots_p= page_p.getKey( "/Annots" );
			if( !annots_p.isArray() ) { // create Annots array
				annots_p= QPDFObjectHandle::newArray();
				page_p.replaceKey( "/Annots", annots_p );
			}
			else { // grab corner_top and corner_left from the bottom right of the newest annot
				for( auto annot_p : annots_p.aitems() ) {
					if( annot_p.isDictionary() ) {
						QPDFObjectHandle annot_bbox_p= annot_p.getKey( "/Rect" );
						if( annot_bbox_p.isArray() && annot_bbox_p.getArrayNItems()== 4 &&
								annot_bbox_p.getArrayItem( 1 ).isNumber() &&
								annot_bbox_p.getArrayItem( 2 ).isNumber() )
							{
								corner_top= annot_bbox_p.getArrayItem( 1 ).getNumericValue();
								corner_left= annot_bbox_p.getArrayItem( 2 ).getNumericValue();
							}
					}
				}
			}

			for( string& path : m_input_attach_file_filename ) {
				if( path== "PROMPT" ) {
					prompt_for_filename( "Please enter a filename for attachment:", path );
				}

				string filename= drop_path( path );

				bool ok_b= false;
				QPDFFileSpecObjectHelper fs= make_file_spec( pdf, path, filename, ok_b );
				if( !ok_b ) {
					cerr << "Error: Failed to open attachment file: " << endl;
					cerr << "   " << path << endl;
					cerr << "   Skipping this file." << endl;
					continue;
				}

				// wrap our location over page bounds, if needed
				if( crop_right< corner_left+ trans ) {
					corner_left= crop_left+ margin;
				}
				if( corner_top- trans< crop_bottom ) {
					corner_top= crop_top- margin;
				}

				QPDFObjectHandle annot_p= QPDFObjectHandle::newDictionary();
				annot_p.replaceKey( "/Type", QPDFObjectHandle::newName( "/Annot" ) );
				annot_p.replaceKey( "/Subtype", QPDFObjectHandle::newName( "/FileAttachment" ) );
				annot_p.replaceKey( "/Rect", QPDFObjectHandle::newFromRectangle(
					QPDFObjectHandle::Rectangle( corner_left, corner_top- trans, corner_left+ trans, corner_top ) ) );
				annot_p.replaceKey( "/Contents", QPDFObjectHandle::newUnicodeString( filename ) );
				annot_p.replaceKey( "/FS", fs.getObjectHandle() );
				annot_p.replaceKey( "/Name", QPDFObjectHandle::newName( "/PushPin" ) );
				annot_p.replaceKey( "/F", QPDFObjectHandle::newInteger( 4 ) ); // print
				annot_p.replaceKey( "/P", page_p );
				annot_p= pdf.makeIndirectObject( annot_p );

				annots_p.appendItem( annot_p );

				// advance the location of our annotation
				corner_left+= trans;
				corner_top-= trans;
			}
		}
		else { // error
			cerr << "Error: page number " << m_input_attach_file_pagenum;
			cerr << " is not present in the input PDF." << endl;
		}
	}
	else { // attach to document using the EmbeddedFiles name tree
		QPDFEmbeddedFileDocumentHelper efdh( pdf );

		for( string& path : m_input_attach_file_filename ) {
			if( path== "PROMPT" ) {
				prompt_for_filename( "Please enter a filename for attachment:", path );
			}

			string filename= drop_path( path );

			bool ok_b= false;
			QPDFFileSpecObjectHelper fs= make_file_spec( pdf, path, filename, ok_b );
			if( !ok_b ) {
				cerr << "Error: Failed to open attachment file: " << endl;
				cerr << "   " << path << endl;
				cerr << "   Skipping this file." << endl;
				continue;
			}

			// contruct a name, if necessary, to prevent possible key collision on the name tree
			string key= path;
			{
				int counter= 1;
				while( efdh.getEmbeddedFile( key ) ) { // append a unique suffix
					key= path+ "-"+ to_string( counter++ );
				}
			}

			efdh.replaceEmbeddedFile( key, fs );
		}
	}
}

static string
normalize_pathname( string output_pathname )
{
	if( output_pathname== "PROMPT" ) {
		prompt_for_filename( "Please enter the directory where you want attachments unpacked:",
												 output_pathname );
	}
	if( output_pathname.empty() ) {
		return output_pathname;
	}
	char last= output_pathname.back();
	if( last== PATH_DELIM || last== '/' ) {
		return output_pathname;
	}
	else { // add delim to end
		return output_pathname+ (char)PATH_DELIM;
	}
}

static void
unpack_file( QPDFObjectHandle filespec_p,
						 const string& output_pathname,
						 bool ask_about_warnings_b )
{
	if( !filespec_p.isDictionary() )
		return;

	// pdftk 2.02 required /Type /Filespec (or /F); many writers omit /Type,
	// so we accept file specifications without it
	QPDFObjectHandle type_p= filespec_p.getKey( "/Type" );
	if( type_p.isName() && type_p.getName()!= "/Filespec" && type_p.getName()!= "/F" )
		return;

	QPDFFileSpecObjectHelper fs( filespec_p );
	QPDFObjectHandle f_p= fs.getEmbeddedFileStream();
	if( !f_p.isStream() )
		return;

	// UF introduced in PDF 1.7; getFilename() prefers it over F
	string fn= drop_path( fs.getFilename() );
	if( fn.empty() )
		return;

	// did the user supply a path?
	if( !output_pathname.empty() ) { // prepend it
		fn= output_pathname+ fn; // output_pathname has been normalized, already
	}

	string data;
	try {
		auto buf_p= f_p.getStreamData( qpdf_dl_all );
		data.assign( (const char*)buf_p->getBuffer(), buf_p->getSize() );
	}
	catch( std::exception& e ) {
		cerr << "Error: unable to read the attachment for:" << endl;
		cerr << "   " << fn << " (" << e.what() << ")" << endl;
		cerr << "   Skipping." << endl;
		return;
	}

	if( ask_about_warnings_b ) {
		// test for existing file by this name
		if( file_exists( fn ) ) {
			cout << "Warning: the file: " << fn << " already exists.  Overwrite? (y/n)" << endl;
			string buff;
			getline( cin, buff );
			if( buff.empty() || ( buff[0]!= 'y' && buff[0]!= 'Y' ) ) {
				cout << "   Skipping: " << fn << endl;
				return; // <--- return
			}
		}
	}

	if( !write_file( fn, data ) ) { // error
		cerr << "Error: unable to create the file:" << endl;
		cerr << "   " << fn << endl;
		cerr << "   Skipping." << endl;
	}
}

void
TK_Session::unpack_files( QPDF& pdf )
{
	// output pathname; PROMPT if necessary
	string output_pathname= normalize_pathname( m_output_filename );

	{ // unpack document attachments
		QPDFEmbeddedFileDocumentHelper efdh( pdf );
		if( efdh.hasEmbeddedFiles() ) {
			for( auto& [key, fs_p] : efdh.getEmbeddedFiles() ) {
				unpack_file( fs_p->getObjectHandle(), output_pathname, m_ask_about_warnings_b );
			}
		}
	}

	{ // unpack page attachments
		for( QPDFPageObjectHelper& page : QPDFPageDocumentHelper( pdf ).getAllPages() ) {
			QPDFObjectHandle annots_p= page.getObjectHandle().getKey( "/Annots" );
			if( !annots_p.isArray() )
				continue;
			for( auto annot_p : annots_p.aitems() ) {
				if( annot_p.isDictionary() ) {
					QPDFObjectHandle subtype_p= annot_p.getKey( "/Subtype" );
					if( subtype_p.isName() && subtype_p.getName()== "/FileAttachment" ) {
						unpack_file( annot_p.getKey( "/FS" ), output_pathname, m_ask_about_warnings_b );
					}
				}
			}
		}
	}
}
