// What a file really is, whatever its name says.
#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>

#include "bytes.h"
#include "dom.h"
#include "file_doc.h"
#include "package.h"

namespace dornix::formats {

enum class Kind {
    docx,
    odt,
    doc,
    rtf,
    pdf,
    wri,  // texts
    xlsx,
    xlsb,
    xls,
    ods,
    xml2003,
    slk,
    dif,  // tables
    pptx,
    ppt,
    odp,  // slides
    html,
    text,
    other
};

struct Opened {
    Kind kind = Kind::other;
    Bytes data;                              // of old files
    std::shared_ptr<const Package> package;  // of new ones
    std::shared_ptr<const dom::Node> tree;   // of files that are one XML
};
Opened open_up(ByteView data, const std::string& ext);  // throws FormatError and protection::Locked

// The content of an OpenDocument file in today's form, also of OpenOffice 1.x: "content.xml"
dom::Node odf_part(const Package& package, const std::string& name);

enum class Program { none, writer, sheets, base, slides, calendar, contacts };
Program program_of(Kind kind);
Program program_by_name(const std::string& ext);
// By the name, and by the content where names lie. none: any text editor will do
Program program_of_file(const std::filesystem::path& file);
// Extensions that belong to a program, for the window that chooses a file
bool only_for_office(const std::string& ext);  // LibreOffice is needed

// An error that LibreOffice cannot help with
class Final : public FormatError {
    using FormatError::FormatError;
};
// Throws Final if the file belongs to another program than the one that has opened it.
void check_program(Kind kind, Program wanted);

// Convert with LibreOffice; to: ".docx". Throws FormatError.
Bytes by_office(ByteView data, const std::string& ext, const std::string& to);
bool has_office();
// Read; what our own reader cannot open, LibreOffice may.
void read_or_convert(ByteView data, const std::string& ext, const std::string& to,
                     const std::function<void(ByteView data, const std::string& ext)>& read);

}  // namespace dornix::formats
