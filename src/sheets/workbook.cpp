#include "workbook.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <set>
#include <tuple>
#include <unordered_set>

#include "engine.h"
#include "i18n.h"
#include "numfmt.h"
#include "sheetio.h"
#include "str.h"
#include "unicode.h"

namespace dornix {

const std::vector<std::string> kColors = {"red",  "green",   "blue", "yellow",
                                          "cyan", "magenta", "gray", "white"};
const std::vector<std::string> kChartKinds = {"column", "bar", "line", "area", "pie"};

namespace {

struct StyleHash {
    size_t operator()(const CellStyle& s) const {
        const std::hash<std::string> h;
        size_t out = h(s.fmt) * 31 + h(s.align);
        out = out * 31 + h(s.color);
        out = out * 31 + h(s.fill);
        out ^= std::hash<const void*>{}(s.extra);
        return out * 64 + (s.bold ? 1 : 0) + (s.italic ? 2 : 0) + (s.underline ? 4 : 0) + (s.wrap ? 8 : 0) +
               (s.border ? 16 : 0);
    }
};

[[noreturn]] void no_room() {
    throw FormatError(_s("There is no more room on the sheet"));
}

bool has_value(const Cell* cell) {
    return cell != nullptr && !cell->v.empty();
}

StylePtr column_style(const Sheet& s, int c) {
    const auto found = s.col_styles.find(c);
    return found == s.col_styles.end() ? plain() : found->second;
}

Cell moved(Cell cell, int dr, int dc) {
    if (cell.is_formula() && (dr != 0 || dc != 0)) {
        cell.v = shift(cell.v.text(), dr, dc);
    }
    return cell;
}

bool begins_formula(const Value& v) {
    return v.is_text() && v.text().starts_with('=');
}

// ---------------------------------------------------------------- continuing a row of cells
std::vector<std::vector<std::string>> name_lists() {
    return {str::words(_s("Monday Tuesday Wednesday Thursday Friday Saturday Sunday")),
            str::words(_s("Mo Tu We Th Fr Sa Su")),
            str::words(
                _s("January February March April May June July August September October November December"))};
}

struct Numbered {  // "Item 07 b"
    std::string before, digits, after;
};
std::optional<Numbered> numbered(const std::string& s) {
    size_t end = s.size();
    while (end > 0 && !str::is_digits(s.substr(end - 1, 1))) {
        --end;
    }
    size_t begin = end;
    while (begin > 0 && str::is_digits(s.substr(begin - 1, 1))) {
        --begin;
    }
    if (begin == end || end - begin > 15) {
        return std::nullopt;
    }
    return Numbered{s.substr(0, begin), s.substr(begin, end - begin), s.substr(end)};
}

using Next = std::function<Value(int)>;

Next numbers_after(const std::vector<Cell>& seed, const std::vector<double>& v) {
    const int n = static_cast<int>(v.size());
    const bool date = numfmt::is_date_code(seed[0].style->fmt);
    const double first = v[0];
    if (n == 1) {
        if (!date || first < 1) {
            return nullptr;
        }
        return [first](int i) { return Value(first + i); };
    }
    if (date && n == 2 && v[1] - first >= 28 && v[1] - first <= 31) {  // 31.01, 28.02: month by month
        const auto a = numfmt::from_serial(first), b = numfmt::from_serial(v[1]);
        if (a && b && a->date.day == b->date.day) {
            return [d = a->date](int i) { return Value(numfmt::to_serial(dates::add_months(d, i))); };
        }
    }
    const double step = (v.back() - first) / (n - 1);
    return [first, step](int i) { return Value(str::to_double(str::format("%.14g", first + step * i))); };
}

Next names_after(const std::vector<std::string>& v) {
    for (const auto& names : name_lists()) {
        std::vector<int> at;
        for (const std::string& s : v) {
            const auto found =
                std::find_if(names.begin(), names.end(), [&](const auto& x) { return str::same(x, s); });
            if (found == names.end()) {
                break;
            }
            at.push_back(static_cast<int>(found - names.begin()));
        }
        if (at.size() != v.size()) {
            continue;
        }
        const int step = at.size() > 1 ? at[1] - at[0] : 1;
        const bool big = v[0] == str::upper(v[0]) && str::length(v[0]) > 1;
        const bool small = v[0] == str::lower(v[0]);
        return [names, step, big, small, first = at[0]](int i) {
            const int n = static_cast<int>(names.size());
            const std::string& s = names[static_cast<size_t>((((first + step * i) % n) + n) % n)];
            return Value(big ? str::upper(s) : small ? str::lower(s) : s);
        };
    }
    std::vector<Numbered> parts;
    for (const std::string& s : v) {
        const auto p = numbered(s);
        if (!p || (!parts.empty() && (p->before != parts[0].before || p->after != parts[0].after))) {
            return nullptr;
        }
        parts.push_back(*p);
    }
    const long long first = str::to_int(parts[0].digits);
    const long long step = parts.size() > 1 ? str::to_int(parts[1].digits) - first : 1;
    return [first, step, p = parts[0]](int i) {
        const std::string n = std::to_string(std::abs(first + step * i));
        return Value(p.before + str::zfill(n, p.digits[0] == '0' ? p.digits.size() : 1) + p.after);
    };
}

// What continues the cells, or null: copy them.
Next series_after(const std::vector<Cell>& seed) {
    std::vector<double> numbers;
    std::vector<std::string> texts;
    for (const Cell& c : seed) {
        if (c.is_formula()) {
            return nullptr;
        }
        if (c.v.is_number()) {
            numbers.push_back(c.v.number());
        } else if (c.v.is_text()) {
            texts.push_back(c.v.text());
        }
    }
    return seed.empty()                    ? nullptr
           : numbers.size() == seed.size() ? numbers_after(seed, numbers)
           : texts.size() == seed.size()   ? names_after(texts)
                                           : nullptr;
}

}  // namespace

// ==================================================================== styles and sheets
StylePtr plain() {
    static const StylePtr style = intern(CellStyle{});
    return style;
}

StylePtr intern(const CellStyle& style) {
    static std::unordered_set<CellStyle, StyleHash> all;
    return &*all.insert(style).first;
}

std::pair<int, int> Sheet::size() const {
    if (!size_) {
        int h = 0, w = 0;
        for (const auto& [p, cell] : cells) {
            h = std::max(h, p.r + 1);
            w = std::max(w, p.c + 1);
        }
        size_ = {h, w};
    }
    return *size_;
}

int Sheet::width(int col) const {
    if (hidden_cols.contains(col)) {
        return 0;
    }
    const auto found = widths.find(col);
    return found == widths.end() ? kDefaultWidth : found->second;
}

StylePtr Sheet::style(int row, int col) const {
    const Cell* found = cell(row, col);
    return found != nullptr ? found->style : column_style(*this, col);
}

Area2 Sheet::selection() const {
    const Place p = anchor.value_or(Place{r, c});
    return {std::min(p.r, r), std::min(p.c, c), std::max(p.r, r), std::max(p.c, c)};
}

const Area2* Sheet::merged(int row, int col) const {
    for (const Area2& m : merges) {
        if (m.contains(row, col)) {
            return &m;
        }
    }
    return nullptr;
}

// ==================================================================== the workbook
Workbook::Workbook() : engine_(std::make_unique<Engine>(*this)) {
    sheets.push_back(std::make_shared<Sheet>(str::say("Sheet%d", 1)));
}
Workbook::~Workbook() = default;

SheetPtr Workbook::find(const std::string& name) const {
    for (const SheetPtr& s : sheets) {
        if (s->name == name || str::same(s->name, name)) {
            return s;
        }
    }
    return nullptr;
}

SheetPtr Workbook::pointer(const Sheet& s) const {
    for (const SheetPtr& p : sheets) {
        if (p.get() == &s) {
            return p;
        }
    }
    return nullptr;
}

bool Workbook::is_empty() const {
    return std::all_of(sheets.begin(), sheets.end(),
                       [](const SheetPtr& s) { return s->cells.empty() && s->charts.empty(); });
}

History::Spot Workbook::spot() const {
    const Sheet& s = sheet();
    const Place a = s.anchor.value_or(Place{-1, -1});
    return {active, s.r, s.c, a.r, a.c};
}

void Workbook::go(const Spot& spot) {
    active = std::clamp(spot[0], 0, static_cast<int>(sheets.size()) - 1);
    Sheet& s = sheet();
    s.r = spot[1];
    s.c = spot[2];
    s.anchor = spot[3] < 0 ? std::nullopt : std::optional(Place{spot[3], spot[4]});
}

void Workbook::changed() {
    engine_->clear();
    for (const SheetPtr& s : sheets) {
        s->forget_size();
    }
}

// ---------------------------------------------------------------- files
void Workbook::load(ByteView data, const std::string& ext) {
    sheetio::load(*this, data, ext);
    if (sheets.empty()) {
        throw FormatError(_s("There are no sheets in the file"));
    }
    active = std::clamp(active, 0, static_cast<int>(sheets.size()) - 1);
    changed();
}

Bytes Workbook::dump(const std::string& ext) {
    return sheetio::dump(*this, ext);
}

std::string Workbook::losses(const std::string& ext) const {
    if (ext == ".csv" || ext == ".tsv") {
        const Sheet& s = sheet();
        if (sheets.size() > 1) {
            return str::say("This format keeps only the values of one sheet: \"%s\".", s.name);
        }
        const bool rich = std::any_of(s.cells.begin(), s.cells.end(), [](const auto& item) {
            const CellStyle& look = *item.second.style;
            return item.second.is_formula() || look.bold || look.italic || look.underline ||
                   !look.color.empty() || !look.fill.empty();
        });
        if (rich || !s.charts.empty()) {
            return _s("This format keeps only values, without formulas, colors and charts.");
        }
    }
    if (ext == ".ods" &&
        std::any_of(sheets.begin(), sheets.end(), [](const auto& s) { return !s->charts.empty(); })) {
        return _s("Charts are not written to ODS.");
    }
    return "";
}

// ==================================================================== values
Value Workbook::value(const Sheet& s, int r, int c) const {
    return engine_->value(s, r, c);
}

Workbook::Look Workbook::shown(const Sheet& s, int r, int c, int width) const {
    const Cell* cell = s.cell(r, c);
    if (!has_value(cell)) {
        return {};
    }
    const Value v = engine_->value(s, r, c);
    if (v.is_error()) {
        return {code(v.error()), "red", v};
    }
    auto [text, color] = numfmt::show(v, cell->style->fmt, width);
    return {std::move(text), std::move(color), v};
}

const Names& Workbook::local_names() const {
    static const Names none;
    return local_functions ? local_function_names(language()) : none;
}

bool Workbook::comma() const {
    return local_functions && numfmt::decimal_mark() == ',';
}

std::string Workbook::show_formula(const std::string& text) const {
    return localize(text, local_names(), comma());
}

std::string Workbook::source(const Sheet& s, int r, int c) const {
    const Cell* cell = s.cell(r, c);
    if (!has_value(cell)) {
        return "";
    }
    const Value& v = cell->v;
    if (cell->is_formula()) {
        return show_formula(v.text());
    }
    if (v.is_error()) {
        return code(v.error());
    }
    if (v.is_bool()) {
        return numfmt::bool_text(v.boolean());
    }
    if (v.is_text()) {  // what would be read as something else gets an apostrophe, as in Excel
        const std::string& t = v.text();
        const bool other =
            cell->text || t.starts_with('=') || t.starts_with('\'') || !(numfmt::parse_input(t).value == v);
        return other ? "'" + t : t;
    }
    const std::string& fmt = cell->style->fmt;
    const double n = v.number();
    if (numfmt::is_date_code(fmt) && !str::contains(fmt, "[")) {
        const auto d = numfmt::from_serial(n);
        if (!d) {
            return numfmt::precise(n);
        }
        const std::string clock = dates::format(*d, d->time.second != 0 ? "%H:%M:%S" : "%H:%M");
        return n > 0 && n < 1 ? clock : dates::show(d->date) + (n == std::floor(n) ? "" : " " + clock);
    }
    if (str::contains(fmt, "%")) {
        return numfmt::precise(str::to_double(str::format("%.13g", n * 100))) + "%";
    }
    return numfmt::precise(n);
}

std::string Workbook::read_formula(const std::string& text) const {
    std::string out = delocalize(str::trim(text), english_function_names(), comma());
    const auto count = [&](char ch) { return std::count(out.begin(), out.end(), ch); };
    const auto opened = count('(') - count(')');
    if (opened > 0 && count('"') % 2 == 0) {  // =SUM(A1:A5 - Excel adds the bracket too
        const std::string closed = out + std::string(static_cast<size_t>(opened), ')');
        try {
            parse(closed);
            return closed;
        } catch (const FormulaError&) {
            // the error of what was typed is the one to show
        }
    }
    parse(out);
    return out;
}

// =TODAY() is shown as a date, a sum of money as money.
std::string Workbook::likely_format(const Node& node, const Sheet& s) const {
    const auto kid = [&](size_t i) { return node.kids[i] ? likely_format(*node.kids[i], s) : ""; };
    const auto one_of = [&](std::initializer_list<const char*> names) {
        return std::any_of(names.begin(), names.end(), [&](const char* n) { return node.text == n; });
    };
    switch (node.kind) {
        case Node::cell:
        case Node::range: {
            const SheetPtr other = node.sheet ? find(*node.sheet) : nullptr;
            return node.sheet && !other ? "" : (other ? *other : s).style(node.area.r1, node.area.c1)->fmt;
        }
        case Node::bin: {
            if (!one_of({"+", "-", "*", "/"})) {
                return "";
            }
            const std::string a = kid(0), b = kid(1);
            if (node.text == "-" && numfmt::is_date_code(a) && numfmt::is_date_code(b)) {
                return str::contains(a, "h") ? "[h]:mm" : "";
            }
            if (one_of({"+", "-"})) {
                return a.empty() ? b : a;
            }
            const auto money = [](const std::string& f) {
                return str::contains(f, "\"") && !numfmt::is_date_code(f);
            };
            return money(a) == money(b) ? "" : money(a) ? a : b;
        }
        case Node::neg:
            return kid(0);
        case Node::call:
            if (one_of({"TODAY", "DATE", "EDATE", "EOMONTH", "WORKDAY", "DATEVALUE"})) {
                return dates::date_code();
            }
            if (node.text == "NOW") {
                return dates::date_code() + " hh:mm";
            }
            if (one_of({"TIME", "TIMEVALUE"})) {
                return "hh:mm";
            }
            if (one_of({"PMT", "PV", "FV", "IPMT", "PPMT", "NPV", "SLN", "DDB", "SYD"})) {
                return numfmt::currency_code();
            }
            if (one_of({"IRR", "RATE", "XIRR", "EFFECT"})) {
                return "0.00%";
            }
            if (one_of({"SUM", "MIN", "MAX", "AVERAGE", "MEDIAN", "SUMIFS", "ROUND"}) && !node.kids.empty()) {
                return kid(0);
            }
            return node.text == "SUBTOTAL" && node.kids.size() > 1 ? kid(1) : "";
        default:
            return "";
    }
}

Cell Workbook::typed(const std::string& text, StylePtr style, const Sheet& s) const {
    if (style->fmt == "@" && !text.starts_with('=')) {
        return {text.empty() ? Value() : Value(text), style, false};
    }
    if (text.starts_with('=') && text.size() > 1) {
        const std::string f = read_formula(text);
        if (style->fmt.empty()) {
            if (const std::string fmt = likely_format(*parse(f), s); !fmt.empty()) {
                style = restyled(style, [&](CellStyle& x) { x.fmt = fmt; });
            }
        }
        return {f, style, false};
    }
    auto [v, fmt] = numfmt::parse_input(text);
    const std::string& old = style->fmt;
    if (!fmt.empty() &&
        (old.empty() || old == "General" || numfmt::is_date_code(fmt) != numfmt::is_date_code(old))) {
        style = restyled(style, [&](CellStyle& x) { x.fmt = fmt; });
    } else if (v.is_number() && fmt.empty() && old.ends_with('%') && !str::contains(text, "%")) {
        v = str::to_double(str::format("%.15g", v.number() / 100));  // 15 typed into a percent cell is 15%
    }
    const bool is_text = begins_formula(v);
    return {std::move(v), style, is_text};
}

// ==================================================================== changing cells
void Workbook::set(Sheet& s, int r, int c, std::optional<Cell> cell) {
    if (cell && cell->v.empty() && cell->style == column_style(s, c)) {
        cell.reset();
    }
    put(s.cells, {r, c}, std::move(cell));
}

void Workbook::type_in(Sheet& s, int r, int c, const std::string& text) {
    set(s, r, c, typed(text, s.style(r, c), s));
}

void Workbook::clear_range(Sheet& s, const Area2& a, bool values, bool styles) {
    for (const Place& p : filled(s, a)) {
        const Cell old = s.cells.at(p);
        set(s, p.r, p.c, Cell{values ? Value() : old.v, styles ? plain() : old.style, old.text && !values});
        if (values) {
            put(s.notes, p, std::nullopt);
        }
    }
    if (styles && a.r1 == 0 && a.r2 == kMaxRows - 1) {
        std::vector<int> columns;
        for (const auto& [c, style] : s.col_styles) {
            if (c >= a.c1 && c <= a.c2) {
                columns.push_back(c);
            }
        }
        for (const int c : columns) {
            put(s.col_styles, c, std::nullopt);
        }
    }
}

std::vector<Place> Workbook::filled(const Sheet& s, const Area2& a) const {
    std::vector<Place> out;
    if (static_cast<double>(a.height()) * a.width() < static_cast<double>(s.cells.size())) {
        for (int r = a.r1; r <= a.r2; ++r) {
            for (int c = a.c1; c <= a.c2; ++c) {
                if (s.cells.contains({r, c})) {
                    out.push_back({r, c});
                }
            }
        }
        return out;
    }
    for (const auto& [p, cell] : s.cells) {
        if (a.contains(p.r, p.c)) {
            out.push_back(p);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

Area2 Workbook::used(const Sheet& s, const Area2& a) const {
    const auto [h, w] = s.size();
    return {a.r1, a.c1, std::max(a.r1, std::min(a.r2, h - 1)), std::max(a.c1, std::min(a.c2, w - 1))};
}

void Workbook::restyle(Sheet& s, const Area2& a, const std::function<void(CellStyle&)>& change) {
    const auto one = [&](int r, int c) {
        const Cell* old = s.cell(r, c);
        Cell cell = old != nullptr ? *old : Cell{Value(), column_style(s, c), false};
        cell.style = restyled(cell.style, change);
        set(s, r, c, std::move(cell));
    };
    const int w = s.size().second;
    if (a.r1 == 0 && a.r2 == kMaxRows - 1) {  // a whole column gets a style of its own
        const int last = std::min(a.c2, std::max(w, a.c1) + 50);
        const auto places = filled(s, a);
        for (int c = a.c1; c <= last; ++c) {
            put(s.col_styles, c, restyled(column_style(s, c), change));
        }
        for (const Place& p : places) {
            one(p.r, p.c);
        }
        return;
    }
    const int last = a.c2 == kMaxCols - 1 ? std::max(w - 1, a.c1) : a.c2;
    for (int r = a.r1; r <= a.r2; ++r) {
        for (int c = a.c1; c <= last; ++c) {
            one(r, c);
        }
    }
}

void Workbook::set_width(Sheet& s, int c, int width) {
    put(s.widths, c, width == kDefaultWidth ? std::nullopt : std::optional(width));
}

void Workbook::fit_width(Sheet& s, int c) {
    int w = 0;
    for (const auto& [p, cell] : s.cells) {
        if (p.c == c && s.merged(p.r, c) == nullptr) {
            w = std::max(w, str::width(shown(s, p.r, c).text));
        }
    }
    set_width(s, c, w != 0 ? std::clamp(w + 1, 4, 60) : kDefaultWidth);
}

// ---------------------------------------------------------------- rows and columns
void Workbook::rewrite_all(const std::function<std::string(const std::string&, const std::string&)>& change) {
    for (const SheetPtr& s : sheets) {
        std::vector<std::pair<Place, Cell>> now;
        for (const auto& [p, cell] : s->cells) {
            if (cell.is_formula()) {
                std::string f = change(cell.v.text(), s->name);
                if (f != cell.v.text()) {
                    now.emplace_back(p, Cell{std::move(f), cell.style, false});
                }
            }
        }
        for (auto& [p, cell] : now) {
            put(s->cells, p, std::move(cell));
        }
        auto charts = s->charts;
        for (Chart& chart : charts) {
            for (Series& q : chart.series) {
                for (std::string* t : {&q.name, &q.cats, &q.vals}) {
                    if (t->starts_with('=')) {
                        *t = change(*t, s->name);
                    }
                }
            }
        }
        if (charts != s->charts) {
            assign(s->charts, std::move(charts));
        }
        for (const char* key : {"_xlnm.Print_Area", "_xlnm.Print_Titles"}) {
            if (const auto kept = s->keep.find(key); kept != s->keep.end()) {
                put(s->keep, std::string(key), change(kept->second, s->name));
            }
        }
    }
    const auto all = names;
    for (const auto& [name, target] : all) {
        put(names, name, change(target, ""));
    }
}

void Workbook::insert(Sheet& s, bool rows, int at, int n) {
    const auto [h, w] = s.size();
    if (n > 0 && (rows ? h : w) + n > (rows ? kMaxRows : kMaxCols)) {
        no_room();
    }
    const auto now = [&](int i) { return i < at ? i : n < 0 && i < at - n ? -1 : i + n; };  // -1: deleted
    const auto place = [&](Place p) {
        (rows ? p.r : p.c) = now(rows ? p.r : p.c);
        return p;
    };
    const auto lines = [&](const auto& map) {
        std::remove_cvref_t<decltype(map)> out;
        for (const auto& [i, v] : map) {
            if (now(i) >= 0) {
                out.emplace(now(i), v);
            }
        }
        return out;
    };
    const auto hidden = [&](const std::set<int>& all) {
        std::set<int> out;
        for (const int i : all) {
            if (now(i) >= 0) {
                out.insert(now(i));
            }
        }
        return out;
    };
    const auto area = [&](Area2 a) -> std::optional<Area2> {
        const auto ends = rows ? slide(a.r1, a.r2, at, n) : slide(a.c1, a.c2, at, n);
        if (!ends) {
            return std::nullopt;
        }
        std::tie(rows ? a.r1 : a.c1, rows ? a.r2 : a.c2) = *ends;
        return a;
    };

    Cells cells;
    for (const auto& [p, cell] : s.cells) {
        const Place q = place(p);
        if (q.r >= 0 && q.c >= 0) {
            cells.emplace(q, cell);
        }
        if (n > 0 && n <= 1000 && (rows ? p.r : p.c) == at - 1 && cell.style != plain()) {
            for (int i = at; i < at + n; ++i) {  // new lines look like the one before
                cells.emplace(rows ? Place{i, p.c} : Place{p.r, i}, Cell{Value(), cell.style, false});
            }
        }
    }
    assign(s.cells, std::move(cells));
    std::map<Place, std::string> notes;
    for (const auto& [p, text] : s.notes) {
        if (const Place q = place(p); q.r >= 0 && q.c >= 0) {
            notes.emplace(q, text);
        }
    }
    assign(s.notes, std::move(notes));
    if (rows) {
        assign(s.hidden_rows, hidden(s.hidden_rows));
        if (const auto kept = s.keep.find("heights"); kept != s.keep.end()) {
            std::string heights;
            for (const std::string& item : str::words(kept->second)) {
                const int r = now(static_cast<int>(str::to_int(item.substr(0, item.find(':')))));
                heights +=
                    r < 0 ? "" : std::to_string(r) + item.substr(std::min(item.find(':'), item.size())) + " ";
            }
            put(s.keep, std::string("heights"), heights);
        }
    } else {
        assign(s.widths, lines(s.widths));
        assign(s.col_styles, lines(s.col_styles));
        assign(s.hidden_cols, hidden(s.hidden_cols));
    }
    std::vector<Area2> merges;
    for (const Area2& m : s.merges) {
        if (const auto a = area(m); a && !a->single()) {
            merges.push_back(*a);
        }
    }
    assign(s.merges, std::move(merges));
    if (s.filter) {
        std::optional<AutoFilter> filter;
        if (const auto a = area(s.filter->area)) {
            filter = AutoFilter{*a, {}};
            for (const auto& [c, condition] : s.filter->conditions) {
                if (rows || now(c) >= 0) {
                    filter->conditions.emplace_back(rows ? c : now(c), condition);
                }
            }
        }
        assign(s.filter, std::move(filter));
    }
    rewrite_all([&, name = s.name](const std::string& f, const std::string& home) {
        return insert_lines(f, home, name, rows, at, n);
    });
}

// ---------------------------------------------------------------- copying
Block Workbook::copy_block(const SheetPtr& s, const Area2& a) const {
    Block out{s, used(*s, a), {}, {}, {}};
    for (int r = out.area.r1; r <= out.area.r2; ++r) {
        if (s->hidden_rows.contains(r)) {
            continue;
        }
        out.from.push_back({r, out.area.c1});
        auto& cells = out.cells.emplace_back();
        auto& values = out.values.emplace_back();
        for (int c = out.area.c1; c <= out.area.c2; ++c) {
            const Cell* cell = s->cell(r, c);
            cells.push_back(cell != nullptr ? *cell : Cell{Value(), column_style(*s, c), false});
            values.push_back(value(*s, r, c));
        }
    }
    return out;
}

Area2 Workbook::paste_block(Sheet& s, int r, int c, const Block& block, const std::optional<Area2>& area,
                            Paste what) {
    if (block.cells.empty()) {
        return {r, c, r, c};
    }
    const int h = static_cast<int>(block.cells.size()), w = static_cast<int>(block.cells[0].size());
    const bool turn = what == Paste::turn;
    const int high = turn ? w : h, wide_ = turn ? h : w;
    int times_r = 1, times_c = 1;
    if (area && area->height() % high == 0 && area->width() % wide_ == 0 && area->height() < kMaxRows &&
        area->width() < kMaxCols) {  // one row pasted into twenty selected ones fills them all
        times_r = area->height() / high;
        times_c = area->width() / wide_;
    }
    if (static_cast<long long>(r) + static_cast<long long>(high) * times_r > kMaxRows ||
        static_cast<long long>(c) + static_cast<long long>(wide_) * times_c > kMaxCols) {
        no_room();
    }
    for (int k = 0; k < times_r * times_c; ++k) {
        const int r0 = r + k / times_c * high, c0 = c + k % times_c * wide_;
        for (int i = 0; i < h; ++i) {
            for (int j = 0; j < w; ++j) {
                const int to_r = r0 + (turn ? j : i), to_c = c0 + (turn ? i : j);
                Cell cell = block.cells[static_cast<size_t>(i)][static_cast<size_t>(j)];
                if (what == Paste::values) {
                    StylePtr old = s.style(to_r, to_c);
                    if (old->fmt.empty() && !cell.style->fmt.empty()) {
                        old = restyled(old, [&](CellStyle& x) { x.fmt = cell.style->fmt; });
                    }
                    const Value& v = block.values[static_cast<size_t>(i)][static_cast<size_t>(j)];
                    cell = Cell{v, old, begins_formula(v)};
                } else if (what == Paste::styles) {
                    const Cell* old = s.cell(to_r, to_c);
                    const StylePtr style = cell.style;
                    cell = old != nullptr ? *old : Cell{};
                    cell.style = style;
                } else {
                    const Place from = block.from[static_cast<size_t>(i)];
                    cell = moved(std::move(cell), to_r - from.r, to_c - from.c - j);
                }
                set(s, to_r, to_c, std::move(cell));
            }
        }
    }
    return {r, c, r + high * times_r - 1, c + wide_ * times_c - 1};
}

Area2 Workbook::move(const SheetPtr& s, const Area2& area, const SheetPtr& target, int r, int c) {
    const Area2 a = used(*s, area);
    const int dr = r - a.r1, dc = c - a.c1;
    if (a.r2 + dr >= kMaxRows || a.c2 + dc >= kMaxCols) {
        no_room();
    }
    Cells block;
    for (const Place& p : filled(*s, a)) {
        block.emplace(p, s->cells.at(p));
    }
    std::vector<std::pair<Place, std::string>> notes;
    for (const auto& [p, text] : s->notes) {
        if (a.contains(p.r, p.c)) {
            notes.emplace_back(p, text);
        }
    }
    for (const auto& [p, cell] : block) {
        put(s->cells, p, std::nullopt);
    }
    for (const auto& [p, text] : notes) {
        put(s->notes, p, std::nullopt);
    }
    for (int i = a.r1; i <= a.r2; ++i) {
        for (int j = a.c1; j <= a.c2; ++j) {
            const auto found = block.find({i, j});
            put(target->cells, {i + dr, j + dc},
                found == block.end() ? std::nullopt : std::optional(found->second));
        }
    }
    for (const auto& [p, text] : notes) {
        put(target->notes, {p.r + dr, p.c + dc}, text);
    }
    if (target == s) {
        rewrite_all([&, name = s->name](const std::string& f, const std::string& home) {
            return move_block(f, home, name, a, dr, dc);
        });
    }
    return {a.r1 + dr, a.c1 + dc, a.r2 + dr, a.c2 + dc};
}

Area2 Workbook::paste_text(Sheet& s, int r, int c, const std::string& text) {
    auto lines = str::split(str::replace(text, "\r\n", "\n"), '\n');
    if (lines.size() > 1 && lines.back().empty()) {
        lines.pop_back();
    }
    lines.resize(std::min(lines.size(), static_cast<size_t>(kMaxRows - r)));
    size_t width = 1;
    for (size_t i = 0; i < lines.size(); ++i) {
        auto texts = str::split(lines[i], '\t');
        texts.resize(std::min(texts.size(), static_cast<size_t>(kMaxCols - c)));
        width = std::max(width, texts.size());
        for (size_t j = 0; j < texts.size(); ++j) {
            const int row = r + static_cast<int>(i), col = c + static_cast<int>(j);
            const StylePtr style = s.style(row, col);
            Cell cell;
            try {
                cell = typed(texts[j], style, s);
            } catch (const FormulaError&) {
                cell = Cell{texts[j], style, true};
            }
            set(s, row, col, std::move(cell));
        }
    }
    return {r, c, r + static_cast<int>(lines.size()) - 1, c + static_cast<int>(width) - 1};
}

// Continue what the selection begins with: 1, 2 -> 3, 4; Monday -> Tuesday; formulas move.
void Workbook::fill(Sheet& s, const Area2& a, bool down, bool repeat) {
    const int count = down ? a.height() : a.width();
    for (int line = down ? a.c1 : a.r1; line <= (down ? a.c2 : a.r2); ++line) {
        const auto place = [&](int i) { return down ? Place{a.r1 + i, line} : Place{line, a.c1 + i}; };
        int n = count;
        while (n > 1 && !has_value(s.cell(place(n - 1).r, place(n - 1).c))) {
            --n;
        }
        if (n == count) {
            n = 1;  // everything is filled: repeat the first cell, as Ctrl+D does
        }
        std::vector<Cell> seed;
        for (int i = 0; i < n; ++i) {
            const Cell* cell = s.cell(place(i).r, place(i).c);
            seed.push_back(cell != nullptr ? *cell : Cell{});
        }
        const Next next = repeat ? nullptr : series_after(seed);
        for (int i = n; i < count; ++i) {
            const Place to = place(i), from = place(i % n);
            Cell cell = seed[static_cast<size_t>(i % n)];
            if (next) {
                cell.v = next(i);
            } else {
                cell = moved(std::move(cell), to.r - from.r, to.c - from.c);
            }
            set(s, to.r, to.c, std::move(cell));
        }
    }
}

// ==================================================================== tables
Area2 Workbook::region(const Sheet& s, int r, int c) const {
    const auto full = [&](int r1, int c1, int r2, int c2) {
        for (int i = r1; i <= r2; ++i) {
            for (int j = c1; j <= c2; ++j) {
                if (has_value(s.cell(i, j))) {
                    return true;
                }
            }
        }
        return false;
    };
    const auto [h, w] = s.size();
    Area2 a{r, c, r, c};
    for (bool grown = true; grown;) {
        grown = false;
        if (a.r1 > 0 && full(a.r1 - 1, std::max(0, a.c1 - 1), a.r1 - 1, a.c2 + 1)) {
            --a.r1;
            grown = true;
        }
        if (a.r2 < h - 1 && full(a.r2 + 1, std::max(0, a.c1 - 1), a.r2 + 1, a.c2 + 1)) {
            ++a.r2;
            grown = true;
        }
        if (a.c1 > 0 && full(a.r1, a.c1 - 1, a.r2, a.c1 - 1)) {
            --a.c1;
            grown = true;
        }
        if (a.c2 < w - 1 && full(a.r1, a.c2 + 1, a.r2, a.c2 + 1)) {
            ++a.c2;
            grown = true;
        }
    }
    return a;
}

Area2 Workbook::table_at(const Sheet& s) const {
    const Area2 a = s.selection();
    return a.single() ? region(s, s.r, s.c) : used(s, a);
}

// Is the first row a row of names? Texts above numbers, or texts in another style.
bool Workbook::has_heads(const Sheet& s, const Area2& a) const {
    if (a.r1 == a.r2) {
        return false;
    }
    bool any = false, below = false;
    for (int c = a.c1; c <= a.c2; ++c) {
        const Value first = value(s, a.r1, c), second = value(s, a.r1 + 1, c);
        if (!first.empty() && !first.is_text()) {
            return false;
        }
        any = any || !first.blank();
        below = below || (!second.empty() && !second.is_text());
    }
    return any && (below || (s.style(a.r1, a.c1)->bold && !s.style(a.r1 + 1, a.c1)->bold) ||
                   (s.filter && s.filter->area.r1 == a.r1 && s.filter->area.c1 == a.c1));
}

void Workbook::sort(Sheet& s, const Area2& a, const std::vector<std::pair<int, bool>>& keys, bool heads) {
    const int first = a.r1 + (heads ? 1 : 0);
    std::vector<int> rows;
    for (int r = first; r <= a.r2; ++r) {
        rows.push_back(r);
    }
    for (auto k = keys.rbegin(); k != keys.rend(); ++k) {
        std::vector<std::pair<Order, int>> full;
        std::vector<int> empty;  // go last, as in Excel
        for (const int r : rows) {
            const Value v = value(s, r, k->first);
            if (v.blank()) {
                empty.push_back(r);
            } else {
                full.emplace_back(v.is_error() ? Order{3, 0, ""} : order(v), r);
            }
        }
        std::stable_sort(full.begin(), full.end(), [down = k->second](const auto& x, const auto& y) {
            return down ? y.first < x.first : x.first < y.first;
        });
        rows.clear();
        for (const auto& [key, r] : full) {
            rows.push_back(r);
        }
        rows.insert(rows.end(), empty.begin(), empty.end());
    }
    const Area2 body{first, a.c1, a.r2, a.c2};
    Cells old;
    for (const Place& p : filled(s, body)) {
        old.emplace(p, s.cells.at(p));
    }
    std::map<Place, std::string> notes;
    for (const auto& [p, text] : s.notes) {
        if (body.contains(p.r, p.c)) {
            notes.emplace(p, text);
        }
    }
    for (const auto& [p, text] : notes) {
        put(s.notes, p, std::nullopt);
    }
    for (size_t i = 0; i < rows.size(); ++i) {
        const int r = first + static_cast<int>(i);
        for (int c = a.c1; c <= a.c2; ++c) {
            const Place from{rows[i], c};
            const auto found = old.find(from);
            set(s, r, c,
                found == old.end() ? std::nullopt : std::optional(moved(found->second, r - from.r, 0)));
            if (const auto note = notes.find(from); note != notes.end()) {
                put(s.notes, {r, c}, note->second);
            }
        }
    }
}

// Delete repeated rows inside the area. Returns how many.
int Workbook::unique(Sheet& s, const Area2& a, bool heads) {
    const int first = a.r1 + (heads ? 1 : 0);
    std::set<std::vector<Order>> seen;
    std::vector<std::pair<int, std::vector<std::optional<Cell>>>> keep;
    for (int r = first; r <= a.r2; ++r) {
        std::vector<Order> row;
        std::vector<std::optional<Cell>> cells;
        for (int c = a.c1; c <= a.c2; ++c) {
            const Value v = value(s, r, c);
            row.push_back(v.is_error() ? Order{4, static_cast<double>(v.error()), ""} : order(v));
            const Cell* cell = s.cell(r, c);
            cells.push_back(cell != nullptr ? std::optional(*cell) : std::nullopt);
        }
        if (seen.insert(std::move(row)).second) {
            keep.emplace_back(r, std::move(cells));
        }
    }
    const int rows = a.r2 - first + 1;
    for (int i = 0; i < rows; ++i) {
        for (int j = 0; j < a.width(); ++j) {
            std::optional<Cell> cell;
            if (static_cast<size_t>(i) < keep.size()) {
                const auto& [from, cells] = keep[static_cast<size_t>(i)];
                cell = cells[static_cast<size_t>(j)];
                if (cell) {
                    cell = moved(*cell, first + i - from, 0);
                }
            }
            set(s, first + i, a.c1 + j, std::move(cell));
        }
    }
    return rows - static_cast<int>(keep.size());
}

// Show only the rows that fit; nothing switches the filter off.
void Workbook::set_filter(Sheet& s, const std::optional<AutoFilter>& filter) {
    std::set<int> hidden = s.hidden_rows;
    if (s.filter) {
        const Area2 a = s.filter->area;
        std::erase_if(hidden, [&](int r) { return r > a.r1 && r <= a.r2; });
    }
    assign(s.filter, filter);
    if (filter) {
        struct Test {
            int column;
            std::function<bool(const Value&)> fits;
            bool by_text;  // a date or money is also found by what is seen on the screen
        };
        std::vector<Test> tests;
        for (const auto& [c, condition] : filter->conditions) {
            auto fits = criterion(condition);
            const bool by_text = !fits(Value(std::string(1, '\0')));
            tests.push_back({c, std::move(fits), by_text});
        }
        for (int r = filter->area.r1 + 1; r <= filter->area.r2; ++r) {
            const bool good = std::all_of(tests.begin(), tests.end(), [&](const Test& t) {
                if (t.fits(value(s, r, t.column))) {
                    return true;
                }
                const std::string text = t.by_text ? shown(s, r, t.column).text : "";
                return !text.empty() && t.fits(text);
            });
            if (!good) {
                hidden.insert(r);
            }
        }
    }
    assign(s.hidden_rows, std::move(hidden));
}

// ==================================================================== sheets and names
std::string Workbook::free_name(const std::string& base) const {
    for (int n = base.empty() ? static_cast<int>(sheets.size()) + 1 : 2;; ++n) {
        std::string name =
            base.empty() ? str::say("Sheet%d", n) : str::part(base, 0, 26) + " (" + std::to_string(n) + ")";
        if (!find(name)) {
            return name;
        }
    }
}

// The rules are Excel's.
std::string Workbook::bad_name(const std::string& name) {
    if (str::is_blank(name)) {
        return _s("Type a name");
    }
    if (str::length(name) > 31) {
        return _s("The name is longer than 31 characters");
    }
    if (name.find_first_of("[]:*?/\\") != std::string::npos || name.front() == '\'' || name.back() == '\'') {
        return _s("These characters are not allowed: [ ] : * ? / \\ '");
    }
    return "";
}

SheetPtr Workbook::add_sheet(const std::string& name, int at) {
    auto s = std::make_shared<Sheet>(name.empty() ? free_name() : name);
    at = at < 0 ? active + 1 : at;
    auto all = sheets;
    all.insert(all.begin() + at, s);
    assign(sheets, std::move(all));
    active = at;
    return s;
}

SheetPtr Workbook::copy_sheet(const SheetPtr& from) {
    const SheetPtr s = add_sheet(free_name(from->name));
    const std::string name = s->name;
    *s = *from;
    s->name = name;
    for (auto& [p, cell] : s->cells) {
        if (cell.is_formula()) {
            cell.v = rename_sheet(cell.v.text(), from->name, name);
        }
    }
    for (Chart& chart : s->charts) {
        for (Series& q : chart.series) {
            for (std::string* t : {&q.name, &q.cats, &q.vals}) {
                if (t->starts_with('=')) {
                    *t = rename_sheet(*t, from->name, name);
                }
            }
        }
    }
    return s;
}

void Workbook::delete_sheet(const SheetPtr& s) {
    auto all = sheets;
    std::erase(all, s);
    assign(sheets, std::move(all));
    active = std::min(active, static_cast<int>(sheets.size()) - 1);
    rewrite_all(
        [&](const std::string& f, const std::string&) { return rename_sheet(f, s->name, std::nullopt); });
}

void Workbook::rename(const SheetPtr& s, const std::string& name) {
    const std::string old = s->name;
    assign(s->name, name);
    rewrite_all([&](const std::string& f, const std::string&) { return rename_sheet(f, old, name); });
}

void Workbook::move_sheet(const SheetPtr& s, int step) {
    auto all = sheets;
    const auto found = std::find(all.begin(), all.end(), s);
    const int to =
        std::clamp(static_cast<int>(found - all.begin()) + step, 0, static_cast<int>(all.size()) - 1);
    all.erase(found);
    all.insert(all.begin() + to, s);
    assign(sheets, std::move(all));
    active = to;
}

void Workbook::set_name(const std::string& label, const std::optional<std::string>& target) {
    const std::string key = str::lower(label);
    put(labels, key, target ? std::optional(label) : std::nullopt);
    put(names, key, target);
}

std::string Workbook::bad_label(const std::string& label) {
    bool good = !label.empty();
    for (const char32_t ch : wide(label)) {
        good = good && (unicode::is_word(ch) || ch == '.');
    }
    const std::string big = str::upper(label);
    if (!good || str::is_digits(label.substr(0, 1)) || label[0] == '.' || label[0] == '_' ||
        parse_cell(label) || big == "TRUE" || big == "FALSE" || big == "R" || big == "C") {
        return _s("A name starts with a letter, has no spaces and does not look like a cell");
    }
    return "";
}

// ==================================================================== charts and texts
// Names in the first row and column are found by themselves.
Chart Workbook::make_chart(const Sheet& s, const Area2& area, const std::string& kind,
                           const std::string& heading, std::optional<bool> by_rows) const {
    const Area2 a = used(s, area);
    const auto word = [&](int r, int c) {
        const Value v = value(s, r, c);
        return v.is_text() || v.empty();
    };
    const bool high = a.r2 > a.r1, broad = a.c2 > a.c1;
    bool head_col = broad, head_row = high;
    for (int r = a.r1 + (high ? 1 : 0); r <= a.r2 && head_col; ++r) {
        head_col = word(r, a.c1) || numfmt::is_date_code(s.style(r, a.c1)->fmt);
    }
    for (int c = a.c1 + (head_col ? 1 : 0); c <= a.c2 && head_row; ++c) {
        head_row = word(a.r1, c);
    }
    if (high && broad && head_col && value(s, a.r1, a.c1).empty()) {
        head_row = true;  // years above the columns
    }
    const int top = a.r1 + (head_row ? 1 : 0), left = a.c1 + (head_col ? 1 : 0);
    const bool rows = by_rows.value_or(a.c2 - left > a.r2 - top);
    const auto ref = [&](int r1, int c1, int r2, int c2) {
        const auto place = [](int r, int c) { return "$" + col_name(c) + "$" + std::to_string(r + 1); };
        const std::string first = "=" + quote_sheet(s.name) + "!" + place(r1, c1);
        return r1 == r2 && c1 == c2 ? first : first + ":" + place(r2, c2);
    };
    Chart out{kind, heading, {}};
    for (int i = rows ? top : left; i <= (rows ? a.r2 : a.c2); ++i) {
        if (rows) {
            out.series.push_back({head_col ? ref(i, a.c1, i, a.c1) : "",
                                  head_row ? ref(a.r1, left, a.r1, a.c2) : "", ref(i, left, i, a.c2)});
        } else {
            out.series.push_back({head_row ? ref(a.r1, i, a.r1, i) : "",
                                  head_col ? ref(top, a.c1, a.r2, a.c1) : "", ref(top, i, a.r2, i)});
        }
        if (kind == "pie") {
            break;
        }
    }
    return out;
}

std::optional<Workbook::Target> Workbook::area_of(const Sheet& home, const std::string& ref) const {
    NodePtr node;
    try {
        node = parse(ref);
    } catch (const FormulaError&) {
        return std::nullopt;
    }
    if (node->kind != Node::cell && node->kind != Node::range) {
        return std::nullopt;
    }
    const SheetPtr s = node->sheet ? find(*node->sheet) : pointer(home);
    if (!s) {
        return std::nullopt;
    }
    Area2 a = node->area;
    const auto [h, w] = s->size();
    if (a.r2 == kMaxRows - 1) {
        a.r2 = std::max(h - 1, a.r1);
    }
    if (a.c2 == kMaxCols - 1) {
        a.c2 = std::max(w - 1, a.c1);
    }
    return Target{s, a};
}

Workbook::ChartData Workbook::chart_data(const Sheet& s, const Chart& chart) const {
    const auto each = [](const Area2& a, const auto& visit) {
        for (int r = a.r1; r <= std::min(a.r2, a.r1 + 5000); ++r) {
            for (int c = a.c1; c <= std::min(a.c2, a.c1 + 5000); ++c) {
                visit(r, c);
            }
        }
    };
    const auto texts = [&](const std::string& ref) {
        std::vector<std::string> out;
        if (!ref.starts_with('=')) {
            return ref.empty() ? out : std::vector{ref};
        }
        if (const auto t = area_of(s, ref)) {
            each(t->area, [&](int r, int c) { out.push_back(shown(*t->sheet, r, c).text); });
        }
        return out;
    };
    ChartData out;
    size_t n = 0;
    for (size_t i = 0; i < chart.series.size(); ++i) {
        const Series& q = chart.series[i];
        const auto name = texts(q.name);
        auto& [label, values] = out.series.emplace_back();
        label = name.empty() || name[0].empty() ? str::say("Series %d", static_cast<int>(i + 1)) : name[0];
        const auto t = area_of(s, q.vals);
        if (!t) {
            continue;
        }
        each(t->area, [&, &values = values](int r, int c) {
            const Value v = value(*t->sheet, r, c);
            values.push_back(v.is_number() ? std::optional(v.number()) : std::nullopt);
        });
        n = std::max(n, values.size());
        if (!q.cats.empty() && out.cats.empty()) {
            out.cats = texts(q.cats);
        }
    }
    out.cats.resize(n);
    for (size_t i = 0; i < n; ++i) {
        if (out.cats[i].empty()) {
            out.cats[i] = std::to_string(i + 1);
        }
    }
    return out;
}

std::vector<std::vector<std::string>> Workbook::rows_text(const Sheet& s, std::optional<Area2> area) const {
    const auto [h, w] = s.size();
    const Area2 a = area.value_or(Area2{0, 0, h - 1, w - 1});
    std::vector<std::vector<std::string>> out;
    for (int r = a.r1; r <= a.r2; ++r) {
        if (s.hidden_rows.contains(r)) {
            continue;
        }
        auto& row = out.emplace_back();
        for (int c = a.c1; c <= a.c2; ++c) {
            if (!s.hidden_cols.contains(c)) {
                row.push_back(shown(s, r, c).text);
            }
        }
    }
    return out;
}

// Which visible columns of the area are numbers and go to the right
std::vector<bool> Workbook::aligned(const Sheet& s, const Area2& a) const {
    std::vector<bool> out;
    for (int c = a.c1; c <= a.c2; ++c) {
        if (s.hidden_cols.contains(c)) {
            continue;
        }
        int all = 0, numbers = 0;
        for (int r = a.r1; r <= a.r2; ++r) {
            const Value v = value(s, r, c);
            all += v.empty() ? 0 : 1;
            numbers += v.is_number() ? 1 : 0;
        }
        out.push_back(numbers * 2 > all);
    }
    return out;
}

std::string framed(std::vector<std::vector<std::string>> rows, const std::vector<bool>& right, bool heads) {
    size_t n = 0;
    for (const auto& row : rows) {
        n = std::max(n, row.size());
    }
    if (n == 0) {
        return "";
    }
    std::vector<int> width(n, 0);
    for (auto& row : rows) {
        row.resize(n);
        for (size_t i = 0; i < n; ++i) {
            row[i] = str::replace(row[i], "\n", " ");
            width[i] = std::max(width[i], str::width(row[i]));
        }
    }
    const auto rule = [&](const char* a, const char* b, const char* c) {
        std::vector<std::string> parts;
        for (const int w : width) {
            parts.push_back(str::repeat("─", w + 2));
        }
        return a + str::join(parts, b) + c;
    };
    std::vector<std::string> out = {rule("┌", "┬", "┐")};
    for (size_t r = 0; r < rows.size(); ++r) {
        const bool head = heads && r == 0;
        std::string line = "│";
        for (size_t i = 0; i < n; ++i) {
            line += " " + str::pad(rows[r][i], width[i], i < right.size() && right[i] && !head) + " │";
        }
        out.push_back(std::move(line));
        if (head && rows.size() > 1) {
            out.push_back(rule("├", "┼", "┤"));
        }
    }
    out.push_back(rule("└", "┴", "┘"));
    return str::join(out, "\n");
}

}  // namespace dornix
