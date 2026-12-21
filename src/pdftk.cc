/* -*- Mode: C++; tab-width: 2; c-basic-offset: 2 -*- */
/*
	PDFtk, the PDF Toolkit
	Copyright (c) 2003-2013 Steward and Lee, LLC
	QPDF port, 2026: the iText/GCJ engine was replaced by QPDF, adding
	support for AES-128 and AES-256 encryption.

	This program is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 3 of the License, or
	(at your option) any later version.

	This program is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with this program.  If not, see <http://www.gnu.org/licenses/>.

	The original pdftk: www.pdftk.com
*/

#include <iostream>
#include <string>
#include <vector>
#include <cstring>

#include <qpdf/QPDF.hh>

#ifdef _WIN32
#include <windows.h>
#endif

#include "pdftk.h"

using namespace std;

static void
describe_header() {
	cout << endl;
	cout << "pdftk " << PDFTK_VER << " a Handy Tool for Manipulating PDF Documents" << endl;
	cout << "Copyright (c) 2003-13 Steward and Lee, LLC - Please Visit: www.pdftk.com" << endl;
	cout << "QPDF port (with AES-128/AES-256 encryption) using QPDF " << QPDF::QPDFVersion() << endl;
	cout << "This is free software; see the source code for copying conditions. There is" << endl;
	cout << "NO warranty, not even for MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE." << endl;
}

static void
describe_synopsis() {
	cout <<
		"SYNOPSIS\n"
		"       pdftk <input PDF files | - | PROMPT>\n"
		"\t    [ input_pw <input PDF owner passwords | PROMPT> ]\n"
		"\t    [ <operation> <operation arguments> ]\n"
		"\t    [ output <output filename | - | PROMPT> ]\n"
		"\t    [ encrypt_40bit | encrypt_128bit | encrypt_aes128 | encrypt_aes256 ]\n"
		"\t    [ allow <permissions> ]\n"
		"\t    [ owner_pw <owner password | PROMPT> ]\n"
		"\t    [ user_pw <user password | PROMPT> ]\n"
		"\t    [ flatten ] [ need_appearances ]\n"
		"\t    [ compress | uncompress ]\n"
		"\t    [ keep_first_id | keep_final_id ] [ drop_xfa ] [ drop_xmp ]\n"
		"\t    [ verbose ] [ dont_ask | do_ask ]\n"
		"       Where:\n"
		"\t    <operation> may be empty, or:\n"
		"\t    [ cat | shuffle | burst | rotate |\n"
		"\t      generate_fdf | fill_form |\n"
		"\t      background | multibackground |\n"
		"\t      stamp | multistamp |\n"
		"\t      dump_data | dump_data_utf8 |\n"
		"\t      dump_data_fields | dump_data_fields_utf8 |\n"
		"\t      dump_data_annots |\n"
		"\t      update_info | update_info_utf8 |\n"
		"\t      attach_files | unpack_files ]\n"
		"\n"
		"       For Complete Help: pdftk --help\n";
}

static void
describe_full() {
	describe_header();
	cout << endl;

	describe_synopsis();
	cout << endl;

	cout <<
#include "help.inc"
		;
}

static int
pdftk_main( int argc, char* argv[] )
{
	bool help_b= false;
	bool version_b= false;
	bool synopsis_b= ( argc== 1 );
	int ret_val= 0; // default: no error

	for( int ii= 1; ii< argc; ++ii ) {
		version_b=
			( version_b ||
				strcmp( argv[ii], "--version" )== 0 ||
				strcmp( argv[ii], "-version" )== 0 );
		help_b=
			( strcmp( argv[ii], "--help" )== 0 ||
				strcmp( argv[ii], "-help" )== 0 ||
				strcmp( argv[ii], "-h" )== 0 );
	}

	if( help_b ) {
		describe_full();
	}
	else if( version_b ) {
		describe_header();
	}
	else if( synopsis_b ) {
		describe_synopsis();
	}
	else {
		try {
			TK_Session tk_session( argc, argv );

			tk_session.dump_session_data();

			if( tk_session.is_valid() ) {
				// create_output() prints necessary error messages
				ret_val= tk_session.create_output();
			}
			else { // error
				cerr << "Done.  Input errors, so no output created." << endl;
				ret_val= 1;
			}
		}
		catch( std::exception& e ) {
			cerr << "Unhandled Exception in main():" << endl;
			cerr << "   " << e.what() << endl;
			ret_val= 2;
		}
	}

	return ret_val;
}

#ifdef _WIN32
// Windows: take the command line as UTF-16 (so any file name or password
// works, whatever the console code page) and hand pdftk UTF-8.
// Wildcards (*.pdf) are expanded by wsetargv.obj, as the MinGW build did.
int
wmain( int argc, wchar_t* wargv[] )
{
	vector< string > args;
	for( int ii= 0; ii< argc; ++ii ) {
		int len= WideCharToMultiByte( CP_UTF8, 0, wargv[ii], -1, nullptr, 0, nullptr, nullptr );
		string ss( len> 0 ? len- 1 : 0, '\0' );
		if( 1< len )
			WideCharToMultiByte( CP_UTF8, 0, wargv[ii], -1, ss.data(), len, nullptr, nullptr );
		args.push_back( ss );
	}
	vector< char* > argv;
	for( string& ss : args )
		argv.push_back( ss.data() );
	argv.push_back( nullptr );

	// write UTF-8 to the console correctly (dump_data_utf8 etc.);
	// restore the console's code page afterward
	UINT old_cp= GetConsoleOutputCP();
	if( old_cp )
		SetConsoleOutputCP( CP_UTF8 );

	int ret_val= pdftk_main( argc, argv.data() );

	if( old_cp )
		SetConsoleOutputCP( old_cp );
	return ret_val;
}
#else
int
main( int argc, char* argv[] )
{
	return pdftk_main( argc, argv );
}
#endif
