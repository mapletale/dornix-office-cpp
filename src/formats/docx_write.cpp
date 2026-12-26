// Writes DOCX: Word 2007 and everything after it.
#include <algorithm>
#include <map>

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
constexpr const char* kSpace = "xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"";
constexpr const char* kRelation = "http://schemas.openxmlformats.org/officeDocument/2006/relationships";
constexpr const char* kPackageRelations = "http://schemas.openxmlformats.org/package/2006/relationships";
constexpr const char* kCourier =
    R"(<w:rFonts w:ascii="Courier New" w:hAnsi="Courier New" w:cs="Courier New"/>)";
constexpr int kPageWidth = 9638;  // between the margins, in 1/20 of a point
constexpr int kDeepest = 8;       // Word has 9 levels of lists

std::string styles() {
    std::string out =
        std::string(kHeader) + "<w:styles " + kSpace +
        R"(><w:docDefaults><w:rPrDefault><w:rPr>)"
        R"(<w:rFonts w:ascii="Calibri" w:hAnsi="Calibri" w:cs="Calibri" w:eastAsia="Calibri"/><w:sz w:val="24"/><w:szCs w:val="24"/>)"
        R"(</w:rPr></w:rPrDefault><w:pPrDefault><w:pPr><w:spacing w:after="120" w:line="264" w:lineRule="auto"/></w:pPr></w:pPrDefault>)"
        R"(</w:docDefaults><w:style w:type="paragraph" w:default="1" w:styleId="Normal"><w:name w:val="Normal"/><w:qFormat/></w:style>)"
        R"(<w:style w:type="character" w:default="1" w:styleId="DefaultParagraphFont"><w:name w:val="Default Paragraph Font"/></w:style>)"
        R"(<w:style w:type="table" w:default="1" w:styleId="TableNormal"><w:name w:val="Normal Table"/><w:tblPr><w:tblInd w:w="0" w:type="dxa"/>)"
        R"(<w:tblCellMar><w:top w:w="0" w:type="dxa"/><w:left w:w="108" w:type="dxa"/><w:bottom w:w="0" w:type="dxa"/>)"
        R"(<w:right w:w="108" w:type="dxa"/></w:tblCellMar></w:tblPr></w:style>)";
    int level = 0;
    for (const int size : {36, 30, 26, 24, 24, 24}) {
        ++level;
        out += str::format(
            R"(<w:style w:type="paragraph" w:styleId="Heading%d"><w:name w:val="heading %d"/><w:basedOn w:val="Normal"/>)"
            R"(<w:next w:val="Normal"/><w:qFormat/><w:pPr><w:keepNext/><w:spacing w:before="%d" w:after="100"/>)"
            R"(<w:outlineLvl w:val="%d"/></w:pPr><w:rPr><w:b/>%s<w:color w:val="1F3864"/><w:sz w:val="%d"/><w:szCs w:val="%d"/></w:rPr></w:style>)",
            level, level, level == 1 ? 320 : 240, level - 1, level > 4 ? "<w:i/>" : "", size, size);
    }
    return out +
           R"(<w:style w:type="paragraph" w:styleId="Quote"><w:name w:val="Quote"/><w:basedOn w:val="Normal"/><w:qFormat/>)"
           R"(<w:pPr><w:pBdr><w:left w:val="single" w:sz="12" w:space="10" w:color="BBBBBB"/></w:pBdr><w:ind w:left="400"/></w:pPr>)"
           R"(<w:rPr><w:color w:val="444444"/></w:rPr></w:style>)"
           R"(<w:style w:type="paragraph" w:styleId="Code"><w:name w:val="Code"/><w:basedOn w:val="Normal"/><w:pPr>)"
           R"(<w:shd w:val="clear" w:color="auto" w:fill="F6F6F6"/><w:spacing w:after="0" w:line="240" w:lineRule="auto"/></w:pPr>)"
           R"(<w:rPr><w:rFonts w:ascii="Courier New" w:hAnsi="Courier New" w:cs="Courier New"/><w:sz w:val="20"/></w:rPr></w:style>)"
           R"(<w:style w:type="paragraph" w:styleId="ListParagraph"><w:name w:val="List Paragraph"/><w:basedOn w:val="Normal"/>)"
           R"(<w:pPr><w:spacing w:after="40"/></w:pPr></w:style>)"
           R"(<w:style w:type="character" w:styleId="Hyperlink"><w:name w:val="Hyperlink"/><w:rPr><w:color w:val="0563C1"/>)"
           R"(<w:u w:val="single"/></w:rPr></w:style></w:styles>)";
}

std::string run(const std::string& text, const Marks& marks, bool link) {
    std::string look = link ? "<w:rStyle w:val=\"Hyperlink\"/>" : "";
    look += marks.code ? kCourier : "";
    look += marks.bold ? "<w:b/>" : "";
    look += marks.italic ? "<w:i/>" : "";
    look += marks.strike ? "<w:strike/>" : "";
    look += marks.underline ? "<w:u w:val=\"single\"/>" : "";
    const std::string open = look.empty() ? "<w:r>" : "<w:r><w:rPr>" + look + "</w:rPr>";
    std::string out;
    for (size_t from = 0; from <= text.size();) {
        const size_t end = std::min(text.find_first_of("\n\t", from), text.size());
        if (end > from) {
            out += open + "<w:t xml:space=\"preserve\">" +
                   dom::x(std::string_view(text).substr(from, end - from)) + "</w:t></w:r>";
        }
        if (end < text.size()) {
            out += open + (text[end] == '\n' ? "<w:br/>" : "<w:tab/>") + "</w:r>";
        }
        from = end + 1;
    }
    return out;
}

const char* side(Align align) {
    return align == Align::center  ? "<w:jc w:val=\"center\"/>"
           : align == Align::right ? "<w:jc w:val=\"right\"/>"
                                   : "";
}

class Writer {
  public:
    explicit Writer(const Blocks& blocks) {
        for (const Block& b : blocks) {
            if (b.kind != Block::item) {
                open_.clear();
            }
            block(b);
        }
    }

    std::string body;
    std::map<std::string, std::string> links;  // address: number of the relation

    std::string numbering() const {
        std::string out = std::string(kHeader) + "<w:numbering " + kSpace + ">";
        for (size_t k = 0; k <= starts_.size(); ++k) {
            out += str::format(
                "<w:abstractNum w:abstractNumId=\"%zu\"><w:multiLevelType w:val=\"hybridMultilevel\"/>", k);
            for (int d = 0; d <= kDeepest; ++d) {
                static constexpr const char* kPoints[] = {"•", "◦", "▪"};
                const std::string sign = k > 0 ? "%" + std::to_string(d + 1) + "." : kPoints[d % 3];
                out += str::format(
                    R"(<w:lvl w:ilvl="%d"><w:start w:val="%d"/><w:numFmt w:val="%s"/><w:lvlText w:val="%s"/><w:lvlJc w:val="left"/>)"
                    R"(<w:pPr><w:ind w:left="%d" w:hanging="360"/></w:pPr></w:lvl>)",
                    d, k > 0 ? starts_[k - 1] : 1, k > 0 ? "decimal" : "bullet", sign.c_str(), 720 + d * 360);
            }
            out += "</w:abstractNum>";
        }
        for (size_t k = 0; k <= starts_.size(); ++k) {
            out += str::format("<w:num w:numId=\"%zu\"><w:abstractNumId w:val=\"%zu\"/></w:num>", k + 1, k);
        }
        return out + "</w:numbering>";
    }

  private:
    std::string runs(const Spans& spans, bool bold) {
        std::string out;
        for (const markup::Span& s : spans) {
            Marks marks = s.marks;
            marks.bold = marks.bold || bold;
            if (s.link.empty()) {
                out += run(s.text, marks, false);
                continue;
            }
            const auto id = links.try_emplace(s.link, "rIdL" + std::to_string(links.size() + 1)).first;
            out += "<w:hyperlink r:id=\"" + id->second + "\">" + run(s.text, marks, true) + "</w:hyperlink>";
        }
        return out;
    }

    std::string paragraph(const Spans& spans, const std::string& look = "", bool bold = false) {
        return "<w:p>" + (look.empty() ? "" : "<w:pPr>" + look + "</w:pPr>") + runs(spans, bold) + "</w:p>";
    }

    // The number of the list that this item belongs to
    int list_of(const Block& b, int depth) {
        open_.erase(open_.upper_bound(depth), open_.end());
        if (!b.number) {
            open_.erase(depth);
            return 1;
        }
        const auto found = open_.find(depth);
        if (found == open_.end() || found->second.last + 1 != *b.number) {
            starts_.push_back(*b.number);
            open_[depth] = {static_cast<int>(starts_.size()) + 1, *b.number};
        }
        open_[depth].last = *b.number;
        return open_[depth].id;
    }

    void block(const Block& b) {
        switch (b.kind) {
            case Block::heading:
                body += paragraph(b.spans, str::format("<w:pStyle w:val=\"Heading%d\"/>", b.level));
                break;
            case Block::paragraph:
                body += paragraph(
                    b.spans, b.indent > 0 ? str::format("<w:spacing w:after=\"0\"/><w:ind w:left=\"%d\"/>",
                                                        b.indent * 120)
                                          : side(b.align));
                break;
            case Block::item: {
                const int depth = std::min(b.level, kDeepest);
                const int list = list_of(b, depth);
                body += paragraph(
                    b.spans,
                    str::format(
                        R"(<w:pStyle w:val="ListParagraph"/><w:numPr><w:ilvl w:val="%d"/><w:numId w:val="%d"/></w:numPr>)",
                        depth, list));
                break;
            }
            case Block::quote:
                body += paragraph(b.spans, "<w:pStyle w:val=\"Quote\"/>");
                break;
            case Block::code:
                for (const std::string& line : b.lines.empty() ? std::vector<std::string>{""} : b.lines) {
                    body += paragraph({{line, {}, ""}}, "<w:pStyle w:val=\"Code\"/>");
                }
                body += "<w:p><w:pPr><w:spacing w:after=\"0\"/></w:pPr></w:p>";
                break;
            case Block::rule:
                body +=
                    R"(<w:p><w:pPr><w:pBdr><w:bottom w:val="single" w:sz="6" w:space="1" w:color="AAAAAA"/></w:pBdr></w:pPr></w:p>)";
                break;
            case Block::page:
                body += "<w:p><w:r><w:br w:type=\"page\"/></w:r></w:p>";
                break;
            case Block::table:
                table(b);
                break;
        }
    }

    void table(const Block& b) {
        std::vector<int> widths = markup::column_widths(b);
        int all = 0;
        for (const int w : widths) {
            all += w;
        }
        body += str::format("<w:tbl><w:tblPr><w:tblW w:w=\"%d\" w:type=\"dxa\"/><w:tblBorders>", kPageWidth);
        for (const char* edge : {"top", "left", "bottom", "right", "insideH", "insideV"}) {
            body += str::format("<w:%s w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"999999\"/>", edge);
        }
        body += "</w:tblBorders></w:tblPr><w:tblGrid>";
        for (int& w : widths) {
            w = w * kPageWidth / all;
            body += str::format("<w:gridCol w:w=\"%d\"/>", w);
        }
        body += "</w:tblGrid>";
        bool heading = true;
        for (const auto& row : b.rows) {
            body += heading ? "<w:tr><w:trPr><w:tblHeader/></w:trPr>" : "<w:tr>";
            for (size_t c = 0; c < row.size(); ++c) {
                body +=
                    str::format("<w:tc><w:tcPr><w:tcW w:w=\"%d\" w:type=\"dxa\"/>%s</w:tcPr>", widths[c],
                                heading ? "<w:shd w:val=\"clear\" w:color=\"auto\" w:fill=\"F2F2F2\"/>" : "");
                body +=
                    paragraph(row[c],
                              std::string("<w:spacing w:before=\"20\" w:after=\"20\"/>") + side(b.columns[c]),
                              heading) +
                    "</w:tc>";
            }
            body += "</w:tr>";
            heading = false;
        }
        body += "</w:tbl><w:p><w:pPr><w:spacing w:after=\"0\"/></w:pPr></w:p>";
    }

    std::vector<int> starts_;  // the first number of every numbered list
    struct List {
        int id = 0, last = 0;
    };
    std::map<int, List> open_;  // depth: the numbered list that goes on there
};

}  // namespace

Bytes to_docx(const Blocks& blocks, const std::string& title) {
    const Writer writer(blocks);
    const std::string relation = kRelation;
    std::string types =
        std::string(kHeader) +
        R"(<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">)"
        R"(<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>)"
        R"(<Default Extension="xml" ContentType="application/xml"/>)";
    for (const auto& [name, kind] :
         {std::pair("document", "document.main"), {"styles", "styles"}, {"numbering", "numbering"}}) {
        types += str::format(
            R"(<Override PartName="/word/%s.xml" ContentType="application/vnd.openxmlformats-officedocument.wordprocessingml.%s+xml"/>)",
            name, kind);
    }
    types +=
        R"(<Override PartName="/docProps/core.xml" ContentType="application/vnd.openxmlformats-package.core-properties+xml"/></Types>)";
    const std::string relations =
        std::string(kHeader) + "<Relationships xmlns=\"" + kPackageRelations + "\">";
    std::string of_document = relations + "<Relationship Id=\"rId1\" Type=\"" + relation +
                              "/styles\" Target=\"styles.xml\"/>" + "<Relationship Id=\"rId2\" Type=\"" +
                              relation + "/numbering\" Target=\"numbering.xml\"/>";
    for (const auto& [address, id] : writer.links) {
        of_document += "<Relationship Id=\"" + id + "\" Type=\"" + relation +
                       "/hyperlink\" Target=" + dom::attr(address) + " TargetMode=\"External\"/>";
    }
    return zip::pack(
        {{"[Content_Types].xml", types},
         {"_rels/.rels",
          relations + "<Relationship Id=\"rId1\" Type=\"" + relation +
              "/officeDocument\" Target=\"word/document.xml\"/>" +
              R"(<Relationship Id="rId2" Type="http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties" )"
              R"(Target="docProps/core.xml"/></Relationships>)"},
         {"docProps/core.xml",
          std::string(kHeader) +
              R"(<cp:coreProperties )"
              R"(xmlns:cp="http://schemas.openxmlformats.org/package/2006/metadata/core-properties" )"
              R"(xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:title>)" +
              dom::x(title) + "</dc:title></cp:coreProperties>"},
         {"word/document.xml",
          std::string(kHeader) + "<w:document " + kSpace + " xmlns:r=\"" + relation + "\"><w:body>" +
              writer.body +
              R"(<w:sectPr><w:pgSz w:w="11906" w:h="16838"/>)"
              R"(<w:pgMar w:top="1134" w:right="1134" w:bottom="1134" w:left="1134" w:header="708" w:footer="708" w:gutter="0"/>)"
              R"(</w:sectPr></w:body></w:document>)"},
         {"word/styles.xml", styles()},
         {"word/numbering.xml", writer.numbering()},
         {"word/_rels/document.xml.rels", of_document + "</Relationships>"}});
}

}  // namespace dornix::documents
