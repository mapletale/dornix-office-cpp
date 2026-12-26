// Tables in the older text formats: SYLK (.slk), DIF, and the XML of Excel 2002-2003.
#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "codepages.h"
#include "numfmt.h"
#include "sheetio.h"
#include "str.h"
#include "unicode.h"

namespace dornix::sheetio {
namespace {

using dom::Node;

bool digit(char ch) {
    return ch >= '0' && ch <= '9';
}
bool word(char ch) {
    return digit(ch) || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_' ||
           static_cast<unsigned char>(ch) >= 0x80;
}

// ---------------------------------------------------------------- places like R1C1
// "3", "[-3]" or nothing after a letter; moves the position
struct Axis {
    bool given = false, relative = false;
    long n = 0;
};
Axis axis_at(const std::string& f, size_t& i) {
    size_t j = i;
    Axis out;
    if (j < f.size() && f[j] == '[') {
        ++j;
        out.relative = true;
    }
    const size_t from = j;
    j += out.relative && j < f.size() && f[j] == '-' ? 1 : 0;
    const size_t digits = j;
    while (j < f.size() && digit(f[j])) {
        ++j;
    }
    if (j == digits || j - digits > 8 || (out.relative && (j >= f.size() || f[j] != ']'))) {
        return {};
    }
    out.given = true;
    out.n = std::strtol(f.substr(from, j - from).c_str(), nullptr, 10);
    i = j + (out.relative ? 1 : 0);
    return out;
}

std::string line_name(const Axis& a, int own, bool row) {
    const long limit = row ? kMaxRows : kMaxCols;
    const long n = !a.given     ? own
                   : a.relative ? ((own + a.n) % limit + limit) % limit
                                : std::clamp(a.n, 1L, limit) - 1;
    const std::string name = row ? std::to_string(n + 1) : col_name(static_cast<int>(n));
    return (a.given && !a.relative ? "$" : "") + name;
}

// A formula with places like R1C1 and R[-1]C as one with places like A1
std::string a1(const std::string& f, int r, int c) {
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
        if (!word(ch)) {
            out += ch;
            ++i;
            continue;
        }
        const char up = static_cast<char>(ch & ~32);
        const bool free = i == 0 || f[i - 1] != '.';
        const auto ends = [&](size_t j) {
            return j >= f.size() || (!word(f[j]) && f[j] != '.' && f[j] != '(' && f[j] != '!');
        };
        if (free && (up == 'R' || up == 'C')) {
            size_t j = i + 1;
            const Axis first = axis_at(f, j);
            if (up == 'R' && j < f.size() && (f[j] & ~32) == 'C') {
                ++j;
                const Axis second = axis_at(f, j);
                if (ends(j)) {
                    out += line_name(second, c, false) + line_name(first, r, true);
                    i = j;
                    continue;
                }
            } else if (ends(j)) {  // a whole row or column, or several
                const bool row = up == 'R';
                const std::string a = line_name(first, row ? r : c, row);
                std::string b = a;
                if (j + 1 < f.size() && f[j] == ':' && (f[j + 1] & ~32) == up) {
                    size_t k = j + 2;
                    const Axis second = axis_at(f, k);
                    if (ends(k)) {
                        b = line_name(second, row ? r : c, row);
                        j = k;
                    }
                }
                out += a;
                out += ":";
                out += b;
                i = j;
                continue;
            }
        }
        size_t j = i;
        while (j < f.size() && (word(f[j]) || f[j] == '.')) {
            ++j;
        }
        out += f.substr(i, j - i);
        i = j;
    }
    return out;
}

std::vector<std::string> lines_of(const std::string& text) {
    std::vector<std::string> out;
    size_t from = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\n' || text[i] == '\r') {
            out.push_back(text.substr(from, i - from));
            i += text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n' ? 1 : 0;
            from = i + 1;
        }
    }
    out.push_back(text.substr(from));
    return out;
}

void put(Sheet& s, Place p, const std::string& formula, Value v, StylePtr style) {
    if (!formula.empty()) {
        s.known[p] = {formula, v};
        s.cells[p] = Cell{Value(formula), style, false};
    } else if (!v.empty()) {
        const bool sign = v.is_text() && v.text().starts_with('=');
        s.cells[p] = Cell{std::move(v), style, sign};
    }
}

void one_sheet(Workbook& book, SheetPtr s) {
    book.sheets = {std::move(s)};
    book.active = 0;
    book.names.clear();
    book.labels.clear();
}

// ---------------------------------------------------------------- SYLK
std::string sylk_text(const std::string& t) {
    static const std::map<char, char32_t> kMarks = {{'A', 0x300}, {'B', 0x301}, {'C', 0x302}, {'D', 0x303},
                                                    {'H', 0x308}, {'J', 0x30A}, {'K', 0x327}};
    std::string out;
    for (size_t i = 0; i < t.size(); ++i) {
        if (t[i] != '\x1b' || i + 2 >= t.size()) {
            out += t[i];
            continue;
        }
        const char a = t[i + 1], b = t[i + 2];
        if (a == ' ' && b == ':') {
            out += '\n';
            i += 2;
        } else if (a == 'N' && i + 3 < t.size() && kMarks.contains(b)) {
            out += unicode::nfc(narrow(Text{static_cast<char32_t>(t[i + 3]), kMarks.at(b)}));
            i += 3;
        } else if (a >= ' ' && a <= '/' && b >= '0' && b <= '?') {
            out += codepages::decode(std::string(1, static_cast<char>((a - 32) * 16 + b - 48)), "cp1252");
            i += 2;
        } else {
            out += t[i];
        }
    }
    return out;
}

struct Look {  // what one record says about a cell
    std::optional<std::string> fmt, align;
    std::optional<bool> bold, italic;
    StylePtr on(StylePtr style) const {
        return restyled(style, [&](CellStyle& s) {
            s.fmt = fmt.value_or(s.fmt);
            s.align = align.value_or(s.align);
            s.bold = bold.value_or(s.bold);
            s.italic = italic.value_or(s.italic);
        });
    }
};

std::string text_in(ByteView data) {
    return codepages::guess(data);
}

}  // namespace

LostSet load_sylk(Workbook& book, ByteView data) {
    const std::string text = text_in(data);
    auto s = std::make_shared<Sheet>(sheet_name_of_file(book));
    std::vector<std::string> formats;
    std::vector<std::pair<std::string, std::string>> names;
    std::map<int, Look> columns;
    std::map<Place, Look> looks;
    int r = 0, c = 0;
    const bool ready = str::contains(text.substr(0, 40), "CALCOOO");  // LibreOffice writes places like A1
    for (const std::string& line : lines_of(text)) {
        std::vector<std::string> parts;
        for (const std::string& p : str::split(str::replace(line, ";;", "\x01"), ';')) {
            parts.push_back(str::replace(p, "\x01", ";"));
        }
        const std::string kind = parts[0];
        parts.erase(parts.begin());
        std::erase(parts, "");
        std::map<char, std::string> fields;
        for (const std::string& p : parts) {
            fields[p[0]] = p.substr(1);
        }
        if (kind == "P") {
            if (const auto f = fields.find('P'); f != fields.end()) {
                formats.push_back(f->second == "General" ? "" : sylk_text(f->second));
            }
            continue;
        }
        if (kind == "NN") {
            if (fields.contains('N') && fields.contains('E')) {
                names.emplace_back(fields['N'], "=" + a1(fields['E'], 0, 0));
            }
            continue;
        }
        if (kind != "C" && kind != "F") {
            continue;
        }
        std::optional<std::string> value, formula;
        std::optional<int> base_r, base_c;
        Look look;
        bool styled = false;
        for (const std::string& p : parts) {
            const char k = p[0];
            const std::string v = p.substr(1);
            const int n = str::is_digits(v) && v.size() < 9 ? static_cast<int>(str::to_int(v)) : -1;
            if (k == 'Y' && n >= 0) {
                r = n - 1;
            } else if (k == 'X' && n >= 0) {
                c = n - 1;
            } else if (kind == "C") {
                if (k == 'K') {
                    value = v;
                } else if (k == 'E') {
                    formula = v;
                } else if (k == 'R' && n >= 0) {  // the formula of another cell
                    base_r = n - 1;
                } else if (k == 'C' && n >= 0) {
                    base_c = n - 1;
                }
            } else if (k == 'P' && n >= 0 && static_cast<size_t>(n) < formats.size()) {
                look.fmt = formats[static_cast<size_t>(n)];
                styled = true;
            } else if (k == 'F' && v.size() >= 2) {
                look.align = v.back() == 'C'   ? "center"
                             : v.back() == 'L' ? "left"
                             : v.back() == 'R' ? "right"
                                               : "";
                const std::string digits = v.substr(1, v.size() - 2);
                const int places = std::clamp(static_cast<int>(str::to_int(digits)), 0, 15);
                const char* start = v[0] == 'F' || v[0] == '%' || v[0] == 'E' ? "0"
                                    : v[0] == '$'                             ? "#,##0"
                                                                              : nullptr;
                if (start != nullptr && !look.fmt) {
                    look.fmt = std::string(start) +
                               (places > 0 ? "." + std::string(static_cast<size_t>(places), '0') : "") +
                               (v[0] == '%'   ? "%"
                                : v[0] == 'E' ? "E+00"
                                              : "");
                }
                styled = true;
            } else if (k == 'S') {
                look.bold = v.find('D') != v.npos;
                look.italic = v.find('I') != v.npos;
                styled = true;
            } else if (k == 'W') {
                const auto got = str::words(v);
                if (got.size() == 3 && str::is_digits(got[0]) && str::is_digits(got[1]) &&
                    str::is_digits(got[2])) {
                    for (long long i = std::max(1LL, str::to_int(got[0])) - 1;
                         i < std::min(str::to_int(got[1]), 300LL); ++i) {
                        s->widths[static_cast<int>(i)] =
                            static_cast<int>(std::clamp(str::to_int(got[2]), 1LL, 200LL));
                    }
                }
            }
        }
        if (r < 0 || r >= kMaxRows || c < 0 || c >= kMaxCols) {
            continue;
        }
        if (kind == "F") {
            if (fields.contains('R') || (fields.contains('W') && !fields.contains('X'))) {
                continue;
            }
            if (const auto column = fields.find('C');
                column != fields.end() && str::is_digits(column->second)) {
                columns[static_cast<int>(str::to_int(column->second)) - 1] = look;
            } else if (fields.contains('X') || fields.contains('Y') || styled) {
                looks[{r, c}] = look;
                if (const auto old = s->cells.find({r, c}); old != s->cells.end()) {
                    old->second.style = look.on(old->second.style);
                }
            }
            continue;
        }
        Value v;
        if (value) {
            if (value->starts_with('"')) {
                v = sylk_text(value->size() > 1 && value->ends_with('"') ? value->substr(1, value->size() - 2)
                                                                         : value->substr(1));
            } else if (*value == "TRUE" || *value == "FALSE") {
                v = *value == "TRUE";
            } else if (const auto e = error_from(*value)) {
                v = *e;
            } else {
                const auto n = str::number(*value);
                v = n ? Value(*n) : Value(*value);
            }
        }
        std::string whole;
        if (formula) {
            whole = "=" + sylk_text(ready ? *formula : a1(*formula, r, c));
        } else if (base_r || base_c) {
            const Place from{base_r.value_or(r), base_c.value_or(c)};
            const Cell* other = s->cell(from.r, from.c);
            if (other != nullptr && other->is_formula()) {
                whole = shift(other->v.text(), r - from.r, c - from.c);
            }
        }
        const auto own = looks.find({r, c});
        const auto column = columns.find(c);
        put(*s, {r, c}, whole, std::move(v),
            own != looks.end()        ? own->second.on(plain())
            : column != columns.end() ? column->second.on(plain())
                                      : plain());
    }
    one_sheet(book, std::move(s));
    for (const auto& [name, target] : names) {
        add_name(book, name, target);
    }
    return {};
}

// ---------------------------------------------------------------- DIF
LostSet load_dif(Workbook& book, ByteView data) {
    const auto lines = lines_of(text_in(data));
    auto s = std::make_shared<Sheet>(sheet_name_of_file(book));
    size_t i = 0;
    while (i < lines.size() && str::upper(str::trim(lines[i])) != "DATA") {
        i += 3;
    }
    i += 3;
    int r = -1, c = 0;
    while (i + 1 < lines.size()) {
        const std::string head = lines[i];
        std::string text = str::trim(lines[i + 1]);
        const size_t comma = std::min(head.find(','), head.size());
        const std::string kind = str::trim(head.substr(0, comma)),
                          number = head.substr(std::min(comma + 1, head.size()));
        i += 2;
        if (kind == "-1") {
            if (str::upper(text) == "EOD") {
                break;
            }
            ++r;
            c = 0;
            continue;
        }
        Value v;
        if (kind == "0") {
            const std::string up = str::upper(text);
            const auto n = str::number(str::replace(number, ",", "."));
            v = up == "TRUE"    ? Value(true)
                : up == "FALSE" ? Value(false)
                : up == "NA"    ? Value(Err::na)
                : up == "ERROR" ? Value(Err::value)
                : n             ? Value(*n)
                                : Value();
        } else if (kind == "1") {
            if (text.starts_with('"')) {
                while (!(text.size() > 1 && text.ends_with('"')) &&
                       i < lines.size()) {  // a text of several lines
                    text += "\n" + lines[i++];
                }
                text = str::replace(text.substr(1, std::max<size_t>(text.size(), 2) - 2), "\"\"", "\"");
            }
            v = text.empty() ? Value() : Value(text);
        }
        if (r >= 0 && r < kMaxRows && c < kMaxCols) {
            put(*s, {r, c}, "", std::move(v), plain());
        }
        ++c;
    }
    if (r < 0) {
        not_a_workbook();
    }
    one_sheet(book, std::move(s));
    return {};
}

// ---------------------------------------------------------------- XML of Excel 2002-2003
LostSet load_xml2003(Workbook& book, const Node& root) {
    static const std::map<std::string, std::string> kNamed = {{"General Number", ""},
                                                              {"General", ""},
                                                              {"General Date", "dd/mm/yyyy hh:mm"},
                                                              {"Long Date", "d mmmm yyyy"},
                                                              {"Medium Date", "dd-mmm-yy"},
                                                              {"Short Date", "dd/mm/yyyy"},
                                                              {"Long Time", "hh:mm:ss"},
                                                              {"Medium Time", "hh:mm AM/PM"},
                                                              {"Short Time", "hh:mm"},
                                                              {"Currency", "#,##0.00"},
                                                              {"Fixed", "0.00"},
                                                              {"Standard", "#,##0.00"},
                                                              {"Percent", "0.00%"},
                                                              {"Scientific", "0.00E+00"}};
    std::map<std::string, std::map<std::string, const Node*>> raw;
    root.visit([&](const Node& st) {
        if (st.is("ss:CellStyle")) {
            const auto parent = raw.find(st.get("ss:Parent", "Default"));
            auto parts = parent == raw.end() ? std::map<std::string, const Node*>() : parent->second;
            for (const Node& k : st.kids) {
                parts[std::string(k.local())] = &k;
            }
            raw[st.get("ss:ID")] = std::move(parts);
        }
        return !st.is("ss:Worksheet");
    });
    std::map<std::string, StylePtr> styles;
    for (const auto& [key, parts] : raw) {
        CellStyle s;
        const auto part = [&, p = &parts](const char* name) {
            const auto found = p->find(name);
            return found == p->end() ? nullptr : found->second;
        };
        if (const Node* font = part("Font")) {
            s.bold = font->get("ss:Bold") == "1";
            s.italic = font->get("ss:Italic") == "1";
            s.underline = font->get("ss:Underline", "None") != "None";
            s.color = looks::hue(font->get("ss:Color"), false);
        }
        if (const Node* back = part("Interior");
            back != nullptr && back->get("ss:Pattern", "None") != "None") {
            s.fill = looks::hue(back->get("ss:Color"), true);
        }
        if (const Node* side = part("Alignment")) {
            const std::string h = side->get("ss:Horizontal");
            s.align = h == "Left" ? "left" : h == "Center" ? "center" : h == "Right" ? "right" : "";
            s.wrap = side->get("ss:WrapText") == "1";
        }
        if (const Node* format = part("NumberFormat")) {
            const std::string f = format->get("ss:Format");
            const auto named = kNamed.find(f);
            s.fmt = named == kNamed.end() ? f : named->second;
        }
        const Node* borders = part("Borders");
        s.border = borders != nullptr && !borders->kids.empty();
        styles[key] = intern(s);
    }
    const auto usual = styles.find("Default");
    const StylePtr base = usual == styles.end() ? plain() : usual->second;
    const auto size = [](const Node& el, const char* key, int otherwise = 0) {
        const std::string v = el.get(key);
        return str::is_digits(v) && v.size() < 9 ? static_cast<int>(str::to_int(v)) : otherwise;
    };
    std::vector<SheetPtr> sheets;
    LostSet lost;
    for (const Node* ws : root.all("ss:Worksheet")) {
        const std::string name = ws->get("ss:Name");
        auto s = std::make_shared<Sheet>(
            str::part(name.empty() ? str::say("Sheet%d", static_cast<int>(sheets.size()) + 1) : name, 0, 31));
        sheets.push_back(s);
        const Node* table = ws->child("ss:Table");
        if (table == nullptr) {
            continue;
        }
        std::map<int, std::string> column_styles;
        int r = 0, c = 0;
        for (const Node& el : table->kids) {
            if (el.is("ss:Column")) {
                c = size(el, "ss:Index", c + 1) - 1;
                const int n = size(el, "ss:Span") + 1;
                const double width = str::to_double(el.get("ss:Width"));
                for (int i = std::max(c, 0); i < std::min(c + n, 300); ++i) {
                    if (width > 0) {
                        s->widths[i] = std::clamp(static_cast<int>(width / 5.6), 1, 200);
                    }
                    if (el.get("ss:Hidden") == "1") {
                        s->hidden_cols.insert(i);
                    }
                    column_styles[i] = el.get("ss:StyleID");
                }
                c += n;
            }
            if (!el.is("ss:Row")) {
                continue;
            }
            r = size(el, "ss:Index", r + 1) - 1;
            if (r < 0 || r >= kMaxRows) {
                break;
            }
            const int more = size(el, "ss:Span");
            if (el.get("ss:Hidden") == "1") {
                for (int i = r; i <= std::min(r + more, kMaxRows - 1); ++i) {
                    s->hidden_rows.insert(i);
                }
            }
            int at = 0;
            for (const Node* x : el.all("ss:Cell")) {
                at = size(*x, "ss:Index", at + 1) - 1;
                if (at < 0 || at >= kMaxCols) {
                    break;
                }
                const Place p{r, at};
                const int across = size(*x, "ss:MergeAcross"), down = size(*x, "ss:MergeDown");
                if (across > 0 || down > 0) {
                    s->merges.push_back(
                        {r, at, std::min(r + down, kMaxRows - 1), std::min(at + across, kMaxCols - 1)});
                }
                std::string id = x->get("ss:StyleID");
                id = id.empty() ? el.get("ss:StyleID") : id;
                id = id.empty() && column_styles.contains(at) ? column_styles[at] : id;
                const auto found = styles.find(id);
                StylePtr style = found == styles.end() ? base : found->second;
                const auto d = std::find_if(x->kids.begin(), x->kids.end(),
                                            [](const Node& k) { return k.local() == "Data"; });
                Value v;
                if (d != x->kids.end()) {
                    const std::string text = str::replace(d->all_text(), "\r\n", "\n"),
                                      kind = d->get("ss:Type"), t = str::trim(text);
                    if (kind == "Number" && str::number(t)) {
                        v = *str::number(t);
                    } else if (kind == "Boolean") {
                        v = t == "1";
                    } else if (kind == "Error") {
                        v = error_from(t).value_or(Err::value);
                    } else if (const auto n =
                                   kind == "DateTime" ? serial_of_iso(t.substr(0, 19)) : std::nullopt) {
                        v = *n;
                        if (style->fmt.empty()) {
                            style = restyled(style, [&](CellStyle& look) {
                                look.fmt = *n == std::floor(*n) ? "dd/mm/yyyy" : "dd/mm/yyyy hh:mm";
                            });
                        }
                    } else {
                        v = text.empty() ? Value() : Value(text);
                    }
                }
                if (const Node* note = x->child("ss:Comment")) {
                    s->notes[p] = str::trim(note->all_text());
                }
                std::string f = x->get("ss:Formula");
                if (!f.empty()) {
                    if (x->find("ss:ArrayRange") != nullptr) {
                        lost.insert(looks::Lost::arrays);
                    }
                    f = a1(f.starts_with('=') ? f : "=" + f, r, at);
                }
                if (f.empty() && v.empty() && style != plain()) {
                    s->cells[p] = Cell{Value(), style, false};
                }
                put(*s, p, f, std::move(v), style);
                at += across + 1;
            }
            r += more + 1;
        }
    }
    if (sheets.empty()) {
        no_sheets();
    }
    book.sheets = std::move(sheets);
    book.active = 0;
    book.names.clear();
    book.labels.clear();
    if (const Node* names = root.child("ss:Names")) {
        for (const Node* d : names->all("ss:NamedRange")) {
            const std::string name = d->get("ss:Name"), target = d->get("ss:RefersTo");
            if (!name.empty() && target.starts_with('=') && !name.starts_with('_')) {
                add_name(book, name, a1(target, 0, 0));
            }
        }
    }
    return lost;
}

}  // namespace dornix::sheetio
