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
#pragma once

#include <string>
#include <vector>
#include <iosfwd>
#include <memory>
#include <cstdio>

// Path delimiter used when composing output paths (burst, unpack_files).
#ifndef PATH_DELIM
#define PATH_DELIM '\\'
#endif

namespace pdftk {

	// All strings inside pdftk are UTF-8.  On Windows, file names are
	// converted to UTF-16 only at the moment a file is opened.

	// Open a file whose name is UTF-8.  mode is an fopen() mode.
	FILE* fopen_utf8( const std::string& filename, const char* mode );

	bool file_exists( const std::string& filename );

	// Read a whole file (or stdin, when filename is "-") into memory.
	bool read_file( const std::string& filename, std::string& data );

	// Write data to a file (or stdout, when filename is "-").
	bool write_file( const std::string& filename, const std::string& data );

	// Put stdin/stdout into binary mode (Windows text mode would corrupt PDF bytes).
	void set_binary_stdin();
	void set_binary_stdout();

	// Text output stream that writes to a UTF-8-named file.
	std::unique_ptr<std::ostream> open_text_ostream( const std::string& filename );
	std::unique_ptr<std::istream> open_text_istream( const std::string& filename );

	// Strip any leading path from a filename (both '\\' and '/' on Windows).
	std::string drop_path( const std::string& ss );

	// UTF-8 <-> UTF-16 code units (for pdftk's XML numeric entities, which
	// historically encode UTF-16 code units, as Java did).
	std::u16string utf8_to_utf16( const std::string& ss );
	std::string utf16_to_utf8( const std::u16string& ss );

	// pdftk's "XML string" encoding: printable ASCII passes through, < > & " become
	// entities, everything else becomes &#N; (N = UTF-16 code unit).
	std::string utf8_to_xml_entities( const std::string& utf8 );
	// The inverse; also accepts plain UTF-8 mixed in.
	std::string xml_entities_to_utf8( const std::string& ss );

	// Lower-case ASCII copy.
	std::string downcase( const std::string& ss );

	// Format a number the way C++ iostreams do by default (as pdftk 2.02 did).
	std::string format_number( double dd );

	// Interactive prompts (used when an argument is PROMPT).
	void prompt_for_filename( const std::string& message, std::string& fn );
	void prompt_for_password( const std::string& pass_name, const std::string& pass_app, std::string& password );

	// Convert UTF-8 command-line password to PDFDocEncoding bytes, for the
	// RC4 / AES-128 security handlers (revisions 2 through 4).  Returns false
	// when the password contains characters PDFDocEncoding cannot represent.
	bool utf8_password_to_pdfdoc( const std::string& utf8, std::string& pdfdoc );

} // namespace pdftk
