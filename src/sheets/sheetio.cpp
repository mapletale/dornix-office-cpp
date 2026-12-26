#include "sheetio.h"

#include <algorithm>
#include <cmath>

#include "encodings.h"
#include "engine.h"
#include "numfmt.h"
#include "open_up.h"
#include "str.h"
#include "unicode.h"

namespace dornix::sheetio {

void not_a_workbook() {
    throw FormatError(_s("The file is damaged or is not a workbook"));
}

void no_sheets() {
    throw FormatError(_s("There are no sheets with cells in this file"));
}

int file_width(double width) {
    return std::clamp(static_cast<int>(std::lround(width - kEdge)), 1, 200);
}

bool good_name(const std::string& label) {
    const auto letter = [](char ch) {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_' || ch == '\\' ||
               static_cast<unsigned char>(ch) >= 0x80;
    };
    return !label.empty() && letter(label[0]) && std::all_of(label.begin(), label.end(), [&](char ch) {
        return letter(ch) || (ch >= '0' && ch <= '9') || ch == '.' || ch == '?';
    });
}

void add_name(Workbook& book, const std::string& label, const std::string& target) {
    const std::string key = str::lower(label);
    book.names[key] = target;
    book.labels[key] = label;
}

std::string sheet_name_of_file(const Workbook& book) {
    std::string name = book.file.empty() ? "" : book.name();
    name = name.substr(0, name.rfind('.'));
    std::replace_if(
        name.begin(), name.end(),
        [](char ch) { return std::string_view("[]:*?/\\").find(ch) != std::string_view::npos; }, ' ');
    name = str::part(name, 0, 31);
    return str::trim(name).empty() || !Workbook::bad_name(name).empty() ? str::say("Sheet%d", 1) : name;
}

std::optional<double> serial_of_iso(std::string_view text) {
    const std::string t = str::trim(text);
    const auto number = [&](size_t from, size_t count) -> int {
        const std::string part = from + count <= t.size() ? t.substr(from, count) : "";
        return str::is_digits(part) ? static_cast<int>(str::to_int(part)) : -1;
    };
    double out = 0;
    size_t clock = 0;
    if (t.size() >= 10 && t[4] == '-' && t[7] == '-') {
        const dates::Date d{number(0, 4), number(5, 2), number(8, 2)};
        if (!dates::is_valid(d)) {
            return std::nullopt;
        }
        out = numfmt::to_serial(d);
        if (t.size() == 10) {
            return out;
        }
        clock = 11;
    }
    if (t.size() < clock + 5 || t[clock + 2] != ':') {
        return std::nullopt;
    }
    const int h = number(clock, 2), m = number(clock + 3, 2);
    double s = 0;
    if (t.size() >= clock + 8) {
        const size_t end = t.find_first_not_of("0123456789.", clock + 6);
        s = str::to_double(t.substr(clock + 6, end == t.npos ? end : end - clock - 6));
    }
    return h < 0 || h > 24 || m < 0 || m > 59 ? std::nullopt
                                              : std::optional(out + (h * 3600 + m * 60 + s) / 86400);
}

// ==================================================================== CSV
namespace {

std::string text_of(ByteView data, Encoding* encoding = nullptr) {
    const Encoding found = encodings::detect(data);
    if (encoding != nullptr) {
        *encoding = found;
    }
    const std::string text = narrow(encodings::decode(data, found));
    return text.starts_with("\xEF\xBB\xBF") ? text.substr(3) : text;
}

// Calls row() for every line of the table until it returns false.
template <typename Row>
void split_csv(std::string_view text, char separator, const Row& row) {
    std::vector<std::string> line;
    std::string field;
    enum { start, plain_text, quoted, after_quote } state = start;
    bool any = false;
    for (size_t i = 0; i <= text.size(); ++i) {
        const bool last = i == text.size();
        const char ch = last ? '\n' : text[i];
        if (last && !any) {
            break;
        }
        if (state == quoted && !last) {
            if (ch != '"') {
                field += ch;
            } else if (i + 1 < text.size() && text[i + 1] == '"') {
                field += ch;
                ++i;
            } else {
                state = after_quote;
            }
            continue;
        }
        if (ch == '\n' || ch == '\r') {
            if (any) {
                line.push_back(std::move(field));
            }
            if (!row(line)) {
                return;
            }
            line.clear();
            field.clear();
            state = start;
            any = false;
            i += ch == '\r' && i + 1 < text.size() && text[i + 1] == '\n' ? 1 : 0;
            continue;
        }
        any = true;
        if (ch == separator) {
            line.push_back(std::move(field));
            field.clear();
            state = start;
        } else if (ch == '"' && state == start) {
            state = quoted;
        } else {
            field += ch;
            state = plain_text;
        }
    }
}

// The separator that gives the same number of columns in most lines
char separator_of(std::string_view text) {
    text = text.substr(0, text.find('\n') == text.npos ? text.npos : text.rfind('\n') + 1);
    char best = ',';
    double score = 0;
    for (const char d : {';', '\t', ',', '|'}) {
        std::map<size_t, int> counts;
        int lines = 0;
        split_csv(text, d, [&](const std::vector<std::string>& row) {
            if (!row.empty()) {
                ++counts[row.size()];
                ++lines;
            }
            return lines < 100;
        });
        const auto usual = std::max_element(counts.begin(), counts.end(),
                                            [](const auto& a, const auto& b) { return a.second < b.second; });
        if (usual != counts.end() && usual->first > 1) {
            const double s = static_cast<double>(usual->second) / lines *
                             (1 + static_cast<double>(std::min<size_t>(usual->first, 30)) / 100);
            if (s > score) {
                best = d;
                score = s;
            }
        }
    }
    return best;
}

}  // namespace

std::vector<std::vector<std::string>> read_csv(ByteView data) {
    const std::string text = text_of(data);
    std::vector<std::vector<std::string>> out;
    split_csv(text, separator_of(std::string_view(text).substr(0, 100000)),
              [&](std::vector<std::string>& row) {
                  out.push_back(std::move(row));
                  return true;
              });
    return out;
}

Cell csv_cell(const std::string& t) {
    const std::string s = str::trim(t);
    const auto digit = [&](size_t i) { return i < s.size() && s[i] >= '0' && s[i] <= '9'; };
    const bool like_date =
        digit(0) && ((s.size() > 1 && (s[1] == '.' || s[1] == '/') && digit(2)) ||
                     (s[0] == '0' && digit(1) && s.size() > 2 && (s[2] == '.' || s[2] == '/') && digit(3)));
    const bool code = ((s.starts_with('0') && digit(1)) || s.starts_with('+')) && !like_date;
    if (code || t.starts_with('=') || t.starts_with('\'') || s.size() > 25 ||
        (s.size() > 15 && str::is_digits(s))) {
        return Cell{Value(t), plain(), t.starts_with('=')};
    }
    const numfmt::Input got = numfmt::parse_input(t);
    if (got.value.is_text()) {
        return Cell{Value(t), plain(), false};
    }
    return Cell{
        got.value,
        got.format.empty() ? plain() : restyled(plain(), [&](CellStyle& look) { look.fmt = got.format; }),
        false};
}

void load_csv(Workbook& book, ByteView data, const std::string& ext) {
    Encoding encoding = Encoding::utf8;
    std::string text = text_of(data, &encoding);
    const std::string_view first = std::string_view(text).substr(0, 20000);
    CsvLook look;
    look.encoding = encodings::codec_name(encoding);
    look.line_end = first.find("\r\n") != first.npos ? "\r\n" : "\n";
    size_t skip = 0;
    if (text.starts_with("sep=") && text.size() > 5 &&
        (text[5] == '\n' || text[5] == '\r')) {  // Excel's own mark
        look.separator = text[4];
        skip = std::min(text.find('\n', 5), text.size() - 1) + 1;
    } else {
        look.separator = ext == ".tsv" || ext == ".tab" ? '\t' : separator_of(first);
    }
    auto s = std::make_shared<Sheet>(sheet_name_of_file(book));
    int r = 0;
    split_csv(std::string_view(text).substr(skip), look.separator, [&](const std::vector<std::string>& row) {
        if (r >= kMaxRows) {
            throw FormatError(str::say("The file has more than %d lines", kMaxRows));
        }
        for (size_t c = 0; c < std::min<size_t>(row.size(), kMaxCols); ++c) {
            if (!row[c].empty()) {
                s->cells[{r, static_cast<int>(c)}] = csv_cell(row[c]);
            }
        }
        ++r;
        return true;
    });
    for (int c = 0; c < std::min(s->size().second, 200); ++c) {
        size_t width = 0;
        for (int i = 0; i < std::min(200, s->size().first); ++i) {
            if (const Cell* cell = s->cell(i, c); cell != nullptr && !cell->v.empty()) {
                width = std::max(width,
                                 cell->v.is_text() ? str::length(cell->v.text()) : to_text(cell->v).size());
            }
        }
        if (width >= static_cast<size_t>(kDefaultWidth)) {
            s->widths[c] = std::min(static_cast<int>(width) + 1, 40);
        }
    }
    book.csv = look;
    book.sheets = {std::move(s)};
    book.active = 0;
}

std::string csv_text(const Workbook& book, const Sheet& s, int r, int c, char separator) {
    const Cell* cell = s.cell(r, c);
    if (cell == nullptr || cell->v.empty()) {
        return "";
    }
    const Value v = book.value(s, r, c);
    if (v.is_error()) {
        return code(v.error());
    }
    if (v.is_number() &&
        !numfmt::is_date_code(cell->style->fmt)) {  // the whole value, not as it is rounded on the screen
        const std::string t = numfmt::precise(str::to_double(str::format("%.15g", v.number())));
        return separator == ',' ? str::replace(t, ",", ".") : t;
    }
    return numfmt::show(v, cell->style->fmt).text;
}

Bytes dump_csv(const Workbook& book, const std::string& ext) {
    const Sheet& s = book.sheet();
    CsvLook look;
    if (book.csv) {
        look = *book.csv;
    } else {
        look.separator = numfmt::decimal_mark() == ',' ? ';' : ',';
        look.encoding = "utf-8-sig";
        look.line_end = "\r\n";
    }
    if (ext == ".tsv") {
        look.separator = '\t';
    }
    std::string out;
    const auto [h, w] = s.size();
    for (int r = 0; r < h; ++r) {
        for (int c = 0; c < w; ++c) {
            std::string t = csv_text(book, s, r, c, look.separator);
            const bool quotes =
                t.find_first_of(std::string("\"\r\n") + look.separator) != t.npos || (t.empty() && w == 1);
            out += c > 0 ? std::string(1, look.separator) : "";
            out += quotes ? "\"" + str::replace(t, "\"", "\"\"") + "\"" : t;
        }
        out += look.line_end;
    }
    const auto encoding = encodings::from_name(look.encoding).value_or(Encoding::utf8_bom);
    try {
        return encodings::encode(wide(out), encoding);
    } catch (const encodings::CannotEncode&) {
        return encodings::encode(wide(out), Encoding::utf8_bom);
    }
}

// ==================================================================== all formats
void load(Workbook& book, ByteView data, const std::string& ext) {
    if (data.empty()) {
        return;  // an empty file is an empty workbook
    }
    using formats::Kind;
    formats::read_or_convert(data, ext, ".xlsx", [&](ByteView bytes, const std::string& name) {
        const formats::Opened got = formats::open_up(bytes, name);
        formats::check_program(got.kind, formats::Program::sheets);
        LostSet lost;
        switch (got.kind) {
            case Kind::xlsx:
                lost = load_xlsx(book, *got.package);
                break;
            case Kind::xlsb:
                lost = load_xlsb(book, *got.package);
                break;
            case Kind::xls:
                lost = load_xls(book, got.data);
                break;
            case Kind::ods:
                lost = load_ods(book, *got.package);
                break;
            case Kind::slk:
                lost = load_sylk(book, got.data);
                break;
            case Kind::dif:
                lost = load_dif(book, got.data);
                break;
            case Kind::xml2003:
                lost = load_xml2003(book, *got.tree);
                break;
            case Kind::html:
                lost = load_html(book, got.data);
                break;
            default:
                if (got.kind == Kind::text && !formats::only_for_office(name)) {
                    load_csv(book, got.data, name);
                    break;
                }
                if (!formats::has_office()) {
                    not_a_workbook();
                }
                throw FormatError(_s("Conversion failed."));
        }
        book.lossy = looks::say(lost);
    });
}

Bytes dump(const Workbook& book, const std::string& ext) {
    if (ext == ".xlsx" || ext == ".xlsm") {
        return dump_xlsx(book);
    }
    if (ext == ".ods") {
        return dump_ods(book);
    }
    if (ext == ".csv" || ext == ".tsv") {
        return dump_csv(book, ext);
    }
    throw FormatError(ext);
}

}  // namespace dornix::sheetio
