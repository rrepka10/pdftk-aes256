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

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFObjectHandle.hh>

class PdfBookmark {
public:
	static const std::string m_prefix;
	static const std::string m_begin_mark;
	static const std::string m_title_label;
	static const std::string m_level_label;
	static const std::string m_page_number_label;

	std::string m_title; // UTF-8 or XML-entity encoded, per the caller
	int m_level;
	int m_page_num; // 1-based; 0 means no page destination

	PdfBookmark();
	bool valid() const;
};
std::ostream& operator<<( std::ostream& ss, const PdfBookmark& bb );

// read a PDF's outlines into a flat list (titles encoded per utf8_b)
int ReadOutlines( std::vector<PdfBookmark>& bookmark_data, QPDF& pdf, bool utf8_b );

// build an outline tree from a flat bookmark list; page_objs maps 1-based
// page numbers (minus one) to the page objects bookmarks should point to;
// returns the number of bookmarks added; out_outlines receives the indirect
// /Outlines dictionary (or null when there are no bookmarks)
int BuildBookmarks( QPDF& pdf,
										const std::vector<PdfBookmark>& bookmarks,
										const std::vector<QPDFObjectHandle>& page_objs,
										int page_num_offset,
										bool titles_are_utf8_b,
										QPDFObjectHandle outlines );

// the dump_data family
void ReportOnPdf( std::ostream& ofs, QPDF& pdf, bool utf8_b );
void ReportAcroFormFields( std::ostream& ofs, QPDF& pdf, bool utf8_b );
void ReportAnnots( std::ostream& ofs, QPDF& pdf, bool utf8_b );

// update_info: read a dump_data-style file and apply Info and bookmarks
bool UpdateInfo( QPDF& pdf, std::istream& ifs, bool utf8_b );

// helpers shared with other modules
std::string PdfStringToOutput( QPDFObjectHandle oh, bool utf8_b ); // string object -> text
std::string PdfNameToOutput( QPDFObjectHandle oh ); // name object -> text (no leading slash)
