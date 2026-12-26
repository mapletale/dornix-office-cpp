#include "converter.h"

#include <set>
#include <tuple>

#include "app.h"
#include "cards.h"
#include "console.h"
#include "crypt.h"
#include "deck.h"
#include "documents.h"
#include "encodings.h"
#include "file_store.h"
#include "open_up.h"
#include "paths.h"
#include "protection.h"
#include "sheetio.h"
#include "str.h"
#include "to_pdf.h"
#include "unicode.h"
#include "workbook.h"

namespace dornix {
namespace {

using Kind = formats::Program;
using Set = std::set<std::string>;

const Set kWebPages{".html", ".htm", ".xhtml"};
const Set kMarkdown{".md", ".markdown"};

[[noreturn]] void cannot(const std::string& from, const std::string& to) {
    const std::string nothing = _s("a file without extension");
    throw FormatError(
        str::say("Cannot convert %s to %s", from.empty() ? nothing : from, to.empty() ? nothing : to));
}

Bytes table(Workbook& book, const std::string& to) {
    if (Set{".xlsx", ".ods", ".csv", ".tsv"}.contains(to)) {
        return book.dump(to);
    }
    if (to == ".html") {
        return sheetio::dump_html(book, book.sheets);
    }
    if (to == ".pdf") {
        return sheetio::dump_pdf(book, book.sheets);
    }
    cannot(_s("a table"), to);
}

Bytes slides(ByteView data, const std::string& from, const std::string& to,
             const std::filesystem::path& file) {
    Deck deck;
    deck.file = file;
    deck.load(data, from);
    if (to == ".pdf") {
        return deck_to_pdf(deck);
    }
    if (to == ".pptx" || to == ".md" || to == ".html" || to == ".txt") {
        return deck.dump(to == ".txt" ? ".md" : to);
    }
    cannot(from, to);
}

Bytes text(ByteView data, const std::string& from, const std::string& to, const std::filesystem::path& file) {
    if (!Set{".docx", ".odt", ".rtf", ".html", ".md", ".txt", ".pdf"}.contains(to)) {
        cannot(from, to);
    }
    markup::Document document;
    if (kMarkdown.contains(from) || from == ".txt") {
        const std::string plain =
            str::replace(narrow(encodings::decode(data, encodings::detect(data))), "\r\n", "\n");
        if (from == ".txt" && to == ".pdf") {
            return pdf::of_text(wide(plain), narrow(paths::to_text(file.stem())));
        }
        document.blocks = markup::parse(plain);
    } else {
        document = documents::read(data, from);
    }
    const auto& [blocks, title] = std::tie(document.blocks, document.title);
    if (to == ".odt") {
        return documents::to_odt(blocks, title);
    }
    if (to == ".rtf") {
        return documents::to_rtf(blocks, title);
    }
    if (to == ".html") {
        const std::string name = narrow(paths::to_text(file.stem()));
        return markup::to_html(blocks, !title.empty() ? title : !name.empty() ? name : _s("Untitled"));
    }
    if (to == ".md" || to == ".txt") {
        return str::trim_end(markup::show(blocks), "\n") + "\n";
    }
    return to == ".pdf" ? pdf::of_document(blocks, title) : documents::to_docx(blocks, title);
}

}  // namespace

Bytes convert(ByteView data, std::string from, const std::string& to, const std::filesystem::path& file) {
    Kind program = formats::program_by_name(from);
    if (from == ".xml" || from == ".doc" || from == ".xls" ||
        from == ".ppt") {  // these names say little about the content
        const Kind real = formats::program_of(formats::open_up(data, from).kind);
        from = real == Kind::writer   ? ".doc"
               : real == Kind::sheets ? ".xls"
               : real == Kind::slides ? ".ppt"
                                      : from;
        program = real == Kind::none ? program : real;
    }
    if (program == Kind::base) {
        Cards cards;
        cards.file = file;
        cards.load(data, from);
        return to == ".dxdb" ? cards.dump(to) : table(*cards.workbook(), to);
    }
    const bool for_table = Set{".xlsx", ".ods", ".csv", ".tsv", ".xls", ".dxdb"}.contains(to);
    if (program == Kind::sheets || (kWebPages.contains(from) && for_table)) {
        if (to == ".dxdb") {
            Cards cards;
            cards.file = file;
            cards.load(data, from);
            return cards.dump(to);
        }
        if (from != ".csv" || to != ".vcf") {
            Workbook book;
            book.file = file;
            book.load(data, from);
            return table(book, to);
        }
    }
    if (program == Kind::slides || (kMarkdown.contains(from) && to == ".pptx")) {
        return slides(data, from, to, file);
    }
    if (program == Kind::writer || kMarkdown.contains(from) || kWebPages.contains(from) || from == ".txt") {
        return text(data, from, to, file);
    }
    if ((from == ".vcf" && to == ".csv") || (from == ".csv" && to == ".vcf")) {
        throw FormatError(_s("Open the file in the address book for this."));
    }
    cannot(from, to);
}

int convert_file(const std::filesystem::path& from, const std::filesystem::path& to) {
    const auto failed = [](const std::filesystem::path& file, const std::string& why) {
        console::print_error("dornix: " + narrow(paths::to_text(file)) + ": " + why);
        return 1;
    };
    Bytes made;
    try {
        const Bytes data = files::read(from).data;
        if (crypt::is_encrypted(data)) {
            return failed(from,
                          _s("The file is encrypted: open it in the office and save it as another one"));
        }
        if (paths::find(to)) {
            return failed(to, _s("The file exists already"));
        }
        made = convert(data, ext_of(from), ext_of(to), from);
    } catch (const std::exception& error) {
        return failed(from, error_text(error));
    }
    try {
        files::store(to, made);
    } catch (const std::system_error& error) {
        return failed(to, error_text(error));
    }
    console::print_line(str::say("Written: %s", paths::to_text(to)));
    return 0;
}

}  // namespace dornix
