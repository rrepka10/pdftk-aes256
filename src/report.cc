/* -*- Mode: C++; tab-width: 2; c-basic-offset: 2 -*- */
/*
	PDFtk, the PDF Toolkit
	Copyright (c) 2003-2013 Steward and Lee, LLC
	QPDF port, 2026

	This program is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 3 of the License, or
	(at your option) any later version.  See LICENSE.txt.

	Reports (dump_data, dump_data_fields, dump_data_annots) and
	update_info.  The report formats are those of pdftk 2.02.
*/

#include <iostream>
#include <sstream>
#include <cstring>
#include <set>
#include <map>
#include <cstdio>

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFObjectHandle.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>
#include <qpdf/QPDFOutlineDocumentHelper.hh>
#include <qpdf/Buffer.hh>

#include "report.h"
#include "util.h"

using namespace std;
using namespace pdftk;

static const string g_uninitString= "PdftkEmptyString";

//
class PdfInfo {
public:
	static const string m_prefix;
	static const string m_begin_mark;
	static const string m_key_label;
	static const string m_value_label;

	string m_key;
	string m_value;

	PdfInfo() : m_key( g_uninitString ), m_value( g_uninitString ) {}
	bool valid() const { return( m_key!= g_uninitString && m_value!= g_uninitString ); }
};
const string PdfInfo::m_prefix= "Info";
const string PdfInfo::m_begin_mark= "InfoBegin";
const string PdfInfo::m_key_label= "InfoKey:";
const string PdfInfo::m_value_label= "InfoValue:";

static ostream& operator<<( ostream& ss, const PdfInfo& ii ) {
	ss << PdfInfo::m_begin_mark << endl;
	ss << PdfInfo::m_key_label << " " << ii.m_key << endl;
	ss << PdfInfo::m_value_label << " " << ii.m_value << endl;
	return ss;
}

const string PdfBookmark::m_prefix= "Bookmark";
const string PdfBookmark::m_begin_mark= "BookmarkBegin";
const string PdfBookmark::m_title_label= "BookmarkTitle:";
const string PdfBookmark::m_level_label= "BookmarkLevel:";
const string PdfBookmark::m_page_number_label= "BookmarkPageNumber:";
PdfBookmark::PdfBookmark() : m_title( g_uninitString ),
														 m_level(-1), m_page_num(-1) {}
bool PdfBookmark::valid() const {
	return( 0< m_level && 0<= m_page_num && m_title!= g_uninitString );
}

ostream& operator<<( ostream& ss, const PdfBookmark& bb ) {
	ss << PdfBookmark::m_begin_mark << endl;
	ss << PdfBookmark::m_title_label << " " << bb.m_title << endl;
	ss << PdfBookmark::m_level_label << " " << bb.m_level << endl;
	ss << PdfBookmark::m_page_number_label << " " << bb.m_page_num << endl;
	return ss;
}

//
class PdfPageLabel {
public:
	static const string m_prefix;
	static const string m_begin_mark;
};
const string PdfPageLabel::m_prefix= "PageLabel";
const string PdfPageLabel::m_begin_mark= "PageLabelBegin";

//
class PdfPageMedia {
public:
	static const string m_prefix;
	static const string m_begin_mark;
};
const string PdfPageMedia::m_prefix= "PageMedia";
const string PdfPageMedia::m_begin_mark= "PageMediaBegin";

////
//
class PdfData {
public:
	vector<PdfInfo> m_info;
	vector<PdfBookmark> m_bookmarks;

	int m_num_pages;

	string m_id_0;
	string m_id_1;

	PdfData() : m_info(), m_bookmarks(), m_num_pages(-1),
							m_id_0( g_uninitString ), m_id_1( g_uninitString ) {}
};

///////
////
//

string
PdfStringToOutput( QPDFObjectHandle oh, bool utf8_b )
{
	if( oh.isString() ) {
		string utf8= oh.getUTF8Value();
		return utf8_b ? utf8 : utf8_to_xml_entities( utf8 );
	}
	return string();
}

string
PdfNameToOutput( QPDFObjectHandle oh )
{
	if( oh.isName() ) {
		string nn= oh.getName(); // already #-decoded, with a leading slash
		if( !nn.empty() && nn[0]== '/' )
			nn= nn.substr( 1 );
		return utf8_to_xml_entities( nn );
	}
	return string();
}

static map< QPDFObjGen, int >
MapPageNumbers( QPDF& pdf )
{
	// zero-based page numbers, keyed by page object
	map< QPDFObjGen, int > page_numbers;
	int ii= 0;
	for( auto& page : QPDFPageDocumentHelper( pdf ).getAllPages() ) {
		page_numbers[ page.getObjectHandle().getObjGen() ]= ii++;
	}
	return page_numbers;
}

static int
ReadOutlines( vector<PdfBookmark>& bookmark_data,
							QPDFObjectHandle outline_p,
							int level, // top caller passes in zero
							QPDF& pdf,
							QPDFOutlineDocumentHelper& odh,
							const map< QPDFObjGen, int >& page_numbers,
							set< QPDFObjGen >& visited,
							bool utf8_b )
{
	int ret_val= 0;

	while( outline_p.isDictionary() ) {

		// guard against circular outline structures
		if( outline_p.isIndirect() ) {
			if( visited.count( outline_p.getObjGen() ) )
				break;
			visited.insert( outline_p.getObjGen() );
		}

		// load this with collected data, then add to vector
		PdfBookmark bookmark;

		// the title
		QPDFObjectHandle title_p= outline_p.getKey( "/Title" );
		if( title_p.isString() ) {
			bookmark.m_title= PdfStringToOutput( title_p, utf8_b );
		}
		else { // error
			ret_val= 1;
		}

		// the level; 1-based to jive with HTML heading level concept
		bookmark.m_level= level+ 1;

		// page number, 1-based;
		// a zero value indicates no page destination or an error
		{
			bool fail_b= false;

			// the destination object may take be in a couple different places
			// and may take a couple, different forms
			QPDFObjectHandle destination_p= QPDFObjectHandle::newNull();
			if( outline_p.hasKey( "/Dest" ) ) {
				destination_p= outline_p.getKey( "/Dest" );
			}
			else if( outline_p.hasKey( "/A" ) ) {
				QPDFObjectHandle action_p= outline_p.getKey( "/A" );
				if( action_p.isDictionary() ) {
					QPDFObjectHandle s_p= action_p.getKey( "/S" );
					if( s_p.isName() ) {
						if( s_p.getName()== "/GoTo" ) {
							destination_p= action_p.getKey( "/D" );
						}
						// else immediate action is not a link in this document; not an error
					}
					else { // error
						fail_b= true;
					}
				}
				else { // error
					fail_b= true;
				}
			}
			else { // unexpected
				fail_b= true;
			}

			// named destination?
			if( destination_p.isName() || destination_p.isString() ) {
				destination_p= odh.resolveNamedDest( destination_p );
			}
			if( destination_p.isDictionary() && destination_p.hasKey( "/D" ) ) {
				destination_p= destination_p.getKey( "/D" );
			}

			// destination is an array
			if( destination_p.isArray() && 0< destination_p.getArrayNItems() ) {
				QPDFObjectHandle page_p= destination_p.getArrayItem( 0 );
				auto it= page_p.isDictionary() ? page_numbers.find( page_p.getObjGen() ) : page_numbers.end();
				if( it!= page_numbers.end() ) {
					bookmark.m_page_num= it->second+ 1;
				}
				else { // error
					fail_b= true;
				}
			}
			else { // error
				fail_b= true;
			}

			if( fail_b ) { // output our 'null page reference' code
				bookmark.m_page_num= 0;
			}
		}

		// add bookmark to collected data
		if( 0< bookmark.m_level )
			bookmark_data.push_back( bookmark );

		// recurse into any children
		if( outline_p.hasKey( "/First" ) ) {
			QPDFObjectHandle child_p= outline_p.getKey( "/First" );
			if( child_p.isDictionary() ) {
				ret_val+= ReadOutlines( bookmark_data, child_p, level+ 1, pdf, odh, page_numbers, visited, utf8_b );
			}
		}

		// iterate over siblings
		if( outline_p.hasKey( "/Next" ) ) {
			outline_p= outline_p.getKey( "/Next" );
		}
		else // break out of loop
			break;
	}

	return ret_val;
}

int
ReadOutlines( vector<PdfBookmark>& bookmark_data, QPDF& pdf, bool utf8_b )
{
	QPDFObjectHandle outlines_p= pdf.getRoot().getKey( "/Outlines" );
	if( outlines_p.isDictionary() ) {
		QPDFObjectHandle top_outline_p= outlines_p.getKey( "/First" );
		if( top_outline_p.isDictionary() ) {
			QPDFOutlineDocumentHelper odh( pdf );
			auto page_numbers= MapPageNumbers( pdf );
			set< QPDFObjGen > visited;
			return ReadOutlines( bookmark_data, top_outline_p, 0, pdf, odh, page_numbers, visited, utf8_b );
		}
	}
	return 0;
}

static void
ReportInfo( ostream& ofs,
						QPDFObjectHandle info_p,
						bool utf8_b )
{
	if( info_p.isDictionary() ) {
		// iterate over Info keys
		for( const string& key : info_p.getKeys() ) {
			QPDFObjectHandle value_p= info_p.getKey( key );

			// don't output empty keys or values
			if( 1< key.size() &&
					value_p.isString() &&
					!value_p.getUTF8Value().empty() )
				{ // ouput
					ofs << PdfInfo::m_begin_mark << endl;
					ofs << PdfInfo::m_key_label << " " << PdfNameToOutput( QPDFObjectHandle::newName( key ) ) << endl;
					ofs << PdfInfo::m_value_label << " " << PdfStringToOutput( value_p, utf8_b ) << endl;
				}
		}
	}
}

static void
ReportPageLabels( ostream& ofs,
									QPDFObjectHandle numtree_node_p,
									bool utf8_b,
									int depth= 0 )
	// if *numtree_node_p has Nums, report them;
	// else if *numtree_node_p has Kids, recurse
	// output 1-based page numbers; that's what we do for bookmarks
{
	if( 64< depth ) return; // malformed (circular) tree

	QPDFObjectHandle nums_p= numtree_node_p.getKey( "/Nums" );
	if( nums_p.isArray() ) {
		// report page numbers
		int nn= nums_p.getArrayNItems();
		for( int labels_ii= 0; labels_ii+ 1< nn; labels_ii+= 2 ) {

			// label index
			QPDFObjectHandle index_p= nums_p.getArrayItem( labels_ii );

			// label dictionary
			QPDFObjectHandle label_p= nums_p.getArrayItem( labels_ii+ 1 );

			if( index_p.isInteger() && label_p.isDictionary() )
				{
					ofs << PdfPageLabel::m_begin_mark << endl;

					// PageLabelNewIndex
					ofs << "PageLabelNewIndex: " << (long)( index_p.getIntValue() )+ 1 << endl;

					{ // PageLabelStart
						ofs << "PageLabelStart: ";
						QPDFObjectHandle start_p= label_p.getKey( "/St" );
						if( start_p.isInteger() ) {
							ofs << (long)( start_p.getIntValue() ) << endl;
						}
						else {
							ofs << "1" << endl; // the default
						}
					}

					{ // PageLabelPrefix
						QPDFObjectHandle prefix_p= label_p.getKey( "/P" );
						if( prefix_p.isString() ) {
							ofs << "PageLabelPrefix: " << PdfStringToOutput( prefix_p, utf8_b ) << endl;
						}
					}

					{ // PageLabelNumStyle
						QPDFObjectHandle style_p= label_p.getKey( "/S" );
						ofs << "PageLabelNumStyle: ";
						if( style_p.isName() ) {
							string style= style_p.getName();
							if( style== "/D" ) {
								ofs << "DecimalArabicNumerals" << endl;
							}
							else if( style== "/R" ) {
								ofs << "UppercaseRomanNumerals" << endl;
							}
							else if( style== "/r" ) {
								ofs << "LowercaseRomanNumerals" << endl;
							}
							else if( style== "/A" ) {
								ofs << "UppercaseLetters" << endl;
							}
							else if( style== "/a" ) {
								ofs << "LowercaseLetters" << endl;
							}
							else { // error
								ofs << "[PDFTK ERROR]" << endl;
							}
						}
						else { // default
							ofs << "NoNumber" << endl;
						}
					}
				}
			else { // error
				ofs << "[PDFTK ERROR: INVALID label_p IN ReportPageLabelNode]" << endl;
			}
		}
	}
	else { // try recursing
		QPDFObjectHandle kids_p= numtree_node_p.getKey( "/Kids" );
		if( kids_p.isArray() ) {
			for( auto kid_p : kids_p.aitems() ) {
				if( kid_p.isDictionary() ) {
					// recurse
					ReportPageLabels( ofs, kid_p, utf8_b, depth+ 1 );
				}
				else { // error
					ofs << "[PDFTK ERROR: INVALID kid_p]" << endl;
				}
			}
		}
		else { // error; a number tree must have one or the other
			ofs << "[PDFTK ERROR: INVALID PAGE LABEL NUMBER TREE]" << endl;
		}
	}
}

class FormField {
	public:
	string m_ft; // type
	string m_tt; // name
	string m_tu; // alt. name
	int m_ff; // flags
	set< string > m_vv; // value -- may be an array
	string m_dv; // default value

	// variable-text features
	int m_qq; // quadding (justification)
	string m_ds; // default style (rich text)
	string m_rv; // rich text value

	int m_maxlen;

	// for checkboxes and such
	set< string > m_states; // possible states
	string m_state;

	FormField() : m_ft(), m_tt(), m_tu(), m_ff(0), m_vv(), m_dv(),
								m_qq(0), m_ds(), m_rv(),
								m_maxlen(0),
								m_states(), m_state() {}
};

static void
OutputFormField( ostream& ofs,
								 const FormField& ff )
{
	ofs << "---" << endl; // delim
	ofs << "FieldType: " << ff.m_ft << endl;
	ofs << "FieldName: " << ff.m_tt << endl;
	if( !ff.m_tu.empty() )
		ofs << "FieldNameAlt: " << ff.m_tu << endl;
	ofs << "FieldFlags: " << ff.m_ff << endl;
	if( !ff.m_vv.empty() ) {
		for( set< string >::const_iterator it= ff.m_vv.begin(); it!= ff.m_vv.end(); ++it )
			ofs << "FieldValue: " << (*it) << endl;
	}
	if( !ff.m_dv.empty() )
		ofs << "FieldValueDefault: " << ff.m_dv << endl;

	ofs << "FieldJustification: ";
	switch( ff.m_qq ) {
	case 0:
		ofs << "Left";
		break;
	case 1:
		ofs << "Center";
		break;
	case 2:
		ofs << "Right";
		break;
	default:
		ofs << ff.m_qq;
		break;
	}
	ofs << endl;

	if( !ff.m_ds.empty() )
		ofs << "FieldStyleDefault: " << ff.m_ds << endl;
	if( !ff.m_rv.empty() )
		ofs << "FieldValueRichText: " << ff.m_rv << endl;
	if( 0< ff.m_maxlen )
		ofs << "FieldMaxLength: " << ff.m_maxlen << endl;

	for( set< string >::const_iterator it= ff.m_states.begin();
			 it!= ff.m_states.end(); ++it )
		{
			ofs << "FieldStateOption: " << *it << endl;
		}
}

static void
CollectStateNames( QPDFObjectHandle ap_p, const char* key, FormField& acc_state )
{
	QPDFObjectHandle n_p= ap_p.getKey( key );
	if( n_p.isDictionary() ) {
		for( const string& nn : n_p.getKeys() ) {
			acc_state.m_states.insert( PdfNameToOutput( QPDFObjectHandle::newName( nn ) ) );
		}
	}
}

static bool
ReportAcroFormFields( ostream& ofs,
											QPDFObjectHandle kids_array_p,
											FormField& acc_state,
											bool utf8_b,
											set< QPDFObjGen >& visited )
{
	FormField prev_state= acc_state;
	bool ret_val_b= false;

	for( auto kid_p : kids_array_p.aitems() ) {
		if( !kid_p.isDictionary() )
			continue;
		if( kid_p.isIndirect() ) { // guard against circular field trees
			if( visited.count( kid_p.getObjGen() ) )
				continue;
			visited.insert( kid_p.getObjGen() );
		}

		// field type
		if( kid_p.hasKey( "/FT" ) ) {
			QPDFObjectHandle ft_p= kid_p.getKey( "/FT" );
			if( ft_p.isName() ) {
				string ft= ft_p.getName();
				if( ft== "/Btn" ) { // button
					acc_state.m_ft= "Button";
				}
				else if( ft== "/Tx" ) { // text
					acc_state.m_ft= "Text";
				}
				else if( ft== "/Ch" ) { // choice
					acc_state.m_ft= "Choice";
				}
				else if( ft== "/Sig" ) { // signature
					acc_state.m_ft= "Signature";
				}
				else { // warning
					cerr << "pdftk Warning in ReportAcroFormFields(): unexpected field type;" << endl;
				}
			}
		}

		// field name; special inheritance rule: prepend parent name
		if( kid_p.hasKey( "/T" ) ) {
			QPDFObjectHandle pdfs_p= kid_p.getKey( "/T" );
			if( pdfs_p.isString() ) {
				if( !acc_state.m_tt.empty() ) {
					acc_state.m_tt+= ".";
				}
				acc_state.m_tt+= PdfStringToOutput( pdfs_p, utf8_b );
			}
		}

		// field alt. name
		if( kid_p.hasKey( "/TU" ) ) {
			QPDFObjectHandle pdfs_p= kid_p.getKey( "/TU" );
			if( pdfs_p.isString() ) {
				acc_state.m_tu= PdfStringToOutput( pdfs_p, utf8_b );
			}
		}
		else {
			acc_state.m_tu.erase();
		}

		// field flags; inheritable
		if( kid_p.hasKey( "/Ff" ) ) {
			QPDFObjectHandle pdfs_p= kid_p.getKey( "/Ff" );
			if( pdfs_p.isInteger() ) {
				acc_state.m_ff= pdfs_p.getIntValueAsInt();
			}
		}

		// field value; inheritable; may be string or name
		if( kid_p.hasKey( "/V" ) ) {
			QPDFObjectHandle pdfs_p= kid_p.getKey( "/V" );

			if( pdfs_p.isString() ) {
				acc_state.m_vv.insert( PdfStringToOutput( pdfs_p, utf8_b ) );
			}
			else if( pdfs_p.isName() ) {
				acc_state.m_vv.insert( PdfNameToOutput( pdfs_p ) );
			}
			else if( pdfs_p.isArray() ) {
				// multiple selections
				for( auto vv_p : pdfs_p.aitems() ) {
					if( vv_p.isString() ) {
						acc_state.m_vv.insert( PdfStringToOutput( vv_p, utf8_b ) );
					}
					else if( vv_p.isName() ) {
						acc_state.m_vv.insert( PdfNameToOutput( vv_p ) );
					}
				}
			}
		}

		// default value; inheritable
		if( kid_p.hasKey( "/DV" ) ) {
			QPDFObjectHandle pdfs_p= kid_p.getKey( "/DV" );
			if( pdfs_p.isString() ) {
				acc_state.m_dv= PdfStringToOutput( pdfs_p, utf8_b );
			}
		}

		// quadding; inheritable
		if( kid_p.hasKey( "/Q" ) ) {
			QPDFObjectHandle pdfs_p= kid_p.getKey( "/Q" );
			if( pdfs_p.isInteger() ) {
				acc_state.m_qq= pdfs_p.getIntValueAsInt();
			}
		}

		// default style
		if( kid_p.hasKey( "/DS" ) ) {
			QPDFObjectHandle pdfs_p= kid_p.getKey( "/DS" );
			if( pdfs_p.isString() ) {
				acc_state.m_ds= PdfStringToOutput( pdfs_p, utf8_b );
			}
		}
		else {
			acc_state.m_ds.erase();
		}

		// rich text value; may be a string or a stream
		if( kid_p.hasKey( "/RV" ) ) {
			QPDFObjectHandle pdfo_p= kid_p.getKey( "/RV" );
			if( pdfo_p.isString() ) { // string
				acc_state.m_rv= PdfStringToOutput( pdfo_p, utf8_b );
			}
			else if( pdfo_p.isStream() ) { // stream
				try {
					auto buf_p= pdfo_p.getStreamData( qpdf_dl_generalized );
					acc_state.m_rv= string( (const char*)buf_p->getBuffer(), buf_p->getSize() );
				}
				catch( std::exception& ) {
					acc_state.m_rv.erase();
				}
			}
		}
		else {
			acc_state.m_rv.erase();
		}

		// maximum length; inheritable
		if( kid_p.hasKey( "/MaxLen" ) ) {
			QPDFObjectHandle pdfs_p= kid_p.getKey( "/MaxLen" );
			if( pdfs_p.isInteger() ) {
				acc_state.m_maxlen= pdfs_p.getIntValueAsInt();
			}
		}

		// available states
		if( kid_p.hasKey( "/AP" ) ) {
			QPDFObjectHandle ap_p= kid_p.getKey( "/AP" );
			if( ap_p.isDictionary() ) {
				// this is one way to cull button option names: iterate over
				// appearance state names
				CollectStateNames( ap_p, "/N", acc_state );
				CollectStateNames( ap_p, "/D", acc_state );
			}
		}

		// list-box / combo-box possible states
		if( kid_p.hasKey( "/Opt" ) ) {
			QPDFObjectHandle kid_opts_p= kid_p.getKey( "/Opt" );
			if( kid_opts_p.isArray() ) {
				for( auto opt_p : kid_opts_p.aitems() ) {
					if( opt_p.isString() ) {
						acc_state.m_states.insert( PdfStringToOutput( opt_p, utf8_b ) );
					}
				}
			}
		}

		if( kid_p.hasKey( "/Kids" ) ) { // recurse
			QPDFObjectHandle kid_kids_p= kid_p.getKey( "/Kids" );
			if( kid_kids_p.isArray() ) {

				bool kids_have_names_b=
					ReportAcroFormFields( ofs, kid_kids_p, acc_state, utf8_b, visited );

				if( !kids_have_names_b &&
						kid_p.hasKey( "/T" ) )
					{
						// dump form field
						OutputFormField( ofs, acc_state );
					}

				// reset state;
				acc_state= prev_state;
			}
		}
		else if( kid_p.hasKey( "/T" ) ) {
			// term. field; dump form field
			OutputFormField( ofs, acc_state );

			// reset state;
			acc_state= prev_state;

			// record presense of field name
			ret_val_b= true;
		}
	}

	return ret_val_b;
}

void
ReportAcroFormFields( ostream& ofs,
											QPDF& pdf,
											bool utf8_b )
{
	QPDFObjectHandle acro_form_p= pdf.getRoot().getKey( "/AcroForm" );
	if( acro_form_p.isDictionary() ) {
		QPDFObjectHandle fields_p= acro_form_p.getKey( "/Fields" );
		if( fields_p.isArray() ) {
			// enter recursion
			FormField root_field_state;
			set< QPDFObjGen > visited;
			ReportAcroFormFields( ofs, fields_p, root_field_state, utf8_b, visited );
		}
	}
}

struct PdfRect {
	double left= 0, bottom= 0, right= 0, top= 0;
};

static PdfRect
NormalizedRect( QPDFObjectHandle box )
{
	PdfRect rr;
	if( box.isArray() && box.getArrayNItems()== 4 ) {
		double vv[4]= { 0, 0, 0, 0 };
		for( int ii= 0; ii< 4; ++ii ) {
			QPDFObjectHandle nn= box.getArrayItem( ii );
			vv[ii]= nn.isNumber() ? nn.getNumericValue() : 0.0;
		}
		rr.left= min( vv[0], vv[2] );
		rr.right= max( vv[0], vv[2] );
		rr.bottom= min( vv[1], vv[3] );
		rr.top= max( vv[1], vv[3] );
	}
	return rr;
}

static int
PageRotation( QPDFPageObjectHelper& page )
{
	QPDFObjectHandle rot= page.getAttribute( "/Rotate", false );
	int rr= rot.isInteger() ? rot.getIntValueAsInt() : 0;
	rr%= 360;
	if( rr< 0 ) rr+= 360;
	return rr;
}

void
ReportOnPdf( ostream& ofs,
						 QPDF& pdf,
						 bool utf8_b )
{
	QPDFObjectHandle trailer_p= pdf.getTrailer();
	{ // trailer data
		{ // metadata
			QPDFObjectHandle info_p= trailer_p.getKey( "/Info" );
			if( info_p.isDictionary() ) {
				ReportInfo( ofs, info_p, utf8_b );
			}
			else { // warning
				cerr << "Warning: no info dictionary found" << endl;
			}
		}

		{ // pdf ID; optional
			QPDFObjectHandle id_p= trailer_p.getKey( "/ID" );
			if( id_p.isArray() ) {
				int nn= id_p.getArrayNItems();
				for( int ii= 0; ii< nn; ++ii ) {
					ofs << "PdfID" << ii << ": ";

					QPDFObjectHandle id_ss_p= id_p.getArrayItem( ii );
					if( id_ss_p.isString() ) {
						string bb= id_ss_p.getStringValue();
						char buff[8]= "";
						for( unsigned char cc : bb ) {
							snprintf( buff, sizeof(buff), "%02x", cc );
							ofs << buff;
						}
					}
					else { // error
						cerr << "pdftk Error in ReportOnPdf(): invalid pdf id array string;" << endl;
					}

					ofs << endl;
				}
			}
		}
	}

	vector<QPDFPageObjectHelper> pages= QPDFPageDocumentHelper( pdf ).getAllPages();
	size_t numPages= pages.size();

	{ // number of pages and outlines
		ofs << "NumberOfPages: " << (unsigned int)numPages << endl;

		// outlines; optional
		vector<PdfBookmark> bookmark_data;
		ReadOutlines( bookmark_data, pdf, utf8_b );
		for( auto& bb : bookmark_data ) {
			ofs << bb;
		}
	}

	{ // page metrics, rotation, stamptkData
		for( size_t ii= 1; ii<= numPages; ++ii ) {
			QPDFPageObjectHelper& page= pages[ii- 1];

			ofs << PdfPageMedia::m_begin_mark << endl;
			ofs << "PageMediaNumber: " << (unsigned int)ii << endl;

			ofs << "PageMediaRotation: " << (unsigned int)PageRotation( page ) << endl;

			PdfRect page_rect= NormalizedRect( page.getMediaBox( false ) );
			ofs << "PageMediaRect: "
					<< (float)( page_rect.left ) << " "
					<< (float)( page_rect.bottom ) << " "
					<< (float)( page_rect.right ) << " "
					<< (float)( page_rect.top ) << endl;
			ofs << "PageMediaDimensions: "
					<< (float)( page_rect.right- page_rect.left ) << " "
					<< (float)( page_rect.top- page_rect.bottom ) << endl;

			PdfRect page_crop= NormalizedRect( page.getCropBox( false, false ) );
			if( !( page_crop.left== page_rect.left &&
						 page_crop.bottom== page_rect.bottom &&
						 page_crop.right== page_rect.right &&
						 page_crop.top== page_rect.top ) )
				{
					ofs << "PageMediaCropRect: "
							<< (float)( page_crop.left ) << " "
							<< (float)( page_crop.bottom ) << " "
							<< (float)( page_crop.right ) << " "
							<< (float)( page_crop.top ) << endl;
				}

			QPDFObjectHandle stamptkData_p= page.getObjectHandle().getKey( "/stamptkData" );
			if( stamptkData_p.isString() ) {
				ofs << "PageMediaStamptkData: " << PdfStringToOutput( stamptkData_p, utf8_b ) << endl;
			}
		}
	}

	{ // page labels (a/k/a logical page numbers)
		QPDFObjectHandle pagelabels_p= pdf.getRoot().getKey( "/PageLabels" );
		if( pagelabels_p.isDictionary() ) {
			ReportPageLabels( ofs, pagelabels_p, utf8_b );
		}
	}

} // end: ReportOnPdf

//////
////  import data to PDF
//

static const char empty_string[]= "";
static const char*
BufferString( const char* buff, int buff_ii= 0 )
{
	if( isspace( (unsigned char)buff[buff_ii] ) ) // one or no spaces before data
		++buff_ii;
	return( buff[buff_ii] ? (buff+ buff_ii) : empty_string );
}
static int
BufferInt( const char* buff, int buff_ii= 0 )
{
	int ret_val= 0;
	if( isspace( (unsigned char)buff[buff_ii] ) ) // one or no spaces before data
		++buff_ii;
	while( buff[buff_ii] && '0'<= buff[buff_ii] && buff[buff_ii]<= '9' ) {
		ret_val*= 10;
		ret_val+= (buff[buff_ii]- '0');
		++buff_ii;
	}
	return ret_val;
}

static bool
LoadString( string& ss, const char* buff, const char* label ) {
	size_t label_len= strlen( label );
	if( strncmp( buff, label, label_len )== 0 ) {
		if( ss== g_uninitString ) {
			ss= BufferString( buff, (int)label_len );
		}
		else { // warning
			cerr << "pdftk Warning: " << label << " (" << ss << ") already loaded when reading new " << label << " (" << BufferString( buff, (int)label_len ) << ") -- skipping newer item" << endl;
		}
		return true;
	}
	return false;
}
static bool
LoadInt( int& ii, const char* buff, const char* label ) {
	size_t label_len= strlen( label );
	if( strncmp( buff, label, label_len )== 0 ) {
		if( ii< 0 ) { // uninitialized ints are -1
			ii= BufferInt( buff, (int)label_len );
		}
		else { // warning
			cerr << "pdftk Warning: " << label << " (" << ii << ") not empty when reading new " << label << " (" << BufferInt( buff, (int)label_len ) << ") -- skipping newer item" << endl;
		}
		return true;
	}
	return false;
}

static int
LoadDataFile( istream& ifs,
							PdfData* pdf_data_p )
{
	if( ifs ) {
		string line;
		string buff_prev;
		size_t buff_prev_len= 0;

		PdfInfo info;
		bool info_b= false;

		PdfBookmark bookmark;
		bool bookmark_b= false;

		bool more_b= true;
		while( more_b ) {
			more_b= (bool)getline( ifs, line );
			if( !line.empty() && line.back()== '\r' ) // tolerate CRLF line endings
				line.pop_back();
			if( !more_b )
				line.clear();
			const char* buff= line.c_str();

			if( !more_b ||
					strncmp( buff, PdfInfo::m_begin_mark.c_str(), PdfInfo::m_begin_mark.length() )== 0 ||
					strncmp( buff, PdfBookmark::m_begin_mark.c_str(), PdfBookmark::m_begin_mark.length() )== 0 ||
					strncmp( buff, PdfPageLabel::m_begin_mark.c_str(), PdfPageLabel::m_begin_mark.length() )== 0 ||
					( buff_prev_len && strncmp( buff, buff_prev.c_str(), buff_prev_len )!= 0 ) )
			{ // start of a new record or end of file
				// pack data and reset

				if( info_b ) {
					if( info.valid() ) {
						pdf_data_p->m_info.push_back( info );
					}
					else { // warning
						cerr << "pdftk Warning: data info record not valid -- skipped; data:" << endl;
						cerr << info;
					}
				}
				else if( bookmark_b ) {
					if( bookmark.valid() ) {
						pdf_data_p->m_bookmarks.push_back( bookmark );
					}
					else { // warning
						cerr << "pdftk Warning: data bookmark record not valid -- skipped; data:" << endl;
						cerr << bookmark;
					}
				}

				// reset
				buff_prev.clear();
				buff_prev_len= 0;
				//
				info= PdfInfo();
				info_b= false;
				//
				bookmark= PdfBookmark();
				bookmark_b= false;
			}
			if( !more_b )
				break;

			// whitespace or comment; skip
			if( buff[0]== 0 || buff[0]== '#' ) {
				continue;
			}

			// info record
			else if( strncmp( buff, PdfInfo::m_prefix.c_str(), PdfInfo::m_prefix.length() )== 0 ) {
				buff_prev_len= PdfInfo::m_prefix.length();
				info_b= true;

				if( strncmp( buff, PdfInfo::m_begin_mark.c_str(), PdfInfo::m_begin_mark.length() )== 0 ||
						LoadString( info.m_key, buff, PdfInfo::m_key_label.c_str() ) ||
						LoadString( info.m_value, buff, PdfInfo::m_value_label.c_str() ) )
					{
						// success
					}
				else { // warning
					cerr << "pdftk Warning: unexpected Info case in LoadDataFile(); continuing" << endl;
				}
			}

			// bookmark record
			else if( strncmp( buff, PdfBookmark::m_prefix.c_str(), PdfBookmark::m_prefix.length() )== 0 ) {
				buff_prev_len= PdfBookmark::m_prefix.length();
				bookmark_b= true;

				if( strncmp( buff, PdfBookmark::m_begin_mark.c_str(), PdfBookmark::m_begin_mark.length() )== 0 ||
						LoadString( bookmark.m_title, buff, PdfBookmark::m_title_label.c_str() ) ||
						LoadInt( bookmark.m_level, buff, PdfBookmark::m_level_label.c_str() ) ||
						LoadInt( bookmark.m_page_num, buff, PdfBookmark::m_page_number_label.c_str() ) )
					{
						// success
					}
				else { // warning
					cerr << "pdftk Warning: unexpected Bookmark case in LoadDataFile(); continuing" << endl;
				}
			}

			// page label record
			else if( strncmp( buff, PdfPageLabel::m_prefix.c_str(), PdfPageLabel::m_prefix.length() )== 0 ) {
				buff_prev_len= 0;
				// TODO
			}

			// page media record
			else if( strncmp( buff, PdfPageMedia::m_prefix.c_str(), PdfPageMedia::m_prefix.length() )== 0 ) {
				buff_prev_len= 0;
				// TODO
			}

			// pdf id
			else if( strncmp( buff, "PdfID", 5 )== 0 ) {
				buff_prev_len= 0; // not a record

				if( LoadString( pdf_data_p->m_id_0, buff, "PdfID0:" ) ||
						LoadString( pdf_data_p->m_id_1, buff, "PdfID1:" ) )
					{
						// success
					}
				else { // warning
					cerr << "pdftk Warning: unexpected PdfID case in LoadDataFile(); continuing" << endl;
				}
			}

			// number of pages
			else if( LoadInt( pdf_data_p->m_num_pages, buff, "NumberOfPages:" ) ) {
				buff_prev_len= 0; // not a record
			}

			else { // warning
				cerr << "pdftk Warning: unexpected case 1 in LoadDataFile(); continuing" << endl;
			}

			if( buff_prev_len )
				buff_prev= line.substr( 0, buff_prev_len );
			else
				buff_prev.clear();
		}
	}
	else { // error
		cerr << "pdftk Error in LoadDataFile(): invalid istream;" << endl;
	}

	return 0; // success
}

static string
TextToUtf8( const string& ss, bool utf8_b )
{
	return utf8_b ? ss : xml_entities_to_utf8( ss );
}

int
BuildBookmarks( QPDF& pdf,
								const vector<PdfBookmark>& bookmarks,
								const vector<QPDFObjectHandle>& page_objs,
								int page_num_offset,
								bool titles_are_utf8_b,
								QPDFObjectHandle outlines )
{
	// Build the outline tree.  Like pdftk 2.02, a bookmark that jumps
	// more than one level deeper than its predecessor gets placeholder
	// parents with empty titles.
	struct Node {
		QPDFObjectHandle dict;
		int level;
		vector<size_t> kids;
	};
	vector<Node> nodes;
	nodes.push_back( Node{ outlines, 0, {} } ); // root

	vector<size_t> stack{ 0 };
	int num_bookmarks_total= 0;

	auto make_node= [&]( int level, const string& title_utf8, int page_num ) -> size_t {
		QPDFObjectHandle dict= pdf.makeIndirectObject( QPDFObjectHandle::newDictionary() );
		dict.replaceKey( "/Title", QPDFObjectHandle::newUnicodeString( title_utf8 ) );
		if( 0< page_num ) {
			int idx= page_num+ page_num_offset- 1;
			if( 0<= idx && idx< (int)page_objs.size() ) {
				QPDFObjectHandle dest= QPDFObjectHandle::newArray();
				dest.appendItem( page_objs[idx] );
				dest.appendItem( QPDFObjectHandle::newName( "/Fit" ) );
				dict.replaceKey( "/Dest", dest );
			}
		}
		nodes.push_back( Node{ dict, level, {} } );
		size_t id= nodes.size()- 1;
		nodes[ stack.back() ].kids.push_back( id );
		++num_bookmarks_total;
		return id;
	};

	for( const PdfBookmark& bb : bookmarks ) {
		if( bb.m_level< 1 )
			continue;
		while( 1< stack.size() && bb.m_level<= nodes[ stack.back() ].level )
			stack.pop_back();
		while( nodes[ stack.back() ].level< bb.m_level- 1 ) { // add missing level
			stack.push_back( make_node( nodes[ stack.back() ].level+ 1, "", 0 ) );
		}
		stack.push_back( make_node( bb.m_level, TextToUtf8( bb.m_title, titles_are_utf8_b ), bb.m_page_num ) );
	}

	// wire up the tree
	for( size_t nn= 0; nn< nodes.size(); ++nn ) {
		Node& node= nodes[nn];
		if( node.kids.empty() )
			continue;
		for( size_t kk= 0; kk< node.kids.size(); ++kk ) {
			QPDFObjectHandle kid= nodes[ node.kids[kk] ].dict;
			kid.replaceKey( "/Parent", node.dict );
			if( 0< kk )
				kid.replaceKey( "/Prev", nodes[ node.kids[kk- 1] ].dict );
			if( kk+ 1< node.kids.size() )
				kid.replaceKey( "/Next", nodes[ node.kids[kk+ 1] ].dict );
		}
		node.dict.replaceKey( "/First", nodes[ node.kids.front() ].dict );
		node.dict.replaceKey( "/Last", nodes[ node.kids.back() ].dict );
		node.dict.replaceKey( "/Count", QPDFObjectHandle::newInteger(
			nn== 0 ? num_bookmarks_total : (long long)node.kids.size() ) );
	}

	return num_bookmarks_total;
}

bool
UpdateInfo( QPDF& pdf,
						istream& ifs,
						bool utf8_b )
{
	bool ret_val_b= true;

	PdfData pdf_data;
	if( LoadDataFile( ifs, &pdf_data )== 0 ) {

		QPDFObjectHandle trailer_p= pdf.getTrailer();
		QPDFObjectHandle root_p= pdf.getRoot();

		// bookmarks
		if( !pdf_data.m_bookmarks.empty() ) {

			vector<QPDFObjectHandle> page_objs;
			for( auto& page : QPDFPageDocumentHelper( pdf ).getAllPages() )
				page_objs.push_back( page.getObjectHandle() );

			QPDFObjectHandle outlines_p= pdf.makeIndirectObject( QPDFObjectHandle::newDictionary() );
			outlines_p.replaceKey( "/Type", QPDFObjectHandle::newName( "/Outlines" ) );
			BuildBookmarks( pdf, pdf_data.m_bookmarks, page_objs, 0, utf8_b, outlines_p );

			// insert into document; the old bookmarks are dropped when written
			root_p.replaceKey( "/Outlines", outlines_p );
		}

		// metadata
		if( !pdf_data.m_info.empty() ) {
			QPDFObjectHandle info_p= trailer_p.getKey( "/Info" );
			if( !info_p.isDictionary() ) { // create an Info dictionary
				info_p= pdf.makeIndirectObject( QPDFObjectHandle::newDictionary() );
				trailer_p.replaceKey( "/Info", info_p );
			}

			for( const PdfInfo& ii : pdf_data.m_info ) {
				string key= "/"+ xml_entities_to_utf8( ii.m_key );
				if( ii.m_value.empty() ) {
					info_p.removeKey( key );
				}
				else {
					info_p.replaceKey( key, QPDFObjectHandle::newUnicodeString( TextToUtf8( ii.m_value, utf8_b ) ) );
				}
			}
		}
	}
	else { // error
		cerr << "pdftk Error in UpdateInfo(): LoadDataFile() failure;" << endl;
	}

	return ret_val_b;
}

static void
ReportAction( ostream& ofs,
							QPDFObjectHandle action_p,
							bool utf8_b, const string& prefix,
							int depth= 0 )
{
	if( 32< depth ) return; // circular action chain

	if( action_p.hasKey( "/S" ) ) {
		QPDFObjectHandle s_p= action_p.getKey( "/S" );

		// URI action
		if( s_p.isName() && s_p.getName()== "/URI" ) {
			ofs << prefix << "ActionSubtype: URI" << endl;

			// report URI
			if( action_p.hasKey( "/URI" ) ) {
				QPDFObjectHandle uri_p= action_p.getKey( "/URI" );
				if( uri_p.isString() ) {
					ofs << prefix << "ActionURI: " << PdfStringToOutput( uri_p, utf8_b ) << endl;
				}
			}

			// report IsMap
			QPDFObjectHandle ismap_p= action_p.getKey( "/IsMap" );
			if( ismap_p.isBool() && ismap_p.getBoolValue() )
				ofs << prefix << "ActionIsMap: true" << endl;
			else
				ofs << prefix << "ActionIsMap: false" << endl;
		}
	}

	// subsequent actions? can be a single action or an array
	if( action_p.hasKey( "/Next" ) ) {
		QPDFObjectHandle next_p= action_p.getKey( "/Next" );
		if( next_p.isDictionary() ) {
			ReportAction( ofs, next_p, utf8_b, prefix, depth+ 1 );
		}
		else if( next_p.isArray() ) {
			for( auto aa : next_p.aitems() ) {
				if( aa.isDictionary() )
					ReportAction( ofs, aa, utf8_b, prefix, depth+ 1 ); // recurse
			}
		}
	}
}

static const int LLx= 0;
static const int LLy= 1;
static const int URx= 2;
static const int URy= 3;

static void
ReportAnnot( ostream& ofs,
						 QPDFPageObjectHelper& page,
						 QPDFObjectHandle annot_p )
{
	// report things common to all annots

	// subtype
	QPDFObjectHandle subtype_p= annot_p.getKey( "/Subtype" );
	if( subtype_p.isName() ) {
		ofs << "AnnotSubtype: " << PdfNameToOutput( subtype_p ) << endl;
	}

	////
	// rect

	// get raw rect from annot
	float rect[4]= { 0.0, 0.0, 0.0, 0.0 };
	QPDFObjectHandle rect_p= annot_p.getKey( "/Rect" );
	if( rect_p.isArray() && rect_p.getArrayNItems()== 4 ) {
		for( int ii= 0; ii< 4; ++ii ) {
			QPDFObjectHandle coord_p= rect_p.getArrayItem( ii );
			if( coord_p.isNumber() )
				rect[ ii ]= (float)coord_p.getNumericValue();
			else
				rect[ ii ]= -1; // error value
		}
	}

	// transform rect according to page crop box
	// grab width and height for later xform
	float page_crop_width= 0;
	float page_crop_height= 0;
	{
		PdfRect page_crop= NormalizedRect( page.getCropBox( false, false ) );
		rect[0]= (float)( rect[0]- page_crop.left );
		rect[1]= (float)( rect[1]- page_crop.bottom );
		rect[2]= (float)( rect[2]- page_crop.left );
		rect[3]= (float)( rect[3]- page_crop.bottom );

		page_crop_width= (float)( page_crop.right- page_crop.left );
		page_crop_height= (float)( page_crop.top- page_crop.bottom );
	}

	// create new rect based on page rotation
	int page_rot= PageRotation( page );
	float rot_rect[4]= { 0.0, 0.0, 0.0, 0.0 };
	switch( page_rot ) {

	case 90:
		rot_rect[0]= rect[LLy];
		rot_rect[1]= page_crop_width- rect[URx];
		rot_rect[2]= rect[URy];
		rot_rect[3]= page_crop_width- rect[LLx];
		break;

	case 180:
		rot_rect[0]= page_crop_width- rect[URx];
		rot_rect[1]= page_crop_height- rect[URy];
		rot_rect[2]= page_crop_width- rect[LLx];
		rot_rect[3]= page_crop_height- rect[LLy];
		break;

	case 270:
		rot_rect[0]= page_crop_height- rect[URy];
		rot_rect[1]= rect[LLx];
		rot_rect[2]= page_crop_height- rect[LLy];
		rot_rect[3]= rect[URx];
		break;

	default: // 0 deg
		rot_rect[0]= rect[0];
		rot_rect[1]= rect[1];
		rot_rect[2]= rect[2];
		rot_rect[3]= rect[3];
		break;
	}

	// output rotated rect
	ofs << "AnnotRect: " << rot_rect[0] << " " << rot_rect[1];
	ofs << " " << rot_rect[2] << " " << rot_rect[3] << endl;
}

void
ReportAnnots( ostream& ofs,
							QPDF& pdf,
							bool utf8_b )
{
	vector<QPDFPageObjectHelper> pages= QPDFPageDocumentHelper( pdf ).getAllPages();

	////
	// document information

	// document page count
	ofs << "NumberOfPages: " << (int)pages.size() << endl;

	// document base url
	QPDFObjectHandle uri_p= pdf.getRoot().getKey( "/URI" );
	if( uri_p.isDictionary() ) {
		QPDFObjectHandle base_p= uri_p.getKey( "/Base" );
		if( base_p.isString() ) {
			ofs << "PdfUriBase: " << PdfStringToOutput( base_p, utf8_b ) << endl;
		}
	}

	////
	// iterate over pages

	for( size_t ii= 1; ii<= pages.size(); ++ii ) {
		QPDFPageObjectHelper& page= pages[ii- 1];

		QPDFObjectHandle annots_p= page.getObjectHandle().getKey( "/Annots" );
		if( annots_p.isArray() ) {

			// iterate over annotations
			for( auto annot_p : annots_p.aitems() ) {
				if( !annot_p.isDictionary() )
					continue;

				QPDFObjectHandle type_p= annot_p.getKey( "/Type" );
				if( type_p.isNull() || ( type_p.isName() && type_p.getName()== "/Annot" ) ) {

					QPDFObjectHandle subtype_p= annot_p.getKey( "/Subtype" );

					// link annotation
					if( subtype_p.isName() && subtype_p.getName()== "/Link" ) {

						ofs << "---" << endl; // delim
						ReportAnnot( ofs, page, annot_p ); // base annot items
						ofs << "AnnotPageNumber: " << (int)ii << endl;

						// link-specific items
						if( annot_p.hasKey( "/A" ) ) { // action
							QPDFObjectHandle action_p= annot_p.getKey( "/A" );
							if( action_p.isDictionary() ) {
								ReportAction( ofs, action_p, utf8_b, "Annot" );
							}
						}
					}
				}
			}
		}
	}
}
