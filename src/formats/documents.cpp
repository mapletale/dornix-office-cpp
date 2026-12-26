#include "documents.h"

#include "codepages.h"
#include "file_doc.h"
#include "open_up.h"
#include "str.h"

namespace dornix::documents {
namespace {

// Paragraphs of a plain text are between empty lines.
Document of_text(ByteView data) {
    Document out;
    std::vector<std::string> lines;
    const auto flush = [&] {
        if (!lines.empty()) {
            out.blocks.push_back(markup::Block::of_text({{str::join(lines, "\n"), {}, ""}}));
        }
        lines.clear();
    };
    for (const std::string& line :
         str::split(str::replace(str::replace(codepages::guess(data), "\r\n", "\n"), "\r", "\n"), '\n')) {
        if (str::is_blank(line)) {
            flush();
        } else {
            lines.push_back(line);
        }
    }
    flush();
    return out;
}

Document read_known(ByteView data, const std::string& ext) {
    using formats::Kind;
    const formats::Opened got = formats::open_up(data, ext);
    formats::check_program(got.kind, formats::Program::writer);
    switch (got.kind) {
        case Kind::docx:
            return read_docx(*got.package);
        case Kind::odt:
            return read_odt(*got.package);
        case Kind::doc:
            return read_doc(got.data);
        case Kind::rtf:
            return read_rtf(got.data);
        case Kind::html:
            return read_html(got.data);
        case Kind::wri:
            return read_wri(got.data);
        case Kind::pdf:
            return read_pdf(got.data);
        case Kind::text:
            if (!formats::only_for_office(ext)) {
                return of_text(got.data);
            }
            break;
        default:
            break;
    }
    throw FormatError(_s("The format of this file is unknown, or only LibreOffice can read it."));
}

}  // namespace

Document read(ByteView data, const std::string& ext) {
    Document out;
    if (!data.empty()) {
        formats::read_or_convert(data, ext, ".docx", [&](ByteView bytes, const std::string& name) {
            out = read_known(bytes, name);
        });
    }
    for (markup::Block& b : out.blocks) {
        markup::trim(b.spans);
        for (auto& row : b.rows) {
            for (markup::Spans& cell : row) {
                markup::trim(cell);
            }
        }
    }
    return out;
}

}  // namespace dornix::documents
