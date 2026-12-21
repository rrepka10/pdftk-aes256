# Generates src/help.inc from the pdftk 2.02 source:
#   python tools/make_help.py <pdftk-2.02>/pdftk/pdftk.cc src/help.inc

import sys

src_path, out_path = sys.argv[1], sys.argv[2]
lines = open(src_path, encoding="latin-1").read().split("\n")

# locate describe_full's big string literal
start = next(i for i, l in enumerate(lines) if l.startswith("describe_full() {"))
lit_start = next(i for i in range(start, len(lines)) if lines[i].startswith('"DESCRIPTION'))
lit_end = next(i for i in range(lit_start, len(lines)) if lines[i].endswith('";'))

body = []
for i in range(lit_start, lit_end + 1):
    l = lines[i]
    if i == lit_start:
        l = l[1:]  # drop opening quote
    if i == lit_end:
        l = l[:-2]  # drop closing quote and semicolon
        text = l
    else:
        assert l.endswith("\\n\\"), (i, l)
        text = l[:-3]
    body.append(text)

text = "\n".join(body)

def rep(old, new):
    global text
    assert old in text, old
    text = text.replace(old, new)

rep("""       [encrypt_40bit | encrypt_128bit]
\t      If an output PDF user or owner password is given, output PDF
\t      encryption strength defaults to 128 bits.  This can be overrid-
\t      den by specifying encrypt_40bit.""",
"""       [encrypt_40bit | encrypt_128bit | encrypt_aes128 | encrypt_aes256]
\t      If an output PDF user or owner password is given, output PDF
\t      encryption defaults to AES 256-bit (PDF 2.0, Acrobat X and
\t      later).  This can be overridden by specifying:
\t      encrypt_aes128 (AES 128-bit, Acrobat 7 and later),
\t      encrypt_128bit (RC4 128-bit, Acrobat 5 and later), or
\t      encrypt_40bit (RC4 40-bit, obsolete; avoid).

\t      Input PDFs may use any of these: RC4 40-bit and 128-bit, AES
\t      128-bit, and AES 256-bit (revisions 5 and 6).  AES-256 pass-
\t      words may use any Unicode characters and may be up to 127
\t      bytes long; the older methods use at most 32 characters.""")

rep("""       Encrypt a PDF using 128-bit strength (the default), withhold all per-
       missions (the default)
\t pdftk 1.pdf output 1.128.pdf owner_pw foopass""",
"""       Encrypt a PDF using AES 256-bit strength (the default), withhold all
       permissions (the default)
\t pdftk 1.pdf output 1.128.pdf owner_pw foopass

       Encrypt a PDF using AES 128-bit strength, for older PDF readers
\t pdftk 1.pdf output 1.aes128.pdf owner_pw foopass encrypt_aes128""")

rep("""       Apply 40-bit encryption to output, revoking all permissions (the
       default). Set the owner PW to 'foopass'.
\t pdftk 1.pdf 2.pdf cat output 3.pdf encrypt_40bit owner_pw foopass""",
"""       Apply 40-bit encryption to output, revoking all permissions (the
       default). Set the owner PW to 'foopass'.  (40-bit encryption is
       weak; prefer the default.)
\t pdftk 1.pdf 2.pdf cat output 3.pdf encrypt_40bit owner_pw foopass""")

rep("""NOTES
       The pdftk home page permalink is:""",
"""NOTES
       This build of pdftk is a port of pdftk 2.02 to the QPDF library
       (qpdf.sourceforge.io), built with Microsoft Visual Studio.  It
       replaces the iText library and the GCJ compiler used by 2.02.

       The original pdftk home page permalink is:""")

rep("""AUTHOR
       Sid Steward (sid.steward at pdflabs dot com) maintains pdftk.  Please
       email him with questions or bug reports.  Include pdftk in the subject
       line to ensure successful delivery.  Thank you.""",
"""AUTHOR
       Sid Steward wrote pdftk.  Please do not send him reports about this
       QPDF port; it is maintained separately.""")

out = []
out.append("// Generated from pdftk 2.02's describe_full() text by make_help.py;")
out.append("// split into separate literals because MSVC limits a single literal to 16 KB.")
for l in text.split("\n"):
    esc = l  # original already uses C escapes (\\", \\t etc. where needed)
    out.append('"' + esc + '\\n"')
open(out_path, "w", encoding="utf-8", newline="\n").write("\n".join(out) + "\n")
print("lines:", len(text.split("\n")))
