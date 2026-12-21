/* -*- Mode: C++; tab-width: 2; c-basic-offset: 2 -*- */
/*
	PDFtk, the PDF Toolkit
	Copyright (c) 2003-2013 Steward and Lee, LLC
	QPDF port, 2026

	This program is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 3 of the License, or
	(at your option) any later version.  See LICENSE.txt.
*/

#include "util.h"

#include <iostream>
#include <fstream>
#include <sstream>
#include <filesystem>

#include <qpdf/QUtil.hh>

#ifdef _WIN32
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#endif

using namespace std;

namespace pdftk {

#ifdef _WIN32
static wstring
widen( const string& utf8 )
{
	if( utf8.empty() ) return wstring();
	int len= MultiByteToWideChar( CP_UTF8, 0, utf8.data(), (int)utf8.size(), nullptr, 0 );
	wstring ww( len, L'\0' );
	MultiByteToWideChar( CP_UTF8, 0, utf8.data(), (int)utf8.size(), ww.data(), len );
	return ww;
}
#endif

static filesystem::path
to_path( const string& utf8 )
{
#ifdef _WIN32
	return filesystem::path( widen( utf8 ) );
#else
	return filesystem::path( utf8 );
#endif
}

FILE*
fopen_utf8( const string& filename, const char* mode )
{
#ifdef _WIN32
	return _wfopen( widen( filename ).c_str(), widen( mode ).c_str() );
#else
	return fopen( filename.c_str(), mode );
#endif
}

bool
file_exists( const string& filename )
{
	error_code ec;
	return filesystem::exists( to_path( filename ), ec );
}

void
set_binary_stdin()
{
#ifdef _WIN32
	_setmode( _fileno( stdin ), _O_BINARY );
#endif
}

void
set_binary_stdout()
{
#ifdef _WIN32
	fflush( stdout );
	_setmode( _fileno( stdout ), _O_BINARY );
#endif
}

bool
read_file( const string& filename, string& data )
{
	data.clear();
	FILE* fp= nullptr;
	bool close_b= true;
	if( filename== "-" ) {
		set_binary_stdin();
		fp= stdin;
		close_b= false;
	}
	else {
		fp= fopen_utf8( filename, "rb" );
	}
	if( !fp )
		return false;

	char buff[65536];
	size_t nn= 0;
	while( (nn= fread( buff, 1, sizeof(buff), fp ))> 0 ) {
		data.append( buff, nn );
	}
	bool ok_b= !ferror( fp );
	if( close_b )
		fclose( fp );
	return ok_b;
}

bool
write_file( const string& filename, const string& data )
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
	if( !fp )
		return false;
	bool ok_b= ( fwrite( data.data(), 1, data.size(), fp )== data.size() );
	if( close_b )
		ok_b= ( fclose( fp )== 0 ) && ok_b;
	else
		fflush( fp );
	return ok_b;
}

unique_ptr<ostream>
open_text_ostream( const string& filename )
{
	// text mode, so Windows line endings match pdftk 2.02's reports
	auto ofs_p= make_unique<ofstream>( to_path( filename ), ios_base::out );
	if( !*ofs_p )
		return nullptr;
	return ofs_p;
}

unique_ptr<istream>
open_text_istream( const string& filename )
{
	auto ifs_p= make_unique<ifstream>( to_path( filename ), ios_base::in );
	if( !*ifs_p )
		return nullptr;
	return ifs_p;
}

string
drop_path( const string& ss )
{
	string::size_type loc= ss.find_last_of( "\\/" );
	if( loc!= string::npos && loc!= ss.length()- 1 ) {
		return ss.substr( loc+ 1 );
	}
	return ss;
}

u16string
utf8_to_utf16( const string& ss )
{
	u16string out;
	size_t ii= 0;
	while( ii< ss.size() ) {
		unsigned char cc= (unsigned char)ss[ii];
		char32_t cp= 0;
		int extra= 0;
		if( cc< 0x80 ) { cp= cc; extra= 0; }
		else if( (cc & 0xE0)== 0xC0 ) { cp= cc & 0x1F; extra= 1; }
		else if( (cc & 0xF0)== 0xE0 ) { cp= cc & 0x0F; extra= 2; }
		else if( (cc & 0xF8)== 0xF0 ) { cp= cc & 0x07; extra= 3; }
		else { cp= 0xFFFD; extra= 0; } // invalid lead byte
		++ii;
		for( int kk= 0; kk< extra; ++kk, ++ii ) {
			if( ii>= ss.size() || ( (unsigned char)ss[ii] & 0xC0 )!= 0x80 ) {
				cp= 0xFFFD;
				break;
			}
			cp= ( cp<< 6 ) | ( (unsigned char)ss[ii] & 0x3F );
		}
		if( cp>= 0x10000 ) {
			cp-= 0x10000;
			out.push_back( (char16_t)( 0xD800+ ( cp>> 10 ) ) );
			out.push_back( (char16_t)( 0xDC00+ ( cp & 0x3FF ) ) );
		}
		else {
			out.push_back( (char16_t)cp );
		}
	}
	return out;
}

static void
append_utf8( string& out, char32_t cp )
{
	if( cp< 0x80 ) {
		out+= (char)cp;
	}
	else if( cp< 0x800 ) {
		out+= (char)( 0xC0 | ( cp>> 6 ) );
		out+= (char)( 0x80 | ( cp & 0x3F ) );
	}
	else if( cp< 0x10000 ) {
		out+= (char)( 0xE0 | ( cp>> 12 ) );
		out+= (char)( 0x80 | ( ( cp>> 6 ) & 0x3F ) );
		out+= (char)( 0x80 | ( cp & 0x3F ) );
	}
	else {
		out+= (char)( 0xF0 | ( cp>> 18 ) );
		out+= (char)( 0x80 | ( ( cp>> 12 ) & 0x3F ) );
		out+= (char)( 0x80 | ( ( cp>> 6 ) & 0x3F ) );
		out+= (char)( 0x80 | ( cp & 0x3F ) );
	}
}

string
utf16_to_utf8( const u16string& ss )
{
	string out;
	for( size_t ii= 0; ii< ss.size(); ++ii ) {
		char32_t cp= ss[ii];
		if( 0xD800<= cp && cp<= 0xDBFF && ii+ 1< ss.size() &&
				0xDC00<= ss[ii+ 1] && ss[ii+ 1]<= 0xDFFF )
			{
				cp= 0x10000+ ( ( cp- 0xD800 )<< 10 )+ ( ss[ii+ 1]- 0xDC00 );
				++ii;
			}
		append_utf8( out, cp );
	}
	return out;
}

string
utf8_to_xml_entities( const string& utf8 )
{
	string out;
	for( char16_t wc : utf8_to_utf16( utf8 ) ) {
		if( 0x20<= wc && wc<= 0x7e ) {
			switch( wc ) {
			case '<': out+= "&lt;"; break;
			case '>': out+= "&gt;"; break;
			case '&': out+= "&amp;"; break;
			case '"': out+= "&quot;"; break;
			default: out+= (char)wc; break;
			}
		}
		else { // HTML/XML numerical entity
			out+= "&#"+ to_string( (unsigned int)wc )+ ";";
		}
	}
	return out;
}

string
xml_entities_to_utf8( const string& ss )
{
	// decode entities into UTF-16 code units (pdftk's entities are UTF-16 units),
	// while passing any raw UTF-8 through unchanged
	u16string units;
	string raw; // pending raw bytes (UTF-8)
	auto flush_raw= [&]() {
		if( !raw.empty() ) {
			u16string uu= utf8_to_utf16( raw );
			units+= uu;
			raw.clear();
		}
	};

	size_t ii= 0;
	while( ii< ss.size() ) {
		if( ss[ii]== '&' ) {
			size_t semi= ss.find( ';', ii );
			if( semi!= string::npos && semi- ii< 12 ) {
				string ent= ss.substr( ii, semi- ii+ 1 );
				bool handled_b= true;
				char16_t val= 0;
				if( ent== "&lt;" ) val= '<';
				else if( ent== "&gt;" ) val= '>';
				else if( ent== "&amp;" ) val= '&';
				else if( ent== "&quot;" ) val= '"';
				else if( ent== "&apos;" ) val= '\'';
				else if( 3< ent.size() && ent[1]== '#' ) {
					unsigned long number= 0;
					bool numerical_b= true;
					bool hex_b= ( ent[2]== 'x' || ent[2]== 'X' );
					for( size_t kk= hex_b ? 3 : 2; kk+ 1< ent.size(); ++kk ) {
						char cc= ent[kk];
						if( '0'<= cc && cc<= '9' ) number= number* ( hex_b ? 16 : 10 )+ ( cc- '0' );
						else if( hex_b && 'a'<= cc && cc<= 'f' ) number= number* 16+ ( cc- 'a'+ 10 );
						else if( hex_b && 'A'<= cc && cc<= 'F' ) number= number* 16+ ( cc- 'A'+ 10 );
						else { numerical_b= false; break; }
					}
					if( numerical_b ) {
						flush_raw();
						if( number>= 0x10000 ) { // a code point beyond the BMP
							number-= 0x10000;
							units.push_back( (char16_t)( 0xD800+ ( number>> 10 ) ) );
							units.push_back( (char16_t)( 0xDC00+ ( number & 0x3FF ) ) );
						}
						else {
							units.push_back( (char16_t)number );
						}
						ii= semi+ 1;
						continue;
					}
					handled_b= false;
				}
				else {
					handled_b= false;
				}
				if( handled_b ) {
					flush_raw();
					units.push_back( val );
					ii= semi+ 1;
					continue;
				}
			}
		}
		raw+= ss[ii];
		++ii;
	}
	flush_raw();
	return utf16_to_utf8( units );
}

string
downcase( const string& ss )
{
	string out( ss );
	for( char& cc : out ) {
		if( 'A'<= cc && cc<= 'Z' )
			cc= (char)( cc- 'A'+ 'a' );
	}
	return out;
}

string
format_number( double dd )
{
	ostringstream oss;
	oss<< (float)dd;
	return oss.str();
}

void
prompt_for_filename( const string& message, string& fn )
{
	// input could be multibyte, so try working
	// with bytes instead of formatted input features
	char cc= '\n';
	fn= "";
	cout << message << endl;
	while( cin.get( cc ) && cc!= '\n' ) {
		if( cc!= '\r' )
			fn+= cc;
	}
}

void
prompt_for_password( const string& pass_name, const string& pass_app, string& password )
{
	cout << "Please enter the " << pass_name << " password to use on " << pass_app << "." << endl;
	cout << "   It can be empty, or have a maximum of 127 characters:" << endl;
	string buff;
	getline( cin, buff );
	if( !buff.empty() && buff.back()== '\r' )
		buff.pop_back();
	password= buff;
	if( 127< password.size() ) { // too long; trim
		cout << "The password you entered was over 127 characters long," << endl;
		cout << "   so I am dropping: \"" << password.substr( 127 ) << "\"" << endl;
		password= password.substr( 0, 127 );
	}
}

bool
utf8_password_to_pdfdoc( const string& utf8, string& pdfdoc )
{
	return QUtil::utf8_to_pdf_doc( utf8, pdfdoc, '?' );
}

} // namespace pdftk
