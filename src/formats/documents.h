// Documents of other programs as blocks, and blocks as such documents. All readers throw FormatError.
#pragma once

#include <string>

#include "bytes.h"
#include "markup.h"
#include "package.h"

namespace dornix::documents {

using markup::Blocks;
using markup::Document;

// Any document. Throws FormatError and protection::Locked.
Document read(ByteView data, const std::string& ext);

Document read_docx(const Package& package);
Document read_odt(const Package& package);
Document read_rtf(ByteView data);
Document read_doc(ByteView data);    // Word 6 - 2003
Document read_wri(ByteView data);    // Write of Windows 3, Word for DOS, Word 2
Document read_html(ByteView data);   // also MHT, "web page in one file"
Document read_pdf(ByteView data);

Bytes to_docx(const Blocks& blocks, const std::string& title = "");
Bytes to_odt(const Blocks& blocks, const std::string& title = "");
Bytes to_rtf(const Blocks& blocks, const std::string& title = "");

}  // namespace dornix::documents
