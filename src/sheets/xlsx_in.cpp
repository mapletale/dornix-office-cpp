// XLSX to a workbook.
#include <algorithm>
#include <cmath>

#include "numfmt.h"
#include "sheetio.h"
#include "str.h"
#include "unicode.h"
#include "zip.h"

namespace dornix::sheetio {

std::vector<std::string> theme_colors(const Package& p, const std::string& part) {
    std::vector<std::string> out = {"FFFFFF", "000000", "EEECE1", "1F497D", "4F81BD", "C0504D",
                                    "9BBB59", "8064A2", "4BACC6", "F79646", "0000FF", "800080"};
    std::optional<dom::Node> root;
    try {
        root = p.xml(part);
    } catch (const FormatError&) {
    }
    const dom::Node* scheme = root ? root->first("a:clrScheme") : nullptr;
    size_t n = 0;
    for (const char* name : {"a:lt1", "a:dk1", "a:lt2", "a:dk2", "a:accent1", "a:accent2", "a:accent3",
                             "a:accent4", "a:accent5", "a:accent6", "a:hlink", "a:folHlink"}) {
        if (const dom::Node* c = scheme != nullptr ? scheme->child(name) : nullptr) {
            const dom::Node *rgb = c->child("a:srgbClr"), *sys = c->child("a:sysClr");
            const std::string v = rgb != nullptr   ? rgb->get("val")
                                  : sys != nullptr ? sys->get("lastClr")
                                                   : "";
            if (v.size() == 6) {
                out[n] = str::upper(v);
            }
        }
        ++n;
    }
    return out;
}

void read_drawing(const Package& p, const std::string& part, Sheet& s, LostSet& lost);

namespace {

using dom::Node;
using dom::Scanner;
using looks::Lost;

// Children of an element; what stands in "for other programs" too
std::vector<const Node*> kids(const Node* parent, std::string_view name) {
    std::vector<const Node*> out;
    if (parent == nullptr) {
        return out;
    }
    for (const Node& k : parent->kids) {
        if (k.is(name)) {
            out.push_back(&k);
        } else if (k.is("mc:AlternateContent")) {
            const auto more = kids(k.child("mc:Fallback"), name);
            out.insert(out.end(), more.begin(), more.end());
        }
    }
    return out;
}

std::string without_escapes(std::string s) {  // _x000D_
    for (size_t at = s.find("_x"); at != s.npos; at = s.find("_x", at + 1)) {
        if (at + 6 < s.size() && s[at + 6] == '_' &&
            s.find_first_not_of("0123456789abcdefABCDEF", at + 2) == at + 6) {
            const auto ch = static_cast<char32_t>(std::strtoul(s.substr(at + 2, 4).c_str(), nullptr, 16));
            s.replace(at, 7, ch == U'\r' ? "" : narrow(Text(1, ch)));
            at -= at > 0 && s.compare(at, 1, "_") != 0 ? 1 : 0;
        }
    }
    return s;
}

std::string rich_text(const Node& el) {
    std::string out;
    for (const Node& k : el.kids) {
        if (k.is("s:t")) {
            out += k.all_text();
        } else if (k.is("s:r")) {
            out += rich_text(k);
        }
    }
    return out;
}

// ---------------------------------------------------------------- styles
class Styles {
  public:
    Styles(const Package& p, const std::string& theme, const std::string& styles) {
        theme_ = theme_colors(p, theme);
        std::optional<Node> root;
        try {
            root = p.xml(styles);
        } catch (const FormatError&) {  // the values are more important
        }
        if (!root) {
            return;
        }
        if (const Node* colors = root->at("s:colors/s:indexedColors")) {
            size_t n = 0;
            for (const Node* c : kids(colors, "s:rgbColor")) {
                const std::string rgb = c->get("rgb");
                if (n < palette_.size() && rgb.size() >= 6) {
                    palette_[n] = rgb.substr(rgb.size() - 6);
                }
                ++n;
            }
        }
        for (const Node* f : kids(root->child("s:numFmts"), "s:numFmt")) {
            formats_[f->number("numFmtId")] = f->get("formatCode");
        }
        fonts_ = clean(kids(root->child("s:fonts"), "s:font"));
        fills_ = clean(kids(root->child("s:fills"), "s:fill"));
        borders_ = clean(kids(root->child("s:borders"), "s:border"));
        for (const Node* xf : kids(root->child("s:cellXfs"), "s:xf")) {
            xfs_.push_back(*xf);
        }
        done_.resize(xfs_.size());
        if (!xfs_.empty()) {
            const auto n = static_cast<size_t>(xfs_[0].number("fontId"));
            normal_font = n < fonts_.size() ? dom::write(fonts_[n]) : "";
        }
    }

    StylePtr style(size_t n) {
        if (n >= xfs_.size()) {
            return plain();
        }
        if (done_[n] == nullptr) {
            done_[n] = make(xfs_[n]);
        }
        return done_[n];
    }

    std::string rgb(const Node& color) const {
        const std::string rgb = color.get("rgb");
        if (rgb.size() >= 6) {
            return looks::tinted(str::upper(rgb.substr(rgb.size() - 6)), str::to_double(color.get("tint")));
        }
        if (color.find("theme") != nullptr) {
            const int n = color.number("theme", -1);
            return n >= 0 && n < static_cast<int>(theme_.size())
                       ? looks::tinted(theme_[static_cast<size_t>(n)], str::to_double(color.get("tint")))
                       : "";
        }
        if (color.find("indexed") != nullptr) {
            const int n = color.number("indexed", -1);
            return n >= 0 && n < 64 ? palette_[static_cast<size_t>(n)] : "";
        }
        return "";
    }

    std::string normal_font;

  private:
    Node simple(const Node& el) const {
        Node out{std::string(el.local()), "", {}, {}};
        if (out.name.ends_with("olor") && !el.attributes.empty()) {
            const std::string v = rgb(el);
            if (!v.empty()) {
                out.attributes = {{"rgb", "FF" + v}};
            } else {
                out.attributes = {{"auto", "1"}};
            }
            return out;
        }
        for (const auto& [name, value] : el.attributes) {
            if (name.find(':') == name.npos) {
                out.attributes.emplace_back(name, value);
            }
        }
        for (const Node& k : el.kids) {
            if (k.name.starts_with("s:") && k.local() != "scheme" && k.local() != "extLst") {
                out.kids.push_back(simple(k));
            }
        }
        return out;
    }
    std::vector<Node> clean(const std::vector<const Node*>& all) const {
        std::vector<Node> out;
        for (const Node* el : all) {
            out.push_back(simple(*el));
        }
        return out;
    }

    StylePtr make(const Node& xf) const {
        CellStyle s;
        Extra e;
        const int id = xf.number("numFmtId");
        if (const auto own = formats_.find(id); own != formats_.end()) {
            s.fmt = own->second;
        } else if (const auto usual = looks::number_format(id)) {
            s.fmt = *usual;
        }
        if (str::same(s.fmt, "general")) {
            s.fmt.clear();
        }
        if (const size_t n = static_cast<size_t>(xf.number("fontId")); n < fonts_.size()) {
            const Node& f = fonts_[n];
            const auto on = [&](const char* tag) {
                const Node* k = f.child(tag);
                return k != nullptr && k->flag("val", true);
            };
            s.bold = on("b");
            s.italic = on("i");
            const Node* u = f.child("u");
            s.underline = u != nullptr && u->get("val", "single") != "none";
            const Node* color = f.child("color");
            s.color = color != nullptr ? looks::hue(color->get("rgb"), false) : "";
            e.font = dom::write(f);
        }
        if (const size_t n = static_cast<size_t>(xf.number("fillId")); n > 1 && n < fills_.size()) {
            const Node* pattern = fills_[n].child("patternFill");
            if (pattern != nullptr && pattern->get("patternType") == "solid" &&
                pattern->child("fgColor") != nullptr) {
                s.fill = looks::hue(pattern->child("fgColor")->get("rgb"), true);
            }
            if (pattern == nullptr || pattern->get("patternType", "none") != "none") {
                e.fill = dom::write(fills_[n]);
            }
        }
        if (const size_t n = static_cast<size_t>(xf.number("borderId")); n < borders_.size()) {
            for (const char* side : {"left", "right", "top", "bottom", "start", "end"}) {
                const Node* k = borders_[n].child(side);
                s.border =
                    s.border || (k != nullptr && !k->get("style").empty() && k->get("style") != "none");
            }
            const Node* diagonal = borders_[n].child("diagonal");
            if (s.border || (diagonal != nullptr && !diagonal->get("style").empty())) {
                e.border = dom::write(borders_[n]);
            }
        }
        if (const Node* a = xf.child("s:alignment")) {
            const std::string side = a->get("horizontal");
            s.align = side == "left" || side == "right" || side == "center" ? side
                      : side == "centerContinuous"                          ? "center"
                                                                            : "";
            s.wrap = a->flag("wrapText", false);
            const Node clean = simple(*a);
            e.alignment = clean.attributes.empty() ? "" : dom::write(clean);
        }
        if (const Node* p = xf.child("s:protection")) {
            const Node clean = simple(*p);
            e.protection = clean.attributes.empty() ? "" : dom::write(clean);
        }
        if (s == CellStyle{} && e.font == normal_font && e.fill.empty() && e.border.empty() &&
            e.alignment.empty() && e.protection.empty()) {
            return plain();
        }
        return looks::with(s, std::move(e));
    }

    std::vector<std::string> theme_;
    looks::Palette palette_ = looks::usual_palette();
    std::map<int, std::string> formats_;
    std::vector<Node> fonts_, fills_, borders_, xfs_;
    std::vector<StylePtr> done_;
};

// ---------------------------------------------------------------- charts
std::string formula_of(const Node* part) {
    if (part == nullptr) {
        return "";
    }
    for (const char* kind : {"c:strRef", "c:numRef", "c:multiLvlStrRef"}) {
        if (const Node* f = part->child(kind); f != nullptr && f->child("c:f") != nullptr) {
            return "=" + str::trim(f->child("c:f")->all_text());
        }
    }
    return "";
}

std::optional<Chart> chart_in(const Node& root) {
    const Node* area = root.at("c:chart/c:plotArea");
    if (area == nullptr) {
        return std::nullopt;
    }
    const Node* found = nullptr;
    for (const Node& k : area->kids) {
        if (k.name.starts_with("c:") && k.name.ends_with("Chart")) {
            if (found != nullptr) {
                return std::nullopt;
            }
            found = &k;
        }
    }
    if (found == nullptr) {
        return std::nullopt;
    }
    static const std::map<std::string, std::string> kKinds = {
        {"c:barChart", "column"},   {"c:bar3DChart", "column"}, {"c:lineChart", "line"},
        {"c:line3DChart", "line"},  {"c:pieChart", "pie"},      {"c:pie3DChart", "pie"},
        {"c:doughnutChart", "pie"}, {"c:areaChart", "area"},    {"c:area3DChart", "area"}};
    const auto kind = kKinds.find(found->name);
    if (kind == kKinds.end()) {
        return std::nullopt;
    }
    Chart out;
    out.kind = kind->second;
    if (const Node* d = found->child("c:barDir"); d != nullptr && d->get("val") == "bar") {
        out.kind = "bar";
    }
    for (const Node* q : found->all("c:ser")) {
        Series s;
        s.vals = formula_of(q->child("c:val"));
        if (s.vals.empty()) {
            return std::nullopt;
        }
        if (const Node* tx = q->child("c:tx")) {
            s.name = formula_of(tx);
            if (s.name.empty() && tx->child("c:v") != nullptr) {
                s.name = tx->child("c:v")->all_text();
            }
        }
        s.cats = formula_of(q->child("c:cat"));
        out.series.push_back(std::move(s));
    }
    if (const Node* title = root.at("c:chart/c:title/c:tx/c:rich")) {
        title->visit([&](const Node& n) {
            if (n.is("a:t")) {
                out.title += n.all_text();
            }
            return true;
        });
    }
    return out.series.empty() ? std::nullopt : std::optional(out);
}

// ---------------------------------------------------------------- one sheet
struct Context {
    const Package& package;
    Styles& styles;
    const std::vector<std::string>& strings;
    const std::map<std::string, Table>& tables;
    bool old_days;
    LostSet& lost;
    size_t size = 0;  // of all texts in cells
};

void filter_in(Sheet& s, const Node& el) {
    const auto area = parse_range(el.get("ref"));
    if (!area) {
        return;
    }
    AutoFilter filter{*area, {}};
    for (const Node* fc : el.all("s:filterColumn")) {
        const int c = area->c1 + fc->number("colId");
        if (const Node* own = fc->child("s:customFilters")) {
            const auto all = own->all("s:customFilter");
            if (all.size() == 1) {
                const std::string op = all[0]->get("operator", "equal");
                const char* sign = op == "notEqual"             ? "<>"
                                   : op == "lessThan"           ? "<"
                                   : op == "greaterThan"        ? ">"
                                   : op == "lessThanOrEqual"    ? "<="
                                   : op == "greaterThanOrEqual" ? ">="
                                                                : "";
                filter.conditions.emplace_back(c, Value(sign + all[0]->get("val")));
            }
        } else if (const Node* list = fc->child("s:filters")) {
            const auto all = list->all("s:filter");
            if (all.size() == 1) {
                filter.conditions.emplace_back(c, Value(all[0]->get("val")));
            }
        }
    }
    s.filter = std::move(filter);
}

class SheetReader {
  public:
    SheetReader(Context& context, Sheet& s, std::string part)
        : x_(context), s_(s), part_(std::move(part)), relations_(context.package.relations(part_)) {}

    void read() {
        const Bytes text = dom::to_utf8(x_.package.read(part_).value_or(""));
        Scanner in(text);
        for (Scanner::Event e = in.next(); e != Scanner::done; e = in.next()) {
            if (e != Scanner::start) {
                continue;
            }
            const std::string& name = in.name();
            if (name == "s:row") {
                row(in.element());
            } else if (name == "s:c") {
                cell(in);
            } else if (name == "s:sheetPr" || name == "s:printOptions" || name == "s:pageMargins" ||
                       name == "s:pageSetup" || name == "s:headerFooter") {
                keep(in.take());
            } else if (name == "s:sheetViews") {
                view(in.take());
            } else if (name == "s:cols") {
                columns(in.take());
            } else if (name == "s:mergeCell") {
                if (const auto a = parse_range(in.element().get("ref")); a && !a->single()) {
                    s_.merges.push_back(*a);
                }
            } else if (name == "s:autoFilter") {
                filter_in(s_, in.take());
            } else if (name == "s:conditionalFormatting") {
                x_.lost.insert(Lost::conditional);
                in.skip();
            } else if (name == "s:dataValidation") {
                x_.lost.insert(Lost::validation);
                in.skip();
            } else if (name == "s:tablePart") {
                x_.lost.insert(Lost::tables);
            } else if (name == "s:drawing") {
                drawing(in.element().get("r:id"));
            } else if (name == "s:extLst" || name == "s:customSheetViews") {
                in.skip();
            }
        }
        for (const auto& [id, r] : relations_) {
            if (r.type == "comments") {
                notes(r.target);
            }
        }
    }

  private:
    void row(const Node& el) {
        r_ = el.find("r") != nullptr ? el.number("r") - 1 : r_ + 1;
        c_ = -1;
        if (r_ < 0 || r_ >= kMaxRows) {
            return;
        }
        if (el.flag("hidden", false)) {
            s_.hidden_rows.insert(r_);
        }
        if (el.find("ht") != nullptr && el.flag("customHeight", false)) {
            s_.keep["heights"] += std::to_string(r_) + ":" + el.get("ht") + " ";
        }
    }

    std::string whole_formula(std::string f, const Node& el, const Place& at) {
        const std::string kind = el.get("t"), group = el.get("si");
        if (kind == "shared" && !group.empty()) {
            if (f.empty()) {
                const auto first = shared_.find(group);
                if (first == shared_.end()) {
                    return "";
                }
                f = first->second.first;
                try {
                    f = shift("=" + f, at.r - first->second.second.r, at.c - first->second.second.c)
                            .substr(1);
                } catch (const FormulaError&) {
                }
            } else {
                shared_.emplace(group, std::pair(f, at));
            }
        } else if (kind == "array") {
            const auto a = parse_range(el.get("ref"));
            if (a && !a->single()) {
                x_.lost.insert(Lost::arrays);
            }
        }
        if (f.empty()) {
            return "";
        }
        if (f[0] == '=') {
            f.erase(0, 1);
        }
        for (const char* mark : {"_xlfn.", "_xlws.", "_xlpm."}) {
            if (f.find(mark) != f.npos) {
                f = str::replace(f, mark, "");
            }
        }
        f = "=" + f;
        return x_.tables.empty() ? f : without_tables(f, x_.tables, s_.name, at.r);
    }

    void cell(Scanner& in) {
        ++c_;
        const Node el = in.element();
        Place at{r_, c_};
        if (const std::string* ref = el.find("r")) {
            if (const auto p = parse_cell(*ref)) {
                at = *p;
                c_ = at.c;
                r_ = at.r;
            }
        }
        const std::string kind = el.get("t", "n");
        const StylePtr style = x_.styles.style(static_cast<size_t>(std::max(0, el.number("s"))));
        std::string formula, text;
        Node f;
        bool has_text = false, has_formula = false;
        int depth = 1;
        enum { nowhere, in_value, in_formula } where = nowhere;
        while (depth > 0) {
            const Scanner::Event e = in.next();
            if (e == Scanner::done) {
                break;
            }
            if (e == Scanner::text) {
                if (where == in_value) {
                    text += in.content();
                } else if (where == in_formula) {
                    formula += in.content();
                }
            } else if (e == Scanner::end) {
                --depth;
                where = nowhere;
            } else if (in.name() == "s:is") {
                text = without_escapes(rich_text(in.take()));
                has_text = true;
            } else {
                ++depth;
                where = nowhere;
                if (in.name() == "s:v") {
                    where = in_value;
                    has_text = true;
                } else if (in.name() == "s:f") {
                    where = in_formula;
                    f = in.element();
                    has_formula = true;
                }
            }
        }
        if (at.r < 0 || at.r >= kMaxRows || at.c < 0 || at.c >= kMaxCols) {
            return;
        }
        Value v;
        if (has_text) {
            v = value(kind, text, *style);
        }
        if (has_formula && f.get("t") != "dataTable") {
            const std::string whole = whole_formula(formula, f, at);
            if (!whole.empty()) {
                s_.known[at] = {whole, v};
                s_.cells[at] = Cell{Value(whole), style, false};
                return;
            }
        }
        if (!v.empty() || style != plain()) {
            const bool sign = v.is_text() && v.text().starts_with('=');
            s_.cells[at] = Cell{std::move(v), style, sign};
        }
    }

    Value value(const std::string& kind, std::string& text, const CellStyle& style) const {
        if (kind == "s") {
            const auto n = str::integer(text);
            if (!n || *n < 0 || static_cast<size_t>(*n) >= x_.strings.size()) {
                return {};
            }
            const std::string& shared = x_.strings[static_cast<size_t>(*n)];
            x_.size += shared.size();
            if (x_.size > zip::kMostData) {  // a small file can become very large
                throw FormatError(_s("The file is too big"));
            }
            return shared;
        }
        if (kind == "str") {
            return without_escapes(std::move(text));
        }
        if (kind == "inlineStr") {
            return std::move(text);
        }
        const std::string t = str::trim(text);
        if (kind == "b") {
            return t == "1" || t == "true";
        }
        if (kind == "e") {
            return error_from(t).value_or(Err::value);
        }
        if (kind == "d") {
            const auto n = serial_of_iso(t);
            return n ? Value(*n) : Value(text);
        }
        const auto n = str::number(t);
        if (!n) {
            return t.empty() ? Value() : Value(text);
        }
        return x_.old_days && numfmt::is_date_code(style.fmt) ? *n + 1462 : *n;
    }

    void keep(const Node& el) {
        const std::string name(el.local());
        if (name == "sheetPr") {
            if (const Node* tab = el.child("s:tabColor")) {
                s_.keep["tab"] = x_.styles.rgb(*tab);
            }
            const Node* page = el.child("s:pageSetUpPr");
            if (page != nullptr && page->flag("fitToPage", false)) {
                s_.keep["fit"] = "1";
            }
            return;
        }
        Node out{name, "", {}, {}};
        for (const auto& [key, v] : el.attributes) {
            if (key.find(':') == key.npos) {
                out.attributes.emplace_back(key, v);
            }
        }
        for (const Node& k : el.kids) {
            if (k.name.starts_with("s:")) {
                out.kids.push_back(Node{std::string(k.local()), "", {}, k.kids});
            }
        }
        s_.keep[name] = dom::write(out);
    }

    void view(const Node& views) {
        const Node* v = views.child("s:sheetView");
        const Node* pane = v != nullptr ? v->child("s:pane") : nullptr;
        if (pane != nullptr && pane->get("state").starts_with("frozen")) {
            s_.freeze = {std::clamp(static_cast<int>(str::to_double(pane->get("ySplit"))), 0, 1000),
                         std::clamp(static_cast<int>(str::to_double(pane->get("xSplit"))), 0, 1000)};
        }
        if (v != nullptr && v->find("showGridLines") != nullptr && !v->flag("showGridLines", true)) {
            s_.keep["no grid"] = "1";
        }
    }

    void columns(const Node& cols) {
        for (const Node* el : cols.all("s:col")) {
            const int first = el->number("min", 1), end = el->number("max", first),
                      last = end < 16000 ? end : std::min(end, first + 499);
            const double width = str::to_double(el->get("width"));
            const StylePtr style = x_.styles.style(static_cast<size_t>(std::max(0, el->number("style"))));
            for (int c = std::max(first, 1) - 1; c < last; ++c) {
                if (width > 0 && el->flag("customWidth", false) && file_width(width) != kDefaultWidth) {
                    s_.widths[c] = file_width(width);
                }
                if (el->flag("hidden", false)) {
                    s_.hidden_cols.insert(c);
                }
                if (style != plain()) {
                    s_.col_styles[c] = style;
                }
            }
        }
    }

    void drawing(const std::string& id) {
        if (const auto r = relations_.find(id); r != relations_.end()) {
            read_drawing(x_.package, r->second.target, s_, x_.lost);
        }
    }

    void notes(const std::string& part) {
        try {
            const auto root = x_.package.xml(part);
            if (root) {
                root->visit([&](const Node& n) {
                    if (!n.is("s:comment")) {
                        return true;
                    }
                    const auto at = parse_cell(n.get("ref"));
                    if (at && n.child("s:text") != nullptr) {
                        s_.notes[*at] =
                            str::replace(without_escapes(rich_text(*n.child("s:text"))), "\r\n", "\n");
                    }
                    return false;
                });
            }
        } catch (const FormatError&) {
        }
    }

    Context& x_;
    Sheet& s_;
    std::string part_;
    std::map<std::string, Package::Relation> relations_;
    std::map<std::string, std::pair<std::string, Place>> shared_;
    int r_ = -1, c_ = -1;
};

std::vector<std::string> strings_in(const Package& p, const std::string& part) {
    std::vector<std::string> out;
    const Bytes text = dom::to_utf8(p.read(part).value_or(""));
    Scanner in(text);
    for (Scanner::Event e = in.next(); e != Scanner::done; e = in.next()) {
        if (e == Scanner::start && in.name() == "s:si") {
            out.push_back(without_escapes(rich_text(in.take())));
            if (out.back().size() > 32767) {  // Excel has no longer texts
                out.back() = str::part(out.back(), 0, 32767);
            }
        }
    }
    return out;
}

bool name_letter(char ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_' || ch == '\\' ||
           static_cast<unsigned char>(ch) >= 0x80;
}

}  // namespace

void read_drawing(const Package& p, const std::string& part, Sheet& s, LostSet& lost) {
    try {
        const auto root = p.xml(part);
        const auto inside = p.relations(part);
        if (!root) {
            return;
        }
        root->visit([&](const Node& n) {
            if (n.is("c:chart")) {
                const auto to = inside.find(n.get("r:id"));
                const auto tree = to == inside.end() ? std::nullopt : p.xml(to->second.target);
                const auto chart = tree ? chart_in(*tree) : std::nullopt;
                if (chart) {
                    s.charts.push_back(*chart);
                } else {
                    lost.insert(Lost::charts);
                }
            } else if (n.name.starts_with("cx")) {
                lost.insert(Lost::charts);
            }
            return true;
        });
    } catch (const FormatError&) {
        lost.insert(Lost::charts);
    }
}

std::string without_tables(const std::string& f, const std::map<std::string, Table>& tables,
                           const std::string& sheet, int row) {
    const auto one = [&](const Table& t, const std::string& inside) -> std::string {
        Area2 a = t.area;
        std::set<std::string> rows;
        std::vector<int> cols;
        std::vector<std::string> parts;
        const auto clean = [](const std::string& s) {
            std::string out;
            for (size_t i = 0; i < s.size(); ++i) {
                i += s[i] == '\'' && i + 1 < s.size() ? 1 : 0;
                out += s[i];
            }
            return str::lower(str::trim(out));
        };
        const bool this_row = inside.starts_with("@");
        if (this_row) {
            rows.insert("#this row");
        }
        const auto bracket = [&](size_t i) {
            for (; i < inside.size() && inside[i] != '['; ++i) {
                i += inside[i] == '\'' ? 1 : 0;  // the next letter means only itself
            }
            return i < inside.size() ? i : inside.npos;
        };
        if (bracket(0) != inside.npos) {
            for (size_t i = bracket(0); i != inside.npos; i = bracket(i)) {
                size_t j = i + 1;
                for (; j < inside.size() && inside[j] != ']'; ++j) {
                    j += inside[j] == '\'' ? 1 : 0;
                }
                parts.push_back(inside.substr(i + 1, j - i - 1));
                i = j;
            }
        } else if (inside.size() > (this_row ? 1U : 0U)) {
            parts.push_back(inside.substr(this_row ? 1 : 0));
        }
        for (const std::string& raw : parts) {
            const std::string p = str::trim(raw).starts_with("#") ? str::lower(str::trim(raw)) : clean(raw);
            if (p.starts_with("#")) {
                rows.insert(p);
                continue;
            }
            std::string plain_name = p;
            std::replace_if(
                plain_name.begin(), plain_name.end(),
                [](char ch) { return ch == '\n' || ch == '\r' || ch == '\t'; }, ' ');
            const auto found = std::find(t.columns.begin(), t.columns.end(), plain_name);
            if (found == t.columns.end()) {
                return "#REF!";
            }
            cols.push_back(static_cast<int>(found - t.columns.begin()));
        }
        if (!cols.empty()) {
            const auto [low, high] = std::minmax_element(cols.begin(), cols.end());
            a.c2 = a.c1 + *high;
            a.c1 += *low;
        }
        const int first = a.r1 + t.head, last = a.r2 - t.totals;
        int top = first, end = last;
        if (rows.contains("#this row")) {
            top = end = row;
        } else if (rows.contains("#all")) {
            top = a.r1;
            end = a.r2;
        } else if (rows.contains("#headers")) {
            top = a.r1;
            end = rows.contains("#data") ? last : a.r1;
        } else if (rows.contains("#totals")) {
            if (t.totals == 0) {
                return "#REF!";
            }
            top = rows.contains("#data") ? first : a.r2;
            end = a.r2;
        }
        const char* fixed = rows.contains("#this row") ? "" : "$";
        std::string out = "$" + col_name(a.c1) + fixed + std::to_string(top + 1);
        if (top != end || a.c1 != a.c2) {
            out += ":$" + col_name(a.c2) + fixed + std::to_string(end + 1);
        }
        return t.sheet == sheet ? out : quote_sheet(t.sheet) + "!" + out;
    };

    std::string out;
    for (size_t i = 0; i < f.size();) {
        const char ch = f[i];
        if (ch == '"' || ch == '\'') {
            size_t j = i + 1;
            while (j < f.size() && (f[j] != ch || (j + 1 < f.size() && f[j + 1] == ch))) {
                j += f[j] == ch ? 2 : 1;
            }
            j = std::min(j + 1, f.size());
            out += f.substr(i, j - i);
            i = j;
            continue;
        }
        if (!name_letter(ch)) {
            out += ch;
            ++i;
            continue;
        }
        size_t j = i;
        while (j < f.size() && (name_letter(f[j]) || f[j] == '.' || (f[j] >= '0' && f[j] <= '9'))) {
            ++j;
        }
        const std::string name = f.substr(i, j - i);
        const bool after = i > 0 && (std::string_view(".!]$").find(f[i - 1]) != std::string_view::npos ||
                                     (f[i - 1] >= '0' && f[i - 1] <= '9'));
        std::string inside;
        size_t end = j;
        if (end < f.size() && f[end] == '[') {
            int depth = 0;
            for (; end < f.size(); ++end) {
                if (f[end] == '\'') {
                    ++end;
                } else if (f[end] == '[') {
                    ++depth;
                } else if (f[end] == ']' && --depth == 0) {
                    ++end;
                    break;
                }
            }
            end = std::min(end, f.size());
            inside = f.substr(j + 1, end - j > 1 ? end - j - 2 : 0);
        }
        const auto t = tables.find(str::lower(name));
        const bool free = !after && (end >= f.size() || (f[end] != '(' && f[end] != '!'));
        if (t != tables.end() && free) {
            out += one(t->second, inside);
            i = end;
        } else {
            out += name;
            i = j;
        }
    }
    return out;
}

LostSet load_xlsx(Workbook& book, const Package& p) {
    const std::string main = p.main_part();
    const auto root = main.empty() ? std::nullopt : p.xml(main);
    if (!root) {
        not_a_workbook();
    }
    const auto relations = p.relations(main);
    const auto part_of = [&](const char* type, const char* usual) {
        for (const auto& [id, r] : relations) {
            if (r.type == type && p.contains(r.target)) {
                return r.target;
            }
        }
        return join_part(folder_of(main), usual);
    };
    Styles styles(p, part_of("theme", "theme/theme1.xml"), part_of("styles", "styles.xml"));
    const auto strings = strings_in(p, part_of("sharedStrings", "sharedStrings.xml"));

    LostSet lost;
    for (const auto& [part, key] : {std::pair("xl/vbaProject.bin", Lost::macros),
                                    {"xl/pivotTables/", Lost::pivot},
                                    {"xl/media/", Lost::pictures},
                                    {"xl/slicers/", Lost::slicers},
                                    {"xl/externalLinks/", Lost::links},
                                    {"xl/activeX/", Lost::forms},
                                    {"xl/ctrlProps/", Lost::forms}}) {
        if (p.any(part)) {
            lost.insert(key);
        }
    }

    struct Tab {
        std::string name, part, state;
        int place = -1;  // among sheets with cells
    };
    std::vector<Tab> tabs;
    std::map<std::string, Table> tables;
    for (const Node* el : kids(root->child("s:sheets"), "s:sheet")) {
        const auto r = relations.find(el->get("r:id"));
        Tab tab{el->get("name"), r == relations.end() ? "" : r->second.target, el->get("state", "visible"),
                -1};
        const std::string type = r == relations.end() ? "" : r->second.type;
        if (type == "worksheet" || type.ends_with("acrosheet") ||
            (type.empty() && root->at("s:sheets")->kids.size() == 1)) {
            tab.place = 0;
            if (tab.part.empty()) {
                tab.part = "xl/worksheets/sheet1.xml";
            }
            for (const auto& [id, t] : p.relations(tab.part)) {
                if (t.type != "table") {
                    continue;
                }
                try {
                    const auto table = p.xml(t.target);
                    const auto area = table ? parse_range(table->get("ref")) : std::nullopt;
                    if (!area) {
                        continue;
                    }
                    Table out{tab.name,
                              *area,
                              table->number("headerRowCount", 1),
                              table->number("totalsRowCount"),
                              {}};
                    for (const Node* c : kids(table->child("s:tableColumns"), "s:tableColumn")) {
                        std::string name = str::lower(str::trim(
                            str::replace(str::replace(c->get("name"), "_x000a_", " "), "_x000A_", " ")));
                        out.columns.push_back(str::replace(
                            str::replace(str::replace(name, "_x000d_", " "), "_x000D_", " "), "\n", " "));
                    }
                    tables[str::lower(table->get("displayName", table->get("name").c_str()))] =
                        std::move(out);
                } catch (const FormatError&) {
                }
            }
        } else if (type == "chartsheet") {
            lost.insert(Lost::charts);
        }
        tabs.push_back(std::move(tab));
    }

    const Node* about = root->child("s:workbookPr");
    Context context{p, styles, strings, tables, about != nullptr && about->flag("date1904", false), lost, 0};
    std::vector<SheetPtr> sheets;
    for (Tab& tab : tabs) {
        if (tab.place < 0) {
            continue;
        }
        tab.place = static_cast<int>(sheets.size());
        auto s = std::make_shared<Sheet>(
            tab.name.empty() ? str::say("Sheet%d", static_cast<int>(sheets.size()) + 1) : tab.name);
        s->keep["state"] = tab.state;
        SheetReader(context, *s, tab.part).read();
        sheets.push_back(std::move(s));
    }
    if (sheets.empty()) {
        no_sheets();
    }
    book.sheets = std::move(sheets);
    book.active = 0;
    if (const Node* view = root->at("s:bookViews/s:workbookView")) {
        const int n = view->number("activeTab");
        if (n >= 0 && n < static_cast<int>(tabs.size()) && tabs[static_cast<size_t>(n)].place >= 0) {
            book.active = tabs[static_cast<size_t>(n)].place;
        }
    }
    book.names.clear();
    book.labels.clear();
    book.parts.clear();
    if (!styles.normal_font.empty()) {
        book.parts["font"] = styles.normal_font;
    }
    for (const bool local : {false, true}) {  // names of one sheet are used if there is no other one
        for (const Node* d : kids(root->child("s:definedNames"), "s:definedName")) {
            const std::string name = d->get("name");
            std::string target = str::trim(d->all_text());
            if (target.empty() || (d->find("localSheetId") != nullptr) != local) {
                continue;
            }
            if (name.starts_with("_xlnm")) {
                const int n = d->number("localSheetId", -1);
                if ((name == "_xlnm.Print_Area" || name == "_xlnm.Print_Titles") && n >= 0 &&
                    n < static_cast<int>(tabs.size()) && tabs[static_cast<size_t>(n)].place >= 0) {
                    book.sheets[static_cast<size_t>(tabs[static_cast<size_t>(n)].place)]->keep[name] =
                        "=" + target;
                }
                continue;
            }
            if (!d->flag("hidden", false) && !book.names.contains(str::lower(name))) {
                add_name(book, name,
                         tables.empty() ? "=" + target : without_tables("=" + target, tables, "", 0));
            }
        }
    }
    return lost;
}

}  // namespace dornix::sheetio
