/* -*- Mode: C++; tab-width: 2; c-basic-offset: 2 -*- */
/*
	PDFtk, the PDF Toolkit
	Copyright (c) 2003-2013 Steward and Lee, LLC
	QPDF port, 2026: the iText/GCJ engine was replaced by QPDF, and
	AES-128 and AES-256 encryption were added.

	This program is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 3 of the License, or
	(at your option) any later version.  See LICENSE.txt.

	Visit: www.pdftk.com for pdftk information and articles
*/
#pragma once

#include <string>
#include <vector>
#include <map>
#include <memory>

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFObjectHandle.hh>

#ifndef PDFTK_VER
#define PDFTK_VER "2.10"
#endif

#ifndef ASK_ABOUT_WARNINGS
#define ASK_ABOUT_WARNINGS false
#endif

// user permission bits (PDF spec, table "User access permissions");
// same values iText used, so the logic below matches pdftk 2.02
namespace perm {
	const int AllowPrinting=          4 | 2048; // top-quality printing
	const int AllowModifyContents=    8;
	const int AllowCopy=              16;
	const int AllowModifyAnnotations= 32;
	const int AllowFillIn=            256;
	const int AllowScreenReaders=     512;
	const int AllowAssembly=          1024;
	const int AllowDegradedPrinting=  4;
}

class TK_Session {

	bool m_valid_b;
	bool m_authorized_b;
	bool m_input_pdf_readers_opened_b; // have m_input_pdf readers been opened?
	bool m_verbose_reporting_b;
	bool m_ask_about_warnings_b;

public:

	typedef unsigned long PageNumber;
	typedef enum { NORTH= 0, EAST= 90, SOUTH= 180, WEST= 270 } PageRotate; // DF rotation
	typedef bool PageRotateAbsolute; // DF absolute / relative rotation

	struct InputPdf {
		std::string m_filename;
		std::string m_password;
		bool m_authorized_b;

		std::shared_ptr<QPDF> m_qpdf;
		std::shared_ptr<std::string> m_data; // PDF bytes when read from stdin
		PageNumber m_num_pages;

		InputPdf() : m_filename(), m_password(), m_authorized_b(true), m_qpdf(), m_data(), m_num_pages(0) {}
	};
	// pack input PDF in the order they're given on the command line
	std::vector< InputPdf > m_input_pdf;
	typedef std::vector< InputPdf >::size_type InputPdfIndex;

	// store input PDF handles here
	std::map< std::string, InputPdfIndex > m_input_pdf_index;

	bool add_reader( InputPdf* input_pdf_p );
	bool open_input_pdf_readers();

	std::vector< std::string > m_input_attach_file_filename;
	long m_input_attach_file_pagenum;

	std::string m_update_info_filename;
	bool m_update_info_utf8_b;
	std::string m_update_xmp_filename;

	enum keyword {
		none_k= 0,

		// the operations
		cat_k, // combine pages from input PDFs into a single output
		shuffle_k, // like cat, but interleaves pages from input ranges
		burst_k, // split a single, input PDF into individual pages
		barcode_burst_k, // barcode_burst project (not supported in this build)
		filter_k, // apply 'filters' to a single, input PDF based on output args
		dump_data_k, // no PDF output
		dump_data_utf8_k,
		dump_data_fields_k,
		dump_data_fields_utf8_k,
		dump_data_annots_k,
		generate_fdf_k,
		unpack_files_k, // unpack files from input; no PDF output
		//
		first_operation_k= cat_k,
		final_operation_k= unpack_files_k,

		// these are treated the same as operations,
		// but they are processed using the filter operation
		fill_form_k, // read FDF file and fill PDF form fields
		attach_file_k, // attach files to output
		update_info_k,
		update_info_utf8_k, // if info isn't utf-8, it is encoded using xml entities
		update_xmp_k,
		background_k, // promoted from output option to operation in pdftk 1.10
		multibackground_k, // feature added by Bernhard R. Link <brlink@debian.org>, Johann Felix Soden <johfel@gmx.de>
		stamp_k,
		multistamp_k, // feature added by Bernhard R. Link <brlink@debian.org>, Johann Felix Soden <johfel@gmx.de>
		rotate_k, // rotate given pages as directed

		// optional attach_file argument
		attach_file_to_page_k,

		// cat page range keywords
		end_k,
		even_k,
		odd_k,

		output_k,

		// encryption & decryption
		input_pw_k,
		owner_pw_k,
		user_pw_k,
		user_perms_k,

		// output arg.s, only
		encrypt_40bit_k,
		encrypt_128bit_k,
		encrypt_aes128_k, // new in the QPDF port
		encrypt_aes256_k, // new in the QPDF port

		// user permissions
		perm_printing_k,
		perm_modify_contents_k,
		perm_copy_contents_k,
		perm_modify_annotations_k,
		perm_fillin_k,
		perm_screen_readers_k,
		perm_assembly_k,
		perm_degraded_printing_k,
		perm_all_k,

		// filters
		filt_uncompress_k,
		filt_compress_k,

		// forms
		flatten_k,
		need_appearances_k,
		drop_xfa_k,
		drop_xmp_k,
		keep_first_id_k,
		keep_final_id_k,

		// pdftk options
		verbose_k,
		dont_ask_k,
		do_ask_k,

		// page rotation
		rot_north_k,
		rot_east_k,
		rot_south_k,
		rot_west_k,
		rot_left_k,
		rot_right_k,
		rot_upside_down_k
	};
	static keyword is_keyword( const char* ss, int* keyword_len_p );

	keyword m_operation;

	struct PageRef {
		InputPdfIndex m_input_pdf_index;
		PageNumber m_page_num; // 1-based
		PageRotate m_page_rot; // DF rotation
		PageRotateAbsolute m_page_abs; // DF absolute / relative rotation

		PageRef( InputPdfIndex input_pdf_index, PageNumber page_num, PageRotate page_rot= NORTH, PageRotateAbsolute page_abs= false ) :
			m_input_pdf_index( input_pdf_index ),
			m_page_num( page_num ),
			m_page_rot( page_rot ),
			m_page_abs( page_abs ) {}
	};
	std::vector< std::vector< PageRef > > m_page_seq; // one vector for each given page range

	std::string m_form_data_filename;
	std::string m_background_filename;
	std::string m_stamp_filename;
	std::string m_output_filename;
	bool m_output_utf8_b;
	std::string m_output_owner_pw;
	std::string m_output_user_pw;
	int m_output_user_perms;
	bool m_multistamp_b; // use all pages of input stamp PDF, not just the first
	bool m_multibackground_b; // use all pages of input background PDF, not just the first
	bool m_output_uncompress_b;
	bool m_output_compress_b;
	bool m_output_flatten_b;
	bool m_output_need_appearances_b;
	bool m_output_drop_xfa_b;
	bool m_output_drop_xmp_b;
	bool m_output_keep_first_id_b;
	bool m_output_keep_final_id_b;
	bool m_cat_full_pdfs_b; // we are merging entire docs, not select pages

	enum encryption_strength {
		none_enc= 0,
		bits40_enc,  // RC4,  40-bit, revision 2 (PDF 1.1)
		bits128_enc, // RC4, 128-bit, revision 3 (PDF 1.4)
		aes128_enc,  // AES, 128-bit, revision 4 (PDF 1.6)
		aes256_enc   // AES, 256-bit, revision 6 (PDF 2.0 / Acrobat X)
	} m_output_encryption_strength;

	// encryption used when passwords are given without a strength keyword
	static const encryption_strength default_encryption= aes256_enc;

	TK_Session( int argc, char** argv );
	~TK_Session();

	bool is_valid() const;

	void dump_session_data() const;

	void attach_files( QPDF& pdf );
	void unpack_files( QPDF& pdf );

	int create_output();

private:
	bool output_encrypted() const;
	void configure_writer( class QPDFWriter& writer, QPDF& pdf,
												 const std::string& owner_pw, const std::string& user_pw ) const;
	bool write_pdf( QPDF& pdf, const std::string& filename,
									const std::string& owner_pw, const std::string& user_pw ) const;
	bool get_output_filename( std::string& filename ) const;

	int create_output_cat( const std::string& owner_pw, const std::string& user_pw );
	int create_output_burst( const std::string& owner_pw, const std::string& user_pw );
	int create_output_filter( const std::string& owner_pw, const std::string& user_pw );

	enum ArgState {
		input_files_e,
		input_pw_e,

		page_seq_e,
		form_data_filename_e,

		attach_file_filename_e,
		attach_file_pagenum_e,

		update_info_filename_e,
		update_xmp_filename_e,

		output_e, // state where we expect output_k, next
		output_filename_e,

		output_args_e, // output args are order-independent; switch here
		output_owner_pw_e,
		output_user_pw_e,
		output_user_perms_e,

		background_filename_e,
		stamp_filename_e,

		done_e
	};

	// convenience function; return true iff handled
	bool handle_some_output_options( TK_Session::keyword kw, ArgState* arg_state_p );
};

// set in main() from the original, UTF-8 argv
void copy_argv_as_utf8( std::string& ss, char** argv, int ii );
