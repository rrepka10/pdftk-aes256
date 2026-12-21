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
#pragma once

#include <string>
#include <vector>
#include <map>

#include <qpdf/QPDF.hh>

struct FormValue {
	enum Kind { string_k, name_k, array_k } m_kind= string_k;
	std::vector< std::string > m_values; // UTF-8; one entry unless m_kind== array_k
	bool m_rich_text_b= false;           // a rich-text value (/RV) was supplied
};

// fully-qualified field name (UTF-8) -> value
typedef std::map< std::string, FormValue > FormData;

// read form data from an FDF or XFDF file ("-" is stdin); returns false on failure
bool LoadFormData( const std::string& filename, FormData& form_data );

// fill the PDF's fields; returns false if the PDF has no form;
// rich_text_b is set when rich text values were supplied
bool FillForm( QPDF& pdf, const FormData& form_data, bool& rich_text_b );

// draw field appearances into page content and remove the form
void FlattenForm( QPDF& pdf );

// produce an FDF file for the PDF's fields, as pdftk 2.02 did
std::string GenerateFdf( QPDF& pdf );
