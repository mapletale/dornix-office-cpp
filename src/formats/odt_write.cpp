// Writes ODT: LibreOffice and all who know OpenDocument.
#include <algorithm>
#include <map>
#include <set>

#include "documents.h"
#include "dom.h"
#include "str.h"
#include "zip.h"

namespace dornix::documents {
namespace {

using markup::Align;
using markup::Block;
using markup::Marks;
using markup::Spans;

constexpr const char* kHeader = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n";
constexpr const char* kSpaces =
    R"(xmlns:office="urn:oasis:names:tc:opendocument:xmlns:office:1.0" xmlns:style="urn:oasis:names:tc:opendocument:xmlns:style:1.0" )"
    R"(xmlns:text="urn:oasis:names:tc:opendocument:xmlns:text:1.0" xmlns:table="urn:oasis:names:tc:opendocument:xmlns:table:1.0" )"
    R"(xmlns:fo="urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0" xmlns:xlink="http://www.w3.org/1999/xlink" )"
    R"(xmlns:dc="http://purl.org/dc/elements/1.1/" xmlns:meta="urn:oasis:names:tc:opendocument:xmlns:meta:1.0" office:version="1.2")";

std::string content(const std::string& text) {
    std::string out;
    size_t spaces = 0;
    bool first = true;  // on the line: spaces there would be lost
    const auto end_of_spaces = [&] {
        if (spaces > 0 && !first) {
            out += ' ';
            --spaces;
        }
        if (spaces > 0) {
            out += str::format("<text:s text:c=\"%zu\"/>", spaces);
        }
        spaces = 0;
        first = false;
    };
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == ' ') {
            ++spaces;
        } else if (text[i] == '\n' || text[i] == '\t') {
            end_of_spaces();
            out += text[i] == '\n' ? "<text:line-break/>" : "<text:tab/>";
            first = true;
        } else {
            end_of_spaces();
            const size_t end = std::min(text.find_first_of(" \n\t", i), text.size());
            out += dom::x(std::string_view(text).substr(i, end - i));
            i = end - 1;
        }
    }
    // a space at the end of a span is followed by the next one
    if (spaces > 0) {
        end_of_spaces();
    }
    return out;
}

class Writer {
  public:
    explicit Writer(const Blocks& blocks) {
        for (const Block& b : blocks) {
            if (b.kind != Block::item) {
                close(0);
            }
            block(b);
        }
        close(0);
    }

    std::string body;

    std::string automatic_styles() const {
        std::string out;
        for (const auto& [look, name] : looks_) {
            out += "<style:style style:name=\"" + name + "\" style:family=\"text\"><style:text-properties" +
                   look + "/></style:style>";
        }
        const auto paragraph = [&](const std::string& name, const std::string& how) {
            out += "<style:style style:name=\"" + name +
                   "\" style:family=\"paragraph\" style:parent-style-name=\"Text_20_body\">"
                   "<style:paragraph-properties " +
                   how + "/></style:style>";
        };
        paragraph("Pc", "fo:text-align=\"center\"");
        paragraph("Pr", "fo:text-align=\"end\"");
        paragraph("Pp", "fo:break-before=\"page\"");
        paragraph("Cl", "fo:margin-bottom=\"0cm\"");
        paragraph("Cc", "fo:margin-bottom=\"0cm\" fo:text-align=\"center\"");
        paragraph("Cr", "fo:margin-bottom=\"0cm\" fo:text-align=\"end\"");
        for (const int n : indents_) {
            paragraph("Pi" + std::to_string(n),
                      str::format("fo:margin-left=\"%d.%02dcm\" fo:margin-bottom=\"0cm\"", n * 21 / 100,
                                  n * 21 % 100));
        }
        for (const auto& [name, more] : {std::pair("Ch", " fo:background-color=\"#f2f2f2\""), {"Cc", ""}}) {
            out += str::format(
                R"(<style:style style:name="%s" style:family="table-cell"><style:table-cell-properties fo:padding="0.1cm" )"
                R"(fo:border="0.5pt solid #999999"%s/></style:style>)",
                name, more);
        }
        for (const bool numbers : {false, true}) {
            out += numbers ? "<text:list-style style:name=\"LN\">" : "<text:list-style style:name=\"LB\">";
            const char* kind = numbers ? "number" : "bullet";
            for (int d = 1; d <= 10; ++d) {
                out += str::format(
                    "<text:list-level-style-%s text:level=\"%d\" %s>", kind, d,
                    numbers ? "style:num-suffix=\".\" style:num-format=\"1\"" : "text:bullet-char=\"•\"");
                const int left = d * 8 + 4;
                out += str::format(
                    R"(<style:list-level-properties text:list-level-position-and-space-mode="label-alignment">)"
                    R"(<style:list-level-label-alignment text:label-followed-by="listtab" fo:text-indent="-0.6cm" fo:margin-left="%d.%dcm"/>)"
                    R"(</style:list-level-properties></text:list-level-style-%s>)",
                    left / 10, left % 10, kind);
            }
            out += "</text:list-style>";
        }
        return out;
    }

  private:
    std::string spans(const Spans& all, bool bold = false) {
        std::string out;
        for (const markup::Span& s : all) {
            std::string look = s.marks.bold || bold ? " fo:font-weight=\"bold\"" : "";
            look += s.marks.code ? " style:font-name=\"Courier New\" fo:font-family=\"Courier New\"" : "";
            look += s.marks.italic ? " fo:font-style=\"italic\"" : "";
            look += s.marks.strike ? " style:text-line-through-style=\"solid\"" : "";
            look += s.marks.underline ? " style:text-underline-style=\"solid\"" : "";
            std::string t = content(s.text);
            if (!look.empty()) {
                const auto style = looks_.try_emplace(look, "T" + std::to_string(looks_.size() + 1)).first;
                t = "<text:span text:style-name=\"" + style->second + "\">" + t + "</text:span>";
            }
            out += s.link.empty() ? t
                                  : "<text:a xlink:type=\"simple\" xlink:href=" + dom::attr(s.link) + ">" +
                                        t + "</text:a>";
        }
        return out;
    }

    void paragraph(const std::string& style, const std::string& inside) {
        body += "<text:p text:style-name=\"" + style + "\">" + inside + "</text:p>";
    }

    void close(size_t depth) {
        while (open_.size() > depth) {
            body += "</text:list-item></text:list>";
            open_.pop_back();
        }
    }

    void item(const Block& b) {
        const size_t want = static_cast<size_t>(b.level) + 1;
        const std::string style = b.number ? "LN" : "LB";
        if (open_.size() >= want && open_[want - 1] != style) {
            close(want - 1);
        }
        close(want);
        if (open_.size() == want) {
            body += "</text:list-item>";
        }
        while (open_.size() < want) {
            body += "<text:list text:style-name=\"" + style + "\">";
            open_.push_back(style);
            if (open_.size() < want) {
                body += "<text:list-item>";
            }
        }
        body += "<text:list-item" +
                (b.number ? " text:start-value=\"" + std::to_string(*b.number) + "\"" : "") + ">";
        paragraph("List", spans(b.spans));
    }

    void block(const Block& b) {
        switch (b.kind) {
            case Block::heading:
                body += str::format("<text:h text:style-name=\"Heading_20_%d\" text:outline-level=\"%d\">",
                                    b.level, b.level) +
                        spans(b.spans) + "</text:h>";
                break;
            case Block::paragraph:
                if (b.indent > 0) {
                    indents_.insert(b.indent);
                }
                paragraph(b.indent > 0               ? "Pi" + std::to_string(b.indent)
                          : b.align == Align::center ? "Pc"
                          : b.align == Align::right  ? "Pr"
                                                     : "Text_20_body",
                          spans(b.spans));
                break;
            case Block::item:
                item(b);
                break;
            case Block::quote:
                paragraph("Quotations", spans(b.spans));
                break;
            case Block::code:
                for (const std::string& line : b.lines.empty() ? std::vector<std::string>{""} : b.lines) {
                    paragraph("Preformatted_20_Text", content(line));
                }
                break;
            case Block::rule:
                paragraph("Horizontal_20_Line", "");
                break;
            case Block::page:
                paragraph("Pp", "");
                break;
            case Block::table:
                table(b);
                break;
        }
    }

    void table(const Block& b) {
        body += str::format(
            "<table:table table:name=\"%d\"><table:table-column table:number-columns-repeated=\"%zu\"/>",
            ++tables_, b.columns.size());
        bool heading = true;
        for (const auto& row : b.rows) {
            body += heading ? "<table:table-header-rows><table:table-row>" : "<table:table-row>";
            for (size_t c = 0; c < row.size(); ++c) {
                body += std::string("<table:table-cell table:style-name=\"") + (heading ? "Ch" : "Cc") +
                        "\" office:value-type=\"string\">";
                paragraph(b.columns[c] == Align::center  ? "Cc"
                          : b.columns[c] == Align::right ? "Cr"
                                                         : "Cl",
                          spans(row[c], heading));
                body += "</table:table-cell>";
            }
            body += heading ? "</table:table-row></table:table-header-rows>" : "</table:table-row>";
            heading = false;
        }
        body += "</table:table>";
    }

    std::map<std::string, std::string> looks_;  // properties: the name of an automatic style
    std::set<int> indents_;
    std::vector<std::string> open_;  // styles of the open lists
    int tables_ = 0;
};

std::string styles() {
    std::string out =
        R"(<style:default-style style:family="paragraph"><style:text-properties fo:font-size="12pt" fo:font-family="Calibri"/></style:default-style>)"
        R"(<style:style style:name="Standard" style:family="paragraph"/>)"
        R"(<style:style style:name="Text_20_body" style:display-name="Text body" style:family="paragraph" style:parent-style-name="Standard">)"
        R"(<style:paragraph-properties fo:margin-bottom="0.21cm" fo:line-height="110%"/></style:style>)"
        R"(<style:style style:name="List" style:family="paragraph" style:parent-style-name="Text_20_body">)"
        R"(<style:paragraph-properties fo:margin-bottom="0.07cm"/></style:style>)"
        R"(<style:style style:name="Quotations" style:family="paragraph" style:parent-style-name="Text_20_body">)"
        R"(<style:paragraph-properties fo:margin-left="0.7cm" fo:border-left="1.5pt solid #bbbbbb" fo:padding-left="0.3cm"/></style:style>)"
        R"(<style:style style:name="Preformatted_20_Text" style:display-name="Preformatted Text" style:family="paragraph" style:parent-style-name="Standard">)"
        R"(<style:text-properties fo:font-family="Courier New" fo:font-size="10pt"/></style:style>)"
        R"(<style:style style:name="Horizontal_20_Line" style:display-name="Horizontal Line" style:family="paragraph" style:parent-style-name="Standard">)"
        R"(<style:paragraph-properties fo:margin-bottom="0.5cm" fo:border-bottom="0.5pt solid #aaaaaa"/></style:style>)";
    int level = 0;
    for (const int size : {18, 15, 13, 12, 12, 12}) {
        ++level;
        out += str::format(
            R"(<style:style style:name="Heading_20_%d" style:display-name="Heading %d" style:family="paragraph" style:parent-style-name="Standard" )"
            R"(style:next-style-name="Text_20_body" style:default-outline-level="%d"><style:paragraph-properties fo:margin-top="0.45cm" )"
            R"(fo:margin-bottom="0.18cm" fo:keep-with-next="always"/><style:text-properties fo:font-size="%dpt" fo:font-weight="bold" fo:color="#1f3864"/>)"
            R"(</style:style>)",
            level, level, level, size);
    }
    return out;
}

}  // namespace

Bytes to_odt(const Blocks& blocks, const std::string& title) {
    const Writer writer(blocks);
    const auto document = [](const std::string& tag, const std::string& inside) {
        return std::string(kHeader) + "<office:" + tag + " " + kSpaces + ">" + inside + "</office:" + tag +
               ">";
    };
    std::string manifest =
        std::string(kHeader) +
        R"(<manifest:manifest xmlns:manifest="urn:oasis:names:tc:opendocument:xmlns:manifest:1.0" manifest:version="1.2">)";
    for (const auto& [name, kind] : {std::pair("/", "application/vnd.oasis.opendocument.text"),
                                     {"content.xml", "text/xml"},
                                     {"styles.xml", "text/xml"},
                                     {"meta.xml", "text/xml"}}) {
        manifest += str::format("<manifest:file-entry manifest:full-path=\"%s\" manifest:media-type=\"%s\"/>",
                                name, kind);
    }
    return zip::pack(
        {{"mimetype", "application/vnd.oasis.opendocument.text", true},
         {"META-INF/manifest.xml", manifest + "</manifest:manifest>"},
         {"content.xml",
          document("document-content", "<office:automatic-styles>" + writer.automatic_styles() +
                                           "</office:automatic-styles><office:body><office:text>" +
                                           writer.body + "</office:text></office:body>")},
         {"styles.xml",
          document(
              "document-styles",
              "<office:styles>" + styles() +
                  R"(</office:styles><office:automatic-styles><style:page-layout style:name="pm1"><style:page-layout-properties )"
                  R"(fo:page-width="21cm" fo:page-height="29.7cm" fo:margin-top="2cm" fo:margin-bottom="2cm" fo:margin-left="2cm" )"
                  R"(fo:margin-right="2cm"/></style:page-layout></office:automatic-styles><office:master-styles>)"
                  R"(<style:master-page style:name="Standard" style:page-layout-name="pm1"/></office:master-styles>)")},
         {"meta.xml", document("document-meta",
                               "<office:meta><dc:title>" + dom::x(title) + "</dc:title></office:meta>")}});
}

}  // namespace dornix::documents
