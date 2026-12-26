// A workbook to XLSX.
#include <algorithm>

#include "engine.h"
#include "numfmt.h"
#include "sheetio.h"
#include "str.h"
#include "zip.h"

namespace dornix::sheetio {
namespace {

using dom::attr;

constexpr const char* kHead = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n";
constexpr const char* kMain = "http://schemas.openxmlformats.org/spreadsheetml/2006/main";
constexpr const char* kLinks = "http://schemas.openxmlformats.org/officeDocument/2006/relationships";
constexpr const char* kPackage = "http://schemas.openxmlformats.org/package/2006/";

std::string num(long long n) {
    return std::to_string(n);
}

// "_x000D_" in a text would be read as a sign
std::string escaped(const std::string& s) {
    std::string t = s;
    for (size_t at = t.find("_x"); at != t.npos; at = t.find("_x", at + 1)) {
        if (at + 6 < t.size() && t[at + 6] == '_' &&
            t.find_first_not_of("0123456789abcdefABCDEF", at + 2) == at + 6) {
            t.insert(at, "_x005F");
            at += 6;
        }
    }
    return dom::x(t);
}

// Newer functions have a prefix in files, otherwise Excel shows #NAME?
std::string formula_out(const std::string& f) {
    std::vector<Token> all;
    try {
        all = tokens(std::string_view(f).substr(1));
    } catch (const FormulaError&) {
        return f.substr(1);
    }
    std::string out;
    for (const Token& t : all) {
        const std::string name = t.kind == Tok::func ? str::upper(t.text) : "";
        if (!name.empty() && is_new_function(name)) {
            out += name == "FILTER" || name == "SORT" ? "_xlfn._xlws." : "_xlfn.";
        }
        out += t.text;
    }
    return out;
}

class Strings {
  public:
    int number(const std::string& s) {
        ++uses_;
        const auto [found, added] = known_.emplace(s, static_cast<int>(all_.size()));
        if (added) {
            all_.push_back(&found->first);
        }
        return found->second;
    }
    Bytes xml() const {
        Bytes out = std::string(kHead) + "<sst xmlns=\"" + kMain + "\" count=\"" + num(uses_) +
                    "\" uniqueCount=\"" + num(static_cast<long long>(all_.size())) + "\">";
        for (const std::string* s : all_) {
            out += "<si><t xml:space=\"preserve\">" + escaped(*s) + "</t></si>";
        }
        return out + "</sst>";
    }

  private:
    std::unordered_map<std::string, int> known_;
    std::vector<const std::string*> all_;
    long long uses_ = 0;
};

std::string short_text(const std::string& s) {  // Excel has a limit
    return s.size() > 32767 && str::length(s) > 32767 ? str::part(s, 0, 32767) : s;
}

std::string error_code(Err e) {
    return code(e == Err::circ ? Err::ref : e);
}

// ---------------------------------------------------------------- charts
std::string cache(const std::vector<std::string>& texts) {
    std::string out = "<c:strCache><c:ptCount val=\"" + num(static_cast<long long>(texts.size())) + "\"/>";
    for (size_t i = 0; i < texts.size(); ++i) {
        out +=
            "<c:pt idx=\"" + num(static_cast<long long>(i)) + "\"><c:v>" + dom::x(texts[i]) + "</c:v></c:pt>";
    }
    return out + "</c:strCache>";
}

Bytes chart_xml(const Workbook& book, const Sheet& s, const Chart& chart) {
    const std::string kind = chart.kind;
    const bool bars =
        kind == "column" || kind == "bar" || (kind != "line" && kind != "area" && kind != "pie");
    const char* tag = bars             ? "barChart"
                      : kind == "line" ? "lineChart"
                      : kind == "area" ? "areaChart"
                                       : "pieChart";
    const auto data = book.chart_data(s, chart);
    std::string out = std::string(kHead) +
                      "<c:chartSpace xmlns:c=\"http://schemas.openxmlformats.org/drawingml/2006/chart\" "
                      "xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" xmlns:r=\"" +
                      kLinks + "\"><c:roundedCorners val=\"0\"/><c:chart>";
    if (!chart.title.empty()) {
        out += "<c:title><c:tx><c:rich><a:bodyPr/><a:p><a:r><a:t>" + dom::x(chart.title) +
               "</a:t></a:r></a:p></c:rich></c:tx><c:overlay val=\"0\"/></c:title>";
    }
    out += "<c:autoTitleDeleted val=\"" + std::string(chart.title.empty() ? "1" : "0") +
           "\"/><c:plotArea><c:layout/><c:" + tag + ">";
    if (bars) {
        out += std::string("<c:barDir val=\"") + (kind == "bar" ? "bar" : "col") +
               "\"/><c:grouping val=\"clustered\"/>";
    } else if (kind != "pie") {
        out += "<c:grouping val=\"standard\"/>";
    }
    out += kind == "pie" ? "<c:varyColors val=\"1\"/>" : "<c:varyColors val=\"0\"/>";
    for (size_t i = 0; i < chart.series.size(); ++i) {
        const Series& q = chart.series[i];
        if (!q.vals.starts_with("=")) {
            continue;
        }
        const std::string n = num(static_cast<long long>(i));
        out += "<c:ser><c:idx val=\"" + n + "\"/><c:order val=\"" + n + "\"/>";
        if (q.name.starts_with("=")) {
            out += "<c:tx><c:strRef><c:f>" + dom::x(q.name.substr(1)) + "</c:f>" +
                   (i < data.series.size() ? cache({data.series[i].first}) : "") + "</c:strRef></c:tx>";
        } else if (!q.name.empty()) {
            out += "<c:tx><c:v>" + dom::x(q.name) + "</c:v></c:tx>";
        }
        if (kind == "line") {
            out += "<c:marker><c:symbol val=\"none\"/></c:marker>";
        }
        if (q.cats.starts_with("=")) {
            out += "<c:cat><c:strRef><c:f>" + dom::x(q.cats.substr(1)) + "</c:f>" + cache(data.cats) +
                   "</c:strRef></c:cat>";
        }
        out += "<c:val><c:numRef><c:f>" + dom::x(q.vals.substr(1)) + "</c:f>";
        if (i < data.series.size()) {
            const auto& points = data.series[i].second;
            out += "<c:numCache><c:formatCode>General</c:formatCode><c:ptCount val=\"" +
                   num(static_cast<long long>(points.size())) + "\"/>";
            for (size_t k = 0; k < points.size(); ++k) {
                if (points[k]) {
                    out += "<c:pt idx=\"" + num(static_cast<long long>(k)) + "\"><c:v>" +
                           str::shortest(*points[k]) + "</c:v></c:pt>";
                }
            }
            out += "</c:numCache>";
        }
        out += "</c:numRef></c:val>";
        out += kind == "line" ? "<c:smooth val=\"0\"/></c:ser>" : "</c:ser>";
    }
    if (kind == "pie") {
        out += "<c:firstSliceAng val=\"0\"/></c:pieChart>";
    } else {
        out += bars ? "<c:gapWidth val=\"80\"/>" : kind == "line" ? "<c:marker val=\"1\"/>" : "";
        out += std::string("<c:axId val=\"10\"/><c:axId val=\"100\"/></c:") + tag + ">";
        const char* across = kind == "bar" ? "l" : "b";
        const char* up = kind == "bar" ? "b" : "l";
        out += std::string(
                   "<c:catAx><c:axId val=\"10\"/><c:scaling><c:orientation "
                   "val=\"minMax\"/></c:scaling><c:delete val=\"0\"/>"
                   "<c:axPos val=\"") +
               across +
               "\"/><c:majorTickMark val=\"out\"/><c:minorTickMark val=\"none\"/>"
               "<c:tickLblPos val=\"nextTo\"/><c:crossAx val=\"100\"/></c:catAx>"
               "<c:valAx><c:axId val=\"100\"/><c:scaling><c:orientation "
               "val=\"minMax\"/></c:scaling><c:delete val=\"0\"/>"
               "<c:axPos val=\"" +
               up +
               "\"/><c:majorGridlines/><c:majorTickMark val=\"out\"/><c:minorTickMark val=\"none\"/>"
               "<c:tickLblPos val=\"nextTo\"/><c:crossAx val=\"10\"/></c:valAx>";
    }
    out += "</c:plotArea>";
    if (chart.series.size() > 1 || kind == "pie") {
        out += "<c:legend><c:legendPos val=\"r\"/><c:overlay val=\"0\"/></c:legend>";
    }
    return out + "<c:plotVisOnly val=\"1\"/><c:dispBlanksAs val=\"gap\"/></c:chart></c:chartSpace>";
}

// ---------------------------------------------------------------- one sheet
class SheetWriter {
  public:
    SheetWriter(const Workbook& book, const Sheet& s, looks::Table& styles, Strings& strings)
        : book_(book), s_(s), styles_(styles), strings_(strings) {}

    Bytes xml(bool active) {
        Bytes out = std::string(kHead) + "<worksheet xmlns=\"" + kMain + "\" xmlns:r=\"" + kLinks + "\">";
        const std::string tab = kept("tab");
        if (!tab.empty() || !kept("fit").empty()) {
            out += "<sheetPr>" + (tab.empty() ? "" : "<tabColor rgb=\"FF" + tab + "\"/>") +
                   (kept("fit").empty() ? "" : "<pageSetUpPr fitToPage=\"1\"/>") + "</sheetPr>";
        }
        const auto [h, w] = s_.size();
        out += "<dimension ref=\"" + range_name({0, 0, std::max(0, h - 1), std::max(0, w - 1)}) + "\"/>";
        out += std::string("<sheetViews><sheetView workbookViewId=\"0\"") +
               (active ? " tabSelected=\"1\"" : "") + (kept("no grid").empty() ? "" : " showGridLines=\"0\"");
        if (const auto [fr, fc] = s_.freeze; fr > 0 || fc > 0) {
            const char* pane = fr > 0 && fc > 0 ? "bottomRight" : fr > 0 ? "bottomLeft" : "topRight";
            out += "><pane" + (fc > 0 ? " xSplit=\"" + num(fc) + "\"" : "") +
                   (fr > 0 ? " ySplit=\"" + num(fr) + "\"" : "") + " topLeftCell=\"" + cell_name(fr, fc) +
                   "\" activePane=\"" + pane + "\" state=\"frozen\"/><selection pane=\"" + pane +
                   "\"/></sheetView></sheetViews>";
        } else {
            out += "/></sheetViews>";
        }
        out += "<sheetFormatPr defaultRowHeight=\"15\"/>";
        columns(out, w);
        out += "<sheetData>";
        rows(out);
        out += "</sheetData>";
        filter(out);
        if (!s_.merges.empty()) {
            out += "<mergeCells count=\"" + num(static_cast<long long>(s_.merges.size())) + "\">";
            for (const Area2& a : s_.merges) {
                out += "<mergeCell ref=\"" + range_name(a) + "\"/>";
            }
            out += "</mergeCells>";
        }
        for (const char* part : {"printOptions", "pageMargins", "pageSetup", "headerFooter"}) {
            out += kept(part);
        }
        out += s_.charts.empty() ? "" : "<drawing r:id=\"rId1\"/>";
        out += s_.notes.empty() ? "" : "<legacyDrawing r:id=\"rId2\"/>";
        return out + "</worksheet>";
    }

  private:
    std::string kept(const std::string& name) const {
        const auto found = s_.keep.find(name);
        return found == s_.keep.end() ? "" : found->second;
    }

    void columns(Bytes& out, int used) {
        int last = used;
        last = s_.widths.empty() ? last : std::max(last, s_.widths.rbegin()->first + 1);
        last = s_.hidden_cols.empty() ? last : std::max(last, *s_.hidden_cols.rbegin() + 1);
        last = s_.col_styles.empty() ? last : std::max(last, s_.col_styles.rbegin()->first + 1);
        last = std::min(last, kMaxCols);
        std::string open;
        int first = 0;
        const auto close = [&](int c) {
            if (!open.empty()) {
                out += "<col min=\"" + num(first + 1) + "\" max=\"" + num(c) + "\"" + open + "/>";
            }
        };
        out += last > 0 ? "<cols>" : "";
        for (int c = 0; c < last; ++c) {
            const auto style = s_.col_styles.find(c);
            const auto own = s_.widths.find(c);
            const std::string now =
                " width=\"" + str::shortest((own == s_.widths.end() ? kDefaultWidth : own->second) + kEdge) +
                "\"" +
                (style != s_.col_styles.end() ? " style=\"" + num(styles_.number(style->second)) + "\""
                                              : "") +
                (s_.hidden_cols.contains(c) ? " hidden=\"1\"" : "") + " customWidth=\"1\"";
            if (now != open) {
                close(c);
                open = now;
                first = c;
            }
        }
        close(last);
        out += last > 0 ? "</cols>" : "";
    }

    void rows(Bytes& out) {
        std::vector<std::pair<Place, const Cell*>> cells;
        cells.reserve(s_.cells.size());
        std::map<int, std::string> rows;
        for (const auto& [p, cell] : s_.cells) {
            cells.emplace_back(p, &cell);
        }
        std::sort(cells.begin(), cells.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const std::string& item : str::words(kept("heights"))) {
            const auto parts = str::split(item, ':');
            if (parts.size() == 2) {
                rows[static_cast<int>(str::to_int(parts[0]))] +=
                    " ht=" + attr(parts[1]) + " customHeight=\"1\"";
            }
        }
        for (const int r : s_.hidden_rows) {
            rows[r] += " hidden=\"1\"";
        }
        auto row = rows.begin();
        size_t i = 0;
        while (i < cells.size() || row != rows.end()) {
            const int r = std::min(i < cells.size() ? cells[i].first.r : kMaxRows,
                                   row != rows.end() ? row->first : kMaxRows);
            out += "<row r=\"" + num(r + 1) + "\"";
            if (row != rows.end() && row->first == r) {
                out += row->second;
                ++row;
            }
            out += ">";
            for (; i < cells.size() && cells[i].first.r == r; ++i) {
                cell(out, cells[i].first, *cells[i].second);
            }
            out += "</row>";
        }
    }

    void cell(Bytes& out, const Place& p, const Cell& cell) {
        out += "<c r=\"" + cell_name(p.r, p.c) + "\"";
        if (cell.style != plain()) {
            out += " s=\"" + num(styles_.number(cell.style)) + "\"";
        }
        const bool formula = cell.is_formula();
        const Value v = formula ? book_.value(s_, p.r, p.c) : cell.v;
        std::string inside;
        if (v.is_bool()) {
            out += " t=\"b\"";
            inside = v.boolean() ? "1" : "0";
        } else if (v.is_error()) {
            out += " t=\"e\"";
            inside = error_code(v.error());
        } else if (v.is_text()) {
            out += formula ? " t=\"str\"" : " t=\"s\"";
            inside = formula ? escaped(short_text(v.text())) : num(strings_.number(short_text(v.text())));
        } else if (v.is_number()) {
            inside = str::shortest(v.number());
        }
        if (formula) {
            out += "><f>" + dom::x(formula_out(cell.v.text())) + "</f>" +
                   (v.empty() ? "" : "<v>" + inside + "</v>") + "</c>";
        } else if (v.empty()) {
            out += "/>";
        } else {
            out += "><v>" + inside + "</v></c>";
        }
    }

    void filter(Bytes& out) const {
        if (!s_.filter) {
            return;
        }
        out += "<autoFilter ref=\"" + range_name(s_.filter->area) + "\"";
        std::map<int, std::string> columns;
        for (const auto& [c, condition] : s_.filter->conditions) {
            const std::string all =
                condition.is_number() ? str::shortest(condition.number()) : to_text(condition);
            std::string op, value = all;
            for (const char* sign : {"<=", ">=", "<>", "<", ">", "="}) {
                if (all.starts_with(sign)) {
                    op = sign;
                    value = all.substr(op.size());
                    break;
                }
            }
            const auto n = numfmt::parse_number(value);
            if ((op.empty() || op == "=") && value.find_first_of("*?") == value.npos) {
                columns[c] = "<filters><filter val=" + attr(value) + "/></filters>";
            } else {
                const char* name = op == "<"    ? "lessThan"
                                   : op == ">"  ? "greaterThan"
                                   : op == "<=" ? "lessThanOrEqual"
                                   : op == ">=" ? "greaterThanOrEqual"
                                   : op == "<>" ? "notEqual"
                                                : "equal";
                columns[c] = std::string("<customFilters><customFilter operator=\"") + name +
                             "\" val=" + attr(n ? str::shortest(*n) : value) + "/></customFilters>";
            }
        }
        out += columns.empty() ? "/>" : ">";
        for (const auto& [c, text] : columns) {
            out += "<filterColumn colId=\"" + num(c - s_.filter->area.c1) + "\">" + text + "</filterColumn>";
        }
        out += columns.empty() ? "" : "</autoFilter>";
    }

    const Workbook& book_;
    const Sheet& s_;
    looks::Table& styles_;
    Strings& strings_;
};

Bytes notes_xml(const Sheet& s) {
    Bytes out = std::string(kHead) + "<comments xmlns=\"" + kMain +
                "\"><authors><author>Dornix Office</author></authors><commentList>";
    for (const auto& [p, text] : s.notes) {
        out += "<comment ref=\"" + cell_name(p.r, p.c) +
               "\" authorId=\"0\"><text><t xml:space=\"preserve\">" + escaped(text) + "</t></text></comment>";
    }
    return out + "</commentList></comments>";
}

Bytes notes_boxes(const Sheet& s) {  // Excel shows no notes without these drawings
    Bytes out =
        "<xml xmlns:v=\"urn:schemas-microsoft-com:vml\" xmlns:o=\"urn:schemas-microsoft-com:office:office\" "
        "xmlns:x=\"urn:schemas-microsoft-com:office:excel\"><o:shapelayout v:ext=\"edit\"><o:idmap "
        "v:ext=\"edit\" data=\"1\"/>"
        "</o:shapelayout><v:shapetype id=\"_x0000_t202\" coordsize=\"21600,21600\" o:spt=\"202\" "
        "path=\"m,l,21600r21600,l21600,xe\">"
        "<v:stroke joinstyle=\"miter\"/><v:path gradientshapeok=\"t\" o:connecttype=\"rect\"/></v:shapetype>";
    int n = 1025;
    for (const auto& [p, text] : s.notes) {
        out += "<v:shape id=\"_x0000_s" + num(n++) +
               "\" type=\"#_x0000_t202\" style=\"position:absolute;margin-left:60pt;margin-top:2pt;"
               "width:144pt;height:79pt;z-index:1;visibility:hidden\" fillcolor=\"#ffffe1\" "
               "o:insetmode=\"auto\"><v:fill color2=\"#ffffe1\"/>"
               "<v:shadow color=\"black\" obscured=\"t\"/><v:path o:connecttype=\"none\"/><v:textbox "
               "style=\"mso-direction-alt:auto\"/>"
               "<x:ClientData ObjectType=\"Note\"><x:MoveWithCells/><x:SizeWithCells/><x:Anchor>" +
               num(p.c + 1) + ", 15, " + num(p.r) + ", 2, " + num(p.c + 3) + ", 15, " + num(p.r + 5) +
               ", 4</x:Anchor><x:AutoFill>False</x:AutoFill><x:Row>" + num(p.r) + "</x:Row><x:Column>" +
               num(p.c) + "</x:Column></x:ClientData></v:shape>";
    }
    return out + "</xml>";
}

Bytes drawing_xml(const Sheet& s) {
    Bytes out = std::string(kHead) +
                "<xdr:wsDr xmlns:xdr=\"http://schemas.openxmlformats.org/drawingml/2006/spreadsheetDrawing\" "
                "xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\">";
    const int c = s.size().second + 1;
    for (size_t i = 0; i < s.charts.size(); ++i) {
        const int r = static_cast<int>(i) * 16;
        const std::string n = num(static_cast<long long>(i) + 1);
        const auto corner = [&](const char* tag, int col, int row) {
            return std::string("<xdr:") + tag + "><xdr:col>" + num(col) +
                   "</xdr:col><xdr:colOff>0</xdr:colOff><xdr:row>" + num(row) +
                   "</xdr:row><xdr:rowOff>0</xdr:rowOff></xdr:" + tag + ">";
        };
        out += "<xdr:twoCellAnchor>" + corner("from", c, r) + corner("to", c + 7, r + 15) +
               "<xdr:graphicFrame macro=\"\"><xdr:nvGraphicFramePr><xdr:cNvPr id=\"" +
               num(static_cast<long long>(i) + 2) + "\" name=\"Chart " + n +
               "\"/><xdr:cNvGraphicFramePr/></xdr:nvGraphicFramePr><xdr:xfrm><a:off x=\"0\" y=\"0\"/><a:ext "
               "cx=\"0\" cy=\"0\"/></xdr:xfrm>"
               "<a:graphic><a:graphicData "
               "uri=\"http://schemas.openxmlformats.org/drawingml/2006/chart\"><c:chart "
               "xmlns:c=\"http://schemas.openxmlformats.org/drawingml/2006/chart\" xmlns:r=\"" +
               kLinks + "\" r:id=\"rId" + n +
               "\"/></a:graphicData></a:graphic></xdr:graphicFrame><xdr:clientData/></xdr:twoCellAnchor>";
    }
    return out + "</xdr:wsDr>";
}

struct Link {
    std::string id, type, target;
};
Bytes links_xml(const std::vector<Link>& links) {
    Bytes out = std::string(kHead) + "<Relationships xmlns=\"" + kPackage + "relationships\">";
    for (const Link& l : links) {
        out += "<Relationship Id=\"" + l.id + "\" Type=\"" + kLinks + "/" + l.type + "\" Target=\"" +
               l.target + "\"/>";
    }
    return out + "</Relationships>";
}

}  // namespace

Bytes dump_xlsx(const Workbook& book) {
    const auto font = book.parts.find("font");
    looks::Table styles(font == book.parts.end() ? "" : font->second);
    Strings strings;
    std::vector<zip::File> files;
    std::string types =
        "<Default Extension=\"rels\" "
        "ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
        "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
        "<Default Extension=\"vml\" "
        "ContentType=\"application/vnd.openxmlformats-officedocument.vmlDrawing\"/>";
    const auto add = [&](const std::string& name, const char* type, Bytes body) {
        types += "<Override PartName=\"/" + name +
                 "\" ContentType=\"application/vnd.openxmlformats-officedocument." + type + "+xml\"/>";
        files.push_back({name, std::move(body)});
    };
    std::string sheets, names;
    std::vector<Link> links;
    int charts = 0;
    for (size_t i = 0; i < book.sheets.size(); ++i) {
        const Sheet& s = *book.sheets[i];
        const std::string n = num(static_cast<long long>(i) + 1);
        const bool active = static_cast<int>(i) == book.active;
        add("xl/worksheets/sheet" + n + ".xml", "spreadsheetml.worksheet",
            SheetWriter(book, s, styles, strings).xml(active));
        links.push_back({"rId" + n, "worksheet", "worksheets/sheet" + n + ".xml"});
        const auto state = s.keep.find("state");
        const bool hidden =
            !active && state != s.keep.end() && (state->second == "hidden" || state->second == "veryHidden");
        sheets += "<sheet name=" + attr(s.name) + " sheetId=\"" + n + "\"" +
                  (hidden ? " state=\"" + state->second + "\"" : "") + " r:id=\"rId" + n + "\"/>";
        std::vector<Link> own;
        if (!s.charts.empty()) {
            own.push_back({"rId1", "drawing", "../drawings/drawing" + n + ".xml"});
            add("xl/drawings/drawing" + n + ".xml", "drawing", drawing_xml(s));
            std::vector<Link> inside;
            for (size_t k = 0; k < s.charts.size(); ++k) {
                const std::string m = num(++charts);
                add("xl/charts/chart" + m + ".xml", "drawingml.chart", chart_xml(book, s, s.charts[k]));
                inside.push_back(
                    {"rId" + num(static_cast<long long>(k) + 1), "chart", "../charts/chart" + m + ".xml"});
            }
            files.push_back({"xl/drawings/_rels/drawing" + n + ".xml.rels", links_xml(inside)});
        }
        if (!s.notes.empty()) {
            own.push_back({"rId2", "vmlDrawing", "../drawings/vmlDrawing" + n + ".vml"});
            own.push_back({"rId3", "comments", "../comments" + n + ".xml"});
            files.push_back({"xl/drawings/vmlDrawing" + n + ".vml", notes_boxes(s)});
            add("xl/comments" + n + ".xml", "spreadsheetml.comments", notes_xml(s));
        }
        if (!own.empty()) {
            files.push_back({"xl/worksheets/_rels/sheet" + n + ".xml.rels", links_xml(own)});
        }
        for (const auto& [key, text] : s.keep) {
            if (key.starts_with("_xlnm.") && text.size() > 1 && !str::contains(text, "#REF!")) {
                names += "<definedName name=\"" + key + "\" localSheetId=\"" +
                         num(static_cast<long long>(i)) + "\">" + dom::x(text.substr(1)) + "</definedName>";
            }
        }
        if (s.filter) {
            const Area2& a = s.filter->area;
            names += "<definedName name=\"_xlnm._FilterDatabase\" localSheetId=\"" +
                     num(static_cast<long long>(i)) + "\" hidden=\"1\">" +
                     dom::x(quote_sheet(s.name) + "!$" + col_name(a.c1) + "$" + num(a.r1 + 1) + ":$" +
                            col_name(a.c2) + "$" + num(a.r2 + 1)) +
                     "</definedName>";
        }
    }
    for (const auto& [key, target] : book.names) {
        const auto label = book.labels.find(key);
        names += "<definedName name=" + attr(label == book.labels.end() ? key : label->second) + ">" +
                 dom::x(formula_out(target)) + "</definedName>";
    }
    links.push_back({"rIdStyles", "styles", "styles.xml"});
    links.push_back({"rIdStrings", "sharedStrings", "sharedStrings.xml"});
    add("xl/styles.xml", "spreadsheetml.styles", styles.xml());
    add("xl/sharedStrings.xml", "spreadsheetml.sharedStrings", strings.xml());
    add("xl/workbook.xml", "spreadsheetml.sheet.main",
        std::string(kHead) + "<workbook xmlns=\"" + kMain + "\" xmlns:r=\"" + kLinks +
            "\"><workbookPr/><bookViews><workbookView activeTab=\"" + num(book.active) +
            "\"/></bookViews><sheets>" + sheets + "</sheets>" +
            (names.empty() ? "" : "<definedNames>" + names + "</definedNames>") +
            "<calcPr calcId=\"191029\" fullCalcOnLoad=\"1\"/></workbook>");
    files.push_back({"xl/_rels/workbook.xml.rels", links_xml(links)});
    files.push_back({"_rels/.rels", links_xml({{"rId1", "officeDocument", "xl/workbook.xml"}})});
    files.insert(files.begin(), {"[Content_Types].xml", std::string(kHead) + "<Types xmlns=\"" + kPackage +
                                                            "content-types\">" + types + "</Types>"});
    return zip::pack(files);
}

}  // namespace dornix::sheetio
