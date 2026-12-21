/* -*- Mode: C++; tab-width: 2; c-basic-offset: 2 -*- */
/*
	PDFtk, the PDF Toolkit
	Copyright (c) 2003-2013 Steward and Lee, LLC
	QPDF port, 2026

	This program is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 3 of the License, or
	(at your option) any later version.  See LICENSE.txt.

	Command-line parsing.  This is the pdftk 2.02 parser, kept as close
	to the original as possible so that every command line that worked
	with pdftk 2.02 works the same way here.
*/

#include <iostream>
#include <cstring>
#include <cctype>
#include <algorithm>

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFExc.hh>
#include <qpdf/QPDFSystemError.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>

#include "pdftk.h"
#include "util.h"

using namespace std;
using namespace pdftk;

void
copy_argv_as_utf8( string& ss, char** argv, int ii )
{
	// main() converts the wide-character command line to UTF-8 on Windows
	ss= argv[ii];
}

static bool
operation_needs_owner_password( TK_Session::keyword op )
{
	return !( op== TK_Session::dump_data_k ||
						op== TK_Session::dump_data_fields_k ||
						op== TK_Session::dump_data_annots_k ||
						op== TK_Session::generate_fdf_k );
}

bool
TK_Session::add_reader( InputPdf* input_pdf_p )
{
	bool open_success_b= true;
	bool bad_password_b= false;

	if( input_pdf_p->m_filename== "PROMPT" ) {
		prompt_for_filename( "Please enter a filename for an input PDF:",
												 input_pdf_p->m_filename );
	}
	if( input_pdf_p->m_password== "PROMPT" ) {
		prompt_for_password( "open", "the input PDF:\n   "+ input_pdf_p->m_filename, input_pdf_p->m_password );
	}

	// stdin may be read only once; keep its bytes
	if( input_pdf_p->m_filename== "-" && !input_pdf_p->m_data ) {
		input_pdf_p->m_data= make_shared<string>();
		if( !read_file( "-", *input_pdf_p->m_data ) ) {
			cerr << "Error: Unable to read PDF from stdin." << endl;
			open_success_b= false;
		}
	}

	// candidate password encodings: AES-256 (revision 5 and 6) passwords are
	// UTF-8; older security handlers use PDFDocEncoding bytes
	vector< string > passwords;
	passwords.push_back( input_pdf_p->m_password );
	{
		string pdfdoc;
		if( !input_pdf_p->m_password.empty() &&
				utf8_password_to_pdfdoc( input_pdf_p->m_password, pdfdoc ) &&
				pdfdoc!= input_pdf_p->m_password )
			{
				passwords.push_back( pdfdoc );
			}
	}

	shared_ptr<QPDF> pdf_p;
	for( size_t pw_ii= 0; open_success_b && pw_ii< passwords.size(); ++pw_ii ) {
		try {
			auto candidate_p= make_shared<QPDF>();
			candidate_p->setSuppressWarnings( !m_verbose_reporting_b );
			if( input_pdf_p->m_data ) {
				candidate_p->processMemoryFile( "stdin",
																				input_pdf_p->m_data->data(),
																				input_pdf_p->m_data->size(),
																				passwords[pw_ii].c_str() );
			}
			else {
				candidate_p->processFile( input_pdf_p->m_filename.c_str(), passwords[pw_ii].c_str() );
			}

			// with an encrypted PDF, prefer an encoding that unlocks owner access
			if( candidate_p->isEncrypted() && !candidate_p->ownerPasswordMatched() &&
					pw_ii+ 1< passwords.size() )
				{
					if( !pdf_p ) pdf_p= candidate_p;
					continue;
				}
			pdf_p= candidate_p;
			bad_password_b= false;
			break;
		}
		catch( QPDFExc& e ) {
			if( e.getErrorCode()== qpdf_e_password ) {
				bad_password_b= true;
			}
			else {
				cerr << "Error: " << e.what() << endl;
				open_success_b= false;
			}
		}
		catch( QPDFSystemError& e ) { // file open error
			cerr << "Error: Unable to find file." << endl;
			if( m_verbose_reporting_b )
				cerr << "   " << e.what() << endl;
			open_success_b= false;
		}
		catch( std::exception& e ) {
			cerr << "Error: Unexpected Exception in open_reader()" << endl;
			cerr << "   " << e.what() << endl;
			open_success_b= false;
		}
	}

	if( open_success_b && pdf_p ) {
		input_pdf_p->m_qpdf= pdf_p;
		input_pdf_p->m_num_pages= (PageNumber)QPDFPageDocumentHelper( *pdf_p ).getAllPages().size();

		// pdftk requires the owner password to alter an encrypted PDF, so the
		// PDF's permissions are respected; pdftk-java (3.0.2) relaxed this so
		// that an explicitly given user password also works, and so do we
		input_pdf_p->m_authorized_b=
			( !pdf_p->isEncrypted() ||
				pdf_p->ownerPasswordMatched() ||
				( !input_pdf_p->m_password.empty() && pdf_p->userPasswordMatched() ) );

		if( !input_pdf_p->m_authorized_b && operation_needs_owner_password( m_operation ) ) {
			open_success_b= false;
		}
	}
	else {
		if( bad_password_b ) {
			input_pdf_p->m_authorized_b= false;
		}
		open_success_b= false;
	}

	if( !input_pdf_p->m_authorized_b && !open_success_b && m_ask_about_warnings_b ) {
		// prompt for a new password
		cerr << "The password you supplied for the input PDF:" << endl;
		cerr << "   " << input_pdf_p->m_filename << endl;
		cerr << "   did not work.  This PDF is encrypted, and you must supply the" << endl;
		cerr << "   owner password to open it.  If it has no owner password, then" << endl;
		cerr << "   enter the user password, instead.  To quit, enter a blank password" << endl;
		cerr << "   at the next prompt." << endl;

		prompt_for_password( "open", "the input PDF:\n   "+ input_pdf_p->m_filename, input_pdf_p->m_password );
		if( !input_pdf_p->m_password.empty() ) { // reset flags try again
			input_pdf_p->m_authorized_b= true;
			return( add_reader( input_pdf_p ) ); // <--- recurse, return
		}
	}

	// report
	if( !open_success_b ) { // file open error
		cerr << "Error: Failed to open PDF file: " << endl;
		cerr << "   " << input_pdf_p->m_filename << endl;
		if( !input_pdf_p->m_authorized_b ) {
			cerr << "   OWNER PASSWORD REQUIRED, but not given (or incorrect)" << endl;
		}
	}

	// update session state
	if( operation_needs_owner_password( m_operation ) )
		m_authorized_b= m_authorized_b && input_pdf_p->m_authorized_b;

	return open_success_b;
}

bool
TK_Session::open_input_pdf_readers()
{
	// try opening the input files and init m_input_pdf readers
	bool open_success_b= true;

	if( !m_input_pdf_readers_opened_b ) {
		for( vector< InputPdf >::iterator it= m_input_pdf.begin(); it!= m_input_pdf.end(); ++it ) {
			open_success_b= add_reader( &(*it) ) && open_success_b;
		}
		m_input_pdf_readers_opened_b= open_success_b;
	}

	return open_success_b;
}

TK_Session::keyword
TK_Session::is_keyword( const char* ss, int* keyword_len_p )
{
	string ss_copy= downcase( string( ss ).substr( 0, 255 ) );
	*keyword_len_p= (int)ss_copy.size(); // possibly modified, below

	auto is= [&]( std::initializer_list<const char*> names ) {
		for( const char* nn : names ) {
			if( ss_copy== nn ) return true;
		}
		return false;
	};
	auto starts= [&]( const char* nn, int len ) {
		if( strncmp( ss_copy.c_str(), nn, len )== 0 ) {
			*keyword_len_p= len; // note: fixed size
			return true;
		}
		return false;
	};

	// operations
	if( is({ "cat" }) ) return cat_k;
	else if( is({ "shuffle" }) ) return shuffle_k;
	else if( is({ "burst" }) ) return burst_k;
	else if( is({ "filter" }) ) return filter_k;
	else if( is({ "dump_data", "dumpdata", "data_dump", "datadump" }) ) return dump_data_k;
	else if( is({ "dump_data_utf8" }) ) return dump_data_utf8_k;
	else if( is({ "dump_data_fields" }) ) return dump_data_fields_k;
	else if( is({ "dump_data_fields_utf8" }) ) return dump_data_fields_utf8_k;
	else if( is({ "dump_data_annots" }) ) return dump_data_annots_k;
	else if( is({ "generate_fdf", "fdfgen", "fdfdump", "dump_data_fields_fdf" }) ) return generate_fdf_k;
	else if( is({ "fill_form", "fillform" }) ) return fill_form_k;
	else if( is({ "attach_file", "attach_files", "attachfile" }) ) return attach_file_k;
	else if( is({ "unpack_file", "unpack_files", "unpackfiles" }) ) return unpack_files_k;
	else if( is({ "update_info", "undateinfo" }) ) return update_info_k;
	else if( is({ "update_info_utf8", "undateinfoutf8" }) ) return update_info_utf8_k;
	else if( is({ "background" }) ) return background_k;
	else if( is({ "multibackground" }) ) return multibackground_k;
	else if( is({ "multistamp" }) ) return multistamp_k;
	else if( is({ "stamp" }) ) return stamp_k;
	else if( is({ "rotate" }) ) return rotate_k;

	// cat range keywords
	else if( starts( "end", 3 ) ) return end_k; // note: prefix match
	else if( starts( "even", 4 ) ) return even_k;
	else if( starts( "odd", 3 ) ) return odd_k;

	// file attachment option
	else if( is({ "to_page", "topage" }) ) return attach_file_to_page_k;

	else if( is({ "output" }) ) return output_k;

	// encryption & decryption; depends on context
	else if( is({ "owner_pw", "ownerpw" }) ) return owner_pw_k;
	else if( is({ "user_pw", "userpw" }) ) return user_pw_k;
	else if( is({ "input_pw", "inputpw" }) ) return input_pw_k;
	else if( is({ "allow" }) ) return user_perms_k;

	// expect these only in output section
	else if( is({ "encrypt_40bit", "encrypt_40bits", "encrypt40bit", "encrypt40bits",
								"encrypt40_bit", "encrypt40_bits", "encrypt_40_bit", "encrypt_40_bits" }) )
		return encrypt_40bit_k;
	else if( is({ "encrypt_128bit", "encrypt_128bits", "encrypt128bit", "encrypt128bits",
								"encrypt128_bit", "encrypt128_bits", "encrypt_128_bit", "encrypt_128_bits" }) )
		return encrypt_128bit_k;
	else if( is({ "encrypt_aes128", "encrypt_aes_128", "encryptaes128",
								"encrypt_aes128bit", "encrypt_aes128bits", "encrypt_aes_128bit", "encrypt_aes_128_bit" }) )
		return encrypt_aes128_k;
	else if( is({ "encrypt_aes256", "encrypt_aes_256", "encryptaes256",
								"encrypt_aes256bit", "encrypt_aes256bits", "encrypt_aes_256bit", "encrypt_aes_256_bit" }) )
		return encrypt_aes256_k;

	// user permissions; must follow user_perms_k;
	else if( is({ "printing" }) ) return perm_printing_k;
	else if( is({ "modifycontents" }) ) return perm_modify_contents_k;
	else if( is({ "copycontents" }) ) return perm_copy_contents_k;
	else if( is({ "modifyannotations" }) ) return perm_modify_annotations_k;
	else if( is({ "fillin" }) ) return perm_fillin_k;
	else if( is({ "screenreaders" }) ) return perm_screen_readers_k;
	else if( is({ "assembly" }) ) return perm_assembly_k;
	else if( is({ "degradedprinting" }) ) return perm_degraded_printing_k;
	else if( is({ "allfeatures" }) ) return perm_all_k;
	else if( is({ "uncompress" }) ) return filt_uncompress_k;
	else if( is({ "compress" }) ) return filt_compress_k;
	else if( is({ "flatten" }) ) return flatten_k;
	else if( is({ "need_appearances" }) ) return need_appearances_k;
	else if( is({ "drop_xfa" }) ) return drop_xfa_k;
	else if( is({ "drop_xmp" }) ) return drop_xmp_k;
	else if( is({ "keep_first_id" }) ) return keep_first_id_k;
	else if( is({ "keep_final_id" }) ) return keep_final_id_k;
	else if( is({ "verbose" }) ) return verbose_k;
	else if( is({ "dont_ask", "dontask" }) ) return dont_ask_k;
	else if( is({ "do_ask" }) ) return do_ask_k;

	// more cat range keywords
	else if( is({ "north" }) ) { *keyword_len_p= 5; return rot_north_k; }
	else if( is({ "south" }) ) { *keyword_len_p= 5; return rot_south_k; }
	else if( is({ "east" }) ) { *keyword_len_p= 4; return rot_east_k; }
	else if( is({ "west" }) ) { *keyword_len_p= 4; return rot_west_k; }
	else if( is({ "left" }) ) { *keyword_len_p= 4; return rot_left_k; }
	else if( is({ "right" }) ) { *keyword_len_p= 5; return rot_right_k; }
	else if( is({ "down" }) ) { *keyword_len_p= 4; return rot_upside_down_k; }

	return none_k;
}

bool
TK_Session::is_valid() const
{
	return( m_valid_b &&

					( !operation_needs_owner_password( m_operation ) ||
						m_authorized_b ) &&

					!m_input_pdf.empty() &&
					m_input_pdf_readers_opened_b &&

					first_operation_k<= m_operation &&
					m_operation<= final_operation_k &&

					// these op.s require a single input PDF file
					( !( m_operation== burst_k ||
							 m_operation== filter_k ) ||
						( m_input_pdf.size()== 1 ) ) &&

					// these op.s do not require an output filename
					( m_operation== burst_k ||
						m_operation== dump_data_k ||
						m_operation== dump_data_fields_k ||
						m_operation== dump_data_annots_k ||
						m_operation== generate_fdf_k ||
						m_operation== unpack_files_k ||
						!m_output_filename.empty() ) );
}

bool
TK_Session::output_encrypted() const
{
	return( m_output_encryption_strength!= none_enc ||
					!m_output_user_pw.empty() ||
					!m_output_owner_pw.empty() );
}

void
TK_Session::dump_session_data() const
{
	if( !m_verbose_reporting_b )
		return;

	if( !m_input_pdf_readers_opened_b ) {
		cout << "Input PDF Open Errors" << endl;
		return;
	}

	//
	if( is_valid() ) {
		cout << "Command Line Data is valid." << endl;
	}
	else {
		cout << "Command Line Data is NOT valid." << endl;
	}

	// input files
	cout << endl;
	cout << "Input PDF Filenames & Passwords in Order\n( <filename>[, <password>] ) " << endl;
	if( m_input_pdf.empty() ) {
		cout << "   No input PDF filenames have been given." << endl;
	}
	else {
		for( vector< InputPdf >::const_iterator it= m_input_pdf.begin();
				 it!= m_input_pdf.end(); ++it )
			{
				cout << "   " << it->m_filename;
				if( !it->m_password.empty() ) {
					cout << ", " << it->m_password;
				}

				if( !it->m_authorized_b ) {
					cout << ", OWNER PASSWORD REQUIRED, but not given (or incorrect)";
				}

				cout << endl;
			}
	}

	// operation
	cout << endl;
	cout << "The operation to be performed: " << endl;
	switch( m_operation ) {
	case cat_k:
		cout << "   cat - Catenate given page ranges into a new PDF." << endl;
		break;
	case shuffle_k:
		cout << "   shuffle - Interleave given page ranges into a new PDF." << endl;
		break;
	case burst_k:
		cout << "   burst - Split a single, input PDF into individual pages." << endl;
		break;
	case filter_k:
		cout << "   filter - Apply 'filters' to a single, input PDF based on output args." << endl;
		cout << "      (When the operation is omitted, this is the default.)" << endl;
		break;
	case dump_data_k:
		cout << "   dump_data - Report statistics on a single, input PDF." << endl;
		break;
	case dump_data_fields_k:
		cout << "   dump_data_fields - Report form field data on a single, input PDF." << endl;
		break;
	case dump_data_annots_k:
		cout << "   dump_data_annots - Report annotation data on a single, input PDF." << endl;
		break;
	case generate_fdf_k:
		cout << "   generate_fdf - Generate a dummy FDF file from a PDF." << endl;
		break;
	case unpack_files_k:
		cout << "   unpack_files - Copy PDF file attachments into given directory." << endl;
		break;
	case none_k:
		cout << "   NONE - No operation has been given.  See usage instructions." << endl;
		break;
	default:
		cout << "   INTERNAL ERROR - An unexpected operation has been given." << endl;
		break;
	}

	// output file; may be PDF or text
	cout << endl;
	cout << "The output file will be named:" << endl;
	if( m_output_filename.empty() ) {
		cout << "   No output filename has been given." << endl;
	}
	else {
		cout << "   " << m_output_filename << endl;
	}

	// output encryption
	cout << endl;
	bool output_encrypted_b= output_encrypted();

	cout << "Output PDF encryption settings:" << endl;
	if( output_encrypted_b ) {
		cout << "   Output PDF will be encrypted." << endl;

		switch( m_output_encryption_strength ) {
		case none_enc:
			cout << "   Encryption strength not given. Defaulting to: AES 256 bits." << endl;
			break;
		case bits40_enc:
			cout << "   Given output encryption strength: 40 bits (RC4)" << endl;
			break;
		case bits128_enc:
			cout << "   Given output encryption strength: 128 bits (RC4)" << endl;
			break;
		case aes128_enc:
			cout << "   Given output encryption strength: AES 128 bits" << endl;
			break;
		case aes256_enc:
			cout << "   Given output encryption strength: AES 256 bits" << endl;
			break;
		}

		cout << endl;
		{
			using namespace perm;

			if( m_output_user_pw.empty() )
				cout << "   No user password given." << endl;
			else
				cout << "   Given user password: " << m_output_user_pw << endl;
			if( m_output_owner_pw.empty() )
				cout << "   No owner password given." << endl;
			else
				cout << "   Given owner password: " << m_output_owner_pw << endl;
			//
			// the printing section: Top Quality or Degraded, but not both;
			// AllowPrinting is a superset of both flag settings
			if( (m_output_user_perms & AllowPrinting)== AllowPrinting )
				cout << "   ALLOW Top Quality Printing" << endl;
			else if( (m_output_user_perms & AllowPrinting)== AllowDegradedPrinting )
				cout << "   ALLOW Degraded Printing (Top-Quality Printing NOT Allowed)" << endl;
			else
				cout << "   Printing NOT Allowed" << endl;
			if( (m_output_user_perms & AllowModifyContents)== AllowModifyContents )
				cout << "   ALLOW Modifying of Contents" << endl;
			else
				cout << "   Modifying of Contents NOT Allowed" << endl;
			if( (m_output_user_perms & AllowCopy)== AllowCopy )
				cout << "   ALLOW Copying of Contents" << endl;
			else
				cout << "   Copying of Contents NOT Allowed" << endl;
			if( (m_output_user_perms & AllowModifyAnnotations)== AllowModifyAnnotations )
				cout << "   ALLOW Modifying of Annotations" << endl;
			else
				cout << "   Modifying of Annotations NOT Allowed" << endl;
			if( (m_output_user_perms & AllowFillIn)== AllowFillIn )
				cout << "   ALLOW Fill-In" << endl;
			else
				cout << "   Fill-In NOT Allowed" << endl;
			if( (m_output_user_perms & AllowScreenReaders)== AllowScreenReaders )
				cout << "   ALLOW Screen Readers" << endl;
			else
				cout << "   Screen Readers NOT Allowed" << endl;
			if( (m_output_user_perms & AllowAssembly)== AllowAssembly )
				cout << "   ALLOW Assembly" << endl;
			else
				cout << "   Assembly NOT Allowed" << endl;
		}
	}
	else {
		cout << "   Output PDF will not be encrypted." << endl;
	}

	// compression filter
	cout << endl;
	if( m_operation!= filter_k ||
			output_encrypted_b ||
			!( m_output_compress_b ||
				 m_output_uncompress_b ) )
		{
			cout << "No compression or uncompression being performed on output." << endl;
		}
	else {
		if( m_output_compress_b ) {
			cout << "Compression will be applied to some PDF streams." << endl;
		}
		else {
			cout << "Some PDF streams will be uncompressed." << endl;
		}
	}
}

bool
TK_Session::handle_some_output_options( TK_Session::keyword kw, ArgState* arg_state_p )
{
	switch( kw ) {
	case output_k:
		// added this case for the burst operation and "output" support;
		// also helps with backward compatibility of the "background" feature
		// change state
		*arg_state_p= output_filename_e;
		break;

		// state-altering keywords
	case owner_pw_k:
		// change state
		*arg_state_p= output_owner_pw_e;
		break;
	case user_pw_k:
		// change state
		*arg_state_p= output_user_pw_e;
		break;
	case user_perms_k:
		// change state
		*arg_state_p= output_user_perms_e;
		break;

		////
		// no arguments to these keywords, so the state remains unchanged
	case encrypt_40bit_k:
		m_output_encryption_strength= bits40_enc;
		break;
	case encrypt_128bit_k:
		m_output_encryption_strength= bits128_enc;
		break;
	case encrypt_aes128_k:
		m_output_encryption_strength= aes128_enc;
		break;
	case encrypt_aes256_k:
		m_output_encryption_strength= aes256_enc;
		break;
	case filt_uncompress_k:
		m_output_uncompress_b= true;
		break;
	case filt_compress_k:
		m_output_compress_b= true;
		break;
	case flatten_k:
		m_output_flatten_b= true;
		break;
	case need_appearances_k:
		m_output_need_appearances_b= true;
		break;
	case drop_xfa_k:
		m_output_drop_xfa_b= true;
		break;
	case drop_xmp_k:
		m_output_drop_xmp_b= true;
		break;
	case keep_first_id_k:
		m_output_keep_first_id_b= true;
		break;
	case keep_final_id_k:
		m_output_keep_final_id_b= true;
		break;
	case verbose_k:
		m_verbose_reporting_b= true;
		break;
	case dont_ask_k:
		m_ask_about_warnings_b= false;
		break;
	case do_ask_k:
		m_ask_about_warnings_b= true;
		break;

	case background_k:
		if( m_operation!= filter_k ) { // warning
			cerr << "Warning: the \"background\" output option works only in filter mode." << endl;
			cerr << "  This means it won't work in combination with \"cat\", \"burst\"," << endl;
			cerr << "  \"attach_file\", etc.  To run pdftk in filter mode, simply omit" << endl;
			cerr << "  the operation, e.g.: pdftk in.pdf output out.pdf background back.pdf" << endl;
			cerr << "  Or, use background as an operation; this is the preferred technique:" << endl;
			cerr << "    pdftk in.pdf background back.pdf output out.pdf" << endl;
		}
		// change state
		*arg_state_p= background_filename_e;
		break;

	default: // not handled here; no change to *arg_state_p
		return false;
	}

	return true;
}

TK_Session::TK_Session( int argc, char** argv ) :
	m_valid_b( false ),
	m_authorized_b( true ),
	m_input_pdf_readers_opened_b( false ),
	m_verbose_reporting_b( false ),
	m_ask_about_warnings_b( ASK_ABOUT_WARNINGS ), // set default at compile-time

	m_input_pdf(),
	m_input_pdf_index(),
	m_input_attach_file_filename(),
	m_input_attach_file_pagenum( 0 ),
	m_update_info_filename(),
	m_update_info_utf8_b( false ),
	m_update_xmp_filename(),

	m_operation( none_k ),
	m_page_seq(),

	m_form_data_filename(),
	m_background_filename(),
	m_stamp_filename(),
	m_output_filename(),
	m_output_utf8_b( false ),
	m_output_owner_pw(),
	m_output_user_pw(),
	m_output_user_perms( 0 ),
	m_multistamp_b ( false ),
	m_multibackground_b ( false ),
	m_output_uncompress_b( false ),
	m_output_compress_b( false ),
	m_output_flatten_b( false ),
	m_output_need_appearances_b( false ),
	m_output_drop_xfa_b( false ),
	m_output_drop_xmp_b( false ),
	m_output_keep_first_id_b( false ),
	m_output_keep_final_id_b( false ),
	m_cat_full_pdfs_b( true ),
	m_output_encryption_strength( none_enc )
{
	TK_Session::ArgState arg_state = input_files_e;

	// set one and only one to true when p/w used; use to
	// enforce rule that either all p/w use handles or no p/w use handles
	bool password_using_handles_not_b= false;
	bool password_using_handles_b= false;

	InputPdfIndex password_input_pdf_index= 0;

	bool fail_b= false;

	// first, look for our "dont_ask", "do_ask" and "verbose" keywords, since
	// these settings must be known before we begin opening documents, etc.
	for( int ii= 1; ii< argc; ++ii ) {
		int keyword_len= 0;
		keyword kw= is_keyword( argv[ii], &keyword_len );
		if( kw== dont_ask_k ) {
			m_ask_about_warnings_b= false;
		}
		else if( kw== do_ask_k ) {
			m_ask_about_warnings_b= true;
		}
		else if( kw== verbose_k ) {
			m_verbose_reporting_b= true;
		}
	}

	// iterate over cmd line arguments
	for( int ii= 1; ii< argc && !fail_b && arg_state!= done_e; ++ii ) {
		int keyword_len= 0;
		keyword arg_keyword= is_keyword( argv[ii], &keyword_len );

		// these keywords can be false hits because of their loose matching requirements;
		// since they are suffixes to page ranges, their appearance here is most likely a false match;
		if( arg_keyword== end_k ||
				arg_keyword== even_k ||
				arg_keyword== odd_k )
			{
				arg_keyword= none_k;
			}

		switch( arg_state ) {

		case input_files_e:
		case input_pw_e: {
			// look for keywords that would advance our state,
			// and then handle the specifics of the above cases

			if( arg_keyword== input_pw_k ) { // input PDF passwords keyword

				arg_state= input_pw_e;
			}
			else if( arg_keyword== cat_k ) {
				m_operation= cat_k;
				arg_state= page_seq_e; // collect page sequeces
			}
			else if( arg_keyword== shuffle_k ) {
				m_operation= shuffle_k;
				arg_state= page_seq_e; // collect page sequeces
			}
			else if( arg_keyword== burst_k ) {
				m_operation= burst_k;
				arg_state= output_args_e; // makes "output <fn>" bit optional
			}
			else if( arg_keyword== filter_k ) {
				m_operation= filter_k;
				arg_state= output_e; // look for an output filename
			}
			else if( arg_keyword== dump_data_k ) {
				m_operation= dump_data_k;
				arg_state= output_e;
			}
			else if( arg_keyword== dump_data_utf8_k ) {
				m_operation= dump_data_k;
				m_output_utf8_b= true;
				arg_state= output_e;
			}
			else if( arg_keyword== dump_data_fields_k ) {
				m_operation= dump_data_fields_k;
				arg_state= output_e;
			}
			else if( arg_keyword== dump_data_fields_utf8_k ) {
				m_operation= dump_data_fields_k;
				m_output_utf8_b= true;
				arg_state= output_e;
			}
			else if( arg_keyword== dump_data_annots_k ) {
				m_operation= dump_data_annots_k;
				arg_state= output_e;
			}
			else if( arg_keyword== generate_fdf_k ) {
				m_operation= generate_fdf_k;
				m_output_utf8_b= true;
				arg_state= output_e;
			}
			else if( arg_keyword== fill_form_k ) {
				m_operation= filter_k;
				arg_state= form_data_filename_e; // look for an FDF filename
			}
			else if( arg_keyword== attach_file_k ) {
				m_operation= filter_k;
				arg_state= attach_file_filename_e;
			}
			else if( arg_keyword== attach_file_to_page_k ) {
				arg_state= attach_file_pagenum_e;
			}
			else if( arg_keyword== unpack_files_k ) {
				m_operation= unpack_files_k;
				arg_state= output_e;
			}
			else if( arg_keyword== update_info_k ) {
				m_operation= filter_k;
				m_update_info_utf8_b= false;
				arg_state= update_info_filename_e;
			}
			else if( arg_keyword== update_info_utf8_k ) {
				m_operation= filter_k;
				m_update_info_utf8_b= true;
				arg_state= update_info_filename_e;
			}
			else if( arg_keyword== background_k ) {
				m_operation= filter_k;
				arg_state= background_filename_e;
			}
			else if( arg_keyword== multibackground_k ) {
				m_operation= filter_k;
				m_multibackground_b= true;
				arg_state= background_filename_e;
			}
			else if( arg_keyword== stamp_k ) {
				m_operation= filter_k;
				arg_state= stamp_filename_e;
			}
			else if( arg_keyword== multistamp_k ) {
				m_operation= filter_k;
				m_multistamp_b= true;
				arg_state= stamp_filename_e;
			}
			else if( arg_keyword== rotate_k ) {
				m_operation= filter_k;
				arg_state= page_seq_e; // collect page sequeces
			}
			else if( arg_keyword== output_k ) { // we reached the output section
				arg_state= output_filename_e;
			}
			else if( arg_keyword== none_k ) {
				// here is where the two cases (input_files_e, input_pw_e) diverge

				string handle; {
					const char* eq_loc= strchr( argv[ii], '=' );
					// if doc p/w has '=', then
					// command-line must use handles; init. '=' processed, following '=' treated
					// as part of p/w

					if( eq_loc!= nullptr ) {
						for( const char* pp= argv[ii]; pp< eq_loc; ++pp ) {
							if( 'A'<= *pp && *pp<= 'Z' )
								handle+= *pp;
							else { // not a handle
								eq_loc= nullptr;
								handle= "";
								break;
							}
						}
					}
				}

				string handle_and_data; // used for messages
				copy_argv_as_utf8( handle_and_data, argv, ii ); // default: assume no handle
				//
				string data= handle_and_data;
				if( !handle.empty() ) { // remove handle
					if( data.find( '=' )+ 1< data.length() )
						data= data.substr( data.find( '=' )+ 1 );
					else
						data= "";
				}

				if( arg_state== input_files_e ) {
					// input_files_e:
					// expecting input handle=filename pairs, or
					// an input filename w/o a handle
					//
					// treat argv[ii] like an optional input handle and filename
					// like this: [<handle>=]<filename>

					InputPdf input_pdf;
					input_pdf.m_filename= data;

					if( handle.empty() ) { // no handle
						m_input_pdf.push_back( input_pdf );
					}
					else { // use given handle for filename; test, first

						// look up handle
						map< string, InputPdfIndex >::const_iterator it=
							m_input_pdf_index.find( handle );
						if( it!= m_input_pdf_index.end() ) { // error: alreay in use

							cerr << "Error: Handle given here: " << endl;
							cerr << "      " << handle_and_data << endl;
							cerr << "   is already associated with: " << endl;
							cerr << "      " << m_input_pdf[it->second].m_filename << endl;
							cerr << "   Exiting." << endl;
							fail_b= true;
						}
						else { // add handle/filename association
							m_input_pdf.push_back( input_pdf );
							m_input_pdf_index[ handle ]= m_input_pdf.size()- 1;
						}
					}
				} // end: arg_state== input_files_e

				else if( arg_state== input_pw_e ) {
					// expecting input handle=password pairs, or
					// an input PDF password w/o a handle
					//
					// treat argv[ii] like an input handle and password
					// like this <handle>=<password>; if no handle is
					// given, assign passwords to input in order;

					// if handles not used for input PDFs, then assume
					// any equals signs found in p/w are part of p/w
					if( m_input_pdf_index.size()== 0 ) {
						handle= "";
						data= handle_and_data;
					}

					if( handle.empty() ) { // no equal sign; try using default handles
						if( password_using_handles_b ) { // error: expected a handle

							cerr << "Error: Expected a user-supplied handle for this input" << endl;
							cerr << "   PDF password: " << handle_and_data << endl << endl;
							cerr << "   Handles must be supplied with ~all~ input" << endl;
							cerr << "   PDF passwords, or with ~no~ input PDF passwords." << endl;
							cerr << "   If no handles are supplied, then passwords are applied" << endl;
							cerr << "   according to input PDF order." << endl << endl;
							cerr << "   Handles are given like this: <handle>=<password>, and" << endl;
							cerr << "   they must be single, upper case letters, like: A, B, etc." << endl;
							fail_b= true;
						}
						else {
							password_using_handles_not_b= true;

							if( password_input_pdf_index< m_input_pdf.size() ) {
								m_input_pdf[ password_input_pdf_index ].m_password= handle_and_data;
								++password_input_pdf_index;
							}
							else { // error
								cerr << "Error: more input passwords than input PDF documents." << endl;
								cerr << "   Exiting." << endl;
								fail_b= true;
							}
						}
					}
					else { // handle given; use for password
						if( password_using_handles_not_b ) { // error; remark and set fail_b

							cerr << "Error: Expected ~no~ user-supplied handle for this input" << endl;
							cerr << "   PDF password: " << handle_and_data << endl << endl;
							cerr << "   Handles must be supplied with ~all~ input" << endl;
							cerr << "   PDF passwords, or with ~no~ input PDF passwords." << endl;
							cerr << "   If no handles are supplied, then passwords are applied" << endl;
							cerr << "   according to input PDF order." << endl << endl;
							cerr << "   Handles are given like this: <handle>=<password>, and" << endl;
							cerr << "   they must be single, upper case letters, like: A, B, etc." << endl;
							fail_b= true;
						}
						else {
							password_using_handles_b= true;

							// look up this handle
							map< string, InputPdfIndex >::const_iterator it=
								m_input_pdf_index.find( handle );
							if( it!= m_input_pdf_index.end() ) { // found

								if( m_input_pdf[it->second].m_password.empty() ) {
									m_input_pdf[it->second].m_password= data; // set
								}
								else { // error: password already given

									cerr << "Error: Handle given here: " << endl;
									cerr << "      " << handle_and_data << endl;
									cerr << "   is already associated with this password: " << endl;
									cerr << "      " << m_input_pdf[it->second].m_password << endl;
									cerr << "   Exiting." << endl;
									fail_b= true;
								}
							}
							else { // error: no input file matches this handle

								cerr << "Error: Password handle: " << handle_and_data << endl;
								cerr << "   is not associated with an input PDF file." << endl;
								cerr << "   Exiting." << endl;
								fail_b= true;
							}
						}
					}
				} // end: arg_state== input_pw_e
				else { // error
					cerr << "Error: Internal error: unexpected arg_state.  Exiting." << endl;
					fail_b= true;
				}
			}
			else { // error: unexpected keyword; remark and set fail_b
				string argv_ss;
				copy_argv_as_utf8( argv_ss, argv, ii );

				cerr << "Error: Unexpected command-line data: " << endl;
				cerr << "      " << argv_ss << endl;
				if( arg_state== input_files_e ) {
					cerr << "   where we were expecting an input PDF filename," << endl;
					cerr << "   operation (e.g. \"cat\") or \"input_pw\".  Exiting." << endl;
				}
				else {
					cerr << "   where we were expecting an input PDF password" << endl;
					cerr << "   or operation (e.g. \"cat\").  Exiting." << endl;
				}
				fail_b= true;
			}
		}
		break;

		case page_seq_e: {
			if( m_page_seq.empty() ) {
				// we just got here; validate input filenames

				if( m_input_pdf.empty() ) { // error; remark and set fail_b
					cerr << "Error: No input files.  Exiting." << endl;
					fail_b= true;
					break;
				}

				// try opening input PDF readers
				if( !open_input_pdf_readers() ) { // failure
					fail_b= true;
					break;
				}
			} // end: first pass init. pdf files

			if( arg_keyword== output_k ) {
				arg_state= output_filename_e; // advance state
			}
			else if( arg_keyword== none_k ||
							 arg_keyword== end_k )
				{ // treat argv[ii] like a page sequence

					// work on a private, writable copy of the argument
					string arg_copy( argv[ii] );
					vector<char> arg_buff( arg_copy.begin(), arg_copy.end() );
					arg_buff.push_back( 0 );
					char* arg= arg_buff.data();

					bool even_pages_b= false;
					bool odd_pages_b= false;
					int jj= 0;

					InputPdfIndex range_pdf_index= 0; { // defaults to first input document
						string handle;
						for( ; arg[jj] && isupper( (unsigned char)arg[jj] ); ++jj ) {
							handle.push_back( arg[jj] );
						}
						if( !handle.empty() ) {
							// validate handle
							map< string, InputPdfIndex >::const_iterator it= m_input_pdf_index.find( handle );
							if( it== m_input_pdf_index.end() ) { // error
								cerr << "Error: Given handle has no associated file: " << endl;
								cerr << "   " << handle << ", used here: " << arg_copy << endl;
								cerr << "   Exiting." << endl;
								fail_b= true;
								break;
							}
							else {
								range_pdf_index= it->second;
							}
						}
					}

					char* hyphen_loc= strchr( arg+ jj, '-' );
					if( hyphen_loc )
						*hyphen_loc= 0;

					// DF declare rotate vars
					PageRotate page_rotate= NORTH;
					PageRotateAbsolute page_rotate_absolute= false;

					////
					// beginning of page range

					bool reverse_b= ( arg[jj]== 'r' ); // single lc 'r' before page range
					if( reverse_b )
						++jj;

					// parse digits
					PageNumber page_num_beg= 0;
					for( ; arg[jj] && isdigit( (unsigned char)arg[jj] ); ++jj ) { // read any digits
						page_num_beg= page_num_beg* 10+ arg[jj]- '0';
					}
					if( !page_num_beg && arg[jj] ) { // look for usable keyword
						int keyword_len2= 0;
						keyword arg_keyword2= is_keyword( arg+ jj, &keyword_len2 );

						if( arg_keyword2== end_k ) { // may be a single page ref or beg of range
							page_num_beg= m_input_pdf[range_pdf_index].m_num_pages;
							jj+= keyword_len2; // consume keyword
						}
						// else leave keyword
					}

					if( arg[jj] && hyphen_loc ) { // test state
						// error: can't have numbers ~and~ a keyword at the beginning of range

						cerr << "Error: Unexpected combination of digits and text in" << endl;
						cerr << "   page range start, here: " << arg_copy << endl;
						cerr << "   Exiting." << endl;
						fail_b= true;
						break;
					}

					if( m_input_pdf[range_pdf_index].m_num_pages< page_num_beg ) {
						// error: page number out of range
						cerr << "Error: Range start page number exceeds size of PDF" << endl;
						cerr << "   here: " << arg_copy << endl;
						cerr << "   input PDF has: " << m_input_pdf[range_pdf_index].m_num_pages << " pages." << endl;
						cerr << "   Exiting." << endl;
						fail_b= true;
						break;
					}

					if( reverse_b ) // above test ensures good value here
						page_num_beg= m_input_pdf[range_pdf_index].m_num_pages- page_num_beg+ 1;

					////
					// end of page range

					PageNumber page_num_end= page_num_beg; // default value
					if( hyphen_loc ) { // process second half of page range

						// jump over hyphen, which we nulled out
						while( arg[jj] ) // this shouldn't be necessary
							++jj;
						++jj;

						bool reverse2_b= ( arg[jj]== 'r' ); // single lc 'r' before page range
						if( reverse2_b )
							++jj;

						// parse digits
						page_num_end= 0;
						for( ; arg[jj] && isdigit( (unsigned char)arg[jj] ); ++jj ) {
							page_num_end= page_num_end* 10+ arg[jj]- '0';
						}
						if( !page_num_end && arg[jj] ) { // look for usable keyword
							int keyword_len2= 0;
							keyword arg_keyword2= is_keyword( arg+ jj, &keyword_len2 );

							if( arg_keyword2== end_k ) {
								page_num_end= m_input_pdf[range_pdf_index].m_num_pages;
								jj+= keyword_len2; // consume keyword
							}
							// else leave keyword
						}

						if( !page_num_end ) { // error: hyphen but no range end
							cerr << "Error: Unexpected range end; expected a page" << endl;
							cerr << "   number or legal keyword, here: " << arg_copy << endl;
							cerr << "   Exiting." << endl;
							fail_b= true;
							break;
						}

						if( m_input_pdf[range_pdf_index].m_num_pages< page_num_end ) {
							// error: page number out of range
							cerr << "Error: Range end page number exceeds size of PDF" << endl;
							cerr << "   input PDF has: " << m_input_pdf[range_pdf_index].m_num_pages << " pages." << endl;
							cerr << "   Exiting." << endl;
							fail_b= true;
							break;
						}

						if( reverse2_b ) // above test ensures good value here
							page_num_end= m_input_pdf[range_pdf_index].m_num_pages- page_num_end+ 1;
					}

					// trailing keywords (excluding "end" which should have been handled above)
					while( arg[jj] ) { // possibly more than one keyword, e.g., 3-endevenwest

						// read keyword
						int keyword_len2= 0;
						keyword arg_keyword2= is_keyword( arg+ jj, &keyword_len2 );

						if( arg_keyword2== even_k ) {
							even_pages_b= true;
						}
						else if( arg_keyword2== odd_k ) {
							odd_pages_b= true;
						}
						else if( arg_keyword2== rot_north_k ) {
							page_rotate= TK_Session::NORTH; // rotate 0
							page_rotate_absolute= true;
						}
						else if( arg_keyword2== rot_east_k ) {
							page_rotate= TK_Session::EAST; // rotate 90
							page_rotate_absolute= true;
						}
						else if( arg_keyword2== rot_south_k ) {
							page_rotate= TK_Session::SOUTH; // rotate 180
							page_rotate_absolute= true;
						}
						else if( arg_keyword2== rot_west_k ) {
							page_rotate= TK_Session::WEST; // rotate 270
							page_rotate_absolute= true;
						}
						else if( arg_keyword2== rot_left_k ) {
							page_rotate= TK_Session::WEST; // rotate -90
							page_rotate_absolute= false;
						}
						else if( arg_keyword2== rot_right_k ) {
							page_rotate= TK_Session::EAST; // rotate +90
							page_rotate_absolute= false;
						}
						else if( arg_keyword2== rot_upside_down_k ) {
							page_rotate= TK_Session::SOUTH; // rotate +180
							page_rotate_absolute= false;
						}
						else { // error
							cerr << "Error: Unexpected text in page range end, here: " << endl;
							cerr << "   " << arg_copy << endl;
							cerr << "   Exiting." << endl;
							cerr << "   Acceptable keywords, for example: \"even\" or \"odd\"." << endl;
							cerr << "   To rotate pages, use: \"north\" \"south\" \"east\"" << endl;
							cerr << "       \"west\" \"left\" \"right\" or \"down\"" << endl;
							fail_b= true;
							break;
						}

						jj+= keyword_len2;
					}
					if( fail_b )
						break;

					////
					// pack this range into our m_page_seq;

					if( page_num_beg== 0 && page_num_end== 0 ) { // ref the entire document
						page_num_beg= 1;
						page_num_end= m_input_pdf[range_pdf_index].m_num_pages;

						// test that it's a /full/ pdf
						m_cat_full_pdfs_b= m_cat_full_pdfs_b && ( !even_pages_b && !odd_pages_b );
					}
					else if( page_num_beg== 0 || page_num_end== 0 ) { // error
						cerr << "Error: Input page numbers include 0 (zero)" << endl;
						cerr << "   The first PDF page is 1 (one)" << endl;
						cerr << "   Exiting." << endl;
						fail_b= true;
						break;
					}
					else // the user specified select pages
						m_cat_full_pdfs_b= false;

					vector< PageRef > temp_page_seq;
					bool reverse_sequence_b= ( page_num_end< page_num_beg );
					if( reverse_sequence_b ) { // swap
						swap( page_num_beg, page_num_end );
					}

					for( PageNumber kk= page_num_beg; kk<= page_num_end; ++kk ) {
						if( (!even_pages_b || !(kk % 2)) &&
								(!odd_pages_b || (kk % 2)) )
							{
								if( kk<= m_input_pdf[range_pdf_index].m_num_pages ) {
									temp_page_seq.push_back( PageRef( range_pdf_index, kk, page_rotate, page_rotate_absolute ) ); // DF rotate
								}
								else { // error; break later to get most feedback
									cerr << "Error: Page number: " << kk << endl;
									cerr << "   does not exist in file: " << m_input_pdf[range_pdf_index].m_filename << endl;
									fail_b= true;
								}
							}
					}
					if( fail_b )
						break;

					if( reverse_sequence_b ) {
						reverse( temp_page_seq.begin(), temp_page_seq.end() );
					}

					m_page_seq.push_back( temp_page_seq );
				}
			else { // error
				string argv_ss;
				copy_argv_as_utf8( argv_ss, argv, ii );

				cerr << "Error: expecting page ranges.  Instead, I got:" << endl;
				cerr << "   " << argv_ss << endl;
				fail_b= true;
				break;
			}
		}
		break;

		case form_data_filename_e: {
			if( arg_keyword== none_k )
				{ // treat argv[ii] like an FDF file filename

					if( m_form_data_filename.empty() ) {
						copy_argv_as_utf8( m_form_data_filename, argv, ii );
					}
					else { // error
						string argv_ss;
						copy_argv_as_utf8( argv_ss, argv, ii );

						cerr << "Error: Multiple fill_form filenames given: " << endl;
						cerr << "   " << m_form_data_filename << " and " << argv_ss << endl;
						cerr << "Exiting." << endl;
						fail_b= true;
						break;
					}

					// advance state
					arg_state= output_e; // look for an output filename
				}
			else { // error
				string argv_ss;
				copy_argv_as_utf8( argv_ss, argv, ii );

				cerr << "Error: expecting a form data filename," << endl;
				cerr << "   instead I got this keyword: " << argv_ss << endl;
				cerr << "Exiting." << endl;
				fail_b= true;
				break;
			}
		} // end: case form_data_filename_e
		break;

		case attach_file_filename_e: {
			// keep packing filenames until we reach an expected keyword

			if( arg_keyword== attach_file_to_page_k ) {
				arg_state= attach_file_pagenum_e; // advance state
			}
			else if( arg_keyword== output_k ) {
				arg_state= output_filename_e; // advance state
			}
			else if( arg_keyword== none_k ) {
				// pack argv[ii] into our list of attachment filenames
				string argv_ss;
				copy_argv_as_utf8( argv_ss, argv, ii );

				m_input_attach_file_filename.push_back( argv_ss );
			}
			else { // error
				string argv_ss;
				copy_argv_as_utf8( argv_ss, argv, ii );

				cerr << "Error: expecting an attachment filename," << endl;
				cerr << "   instead I got this keyword: " << argv_ss << endl;
				cerr << "Exiting." << endl;
				fail_b= true;
				break;
			}
		}
		break;

		case attach_file_pagenum_e: {
			if( strcmp( argv[ii], "PROMPT" )== 0 ) { // query the user, later
				m_input_attach_file_pagenum= -1;
			}
			else if( strcmp( argv[ii], "end" )== 0 ) { // attach to the final page
				m_input_attach_file_pagenum= -2;
			}
			else {
				m_input_attach_file_pagenum= 0;
				for( int jj= 0; argv[ii][jj]; ++jj ) {
					if( !isdigit( (unsigned char)argv[ii][jj] ) ) { // error
						string argv_ss;
						copy_argv_as_utf8( argv_ss, argv, ii );

						cerr << "Error: expecting a (1-based) page number.  Instead, I got:" << endl;
						cerr << "   " << argv_ss << endl;
						cerr << "Exiting." << endl;
						fail_b= true;
						break;
					}

					m_input_attach_file_pagenum=
						m_input_attach_file_pagenum* 10+ argv[ii][jj]- '0';
				}
			}

			// advance state
			arg_state= output_e; // look for an output filename

		} // end: case attach_file_pagenum_e
		break;

		case update_info_filename_e : {
			if( arg_keyword== none_k ) {
				if( m_update_info_filename.empty() ) {
					copy_argv_as_utf8( m_update_info_filename, argv, ii );
				}
				else { // error
					string argv_ss;
					copy_argv_as_utf8( argv_ss, argv, ii );

					cerr << "Error: Multiple update_info filenames given: " << endl;
					cerr << "   " << m_update_info_filename << " and " << argv_ss << endl;
					cerr << "Exiting." << endl;
					fail_b= true;
					break;
				}
			}
			else { // error
				string argv_ss;
				copy_argv_as_utf8( argv_ss, argv, ii );

				cerr << "Error: expecting an INFO file filename," << endl;
				cerr << "   instead I got this keyword: " << argv_ss << endl;
				cerr << "Exiting." << endl;
				fail_b= true;
				break;
			}

			// advance state
			arg_state= output_e; // look for an output filename

		} // end: case update_info_filename_e
		break;

		case output_e: {
			if( m_input_pdf.empty() ) { // error; remark and set fail_b
				cerr << "Error: No input files.  Exiting." << endl;
				fail_b= true;
				break;
			}

			if( arg_keyword== output_k ) {
				arg_state= output_filename_e; // advance state
			}
			else { // error
				string argv_ss;
				copy_argv_as_utf8( argv_ss, argv, ii );

				cerr << "Error: expecting \"output\" keyword.  Instead, I got:" << endl;
				cerr << "   " << argv_ss << endl;
				fail_b= true;
				break;
			}
		}
		break;

		case output_filename_e: {
			// we have closed all possible input operations and arguments;
			// see if we should perform any default action based on the input state
			//
			if( m_operation== none_k ) {
				if( 1< m_input_pdf.size() ) {
					// no operation given for multiple input PDF, so combine them
					m_operation= cat_k;
				}
				else {
					m_operation= filter_k;
				}
			}

			// try opening input PDF readers (in case they aren't already)
			if( !open_input_pdf_readers() ) { // failure
				fail_b= true;
				break;
			}

			if( ( m_operation== cat_k ||
						m_operation== shuffle_k ) )
				{
					if( m_page_seq.empty() ) {
						// combining pages, but no sequences given; merge all input PDFs in order
						for( InputPdfIndex kk= 0; kk< m_input_pdf.size(); ++kk ) {
							InputPdf& input_pdf= m_input_pdf[kk];

							vector< PageRef > temp_page_seq;
							for( PageNumber jj= 1; jj<= input_pdf.m_num_pages; ++jj ) {
								temp_page_seq.push_back( PageRef( kk, jj ) ); // DF rotate
							}
							m_page_seq.push_back( temp_page_seq );
						}
					}
				}

			if( m_output_filename.empty() ) {
				copy_argv_as_utf8( m_output_filename, argv, ii );

				if( m_output_filename!= "-" ) { // input and output may both be "-" (stdin and stdout)
					// simple-minded test to see if output matches an input filename
					for( vector< InputPdf >::const_iterator it= m_input_pdf.begin();
							 it!= m_input_pdf.end(); ++it )
						{
							if( it->m_filename== m_output_filename ) {
								cerr << "Error: The given output filename: " << m_output_filename << endl;
								cerr << "   matches an input filename.  Exiting." << endl;
								fail_b= true;
								break;
							}
						}
				}
			}
			else { // error
				string argv_ss;
				copy_argv_as_utf8( argv_ss, argv, ii );

				cerr << "Error: Multiple output filenames given: " << endl;
				cerr << "   " << m_output_filename << " and " << argv_ss << endl;
				cerr << "Exiting." << endl;
				fail_b= true;
				break;
			}

			// advance state
			arg_state= output_args_e;
		}
		break;

		case output_args_e: {
			// output args are order-independent but must follow "output <fn>", if present;
			// we are expecting any of these keywords:
			// owner_pw_k, user_pw_k, user_perms_k ...
			// added output_k case in pdftk 1.10; this permits softer "output <fn>" enforcement
			//

			if( handle_some_output_options( arg_keyword, &arg_state ) ) {
				break;
			}
			else {
				string argv_ss;
				copy_argv_as_utf8( argv_ss, argv, ii );

				cerr << "Error: Unexpected data in output section: " << endl;
				cerr << "      " << argv_ss << endl;
				cerr << "Exiting." << endl;
				fail_b= true;
				break;
			}
		}
		break;

		case output_owner_pw_e: {
			if( m_output_owner_pw.empty() ) {

				string argv_ss;
				copy_argv_as_utf8( argv_ss, argv, ii );
				if( argv_ss== "PROMPT" || argv_ss!= m_output_user_pw ) {
					m_output_owner_pw= argv_ss;
				}
				else { // error: identical user and owner password
					// are interpreted by Acrobat (per the spec.) that
					// the doc has no owner password
					cerr << "Error: The user and owner passwords are the same." << endl;
					cerr << "   PDF Viewers interpret this to mean your PDF has" << endl;
					cerr << "   no owner password, so they must be different." << endl;
					cerr << "   Or, supply no owner password to pdftk if this is" << endl;
					cerr << "   what you desire." << endl;
					cerr << "Exiting." << endl;
					fail_b= true;
					break;
				}
			}
			else { // error: we already have an output owner pw
				string argv_ss;
				copy_argv_as_utf8( argv_ss, argv, ii );

				cerr << "Error: Multiple output owner passwords given: " << endl;
				cerr << "   " << m_output_owner_pw << " and " << argv_ss << endl;
				cerr << "Exiting." << endl;
				fail_b= true;
				break;
			}

			// revert state
			arg_state= output_args_e;
		}
		break;

		case output_user_pw_e: {
			if( m_output_user_pw.empty() ) {
				string argv_ss;
				copy_argv_as_utf8( argv_ss, argv, ii );

				if( argv_ss== "PROMPT" || m_output_owner_pw!= argv_ss ) {
					m_output_user_pw= argv_ss;
				}
				else { // error: identical user and owner password
					// are interpreted by Acrobat (per the spec.) that
					// the doc has no owner password
					cerr << "Error: The user and owner passwords are the same." << endl;
					cerr << "   PDF Viewers interpret this to mean your PDF has" << endl;
					cerr << "   no owner password, so they must be different." << endl;
					cerr << "   Or, supply no owner password to pdftk if this is" << endl;
					cerr << "   what you desire." << endl;
					cerr << "Exiting." << endl;
					fail_b= true;
					break;
				}
			}
			else { // error: we already have an output user pw
				string argv_ss;
				copy_argv_as_utf8( argv_ss, argv, ii );

				cerr << "Error: Multiple output user passwords given: " << endl;
				cerr << "   " << m_output_user_pw << " and " << argv_ss << endl;
				cerr << "Exiting." << endl;
				fail_b= true;
				break;
			}

			// revert state
			arg_state= output_args_e;
		}
		break;

		case output_user_perms_e: {
			using namespace perm;

			// we may be given any number of permission arguments,
			// so keep an eye out for other, state-altering keywords
			if( handle_some_output_options( arg_keyword, &arg_state ) ) {
				break;
			}

			switch( arg_keyword ) {

				// possible permissions
			case perm_printing_k:
				// if both perm_printing_k and perm_degraded_printing_k
				// are given, then perm_printing_k wins;
				m_output_user_perms|= AllowPrinting;
				break;
			case perm_modify_contents_k:
				// Acrobat 5 and 6 don't set both bits, even though
				// they both respect AllowModifyContents --> AllowAssembly;
				// so, no harm in this;
				m_output_user_perms|= ( AllowModifyContents | AllowAssembly );
				break;
			case perm_copy_contents_k:
				// Acrobat 5 _does_ allow the user to allow copying contents
				// yet hold back screen reader perms; this is counter-intuitive,
				// and Acrobat 6 does not allow Copy w/o SceenReaders;
				m_output_user_perms|= ( AllowCopy | AllowScreenReaders );
				break;
			case perm_modify_annotations_k:
				m_output_user_perms|= ( AllowModifyAnnotations | AllowFillIn );
				break;
			case perm_fillin_k:
				m_output_user_perms|= AllowFillIn;
				break;
			case perm_screen_readers_k:
				m_output_user_perms|= AllowScreenReaders;
				break;
			case perm_assembly_k:
				m_output_user_perms|= AllowAssembly;
				break;
			case perm_degraded_printing_k:
				m_output_user_perms|= AllowDegradedPrinting;
				break;
			case perm_all_k:
				m_output_user_perms=
					( AllowPrinting | // top quality printing
						AllowModifyContents |
						AllowCopy |
						AllowModifyAnnotations |
						AllowFillIn |
						AllowScreenReaders |
						AllowAssembly );
				break;

			default: { // error: unexpected matter
				string argv_ss;
				copy_argv_as_utf8( argv_ss, argv, ii );

				cerr << "Error: Unexpected data in output section: " << endl;
				cerr << "      " << argv_ss << endl;
				cerr << "Exiting." << endl;
				fail_b= true;
			}
				break;
			}
		}
		break;

		case background_filename_e : {
			if( arg_keyword== none_k ) {
				if( m_background_filename.empty() ) {
					copy_argv_as_utf8( m_background_filename, argv, ii );
				}
				else { // error
					string argv_ss;
					copy_argv_as_utf8( argv_ss, argv, ii );

					cerr << "Error: Multiple background filenames given: " << endl;
					cerr << "   " << m_background_filename << " and " << argv_ss << endl;
					cerr << "Exiting." << endl;
					fail_b= true;
					break;
				}
			}
			else { // error
				string argv_ss;
				copy_argv_as_utf8( argv_ss, argv, ii );

				cerr << "Error: expecting a PDF filename for background operation," << endl;
				cerr << "   instead I got this keyword: " << argv_ss << endl;
				cerr << "Exiting." << endl;
				fail_b= true;
				break;
			}

			// revert state
			// this is more liberal than used with other operations, since we want
			// to preserve backward-compatibility with pdftk 1.00 where "background"
			// was documented as an output option; in pdftk 1.10 we changed it to
			// an operation
			arg_state= output_args_e;
		}
		break;

		case stamp_filename_e : {
			if( arg_keyword== none_k ) {
				if( m_stamp_filename.empty() ) {
					copy_argv_as_utf8( m_stamp_filename, argv, ii );
				}
				else { // error
					string argv_ss;
					copy_argv_as_utf8( argv_ss, argv, ii );

					cerr << "Error: Multiple stamp filenames given: " << endl;
					cerr << "   " << m_stamp_filename << " and " << argv_ss << endl;
					cerr << "Exiting." << endl;
					fail_b= true;
					break;
				}
			}
			else { // error
				string argv_ss;
				copy_argv_as_utf8( argv_ss, argv, ii );

				cerr << "Error: expecting a PDF filename for stamp operation," << endl;
				cerr << "   instead I got this keyword: " << argv_ss << endl;
				cerr << "Exiting." << endl;
				fail_b= true;
				break;
			}

			// advance state
			arg_state= output_e; // look for an output filename
		}
		break;

		default: { // error
			cerr << "Internal Error: Unexpected arg_state.  Exiting." << endl;
			fail_b= true;
			break;
		}
		break;

		} // end: switch(arg_state)

	} // end: iterate over command-line arguments

	if( fail_b ) {
		cerr << "Errors encountered.  No output created." << endl;
		m_valid_b= false;

		m_input_pdf.clear();

		// preserve other data members for diagnostic dump
	}
	else {
		m_valid_b= true;

		if( !m_input_pdf_readers_opened_b ) {
			open_input_pdf_readers();
		}
	}
}

TK_Session::~TK_Session()
{
}
