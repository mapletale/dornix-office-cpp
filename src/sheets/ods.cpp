// OpenDocument spreadsheets: ODS, OTS, FODS and SXC of OpenOffice 1.x.
#include <algorithm>
#include <cmath>
#include <set>

#include "engine.h"
#include "numfmt.h"
#include "open_up.h"
#include "sheetio.h"
#include "str.h"
#include "unicode.h"
#include "zip.h"

namespace dornix::sheetio {
namespace {

using dom::attr;
using dom::Node;
using dom::Scanner;

// ---------------------------------------------------------------- formulas
// of:=SUM([.A1:.B2];[$Sheet2.C3]) -> =SUM(A1:B2,Sheet2!C3)
std::string reference_in(const std::string& inside) {
    std::string sheet, out;
    for (size_t i = 0; i <= inside.size();) {
        size_t end = i;
        bool quoted = false;
        size_t dot = inside.npos;
        for (; end < inside.size() && (quoted || inside[end] != ':'); ++end) {
            if (inside[end] == '\'') {
                quoted = !quoted;
            } else if (!quoted && inside[end] == '.') {
                dot = end;
            }
        }
        std::string name = dot == inside.npos ? "" : inside.substr(i, dot - i);
        const std::string cell =
            dot == inside.npos ? inside.substr(i, end - i) : inside.substr(dot + 1, end - dot - 1);
        if (cell.find("#REF!") != cell.npos || name.find("#REF!") != name.npos) {
            return "#REF!";
        }
        if (const size_t hash = name.find("'#"); hash != name.npos) {  // another file
            name = name.substr(hash + 2);
            sheet = sheet.empty() ? "[1]" : sheet;
        }
        if (name.starts_with("$")) {
            name.erase(0, 1);
        }
        if (name.starts_with("'") && name.size() > 1) {
            name = str::replace(name.substr(1, name.size() - 2), "''", "'");
        }
        if (!name.empty() && (sheet.empty() || sheet == "[1]")) {
            sheet += name;
        }
        out += (out.empty() ? "" : ":") + cell;
        i = end + 1;
    }
    if (const size_t colon = out.find(':'); colon != out.npos) {  // whole columns and rows
        std::string a = out.substr(0, colon), b = out.substr(colon + 1);
        const auto digits = [](const std::string& s) {
            return std::min(s.find_first_of("0123456789"), s.size());
        };
        const auto bare = [](std::string s) { return str::trim_end(s, "$"); };
        const std::string last_row = std::to_string(kMaxRows);
        if (a.substr(digits(a)) == "1" && b.substr(digits(b)) == last_row) {
            out = bare(a.substr(0, digits(a))) + ":" + bare(b.substr(0, digits(b)));
        } else if (str::replace(a.substr(0, digits(a)), "$", "") == "A" &&
                   str::replace(b.substr(0, digits(b)), "$", "") == "XFD") {
            const auto row = [&](const std::string& s) {
                return (digits(s) > 0 && s[digits(s) - 1] == '$' ? "$" : "") + s.substr(digits(s));
            };
            out = row(a) + ":" + row(b);
        }
    }
    return (sheet.empty() ? "" : quote_sheet(sheet) + "!") + out;
}

std::string formula_in(std::string f) {
    for (const char* mark : {"of:", "oooc:", "msoxl:"}) {
        if (f.starts_with(mark)) {
            f.erase(0, std::string_view(mark).size());
            break;
        }
    }
    std::string out;
    int depth = 0;
    for (size_t i = 0; i < f.size(); ++i) {
        const char ch = f[i];
        if (ch == '"') {
            size_t j = i + 1;
            while (j < f.size() && (f[j] != '"' || (j + 1 < f.size() && f[j + 1] == '"'))) {
                j += f[j] == '"' ? 2 : 1;
            }
            out += f.substr(i, j - i + 1);
            i = j;
        } else if (ch == '[') {
            size_t j = i + 1;
            for (bool quoted = false; j < f.size() && (quoted || f[j] != ']'); ++j) {
                quoted = quoted != (f[j] == '\'');
            }
            out += reference_in(f.substr(i + 1, j - i - 1));
            i = j;
        } else if (ch == ';') {
            out += ',';
        } else if (ch == '|' && depth > 0) {
            out += ';';
        } else {
            depth += ch == '{' ? 1 : ch == '}' ? -1 : 0;
            out += ch;
        }
    }
    out = str::replace(str::replace(out, "COM.MICROSOFT.", ""), "ORG.LIBREOFFICE.", "");
    parse(out);
    return out;
}

std::string formula_out(const std::string& f) {
    static const std::set<std::string> kForeign = {
        "IFS",      "SWITCH",    "TEXTJOIN", "CONCAT",    "MAXIFS",     "MINIFS",
        "XLOOKUP",  "XMATCH",    "FILTER",   "SORT",      "SORTBY",     "UNIQUE",
        "SEQUENCE", "RANDARRAY", "LET",      "ENCODEURL", "WEBSERVICE", "FILTERXML"};
    std::string out;
    int depth = 0;
    for (const Token& t : tokens(std::string_view(f).substr(1))) {
        std::string s = t.text;
        if (t.kind == Tok::ref) {
            const size_t bang = s.rfind('!');
            const std::string head = bang == s.npos ? "" : "$" + s.substr(0, bang);
            auto parts = str::split(bang == s.npos ? s : s.substr(bang + 1), ':');
            const auto bare = [](std::string p) { return p.starts_with("$") ? p.substr(1) : p; };
            if (parts.size() == 2 &&
                bare(parts[0]).find_first_of("0123456789") == std::string::npos) {  // A:C
                parts = {parts[0] + "1", parts[1] + std::to_string(kMaxRows)};
            } else if (parts.size() == 2 && str::is_digits(bare(parts[0]))) {
                parts = {"A" + parts[0], "XFD" + parts[1]};
            }
            s = "[" + head + "." + str::join(parts, ":.") + "]";
        } else if (t.kind == Tok::func) {
            const std::string name = str::upper(s);
            if (is_new_function(name) && (kForeign.contains(name) || name.find('.') != name.npos)) {
                s = "COM.MICROSOFT." + s;
            }
        } else if (t.kind == Tok::op) {
            depth += s == "{" ? 1 : s == "}" ? -1 : 0;
            s = s == "," ? ";" : s == ";" && depth > 0 ? "|" : s;
        }
        out += s;
    }
    return "of:=" + out;
}

// ---------------------------------------------------------------- number formats
class Formats {
  public:
    void add(const Node& st) { all_.emplace(st.get("style:name"), st); }
    std::string code(const std::string& name) const {
        const auto found = all_.find(name);
        if (found == all_.end()) {
            return "";
        }
        const std::string title = found->second.get("number:title");  // our own file has the whole code there
        return title.starts_with("Dornix: ") ? title.substr(8) : whole(found->second);
    }

  private:
    static std::string literal(const std::string& text) {
        const bool simple = text.find_first_not_of(" -+().,/:%") == text.npos;
        return simple || text.empty() ? text : "\"" + str::replace(text, "\"", "") + "\"";
    }

    std::string whole(const Node& st) const {
        std::string first, second;
        for (const Node* m : st.all("style:map")) {
            const std::string condition = str::replace(m->get("style:condition"), " ", "");
            const auto other = all_.find(m->get("style:apply-style-name"));
            if (other == all_.end()) {
                continue;
            }
            if (condition == "value()>=0" || condition == "value()>0") {
                first = one(other->second);
            } else if (condition == "value()<0") {
                second = one(other->second);
            }
        }
        const std::string main = one(st);
        return first.empty() ? main : second.empty() ? first + ";" + main : first + ";" + second + ";" + main;
    }

    static std::string one(const Node& st) {
        const bool dates = st.is("number:date-style") || st.is("number:time-style");
        const bool elapsed = st.get("number:truncate-on-overflow") == "false";
        std::string out;
        bool plain = true;
        for (const Node& k : st.kids) {
            const bool longer = k.get("number:style") == "long";
            const std::string_view tag = k.local();
            if (k.is("number:text")) {
                const std::string t = k.all_text();
                out += literal(t.empty() ? " " : t);
                plain = plain && t.empty();
            } else if (k.is("style:text-properties")) {
                out = str::lower(k.get("fo:color")) == "#ff0000" ? "[Red]" + out : out;
            } else if (dates) {
                if (tag == "year") {
                    out += longer ? "yyyy" : "yy";
                } else if (tag == "month") {
                    out += k.get("number:textual") == "true" ? (longer ? "mmmm" : "mmm")
                           : longer                          ? "mm"
                                                             : "m";
                } else if (tag == "day") {
                    out += longer ? "dd" : "d";
                } else if (tag == "day-of-week") {
                    out += longer ? "dddd" : "ddd";
                } else if (tag == "hours") {
                    out += elapsed ? "[h]" : longer ? "hh" : "h";
                } else if (tag == "minutes") {
                    out += longer ? "mm" : "m";
                } else if (tag == "seconds") {
                    const int places = std::clamp(k.number("number:decimal-places"), 0, 6);
                    out += (longer ? "ss" : "s") +
                           (places > 0 ? "." + std::string(static_cast<size_t>(places), '0') : "");
                } else if (tag == "am-pm") {
                    out += "AM/PM";
                }
            } else if (tag == "number" || tag == "scientific-number") {
                const int whole = std::clamp(k.number("number:min-integer-digits", 1), 0, 20);
                const bool known = k.find("number:decimal-places") != nullptr;
                const int places = std::clamp(k.number("number:decimal-places"), 0, 20);
                const int least = std::clamp(k.number("number:min-decimal-places", places), 0, places);
                if (tag == "number" && !known && whole <= 1 && k.get("number:grouping") != "true") {
                    out += "General";
                    continue;
                }
                plain = false;
                std::string digits(static_cast<size_t>(whole), '0');
                if (k.get("number:grouping") == "true") {
                    digits = whole >= 4   ? "0,000"
                             : whole == 3 ? "#,000"
                             : whole == 2 ? "#,#00"
                             : whole == 1 ? "#,##0"
                                          : "#,###";
                } else if (whole == 0) {
                    digits = "#";
                }
                out += digits + (places > 0 ? "." + std::string(static_cast<size_t>(least), '0') +
                                                  std::string(static_cast<size_t>(places - least), '#')
                                            : "");
                if (tag == "scientific-number") {
                    out += "E+" + std::string(static_cast<size_t>(std::clamp(
                                                  k.number("number:min-exponent-digits", 2), 1, 5)),
                                              '0');
                }
                const double factor = str::to_double(k.get("number:display-factor"), 1);
                out += factor >= 1e6 ? ",," : factor >= 1e3 ? "," : "";
            } else if (tag == "fraction") {
                const int n = std::clamp(k.number("number:min-denominator-digits", 1), 1, 5);
                out += "# " + std::string(static_cast<size_t>(n), '?') + "/" +
                       std::string(static_cast<size_t>(n), '?');
                plain = false;
            } else if (tag == "currency-symbol") {
                out += "\"" + k.all_text() + "\"";
                plain = false;
            } else if (tag == "text-content") {
                out += "@";
                plain = false;
            }
        }
        return plain && !dates ? "" : out;
    }

    std::map<std::string, Node> all_;
};

// ---------------------------------------------------------------- styles
class Styles {
  public:
    void read(const Node& root) {
        for (const char* place : {"office:styles", "office:automatic-styles"}) {
            const Node* list = root.child(place);
            for (const Node& st : list != nullptr ? list->kids : std::vector<Node>()) {
                add(st);
            }
        }
    }
    void add(const Node& st) {
        if (st.name.starts_with("number:")) {
            formats_.add(st);
        } else if (st.is("style:style") || st.is("style:default-style")) {
            const std::string family = st.get("style:family");
            if (family == "table-cell" || family == "table-column") {
                all_.emplace(st.get("style:name"), st);
            }
        }
    }
    StylePtr cell(const std::string& name) {
        if (name.empty()) {
            return plain();
        }
        const auto known = done_.find(name);
        return known != done_.end() ? known->second : done_[name] = make(name, 0);
    }
    std::optional<int> width(const std::string& name) const {
        const auto found = all_.find(name);
        const Node* p = found == all_.end() ? nullptr : found->second.child("style:table-column-properties");
        const std::string w = p != nullptr ? p->get("style:column-width") : "";
        const size_t end = w.find_first_not_of("0123456789.");
        if (end == w.npos || end == 0) {
            return std::nullopt;
        }
        const std::string unit = w.substr(end);
        const double cm = str::to_double(w.substr(0, end)) * (unit == "in"   ? 2.54
                                                              : unit == "mm" ? 0.1
                                                              : unit == "pt" ? 0.0353
                                                                             : 1);
        return std::clamp(static_cast<int>(std::lround(cm / 0.2)), 1, 200);
    }

  private:
    StylePtr make(const std::string& name, int depth) {
        const auto found = all_.find(name);
        if (found == all_.end() || depth > 20) {
            return plain();
        }
        const Node& st = found->second;
        CellStyle s = *make(st.get("style:parent-style-name"), depth + 1);
        if (const std::string format = st.get("style:data-style-name"); !format.empty()) {
            s.fmt = formats_.code(format);
        }
        if (const Node* p = st.child("style:text-properties")) {
            const auto weight = p->get("fo:font-weight");
            s.bold = weight.empty() ? s.bold
                                    : weight == "bold" || weight == "600" || weight == "700" ||
                                          weight == "800" || weight == "900";
            s.italic = p->get("fo:font-style", s.italic ? "italic" : "") == "italic";
            s.underline = p->get("style:text-underline-style", s.underline ? "solid" : "none") != "none";
            if (const std::string* color = p->find("fo:color")) {
                s.color = looks::hue(*color, false);
            }
        }
        if (const Node* p = st.child("style:table-cell-properties")) {
            if (const std::string* back = p->find("fo:background-color")) {
                s.fill = looks::hue(*back, true);
            }
            s.wrap = p->get("fo:wrap-option", s.wrap ? "wrap" : "") == "wrap";
            for (const auto& [key, v] : p->attributes) {
                if (key.starts_with("fo:border")) {
                    s.border = v != "none" && !v.empty();
                    if (s.border) {
                        break;
                    }
                }
            }
        }
        if (const Node* p = st.child("style:paragraph-properties")) {
            const std::string side = p->get("fo:text-align");
            s.align = side == "center"                    ? "center"
                      : side == "end" || side == "right"  ? "right"
                      : side == "start" || side == "left" ? "left"
                                                          : s.align;
        }
        return intern(s);
    }

    Formats formats_;
    std::map<std::string, Node> all_;
    std::map<std::string, StylePtr> done_;
};

// ---------------------------------------------------------------- cells
std::string paragraph(const Node& p) {
    std::string out;
    for (const Node& k : p.kids) {
        if (k.name.empty()) {
            out += k.text;
        } else if (k.is("text:s")) {
            out += std::string(static_cast<size_t>(std::clamp(k.number("text:c", 1), 1, 1000)), ' ');
        } else if (k.is("text:tab") || k.is("text:tab-stop")) {
            out += "\t";
        } else if (k.is("text:line-break")) {
            out += "\n";
        } else if (!k.is("office:annotation")) {
            out += paragraph(k);
        }
    }
    return out;
}

std::string paragraphs(const Node& el) {
    std::string out;
    bool first = true;
    for (const Node& p : el.kids) {
        if (p.is("text:p") || p.is("text:h")) {
            out += (first ? "" : "\n") + paragraph(p);
            first = false;
        }
    }
    return out;
}

// The number format, guessed from what the other program showed
std::string seen_format(const std::string& shown, const std::string& kind) {
    const std::string s = str::replace(str::replace(shown, "\u00a0", " "), "\u202f", " ");
    const size_t from = s.find_first_of("0123456789");
    if (from == s.npos) {
        return kind == "percentage" ? "0%" : "";
    }
    std::string n = s.substr(from, s.find_first_not_of("0123456789 .,", from) - from);
    n = str::trim_end(n);
    const size_t point = n.find_last_of(".,");
    const size_t places = point == n.npos ? 0 : n.size() - point - 1;
    const bool decimal = places > 0 && places != 3 && str::is_digits(n.substr(point + 1));
    bool groups = false;
    for (size_t i = 1; i + 3 < n.size() + 0; ++i) {
        groups = groups || ((n[i] == ' ' || n[i] == ',') && str::is_digits(n.substr(i - 1, 1)) &&
                            str::is_digits(n.substr(i + 1, 3)) && n.size() >= i + 4);
    }
    const std::string code =
        std::string(groups ? "#,##0" : "0") + (decimal ? "." + std::string(places, '0') : "");
    if (kind == "percentage") {
        return code + "%";
    }
    if (kind == "currency") {
        std::string symbol;
        for (const char ch : s) {
            symbol += std::string_view("-0123456789 .,").find(ch) == std::string_view::npos
                          ? std::string(1, ch)
                          : "";
        }
        return numfmt::currency_code(str::part(symbol, 0, 3), decimal ? static_cast<int>(places) : 0);
    }
    return decimal || groups ? code : "";
}

std::optional<double> clock_in(const std::string& t) {  // PT10H30M00.5S
    if (!t.starts_with("P") && !t.starts_with("-P")) {
        return std::nullopt;
    }
    double out = 0;
    std::string number;
    bool time = false;
    for (const char ch : t) {
        if ((ch >= '0' && ch <= '9') || ch == '.') {
            number += ch;
        } else {
            const double n = str::to_double(number);
            out += ch == 'D'           ? n * 86400
                   : ch == 'H'         ? n * 3600
                   : ch == 'M' && time ? n * 60
                   : ch == 'S'         ? n
                                       : 0;
            time = time || ch == 'T';
            number.clear();
        }
    }
    return (t.starts_with("-") ? -out : out) / 86400;
}

std::optional<Chart> chart_in(const Package& package, const std::string& folder) {
    std::optional<Node> root;
    try {
        root = package.xml(folder + "/content.xml");
    } catch (const FormatError&) {
    }
    const Node* chart = root ? root->at("office:body/office:chart/chart:chart") : nullptr;
    const Node* area = chart != nullptr ? chart->child("chart:plot-area") : nullptr;
    if (area == nullptr) {
        return std::nullopt;
    }
    static const std::map<std::string, std::string> kKinds = {{"chart:bar", "column"},
                                                              {"chart:line", "line"},
                                                              {"chart:area", "area"},
                                                              {"chart:circle", "pie"},
                                                              {"chart:ring", "pie"}};
    const auto kind = kKinds.find(chart->get("chart:class"));
    if (kind == kKinds.end()) {
        return std::nullopt;
    }
    Chart out;
    out.kind = kind->second;
    root->visit([&](const Node& st) {
        if (st.is("style:style") && st.get("style:name") == area->get("chart:style-name")) {
            const Node* p = st.child("style:chart-properties");
            if (out.kind == "column" && p != nullptr && p->get("chart:vertical") == "true") {
                out.kind = "bar";
            }
        }
        return !st.is("office:body");
    });
    if (const Node* title = chart->child("chart:title")) {
        out.title = paragraphs(*title);
    }
    const auto reference = [](const std::string& address) {
        return address.empty() ? "" : "=" + reference_in(address);
    };
    std::string cats;
    if (const Node* c = area->first("chart:categories")) {
        cats = reference(c->get("table:cell-range-address"));
    }
    for (const Node* q : area->all("chart:series")) {
        const std::string vals = reference(q->get("chart:values-cell-range-address"));
        if (vals.empty() || (!q->get("chart:class").empty() && q->get("chart:class") != kind->first)) {
            return std::nullopt;
        }
        out.series.push_back({reference(q->get("chart:label-cell-address")), cats, vals});
    }
    return out.series.empty() ? std::nullopt : std::optional(out);
}

class SheetReader {
  public:
    SheetReader(Styles& styles, Sheet& s, const Package& package)
        : styles_(styles), s_(s), package_(package) {}
    bool lost_charts = false;

    void shapes(const Node& el) {
        el.visit([&](const Node& n) {
            if (n.is("draw:object")) {
                std::string folder = n.get("xlink:href");
                folder = folder.starts_with("./") ? folder.substr(2) : folder;
                if (const auto chart = chart_in(package_, folder)) {
                    s_.charts.push_back(*chart);
                } else {
                    lost_charts = true;
                }
            }
            return true;
        });
    }

    void column(const Node& el) {
        const int n = std::max(1, el.number("table:number-columns-repeated", 1));
        const auto width = styles_.width(el.get("table:style-name"));
        const StylePtr look = styles_.cell(el.get("table:default-cell-style-name"));
        for (int c = columns_; c < columns_ + (n > 5000 ? std::max(0, std::min(n, 300 - columns_)) : n);
             ++c) {
            if (width && *width != kDefaultWidth) {
                s_.widths[c] = *width;
            }
            if (el.get("table:visibility") == "collapse") {
                s_.hidden_cols.insert(c);
            }
            if (look != plain()) {
                s_.col_styles[c] = look;
            }
        }
        columns_ += std::min(n, kMaxCols);
    }

    void row(const Node& el) {
        const int n = std::clamp(el.number("table:number-rows-repeated", 1), 1, kMaxRows);
        usual_ = el.get("table:default-cell-style-name");
        std::vector<std::pair<int, Cell>> line;
        bool values = false;
        int c = 0;
        for (const Node& x : el.kids) {
            if (!x.is("table:table-cell") && !x.is("table:covered-table-cell")) {
                continue;
            }
            const int times = std::clamp(x.number("table:number-columns-repeated", 1), 1, kMaxCols);
            Cell cell = this->cell(x, c);
            values = values || !cell.v.empty();
            if (r_ < kMaxRows && (!cell.v.empty() || (cell.style != plain() &&
                                                      !x.get("table:style-name").empty() && times < 200))) {
                for (int i = c; i < std::min(c + std::min(times, 300), kMaxCols); ++i) {
                    line.emplace_back(i, cell);
                }
            }
            c += times;
        }
        if (values || n <= 200) {
            for (int i = r_; i < std::min(r_ + std::min(n, 5000), kMaxRows); ++i) {
                for (const auto& [col, cell] : line) {
                    s_.cells[{i, col}] = cell;
                }
            }
        }
        const std::string seen = el.get("table:visibility");
        if ((seen == "collapse" || seen == "filter") && n < 100000) {
            for (int i = r_; i < std::min(r_ + n, kMaxRows); ++i) {
                s_.hidden_rows.insert(i);
            }
        }
        r_ = std::min(r_ + n, kMaxRows);
    }

  private:
    Cell cell(const Node& x, int c) {
        const std::string own = x.get("table:style-name");
        StylePtr style = plain();
        if (!own.empty()) {
            style = styles_.cell(own);
        } else if (!usual_.empty()) {
            style = styles_.cell(usual_);
        } else if (const auto column = s_.col_styles.find(c); column != s_.col_styles.end()) {
            style = column->second;
        }
        Value v;
        std::string format;
        const std::string kind = x.get("office:value-type"), raw = x.get("office:value"),
                          shown = paragraphs(x);
        if ((kind == "float" || kind == "percentage" || kind == "currency") && str::number(raw)) {
            v = *str::number(raw);
            format = kind == "float" ? "" : seen_format(shown, kind);
        } else if (kind == "date") {
            const std::string date = x.get("office:date-value");
            const auto n = serial_of_iso(date);
            v = n ? Value(*n) : Value(date);
            format = std::string("dd.mm.yyyy") + (n && *n != std::floor(*n) ? " hh:mm" : "");
        } else if (kind == "time") {
            const auto n = clock_in(x.get("office:time-value"));
            v = n ? Value(*n) : Value(shown);
            format = n && *n >= 1 ? "[h]:mm" : "hh:mm";
        } else if (kind == "boolean") {
            v = x.get("office:boolean-value") == "true";
        } else if (kind == "string" || !shown.empty()) {
            v = shown.empty() ? x.get("office:string-value") : shown;
            v = v.text().empty() ? Value() : v;
        }
        if (!format.empty() && style->fmt.empty()) {
            style = restyled(style, [&](CellStyle& s) { s.fmt = format; });
        }
        const Place at{r_, c};
        for (const Node& k : x.kids) {
            if (k.is("office:annotation")) {
                s_.notes[at] = paragraphs(k);
            } else if (k.name.starts_with("draw:")) {
                shapes(k);
            }
        }
        const int cols = x.number("table:number-columns-spanned", 1),
                  rows = x.number("table:number-rows-spanned", 1);
        if ((cols > 1 || rows > 1) && cols > 0 && rows > 0) {
            s_.merges.push_back({r_, c, std::min(r_ + rows, kMaxRows) - 1, std::min(c + cols, kMaxCols) - 1});
        }
        if (const std::string* f = x.find("table:formula")) {
            try {
                const std::string formula = formula_in(*f);
                if (v.is_text()) {
                    if (const auto e = error_from(v.text())) {
                        v = *e;
                    }
                }
                s_.known[at] = {formula, v};
                return {Value(formula), style, false};
            } catch (const FormulaError&) {
            }
        }
        const bool sign = v.is_text() && v.text().starts_with('=');
        return {std::move(v), style, sign};
    }

    Styles& styles_;
    Sheet& s_;
    const Package& package_;
    std::string usual_;
    int r_ = 0, columns_ = 0;
};

void filter_in(Workbook& book, const Node& range) {
    const std::string ref = reference_in(range.get("table:target-range-address"));
    const size_t bang = ref.rfind('!');
    const auto area = bang == ref.npos ? std::nullopt : parse_range(ref.substr(bang + 1));
    const auto name = split_ref(ref).first;
    const SheetPtr s = area && name ? book.find(*name) : nullptr;
    const Node* filter = range.first("table:filter");
    if (s == nullptr || (filter == nullptr && range.get("table:display-filter-buttons") != "true")) {
        return;
    }
    AutoFilter out{*area, {}};
    range.visit([&](const Node& c) {
        if (c.is("table:filter-condition")) {
            const std::string op = c.get("table:operator", "=");
            if (op == "=" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=") {
                out.conditions.emplace_back(area->c1 + c.number("table:field-number"),
                                            Value((op == "="    ? ""
                                                   : op == "!=" ? "<>"
                                                                : op) +
                                                  c.get("table:value")));
            }
        }
        return true;
    });
    s->filter = std::move(out);
}

// Rows and columns that stay in place are kept in the settings of the file.
void settings_in(Workbook& book, const Package& package) {
    std::optional<Node> root;
    try {
        root = package.xml("settings.xml");
    } catch (const FormatError&) {
    }
    if (!root) {
        return;
    }
    root->visit([&](const Node& el) {
        if (el.is("config:config-item") && el.get("config:name") == "ActiveTable") {
            const auto at = std::find(book.sheets.begin(), book.sheets.end(), book.find(el.all_text()));
            book.active = at == book.sheets.end() ? 0 : static_cast<int>(at - book.sheets.begin());
        }
        const SheetPtr s = el.is("config:config-item-map-entry") ? book.find(el.get("config:name")) : nullptr;
        if (s == nullptr) {
            return true;
        }
        std::map<std::string, std::string> v;
        for (const Node* i : el.all("config:config-item")) {
            v[i->get("config:name")] = str::trim(i->all_text());
        }
        const auto split = [&](const std::string& side) {
            return v[side + "SplitMode"] == "2"
                       ? static_cast<int>(std::clamp(str::to_int(v[side + "SplitPosition"]), 0LL, 1000LL))
                       : 0;
        };
        s->freeze = {split("Vertical"), split("Horizontal")};
        return true;
    });
}

// ---------------------------------------------------------------- writing
std::string settings_out(const Workbook& book) {
    const auto item = [](const char* name, const char* kind, int v) {
        return std::string("<config:config-item config:name=\"") + name + "\" config:type=\"" + kind + "\">" +
               std::to_string(v) + "</config:config-item>";
    };
    std::string tables;
    for (const SheetPtr& s : book.sheets) {
        if (const auto [r, c] = s->freeze; r > 0 || c > 0) {
            tables += "<config:config-item-map-entry config:name=" + attr(s->name) + ">" +
                      item("HorizontalSplitMode", "short", c > 0 ? 2 : 0) +
                      item("VerticalSplitMode", "short", r > 0 ? 2 : 0) +
                      item("HorizontalSplitPosition", "int", c) + item("VerticalSplitPosition", "int", r) +
                      item("ActiveSplitRange", "short",
                           r > 0 && c > 0 ? 3
                           : c > 0        ? 1
                                          : 2) +
                      item("PositionRight", "int", c) + item("PositionBottom", "int", r) +
                      "</config:config-item-map-entry>";
        }
    }
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<office:document-settings "
           "xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:office:1.0\" "
           "xmlns:config=\"urn:oasis:names:tc:opendocument:xmlns:config:1.0\" "
           "xmlns:ooo=\"http://openoffice.org/2004/office\" office:version=\"1.2\">"
           "<office:settings><config:config-item-set "
           "config:name=\"ooo:view-settings\"><config:config-item-map-indexed config:name=\"Views\">"
           "<config:config-item-map-entry><config:config-item config:name=\"ViewId\" "
           "config:type=\"string\">view1</config:config-item>"
           "<config:config-item config:name=\"ActiveTable\" config:type=\"string\">" +
           dom::x(book.sheet().name) +
           "</config:config-item>"
           "<config:config-item-map-named config:name=\"Tables\">" +
           tables +
           "</config:config-item-map-named></config:config-item-map-entry>"
           "</config:config-item-map-indexed></config:config-item-set></office:settings></"
           "office:document-settings>";
}

class Writer {
  public:
    explicit Writer(const Workbook& book) : book_(book) {}
    std::vector<Bytes> charts;  // for "Object 1", "Object 2" ...

    Bytes content() {
        for (const SheetPtr& s : book_.sheets) {
            sheet(*s);
        }
        std::string names;
        for (const auto& [key, target] : book_.names) {
            std::string ref;
            try {
                ref = formula_out(target).substr(4);
            } catch (const FormulaError&) {
                continue;
            }
            if (ref.starts_with("[") && ref.find('[', 1) == ref.npos && ref.ends_with("]")) {
                const auto label = book_.labels.find(key);
                names +=
                    "<table:named-range table:name=" +
                    attr(label == book_.labels.end() ? key : label->second) +
                    " table:base-cell-address=" + attr("$" + quote_sheet(book_.sheets[0]->name) + ".$A$1") +
                    " table:cell-range-address=" + attr(ref.substr(1, ref.size() - 2)) + "/>";
            }
        }
        if (!names.empty()) {
            body_ += "<table:named-expressions>" + names + "</table:named-expressions>";
        }
        body_ += filters();
        return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<office:document-content "
               "xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:office:1.0\" "
               "xmlns:table=\"urn:oasis:names:tc:opendocument:xmlns:table:1.0\" "
               "xmlns:text=\"urn:oasis:names:tc:opendocument:xmlns:text:1.0\" "
               "xmlns:style=\"urn:oasis:names:tc:opendocument:xmlns:style:1.0\" "
               "xmlns:fo=\"urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0\" "
               "xmlns:number=\"urn:oasis:names:tc:opendocument:xmlns:datastyle:1.0\" "
               "xmlns:draw=\"urn:oasis:names:tc:opendocument:xmlns:drawing:1.0\" "
               "xmlns:svg=\"urn:oasis:names:tc:opendocument:xmlns:svg-compatible:1.0\" "
               "xmlns:xlink=\"http://www.w3.org/1999/xlink\" "
               "xmlns:of=\"urn:oasis:names:tc:opendocument:xmlns:of:1.2\" "
               "xmlns:dc=\"http://purl.org/dc/elements/1.1/\" office:version=\"1.2\">"
               "<office:automatic-styles>" +
               styles_xml_ + "</office:automatic-styles><office:body><office:spreadsheet>" + body_ +
               "</office:spreadsheet></office:body></office:document-content>";
    }

  private:
    static std::string address(const std::string& formula) {
        std::string ref;
        try {
            ref = formula_out(formula).substr(4);
        } catch (const FormulaError&) {
            return "";
        }
        return ref.starts_with("[") && ref.ends_with("]") ? ref.substr(1, ref.size() - 2) : "";
    }

    static Bytes chart(const Chart& c) {
        const std::string kind = c.kind == "pie"                        ? "circle"
                                 : c.kind == "line" || c.kind == "area" ? c.kind
                                                                        : "bar";
        std::string series, cats;
        for (const Series& q : c.series) {
            if (!q.vals.starts_with("=")) {
                continue;
            }
            cats = cats.empty() && q.cats.starts_with("=") ? address(q.cats) : cats;
            series += "<chart:series chart:class=\"chart:" + kind +
                      "\" chart:values-cell-range-address=" + attr(address(q.vals)) +
                      (q.name.starts_with("=") ? " chart:label-cell-address=" + attr(address(q.name)) : "") +
                      "/>";
        }
        return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<office:document-content "
               "xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:office:1.0\" "
               "xmlns:table=\"urn:oasis:names:tc:opendocument:xmlns:table:1.0\" "
               "xmlns:text=\"urn:oasis:names:tc:opendocument:xmlns:text:1.0\" "
               "xmlns:style=\"urn:oasis:names:tc:opendocument:xmlns:style:1.0\" "
               "xmlns:chart=\"urn:oasis:names:tc:opendocument:xmlns:chart:1.0\" "
               "xmlns:svg=\"urn:oasis:names:tc:opendocument:xmlns:svg-compatible:1.0\" "
               "office:version=\"1.2\"><office:automatic-styles>"
               "<style:style style:name=\"ch1\" style:family=\"chart\"><style:chart-properties "
               "chart:vertical=\"" +
               std::string(c.kind == "bar" ? "true" : "false") +
               "\"/></style:style></office:automatic-styles><office:body><office:chart><chart:chart "
               "svg:width=\"14cm\" svg:height=\"7.5cm\" chart:class=\"chart:" +
               kind + "\">" +
               (c.title.empty() ? ""
                                : "<chart:title><text:p>" + dom::x(c.title) + "</text:p></chart:title>") +
               (c.series.size() > 1 || kind == "circle" ? "<chart:legend chart:legend-position=\"end\"/>"
                                                        : "") +
               "<chart:plot-area chart:style-name=\"ch1\"><chart:axis chart:dimension=\"x\" "
               "chart:name=\"primary-x\">" +
               (cats.empty() ? "" : "<chart:categories table:cell-range-address=" + attr(cats) + "/>") +
               "</chart:axis><chart:axis chart:dimension=\"y\" chart:name=\"primary-y\"><chart:grid "
               "chart:class=\"major\"/></chart:axis>" +
               series +
               "</chart:plot-area></chart:chart></office:chart></office:body></office:document-content>";
    }

    std::string filters() const {
        std::string out;
        int n = 0;
        for (const SheetPtr& s : book_.sheets) {
            if (!s->filter) {
                continue;
            }
            const Area2& a = s->filter->area;
            const std::string where = quote_sheet(s->name) + ".";
            out += "<table:database-range table:name=\"__Anonymous_Sheet_DB__" + std::to_string(n++) +
                   "\" table:target-range-address=" +
                   attr(where + cell_name(a.r1, a.c1) + ":" + where + cell_name(a.r2, a.c2)) +
                   " table:display-filter-buttons=\"true\">";
            std::string conditions;
            for (const auto& [c, v] : s->filter->conditions) {
                std::string text = v.is_number() ? str::shortest(v.number()) : to_text(v), op = "=";
                for (const char* sign : {"<=", ">=", "<>", "<", ">", "="}) {
                    if (text.starts_with(sign)) {
                        op = std::string_view(sign) == "<>" ? "!=" : sign;
                        text.erase(0, std::string_view(sign).size());
                        break;
                    }
                }
                conditions += "<table:filter-condition table:field-number=\"" + std::to_string(c - a.c1) +
                              "\" table:value=" + attr(text) + " table:operator=" + attr(op) +
                              (numfmt::parse_number(text) ? " table:data-type=\"number\"" : "") + "/>";
            }
            const bool several = s->filter->conditions.size() > 1;
            out += conditions.empty()
                       ? ""
                       : std::string("<table:filter>") + (several ? "<table:filter-and>" : "") + conditions +
                             (several ? "</table:filter-and>" : "") + "</table:filter>";
            out += "</table:database-range>";
        }
        return out.empty() ? "" : "<table:database-ranges>" + out + "</table:database-ranges>";
    }

    std::string style_of(StylePtr full) {
        const StylePtr look =
            full->extra == nullptr ? full : restyled(full, [](CellStyle& s) { s.extra = nullptr; });
        if (look == plain()) {
            return "";
        }
        const auto [found, added] = styles_.emplace(look, "ce" + std::to_string(styles_.size() + 1));
        if (added) {
            const CellStyle& s = *look;
            const auto format = formats_.find(s.fmt);
            std::string data;
            if (format != formats_.end()) {
                data = format->second;
            } else {
                const std::string name = "N" + std::to_string(formats_.size() + 100),
                                  xml = numfmt::to_odf(s.fmt, name);
                data = xml.empty() ? "" : name;
                styles_xml_ += xml;
                formats_[s.fmt] = data;
            }
            styles_xml_ +=
                "<style:style style:name=\"" + found->second +
                "\" style:family=\"table-cell\" style:parent-style-name=\"Default\"" +
                (data.empty() ? "" : " style:data-style-name=\"" + data + "\"") +
                "><style:table-cell-properties" +
                (s.fill.empty() ? "" : " fo:background-color=\"#" + looks::fill_rgb(s.fill) + "\"") +
                (s.wrap ? " fo:wrap-option=\"wrap\"" : "") +
                (s.border ? " fo:border=\"0.5pt solid #a0a0a0\"" : "") + "/><style:paragraph-properties" +
                (s.align.empty() ? ""
                                 : std::string(" fo:text-align=\"") +
                                       (s.align == "left"    ? "start"
                                        : s.align == "right" ? "end"
                                                             : "center") +
                                       "\"") +
                "/><style:text-properties" + (s.bold ? " fo:font-weight=\"bold\"" : "") +
                (s.italic ? " fo:font-style=\"italic\"" : "") +
                (s.underline ? " style:text-underline-style=\"solid\"" : "") +
                (s.color.empty() ? "" : " fo:color=\"#" + looks::font_rgb(s.color) + "\"") +
                "/></style:style>";
        }
        return found->second;
    }

    std::string width_of(int w) {
        const std::string name = "co" + std::to_string(w);
        if (widths_.insert(w).second) {
            styles_xml_ +=
                "<style:style style:name=\"" + name +
                "\" style:family=\"table-column\"><style:table-column-properties style:column-width=\"" +
                str::format("%.2fcm", w * 0.2) + "\"/></style:style>";
        }
        return name;
    }

    void sheet(const Sheet& s) {
        auto [h, w] = s.size();
        for (const Area2& m : s.merges) {  // these can lie on empty cells
            h = std::max(h, std::min(m.r2, 100000) + 1);
            w = std::max(w, m.c2 + 1);
        }
        for (const auto& [p, note] : s.notes) {
            h = std::max(h, p.r + 1);
            w = std::max(w, p.c + 1);
        }
        h = s.hidden_rows.empty() ? h : std::max(h, *s.hidden_rows.rbegin() + 1);
        const int columns = std::max({w, 1, s.widths.empty() ? 0 : s.widths.rbegin()->first + 1,
                                      s.hidden_cols.empty() ? 0 : *s.hidden_cols.rbegin() + 1,
                                      s.col_styles.empty() ? 0 : s.col_styles.rbegin()->first + 1});
        body_ += "<table:table table:name=" + attr(s.name) + ">";
        if (!s.charts.empty()) {
            body_ += "<table:shapes>";
            for (size_t i = 0; i < s.charts.size(); ++i) {
                charts.push_back(chart(s.charts[i]));
                body_ +=
                    str::format(
                        "<draw:frame draw:z-index=\"%d\" svg:width=\"14cm\" svg:height=\"7.5cm\" "
                        "svg:x=\"%.1fcm\" svg:y=\"%.1fcm\">",
                        static_cast<int>(i), (s.size().second + 1) * 2.0, static_cast<double>(i) * 8 + 0.2) +
                    "<draw:object xlink:href=\"./Object " + std::to_string(charts.size()) +
                    "\" xlink:type=\"simple\" xlink:show=\"embed\" xlink:actuate=\"onLoad\"/></draw:frame>";
            }
            body_ += "</table:shapes>";
        }
        for (int c = 0; c < columns; ++c) {
            const auto own = s.widths.find(c);
            const auto look = s.col_styles.find(c);
            const std::string style = look == s.col_styles.end() ? "" : style_of(look->second);
            body_ += "<table:table-column table:style-name=\"" +
                     width_of(own == s.widths.end() ? kDefaultWidth : own->second) + "\"" +
                     (s.hidden_cols.contains(c) ? " table:visibility=\"collapse\"" : "") +
                     (style.empty() ? "" : " table:default-cell-style-name=\"" + style + "\"") + "/>";
        }
        std::set<Place> places;  // everything that must be written
        for (const auto& [p, cell] : s.cells) {
            places.insert(p);
        }
        for (const auto& [p, note] : s.notes) {
            places.insert(p);
        }
        for (const Area2& m : s.merges) {
            for (int r = m.r1; r <= std::min(m.r2, h - 1); ++r) {
                for (int c = m.c1; c <= m.c2; ++c) {
                    places.insert({r, c});
                }
            }
        }
        const auto space = [&](int n) {
            if (n > 0) {
                body_ += "<table:table-cell table:number-columns-repeated=\"" + std::to_string(n) + "\"/>";
            }
        };
        auto at = places.begin();
        for (int r = 0; r < std::max(h, 1);) {
            const bool hidden = s.hidden_rows.contains(r);
            if (at == places.end() || at->r != r) {  // empty lines
                const int next = at == places.end() ? std::max(h, 1) : at->r;
                int end = r + 1;
                while (end < next && s.hidden_rows.contains(end) == hidden) {
                    ++end;
                }
                body_ += "<table:table-row table:number-rows-repeated=\"" + std::to_string(end - r) + "\"" +
                         (hidden ? " table:visibility=\"collapse\"" : "") + ">";
                space(std::max(w, 1));
                body_ += "</table:table-row>";
                r = end;
                continue;
            }
            body_ += hidden ? "<table:table-row table:visibility=\"collapse\">" : "<table:table-row>";
            int c = 0;
            for (; at != places.end() && at->r == r; ++at) {
                space(at->c - c);
                cell(s, *at);
                c = at->c + 1;
            }
            space(w - c);
            body_ += "</table:table-row>";
            ++r;
        }
        body_ += "</table:table>";
    }

    void cell(const Sheet& s, const Place& p) {
        static const Cell kEmpty;
        const Cell* found = s.cell(p.r, p.c);
        const Cell& cell = found != nullptr ? *found : kEmpty;
        const std::string style = style_of(cell.style);
        std::string about = style.empty() ? "" : " table:style-name=\"" + style + "\"";
        const Value v = book_.value(s, p.r, p.c);
        if (cell.is_formula()) {
            try {
                about += " table:formula=" + attr(formula_out(cell.v.text()));
            } catch (const FormulaError&) {
            }
        }
        std::string text = book_.shown(s, p.r, p.c).text;
        if (v.is_bool()) {
            about += std::string(" office:value-type=\"boolean\" office:boolean-value=\"") +
                     (v.boolean() ? "true" : "false") + "\"";
        } else if (v.is_number()) {
            about += number(v.number(), cell.style->fmt);
        } else if (!v.empty()) {
            about += " office:value-type=\"string\"";
            text = v.is_error() ? code(v.error()) : to_text(v);
        }
        const char* tag = "table:table-cell";
        if (const Area2* m = s.merged(p.r, p.c)) {
            if (m->r1 == p.r && m->c1 == p.c) {
                about += " table:number-columns-spanned=\"" + std::to_string(m->width()) +
                         "\" table:number-rows-spanned=\"" + std::to_string(m->height()) + "\"";
            } else {
                tag = "table:covered-table-cell";
            }
        }
        const auto note = s.notes.find(p);
        const std::string inner =
            (note == s.notes.end() ? ""
                                   : "<office:annotation>" + lines(note->second) + "</office:annotation>") +
            (v.empty() ? "" : lines(text));
        body_ += std::string("<") + tag + about + (inner.empty() ? "/>" : ">" + inner + "</" + tag + ">");
    }

    std::string number(double v, const std::string& fmt) {
        if (numfmt::is_date_code(fmt)) {
            const auto [day, added] = days_.emplace(fmt, false);
            if (added) {
                day->second = str::contains(numfmt::to_odf(fmt, ""), "<number:date");
            }
            const auto when = numfmt::from_serial(v);
            if (day->second && v >= 1 && when) {
                const auto& t = when->time;
                return " office:value-type=\"date\" office:date-value=\"" + dates::iso(when->date) +
                       (t.seconds() > 0 ? str::format("T%02d:%02d:%02d", t.hour, t.minute, t.second) : "") +
                       "\"";
            }
            if (v >= 0 && v < 1e6) {
                const auto t = std::llround(v * 86400);
                return " office:value-type=\"time\" office:time-value=\"" +
                       str::format("PT%02lldH%02lldM%02lldS", t / 3600, t / 60 % 60, t % 60) + "\"";
            }
        }
        return std::string(" office:value-type=\"") + (fmt.find('%') != fmt.npos ? "percentage" : "float") +
               "\" office:value=\"" + str::shortest(v) + "\"";
    }

    static std::string lines(const std::string& text) {
        std::string out;
        for (const std::string& line : str::split(text, '\n')) {
            out += "<text:p>";
            const std::string safe = dom::x(line);
            for (size_t i = 0; i < safe.size(); ++i) {
                const bool edge = i == 0 || i + 1 == safe.size() || safe[i + 1] == ' ';
                out += safe[i] == '\t'          ? "<text:tab/>"
                       : safe[i] == ' ' && edge ? "<text:s/>"
                                                : std::string(1, safe[i]);
            }
            out += "</text:p>";
        }
        return out;
    }

    const Workbook& book_;
    std::string body_, styles_xml_;
    std::map<StylePtr, std::string> styles_;
    std::map<std::string, std::string> formats_;
    std::set<int> widths_;
    std::map<std::string, bool> days_;  // formats: do they show a day, not only the time?
};

}  // namespace

LostSet load_ods(Workbook& book, const Package& p) {
    Bytes content = dom::to_utf8(p.read("content.xml").value_or(""));
    if (content.find("http://openoffice.org/2000/") != content.npos) {
        content = dom::write(formats::odf_part(p, "content.xml"));
    }
    Styles styles;
    try {
        if (p.contains("styles.xml")) {
            styles.read(formats::odf_part(p, "styles.xml"));
        }
    } catch (const FormatError&) {
    }
    std::vector<SheetPtr> sheets;
    std::vector<std::pair<std::string, std::string>> names;
    std::optional<SheetReader> reader;
    std::vector<Node> ranges;
    bool any = false, lost_charts = false;
    Scanner in(content);
    for (Scanner::Event e = in.next(); e != Scanner::done; e = in.next()) {
        if (e != Scanner::start) {
            continue;
        }
        const std::string& name = in.name();
        if (name == "office:automatic-styles" || name == "office:styles") {
            for (const Node& st : in.take().kids) {
                styles.add(st);
            }
        } else if (name == "office:spreadsheet") {
            any = true;
        } else if (name == "table:table") {
            auto s = std::make_shared<Sheet>(str::part(in.element().get("table:name", "Sheet"), 0, 31));
            sheets.push_back(s);
            lost_charts = lost_charts || (reader && reader->lost_charts);
            reader.emplace(styles, *s, p);
        } else if (name == "table:table-column" && reader) {
            reader->column(in.element());
        } else if (name == "table:table-row" && reader) {
            reader->row(in.take());
        } else if (name == "table:named-range") {
            names.emplace_back(in.element().get("table:name"), in.element().get("table:cell-range-address"));
        } else if (name == "table:shapes" && reader) {
            reader->shapes(in.take());
        } else if (name == "table:database-range") {
            ranges.push_back(in.take());
        } else if (name == "table:tracked-changes" || name == "office:forms" || name == "table:dde-links" ||
                   name == "table:calculation-settings" || name == "table:data-pilot-tables" ||
                   name == "office:master-styles") {
            in.skip();
        }
    }
    if (!any) {
        not_a_workbook();
    }
    if (sheets.empty()) {
        no_sheets();
    }
    book.sheets = std::move(sheets);
    book.active = 0;
    book.names.clear();
    book.labels.clear();
    settings_in(book, p);
    for (const auto& [name, ref] : names) {
        if (!name.empty() && !ref.empty()) {
            try {
                add_name(book, name, formula_in("of:=[" + ref + "]"));
            } catch (const FormulaError&) {
            }
        }
    }
    LostSet lost;
    for (const Node& range : ranges) {
        filter_in(book, range);
    }
    if (lost_charts || (reader && reader->lost_charts)) {
        lost.insert(looks::Lost::charts);
    }
    if (p.any("Pictures/")) {
        lost.insert(looks::Lost::pictures);
    }
    return lost;
}

Bytes dump_ods(const Workbook& book) {
    const std::string kind = "application/vnd.oasis.opendocument.";
    std::vector<zip::File> files;
    std::string manifest =
        "<manifest:file-entry manifest:full-path=\"/\" manifest:media-type=\"" + kind + "spreadsheet\"/>";
    const auto add = [&](const std::string& name, Bytes body) {
        manifest +=
            "<manifest:file-entry manifest:full-path=\"" + name + "\" manifest:media-type=\"text/xml\"/>";
        files.push_back({name, std::move(body)});
    };
    files.push_back({"mimetype", kind + "spreadsheet", true});  // first and not compressed
    Writer writer(book);
    add("content.xml", writer.content());
    add("settings.xml", settings_out(book));
    for (size_t i = 0; i < writer.charts.size(); ++i) {
        const std::string folder = "Object " + std::to_string(i + 1) + "/";
        manifest += "<manifest:file-entry manifest:full-path=\"" + folder + "\" manifest:media-type=\"" +
                    kind + "chart\"/>";
        add(folder + "content.xml", std::move(writer.charts[i]));
    }
    files.push_back({"META-INF/manifest.xml",
                     "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<manifest:manifest "
                     "xmlns:manifest=\"urn:oasis:names:tc:opendocument:xmlns:manifest:1.0\" "
                     "manifest:version=\"1.2\">" +
                         manifest + "</manifest:manifest>"});
    return zip::pack(files);
}

}  // namespace dornix::sheetio
