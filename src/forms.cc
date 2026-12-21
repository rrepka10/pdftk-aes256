/* -*- Mode: C++; tab-width: 2; c-basic-offset: 2 -*- */
/*
	PDFtk, the PDF Toolkit
	Copyright (c) 2003-2013 Steward and Lee, LLC
	QPDF port, 2026

	This program is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 3 of the License, or
	(at your option) any later version.  See LICENSE.txt.

	Form handling: FDF and XFDF input, fill_form, flatten, generate_fdf.
*/

#include <iostream>
#include <sstream>
#include <set>
#include <functional>

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFObjectHandle.hh>
#include <qpdf/QPDFExc.hh>
#include <qpdf/QPDFAcroFormDocumentHelper.hh>
#include <qpdf/QPDFFormFieldObjectHelper.hh>
#include <qpdf/QPDFAnnotationObjectHelper.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>
#include <qpdf/QUtil.hh>

#include "forms.h"
#include "util.h"

using namespace std;
using namespace pdftk;

////
// FDF input

static void
ReadFdfFields( QPDFObjectHandle fields, const string& prefix, FormData& form_data, int depth= 0 )
{
	if( !fields.isArray() || 64< depth )
		return;

	for( auto field : fields.aitems() ) {
		if( !field.isDictionary() )
			continue;

		string name= prefix;
		QPDFObjectHandle tt= field.getKey( "/T" );
		if( tt.isString() ) {
			if( !name.empty() ) name+= ".";
			name+= tt.getUTF8Value();
		}

		QPDFObjectHandle vv= field.getKey( "/V" );
		QPDFObjectHandle rv= field.getKey( "/RV" );
		if( !vv.isNull() || !rv.isNull() ) {
			FormValue value;
			if( vv.isName() ) {
				value.m_kind= FormValue::name_k;
				value.m_values.push_back( vv.getName().substr( 1 ) );
			}
			else if( vv.isString() ) {
				value.m_values.push_back( vv.getUTF8Value() );
			}
			else if( vv.isArray() ) {
				value.m_kind= FormValue::array_k;
				for( auto item : vv.aitems() ) {
					if( item.isString() ) value.m_values.push_back( item.getUTF8Value() );
					else if( item.isName() ) value.m_values.push_back( item.getName().substr( 1 ) );
				}
			}
			else if( vv.isNull() ) {
				value.m_values.push_back( "" );
			}
			value.m_rich_text_b= !rv.isNull();
			form_data[ name ]= value;
		}

		ReadFdfFields( field.getKey( "/Kids" ), name, form_data, depth+ 1 );
	}
}

static bool
LoadFdf( const string& data, FormData& form_data )
{
	// FDF uses PDF syntax; present it to QPDF as a PDF, which reconstructs
	// any missing cross-reference table
	string::size_type header= data.find( "%FDF-" );
	if( header== string::npos || 1024< header )
		return false;

	auto pdf_data= make_shared<string>( data );
	(*pdf_data)[header+ 1]= 'P';
	(*pdf_data)[header+ 2]= 'D';
	(*pdf_data)[header+ 3]= 'F';

	// QPDF refuses a file without a page tree, which an FDF lacks. So append
	// a stand-in catalog with one blank page and a trailer pointing to it,
	// then a bogus startxref that makes QPDF rebuild the cross-reference
	// table by scanning every object (which also copes with FDFs that have
	// no xref table at all). The rebuild uses the last trailer: ours.
	// QPDF ignores object numbers far beyond the file's size, so number the
	// stand-ins just above the highest "N G obj" found in the FDF
	long long max_id= 0;
	for( string::size_type pos= pdf_data->find( "obj" ); pos!= string::npos;
			 pos= pdf_data->find( "obj", pos+ 3 ) ) {
		// walk back over " G " and "N"
		string::size_type ii= pos;
		while( 0< ii && isspace( (unsigned char)(*pdf_data)[ii- 1] ) ) --ii;
		while( 0< ii && isdigit( (unsigned char)(*pdf_data)[ii- 1] ) ) --ii; // generation
		while( 0< ii && isspace( (unsigned char)(*pdf_data)[ii- 1] ) ) --ii;
		string::size_type end= ii;
		while( 0< ii && isdigit( (unsigned char)(*pdf_data)[ii- 1] ) ) --ii; // object number
		if( ii< end && end- ii< 10 )
			max_id= max( max_id, stoll( pdf_data->substr( ii, end- ii ) ) );
	}
	const string cat_id= to_string( max_id+ 1 );
	const string pages_id= to_string( max_id+ 2 );
	const string page_id= to_string( max_id+ 3 );
	*pdf_data+=
		"\n"+ cat_id+ " 0 obj\n<< /Type /Catalog /Pages "+ pages_id+ " 0 R >>\nendobj\n"+
		pages_id+ " 0 obj\n<< /Type /Pages /Kids [ "+ page_id+ " 0 R ] /Count 1 >>\nendobj\n"+
		page_id+ " 0 obj\n<< /Type /Page /Parent "+ pages_id+ " 0 R /MediaBox [ 0 0 1 1 ] >>\nendobj\n"
		"trailer\n<< /Root "+ cat_id+ " 0 R /Size "+ to_string( max_id+ 4 )+ " >>\n"
		"startxref\n0\n%%EOF\n";

	try {
		QPDF fdf;
		fdf.setSuppressWarnings( true );
		fdf.processMemoryFile( "FDF", pdf_data->data(), pdf_data->size() );

		// find the FDF's own catalog: the object holding the /FDF dictionary
		QPDFObjectHandle fdf_dict;
		for( QPDFObjectHandle obj : fdf.getAllObjects() ) {
			if( obj.isDictionary() && obj.getKey( "/FDF" ).isDictionary() ) {
				fdf_dict= obj.getKey( "/FDF" ); // keep the last one, as an update would
			}
		}
		if( !fdf_dict.isDictionary() )
			return false;
		ReadFdfFields( fdf_dict.getKey( "/Fields" ), "", form_data );
		return true;
	}
	catch( std::exception& ) {
		return false;
	}
}

////
// XFDF input (a small XML reader; XFDF needs only elements, attributes and text)

namespace {

struct XmlNode {
	string m_name;
	map< string, string > m_attrs;
	string m_text;
	vector< XmlNode > m_kids;
};

class XmlReader {
public:
	explicit XmlReader( const string& data ) : m_data( data ), m_pos( 0 ), m_latin1_b( false ) {}

	bool parse( XmlNode& root ) {
		skip_prolog();
		if( !read_element( root, 0 ) )
			return false;
		return true;
	}

private:
	const string& m_data;
	size_t m_pos;
	bool m_latin1_b;

	bool at_end() const { return m_pos>= m_data.size(); }

	void skip_ws() {
		while( !at_end() && isspace( (unsigned char)m_data[m_pos] ) ) ++m_pos;
	}

	void skip_prolog() {
		// UTF-8 byte-order mark
		if( m_data.compare( 0, 3, "\xEF\xBB\xBF" )== 0 ) m_pos= 3;
		for( ;; ) {
			skip_ws();
			if( m_data.compare( m_pos, 5, "<?xml" )== 0 ) {
				size_t end= m_data.find( "?>", m_pos );
				string decl= m_data.substr( m_pos, end== string::npos ? string::npos : end- m_pos );
				string ldecl= downcase( decl );
				if( ldecl.find( "iso-8859-1" )!= string::npos || ldecl.find( "latin1" )!= string::npos ||
						ldecl.find( "windows-1252" )!= string::npos )
					m_latin1_b= true;
				m_pos= ( end== string::npos ) ? m_data.size() : end+ 2;
			}
			else if( m_data.compare( m_pos, 2, "<?" )== 0 ) {
				size_t end= m_data.find( "?>", m_pos );
				m_pos= ( end== string::npos ) ? m_data.size() : end+ 2;
			}
			else if( m_data.compare( m_pos, 4, "<!--" )== 0 ) {
				size_t end= m_data.find( "-->", m_pos );
				m_pos= ( end== string::npos ) ? m_data.size() : end+ 3;
			}
			else if( m_data.compare( m_pos, 2, "<!" )== 0 ) { // DOCTYPE
				size_t end= m_data.find( '>', m_pos );
				m_pos= ( end== string::npos ) ? m_data.size() : end+ 1;
			}
			else
				break;
		}
	}

	string to_utf8( const string& ss ) const {
		if( !m_latin1_b ) return ss;
		string out;
		for( unsigned char cc : ss ) {
			if( cc< 0x80 ) out+= (char)cc;
			else { out+= (char)( 0xC0 | ( cc>> 6 ) ); out+= (char)( 0x80 | ( cc & 0x3F ) ); }
		}
		return out;
	}

	static string decode_entities( const string& ss ) {
		string out;
		for( size_t ii= 0; ii< ss.size(); ++ii ) {
			if( ss[ii]== '&' ) {
				size_t semi= ss.find( ';', ii );
				if( semi!= string::npos ) {
					string ent= ss.substr( ii+ 1, semi- ii- 1 );
					unsigned long cp= 0;
					bool ok_b= true;
					if( ent== "lt" ) cp= '<';
					else if( ent== "gt" ) cp= '>';
					else if( ent== "amp" ) cp= '&';
					else if( ent== "quot" ) cp= '"';
					else if( ent== "apos" ) cp= '\'';
					else if( 1< ent.size() && ent[0]== '#' ) {
						try {
							cp= ( ent[1]== 'x' || ent[1]== 'X' ) ? stoul( ent.substr( 2 ), nullptr, 16 ) : stoul( ent.substr( 1 ) );
						}
						catch( ... ) { ok_b= false; }
					}
					else ok_b= false;
					if( ok_b ) {
						out+= QUtil::toUTF8( cp );
						ii= semi;
						continue;
					}
				}
			}
			out+= ss[ii];
		}
		return out;
	}

	bool read_element( XmlNode& node, int depth ) {
		if( 256< depth ) return false;
		skip_ws();
		if( at_end() || m_data[m_pos]!= '<' ) return false;
		++m_pos;
		size_t name_end= m_data.find_first_of( " \t\r\n/>", m_pos );
		if( name_end== string::npos ) return false;
		node.m_name= m_data.substr( m_pos, name_end- m_pos );
		m_pos= name_end;

		// attributes
		for( ;; ) {
			skip_ws();
			if( at_end() ) return false;
			if( m_data[m_pos]== '/' ) { // empty element
				m_pos+= 2;
				return true;
			}
			if( m_data[m_pos]== '>' ) {
				++m_pos;
				break;
			}
			size_t eq= m_data.find( '=', m_pos );
			if( eq== string::npos ) return false;
			string attr= m_data.substr( m_pos, eq- m_pos );
			while( !attr.empty() && isspace( (unsigned char)attr.back() ) ) attr.pop_back();
			m_pos= eq+ 1;
			skip_ws();
			if( at_end() ) return false;
			char quote= m_data[m_pos];
			if( quote!= '"' && quote!= '\'' ) return false;
			size_t close= m_data.find( quote, m_pos+ 1 );
			if( close== string::npos ) return false;
			node.m_attrs[ attr ]= decode_entities( to_utf8( m_data.substr( m_pos+ 1, close- m_pos- 1 ) ) );
			m_pos= close+ 1;
		}

		// content
		for( ;; ) {
			if( at_end() ) return false;
			if( m_data.compare( m_pos, 2, "</" )== 0 ) {
				size_t end= m_data.find( '>', m_pos );
				m_pos= ( end== string::npos ) ? m_data.size() : end+ 1;
				return true;
			}
			else if( m_data.compare( m_pos, 9, "<![CDATA[" )== 0 ) {
				size_t end= m_data.find( "]]>", m_pos );
				if( end== string::npos ) return false;
				node.m_text+= to_utf8( m_data.substr( m_pos+ 9, end- m_pos- 9 ) );
				m_pos= end+ 3;
			}
			else if( m_data.compare( m_pos, 4, "<!--" )== 0 ) {
				size_t end= m_data.find( "-->", m_pos );
				m_pos= ( end== string::npos ) ? m_data.size() : end+ 3;
			}
			else if( m_data[m_pos]== '<' ) {
				XmlNode kid;
				if( !read_element( kid, depth+ 1 ) ) return false;
				node.m_kids.push_back( move( kid ) );
			}
			else {
				size_t next= m_data.find( '<', m_pos );
				if( next== string::npos ) next= m_data.size();
				node.m_text+= decode_entities( to_utf8( m_data.substr( m_pos, next- m_pos ) ) );
				m_pos= next;
			}
		}
	}
};

// strip any namespace prefix from an element name
string local_name( const string& nn ) {
	size_t colon= nn.find( ':' );
	return colon== string::npos ? nn : nn.substr( colon+ 1 );
}

void
ReadXfdfFields( const XmlNode& node, const string& prefix, FormData& form_data )
{
	for( const XmlNode& kid : node.m_kids ) {
		string kid_name= local_name( kid.m_name );
		if( kid_name== "fields" ) {
			ReadXfdfFields( kid, prefix, form_data );
		}
		else if( kid_name== "field" ) {
			auto it= kid.m_attrs.find( "name" );
			string name= prefix;
			if( it!= kid.m_attrs.end() ) {
				if( !name.empty() ) name+= ".";
				name+= it->second;
			}

			FormValue value;
			bool has_value_b= false;
			for( const XmlNode& vv : kid.m_kids ) {
				string vv_name= local_name( vv.m_name );
				if( vv_name== "value" ) {
					value.m_values.push_back( vv.m_text );
					has_value_b= true;
				}
				else if( vv_name== "value-richtext" ) {
					value.m_rich_text_b= true;
					if( !has_value_b ) { // use the plain text of the rich text as the value
						function<string( const XmlNode& )> text_of= [&]( const XmlNode& nn ) {
							string tt= nn.m_text;
							for( const XmlNode& ss : nn.m_kids ) tt+= text_of( ss );
							return tt;
						};
						value.m_values.push_back( text_of( vv ) );
						has_value_b= true;
					}
				}
			}
			if( has_value_b ) {
				if( 1< value.m_values.size() )
					value.m_kind= FormValue::array_k;
				form_data[ name ]= value;
			}

			ReadXfdfFields( kid, name, form_data );
		}
	}
}

} // namespace

static bool
LoadXfdf( const string& data, FormData& form_data )
{
	XmlNode root;
	XmlReader reader( data );
	if( !reader.parse( root ) || local_name( root.m_name )!= "xfdf" )
		return false;
	ReadXfdfFields( root, "", form_data );
	return true;
}

bool
LoadFormData( const string& filename, FormData& form_data )
{
	string data;
	if( !read_file( filename, data ) )
		return false;

	// first try fdf; maybe it's xfdf?
	return LoadFdf( data, form_data ) || LoadXfdf( data, form_data );
}

////
// fill_form

static bool
IsOffValue( const string& vv )
{
	return vv.empty() || vv== "Off" || vv== "off" || vv== "OFF";
}

bool
FillForm( QPDF& pdf, const FormData& form_data, bool& rich_text_b )
{
	rich_text_b= false;

	QPDFAcroFormDocumentHelper afdh( pdf );
	if( !afdh.hasAcroForm() )
		return false;

	for( QPDFFormFieldObjectHelper field : afdh.getFormFields() ) {
		auto it= form_data.find( field.getFullyQualifiedName() );
		if( it== form_data.end() )
			continue;
		const FormValue& value= it->second;
		if( value.m_rich_text_b )
			rich_text_b= true;

		string first= value.m_values.empty() ? string() : value.m_values.front();

		if( field.getFieldType()== "/Btn" ) {
			if( field.isPushbutton() )
				continue;
			// checkboxes and radio buttons take a name: the "on" state, or Off
			field.setV( QPDFObjectHandle::newName( "/"+ ( IsOffValue( first ) ? string( "Off" ) : first ) ), false );
		}
		else if( field.getFieldType()== "/Sig" ) {
			continue; // signatures are not filled
		}
		else if( field.getFieldType()== "/Ch" && value.m_kind== FormValue::array_k ) {
			QPDFObjectHandle arr= QPDFObjectHandle::newArray();
			for( const string& vv : value.m_values )
				arr.appendItem( QPDFObjectHandle::newUnicodeString( vv ) );
			field.setV( arr, false );
		}
		else { // text, or a single choice
			field.setV( first, false );
		}

		// create field appearances (pdftk 2.02 had iText create them)
		if( field.getFieldType()== "/Tx" || field.getFieldType()== "/Ch" ) {
			for( QPDFAnnotationObjectHelper widget : afdh.getAnnotationsForField( field ) ) {
				try {
					field.generateAppearance( widget );
				}
				catch( std::exception& e ) {
					cerr << "Warning: could not create an appearance for field: "
							 << field.getFullyQualifiedName() << " (" << e.what() << ")" << endl;
				}
			}
		}
	}

	return true;
}

////
// flatten

void
FlattenForm( QPDF& pdf )
{
	QPDFAcroFormDocumentHelper afdh( pdf );
	if( !afdh.hasAcroForm() )
		return;

	// make sure every field has an appearance before we draw them
	if( afdh.getNeedAppearances() ) {
		try {
			afdh.generateAppearancesIfNeeded();
		}
		catch( std::exception& e ) {
			cerr << "Warning: could not create all field appearances: " << e.what() << endl;
		}
	}

	for( QPDFPageObjectHelper page : QPDFPageDocumentHelper( pdf ).getAllPages() ) {
		QPDFObjectHandle page_oh= page.getObjectHandle();
		QPDFObjectHandle annots= page_oh.getKey( "/Annots" );
		if( !annots.isArray() )
			continue;

		int rotate= 0;
		{
			QPDFObjectHandle rot= page.getAttribute( "/Rotate", false );
			if( rot.isInteger() ) rotate= rot.getIntValueAsInt();
		}

		QPDFObjectHandle resources= page.getAttribute( "/Resources", true );
		if( !resources.isDictionary() ) {
			resources= QPDFObjectHandle::newDictionary();
			page_oh.replaceKey( "/Resources", resources );
		}
		QPDFObjectHandle xobjects= resources.getKey( "/XObject" );
		if( !xobjects.isDictionary() ) {
			xobjects= QPDFObjectHandle::newDictionary();
			resources.replaceKey( "/XObject", xobjects );
		}

		string content;
		QPDFObjectHandle new_annots= QPDFObjectHandle::newArray();
		bool changed_b= false;
		int min_suffix= 1;

		for( auto annot : annots.aitems() ) {
			if( !annot.isDictionary() ) {
				continue;
			}
			QPDFAnnotationObjectHelper aoh( annot );
			if( aoh.getSubtype()!= "/Widget" ) {
				new_annots.appendItem( annot );
				continue;
			}
			changed_b= true;

			QPDFObjectHandle as= aoh.getAppearanceStream( "/N" );
			if( as.isStream() ) {
				if( !as.isIndirect() )
					as= pdf.makeIndirectObject( as );
				string name= resources.getUniqueResourceName( "/Fxo", min_suffix );
				string placement= aoh.getPageContentForAppearance( name, rotate, 0, an_invisible | an_hidden );
				if( !placement.empty() ) {
					xobjects.replaceKey( name, as );
					content+= placement;
				}
			}
		}

		if( changed_b ) {
			if( new_annots.getArrayNItems()== 0 )
				page_oh.removeKey( "/Annots" );
			else
				page_oh.replaceKey( "/Annots", new_annots );

			if( !content.empty() ) {
				page.addPageContents( pdf.newStream( "q\n" ), true );
				page.addPageContents( pdf.newStream( "\nQ\n"+ content ), false );
			}
		}
	}

	// the fields are now part of the page content
	pdf.getRoot().removeKey( "/AcroForm" );
}

////
// generate_fdf

static string
FdfString( const string& utf8 )
{
	// a PDF literal string, in PDFDocEncoding when possible, else UTF-16BE
	string bytes;
	if( !QUtil::utf8_to_pdf_doc( utf8, bytes, '?' ) ) {
		bytes= QUtil::utf8_to_utf16( utf8 );
	}
	string out= "(";
	for( char cc : bytes ) {
		switch( cc ) {
		case '(': out+= "\\("; break;
		case ')': out+= "\\)"; break;
		case '\\': out+= "\\\\"; break;
		case '\n': out+= "\\n"; break;
		case '\r': out+= "\\r"; break;
		case '\t': out+= "\\t"; break;
		case '\b': out+= "\\b"; break;
		case '\f': out+= "\\f"; break;
		default: out+= cc; break;
		}
	}
	out+= ")";
	return out;
}

namespace {
struct FdfNode {
	bool m_has_value_b= false;
	bool m_is_name_b= false;
	string m_value;
	map< string, FdfNode > m_kids;
};
}

static void
WriteFdfFields( ostream& os, const map< string, FdfNode >& nodes )
{
	bool first_b= true;
	for( auto& [name, node] : nodes ) {
		if( !first_b )
			os << " \n"; // separator, as iText wrote it
		first_b= false;
		os << "<<\n";
		if( !node.m_kids.empty() ) {
			os << "/Kids [\n";
			WriteFdfFields( os, node.m_kids );
			os << "]\n";
		}
		else if( node.m_has_value_b ) {
			if( node.m_is_name_b )
				os << "/V " << QPDFObjectHandle::newName( "/"+ node.m_value ).unparse() << "\n";
			else
				os << "/V " << FdfString( node.m_value ) << "\n";
		}
		os << "/T " << FdfString( name ) << "\n";
		os << ">>";
	}
}

string
GenerateFdf( QPDF& pdf )
{
	map< string, FdfNode > root;

	QPDFAcroFormDocumentHelper afdh( pdf );
	if( afdh.hasAcroForm() ) {
		for( QPDFFormFieldObjectHelper field : afdh.getFormFields() ) {
			string full_name= field.getFullyQualifiedName();
			if( full_name.empty() )
				continue;

			// split the name into its parts
			map< string, FdfNode >* level= &root;
			FdfNode* node= nullptr;
			size_t start= 0;
			for( ;; ) {
				size_t dot= full_name.find( '.', start );
				string part= full_name.substr( start, dot== string::npos ? string::npos : dot- start );
				node= &(*level)[ part ];
				if( dot== string::npos ) break;
				level= &node->m_kids;
				start= dot+ 1;
			}

			QPDFObjectHandle vv= field.getValue();
			node->m_has_value_b= true;
			if( vv.isName() ) {
				node->m_is_name_b= true;
				node->m_value= vv.getName().substr( 1 );
			}
			else if( vv.isString() ) {
				node->m_value= vv.getUTF8Value();
			}
			else if( vv.isArray() && 0< vv.getArrayNItems() && vv.getArrayItem( 0 ).isString() ) {
				node->m_value= vv.getArrayItem( 0 ).getUTF8Value();
			}
			else if( field.getFieldType()== "/Btn" ) {
				node->m_is_name_b= true;
				node->m_value= "";
			}
		}
	}

	ostringstream os;
	os << "%FDF-1.2\n%\xE2\xE3\xCF\xD3\n";
	os << "1 0 obj \n<<\n/FDF \n<<\n/Fields [\n";
	WriteFdfFields( os, root );
	os << "]\n>>\n>>\nendobj \n";
	os << "trailer\n\n<<\n/Root 1 0 R\n>>\n%%EOF\n";
	return os.str();
}
