// Tables of web pages. Every table becomes a sheet.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <set>

#include "numfmt.h"
#include "sheetio.h"
#include "str.h"
#include "unicode.h"
#include "webpage.h"

namespace dornix::sheetio {
namespace {

using webpage::get;

constexpr size_t kLongestName = 28;
constexpr int kNarrowest = 6, kWidest = 50;

// How Excel calls a format in its pages: names, or \@ and \0022
std::string number_format(const std::string& css) {
    static const std::map<std::string, const char*, std::less<>> kNames = {
        {"general", ""},
        {"standard", "#,##0.00"},
        {"fixed", "0.00"},
        {"percent", "0.00%"},
        {"scientific", "0.00E+00"},
        {"short date", "dd/mm/yyyy"},
        {"medium date", "dd-mmm-yy"},
        {"long date", "d mmmm yyyy"},
        {"general date", "dd/mm/yyyy hh:mm"},
        {"short time", "hh:mm"},
        {"medium time", "hh:mm AM/PM"},
        {"long time", "hh:mm:ss"},
        {"currency", "#,##0.00"}};
    const std::string s = str::trim(css, " \t\"'");
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\' || i + 1 >= s.size()) {
            out += s[i];
            continue;
        }
        const std::string code = s.substr(i + 1, 4);
        if (code.size() == 4 && code.find_first_not_of("0123456789abcdefABCDEF") == code.npos) {
            unicode::append_utf8(out, static_cast<char32_t>(std::strtol(code.c_str(), nullptr, 16)));
            i += i + 5 < s.size() && s[i + 5] == ' ' ? 5 : 4;
        } else if (std::string_view("\"'\\;@#").find(s[i + 1]) != std::string_view::npos) {
            out += s[++i];
        } else {
            out += s[i];
        }
    }
    const auto known = kNames.find(str::lower(out));
    return known == kNames.end() ? out : known->second;
}

// "#ff0000" anywhere in a text
std::string rgb(const std::string& css) {
    for (size_t at = css.find('#'); at != css.npos; at = css.find('#', at + 1)) {
        const std::string digits = css.substr(at + 1, 6);
        if (digits.size() == 6 && digits.find_first_not_of("0123456789abcdefABCDEF") == digits.npos) {
            return digits;
        }
    }
    return "";
}

Cell cell_of(const webpage::Cell& from) {
    const std::string format = number_format(get(from.look, "mso-number-format"));
    const std::string type = get(from.attributes, "data-type") + get(from.attributes, "t");
    const bool is_text =
        format == "@" || from.attributes.contains("x:str") || type == "s" || type == "string";
    const std::string raw = from.attributes.contains("x:num")
                                ? get(from.attributes, "x:num")
                                : get(from.attributes, "sdval");  // Excel, LibreOffice
    Cell out;
    if (const auto number = str::number(raw)) {
        out.v = *number;
    } else if (const auto error = error_from(from.text)) {
        out.v = *error;
    } else if (is_text && !from.text.empty()) {
        out.v = from.text;
        out.text = from.text[0] == '=';
    } else if (!from.text.empty()) {
        out = csv_cell(from.text);
    }
    const std::string back =
        get(from.look, "background-color") + get(from.look, "background") + get(from.attributes, "bgcolor");
    const std::string weight = get(from.look, "font-weight");
    const std::string own = get(from.look, "text-align"),
                      align = own.empty() ? str::lower(get(from.attributes, "align")) : own;
    const std::string fill = rgb(back), color = rgb(get(from.look, "color"));
    const bool empty = from.text.empty();
    out.style = restyled(out.style, [&](CellStyle& s) {
        s.fill = fill.empty() ? "" : looks::hue(fill, true);
        if (empty) {
            return;
        }
        s.bold = from.heading || weight.starts_with("bold") ||
                 (str::is_digits(weight) && str::to_int(weight) >= 600);
        s.italic = get(from.look, "font-style") == "italic";
        s.underline = str::contains(get(from.look, "text-decoration"), "underline");
        s.align = align == "center" || (align.empty() && from.heading) ? "center"
                  : align == "right" || align == "end"                 ? "right"
                                                                       : "";
        s.color = color.empty() ? "" : looks::hue(color, false);
        s.fmt = format.empty() || format == "@" ? s.fmt : format;
    });
    return out;
}

int many(const webpage::Cell& cell, const char* what, int most) {
    const std::string s = str::trim(get(cell.attributes, what));
    return str::is_digits(s)
               ? static_cast<int>(std::clamp(str::to_int(s), 1LL, static_cast<long long>(std::max(1, most))))
               : 1;
}

std::string clean_name(std::string name) {
    for (char& c : name) {
        c = std::string_view("[]:*?/\\").find(c) != std::string_view::npos ? ' ' : c;
    }
    return str::trim(str::part(str::join(str::words(name), " "), 0, kLongestName));
}

SheetPtr sheet_of(const webpage::Table& table, const std::string& name) {
    auto s = std::make_shared<Sheet>(name);
    std::set<Place> taken;  // by cells that are wider or higher than one
    std::map<int, int> widths;
    const int rows = static_cast<int>(std::min(table.rows.size(), static_cast<size_t>(kMaxRows)));
    for (int r = 0; r < rows; ++r) {
        int c = 0;
        for (const webpage::Cell& from : table.rows[static_cast<size_t>(r)]) {
            while (taken.contains({r, c})) {
                ++c;
            }
            if (c >= kMaxCols) {
                break;
            }
            const int w = many(from, "colspan", kMaxCols - c), h = many(from, "rowspan", rows - r);
            if (w > 1 || h > 1) {
                for (int i = r; i < r + h; ++i) {
                    for (int j = c; j < c + w; ++j) {
                        taken.insert({i, j});
                    }
                }
                s->merges.push_back({r, c, r + h - 1, c + w - 1});
            }
            Cell cell = cell_of(from);
            if (!cell.v.empty() || cell.style != plain()) {
                if (w == 1 && !cell.v.empty()) {
                    for (const std::string& line : str::split(from.text, '\n')) {
                        widths[c] = std::max(widths[c], str::width(line));
                    }
                }
                s->cells[{r, c}] = std::move(cell);
            }
            c += w;
        }
    }
    for (const auto& [c, w] : widths) {
        s->widths[c] = std::clamp(w + 2, kNarrowest, kWidest);
    }
    return s;
}

}  // namespace

LostSet load_html(Workbook& book, ByteView data) {
    webpage::Tables page = webpage::tables(data);
    std::erase_if(page.tables, [](const webpage::Table& t) {
        return std::all_of(t.rows.begin(), t.rows.end(), [](const auto& row) {
            return std::all_of(row.begin(), row.end(), [](const webpage::Cell& c) { return c.text.empty(); });
        });
    });
    if (page.tables.empty()) {
        throw FormatError(_s("There are no tables in this file"));
    }
    std::vector<SheetPtr> sheets;
    std::set<std::string> used;
    for (size_t i = 0; i < page.tables.size(); ++i) {
        std::string name = page.tables[i].name;
        if (name.empty() && page.sheets.size() == page.tables.size()) {
            name = page.sheets[i];
        } else if (name.empty() && page.tables.size() == 1) {
            name = page.title;
        }
        const std::string base = clean_name(name);
        std::string own = base.empty() ? str::say("Sheet%d", i + 1) : base;
        for (int k = 2; used.contains(str::lower(own)); ++k) {
            own = base + " " + std::to_string(k);
        }
        used.insert(str::lower(own));
        sheets.push_back(sheet_of(page.tables[i], own));
    }
    book.sheets = std::move(sheets);
    book.active = 0;
    return {};
}

}  // namespace dornix::sheetio
