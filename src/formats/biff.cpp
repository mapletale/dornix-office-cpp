#include "biff.h"

#include <cmath>
#include <cstdlib>

#include "binary.h"
#include "codepages.h"
#include "str.h"

namespace dornix::biff {
namespace {

using namespace binary;

struct Known {
    int number;
    const char* name;
    int count;  // -1: it is written in the file
};
constexpr Known kFunctions[] = {
#include "biff_functions.inc"
};

const Known& function(int number) {
    for (const Known& f : kFunctions) {
        if (f.number == number) {
            return f;
        }
    }
    throw Unreadable("function " + std::to_string(number));
}

std::string number_text(double v) {
    if (!std::isfinite(v)) {
        throw Unreadable("number");
    }
    return str::upper(str::shortest(v));
}

std::string quoted(const std::string& s) {
    return "\"" + str::replace(s, "\"", "\"\"") + "\"";
}

}  // namespace

Err error(int number) {
    switch (number) {
        case 0:
            return Err::null;
        case 7:
            return Err::div0;
        case 15:
            return Err::value;
        case 23:
            return Err::ref;
        case 29:
            return Err::name;
        case 36:
            return Err::num;
        default:
            return Err::na;
    }
}

std::string built_in_name(int number) {
    static constexpr const char* kNames[] = {
        "Consolidate_Area", "Auto_Open",       "Auto_Close",   "Extract",        "Database",
        "Criteria",         "Print_Area",      "Print_Titles", "Recorder",       "Data_Form",
        "Auto_Activate",    "Auto_Deactivate", "Sheet_Title",  "_FilterDatabase"};
    return number >= 0 && number < 14 ? kNames[number] : "Name";
}

std::string unicode_string(ByteView data, size_t& at, size_t count) {
    const bool wide_ones = (u8(data, at) & 1) != 0;
    ++at;
    const ByteView body = part(data, at, wide_ones ? 2 * count : count);
    at += wide_ones ? 2 * count : count;
    return wide_ones ? codepages::from_utf16(body) : codepages::from_latin1(body);
}

// ---------------------------------------------------------------- references
Decoder::Corner Decoder::corner(ByteView d, size_t i) const {
    if (kind_ == 5) {
        const int r = u16(d, i);
        return {r & 0x3FFF, u8(d, i + 2), (r & 0x8000) != 0, (r & 0x4000) != 0};
    }
    const int c = u16(d, i + (kind_ == 8 ? 2 : 4));
    return {kind_ == 8 ? u16(d, i) : static_cast<int>(u32(d, i) & 0xFFFFF), c & 0x3FFF, (c & 0x8000) != 0,
            (c & 0x4000) != 0};
}

std::pair<Decoder::Corner, Decoder::Corner> Decoder::area(ByteView d, size_t i) const {
    if (kind_ == 5) {
        const int r1 = u16(d, i), r2 = u16(d, i + 2);
        return {{r1 & 0x3FFF, u8(d, i + 4), (r1 & 0x8000) != 0, (r1 & 0x4000) != 0},
                {r2 & 0x3FFF, u8(d, i + 5), (r2 & 0x8000) != 0, (r2 & 0x4000) != 0}};
    }
    const size_t row = kind_ == 8 ? 2 : 4;
    const auto one = [&](size_t n) {
        const int c = u16(d, i + 2 * row + 2 * n);
        const int r = kind_ == 8 ? u16(d, i + n * row) : static_cast<int>(u32(d, i + n * row) & 0xFFFFF);
        return Corner{r, c & 0x3FFF, (c & 0x8000) != 0, (c & 0x4000) != 0};
    };
    return {one(0), one(1)};
}

// In shared formulas relative references are distances from the cell.
Decoder::Corner Decoder::moved(Corner p, Place home, bool near) const {
    if (near) {
        p.c = kind_ == 12 ? p.c : p.c & 0xFF;  // one byte of a distance
        p.r = p.rr ? (home.r + p.r) % rows() : p.r;
        p.c = p.cr ? (home.c + p.c) % cols() : p.c;
    }
    return p;
}

std::string Decoder::show(const Corner& a, const Corner& b) const {
    const auto col = [](const Corner& p) { return (p.cr ? "" : "$") + col_name(p.c); };
    const auto row = [](const Corner& p) { return (p.rr ? "" : "$") + std::to_string(p.r + 1); };
    if (a.r == 0 && b.r == rows() - 1) {
        return col(a) + ":" + col(b);
    }
    if (a.c == 0 && b.c == cols() - 1) {
        return row(a) + ":" + row(b);
    }
    return col(a) + row(a) + ":" + col(b) + row(b);
}

std::string Decoder::prefix(const std::string& first, const std::string& last) {
    if (first == last) {
        return quote_sheet(first) + "!";
    }
    return "'" + str::replace(first, "'", "''") + ":" + str::replace(last, "'", "''") + "'!";
}

std::string Decoder::prefix(size_t place) const {
    if (place >= places.size()) {
        throw Unreadable("sheet");
    }
    const Span& s = places[place];
    return s.what == Span::gone         ? "#REF!"
           : s.what == Span::other_file ? "[1]Sheet!"
                                        : prefix(s.first, s.last);
}

std::string Decoder::table(unsigned number, unsigned flags, int c1, int c2, Place home) const {
    const auto found = tables.find(number);
    if (found == tables.end()) {
        throw Unreadable("table");
    }
    const Table& t = found->second;
    const unsigned kind = flags & 3,
                   which = flags >> 2 & 0x1F;  // 1 all, 2 headers, 4 data, 8 totals, 16 this row
    Area2 a = t.area;
    if (kind != 0) {
        a.c2 = a.c1 + (kind == 2 ? c2 : c1);
        a.c1 += c1;
    }
    if ((which & 16) != 0) {
        a.r1 = a.r2 = home.r;
    } else if ((which & 1) == 0) {
        const int r1 = a.r1, r2 = a.r2;
        a.r1 = (which & 2) != 0 ? r1 : which == 8 ? r2 : r1 + t.head;
        a.r2 = which == 2 ? r1 : (which & 8) != 0 ? r2 : r2 - t.totals;
    }
    return quote_sheet(t.sheet) + "!" + range_name(a);
}

// A table of values: {1,2;3,4}
std::string Decoder::array(ByteView d, size_t& i) const {
    size_t cols = 0, rows = 0;
    if (kind_ == 12) {
        cols = u32(d, i);
        rows = u32(d, i + 4);
        i += 8;
    } else {
        cols = kind_ == 8 ? u8(d, i) + 1U : u8(d, i) == 0 ? 256U : u8(d, i);
        rows = u16(d, i + 1) + (kind_ == 8 ? 1U : 0U);
        i += 3;
    }
    if (i > d.size() || rows == 0 || cols == 0 || rows > 100000 || cols > 100000 || rows * cols > 100000) {
        throw Unreadable("array");
    }
    std::string out = "{";
    for (size_t r = 0; r < rows; ++r) {
        out += r > 0 ? ";" : "";
        for (size_t c = 0; c < cols; ++c) {
            out += c > 0 ? "," : "";
            if (i >= d.size()) {
                throw Unreadable("array");
            }
            const int t = u8(d, i++);
            const bool is_new = kind_ == 12;
            if (t == (is_new ? 0 : 1)) {
                out += number_text(f64(d, i));
                i += 8;
            } else if (t == (is_new ? 1 : 2)) {
                std::string s;
                if (is_new) {
                    const size_t n = u16(d, i);
                    s = codepages::from_utf16(part(d, i + 2, 2 * n));
                    i += 2 + 2 * n;
                } else if (kind_ == 8) {
                    const size_t n = u16(d, i);
                    i += 2;
                    s = unicode_string(d, i, n);
                } else {
                    const size_t n = u8(d, i);
                    s = codepages::decode(part(d, i + 1, n), codec);
                    i += 1 + n;
                }
                out += quoted(s);
            } else if (t == (is_new ? 2 : 4)) {
                out += u8(d, i) != 0 ? "TRUE" : "FALSE";
                i += is_new ? 1 : 8;
            } else if (t == (is_new ? 4 : 16)) {
                out += code(error(u8(d, i)));
                i += is_new ? 4 : 8;
            } else if (is_new) {
                throw Unreadable("array");
            } else {
                out += "\"\"";
                i += 8;
            }
        }
    }
    return out + "}";
}

// ---------------------------------------------------------------- tokens
std::string Decoder::text(ByteView d, ByteView extra, Place home, bool near) const {
    static constexpr const char* kBinary[] = {
        "+", "-", "*", "/", "^", "&", "<", "<=", "=", ">=", ">", "<>", " ", ",", ":"};
    std::vector<std::string> out;
    const auto pop = [&] {
        if (out.empty()) {
            throw Unreadable("nothing to take");
        }
        std::string s = std::move(out.back());
        out.pop_back();
        return s;
    };
    const auto need = [&](size_t end) {
        if (end > d.size()) {
            throw Unreadable("the end");
        }
    };
    const auto one = [&](const Corner& p) {
        return (p.cr ? "" : "$") + col_name(p.c) + (p.rr ? "" : "$") + std::to_string(p.r + 1);
    };
    const int k = kind_;
    size_t ex = 0;
    for (size_t i = 0; i < d.size();) {
        const int t = u8(d, i++);
        const int base = t < 0x20 ? t : (t & 0x1F) | 0x20;
        if (base >= 3 && base <= 17) {
            const std::string b = pop(), a = pop();
            out.push_back(a + kBinary[base - 3] + b);
        } else if (base == 0x12) {
            out.push_back("+" + pop());
        } else if (base == 0x13) {
            out.push_back("-" + pop());
        } else if (base == 0x14) {
            out.push_back(pop() + "%");
        } else if (base == 0x15) {
            out.push_back("(" + pop() + ")");
        } else if (base == 0x16) {
            out.emplace_back();
        } else if (base == 0x17) {
            std::string s;
            if (k == 12) {
                const size_t n = u16(d, i);
                s = codepages::from_utf16(part(d, i + 2, 2 * n));
                i += 2 + 2 * n;
            } else if (k == 8) {
                const size_t n = u8(d, i++);
                s = unicode_string(d, i, n);
            } else {
                const size_t n = u8(d, i);
                s = codepages::decode(part(d, i + 1, n), codec);
                i += 1 + n;
            }
            need(i);
            out.push_back(quoted(s));
        } else if (base == 0x18 && k == 12) {  // a part of a table
            if (u8(d, i) != 0x19) {
                throw Unreadable("list");
            }
            out.push_back(table(u32(d, i + 5), u16(d, i + 3), u16(d, i + 9), u16(d, i + 11), home));
            i += 13;
        } else if (base == 0x19) {
            const int flags = u8(d, i);
            const size_t n = u16(d, i + 1);
            i += 3 + ((flags & 4) != 0 ? 2 * (n + 1) : 0);
            if ((flags & 0x10) != 0) {
                out.push_back("SUM(" + pop() + ")");
            }
        } else if (base == 0x1C) {
            out.emplace_back(code(error(u8(d, i++))));
        } else if (base == 0x1D) {
            out.emplace_back(u8(d, i++) != 0 ? "TRUE" : "FALSE");
        } else if (base == 0x1E) {
            out.push_back(std::to_string(u16(d, i)));
            i += 2;
        } else if (base == 0x1F) {
            need(i + 8);
            out.push_back(number_text(f64(d, i)));
            i += 8;
        } else if (base == 0x20) {
            out.push_back(array(extra, ex));
            i += k == 12 ? 14 : 7;
        } else if (base == 0x21 || base == 0x22) {
            int number = 0, count = 0;
            if (base == 0x21) {
                number = u16(d, i);
                i += 2;
                count = function(number).count;
                if (count < 0) {
                    throw Unreadable(function(number).name);
                }
            } else {
                count = u8(d, i) & 0x7F;
                number = u16(d, i + 1) & 0x7FFF;
                i += 3;
            }
            if (static_cast<size_t>(count) > out.size()) {
                throw Unreadable("arguments");
            }
            std::vector<std::string> args(std::make_move_iterator(out.end() - count),
                                          std::make_move_iterator(out.end()));
            out.resize(out.size() - static_cast<size_t>(count));
            std::string name;
            if (base == 0x22 && number == 255) {  // its name is the first argument
                if (args.empty()) {
                    throw Unreadable("function without a name");
                }
                name = args[0].substr(args[0].rfind('!') + 1);
                args.erase(args.begin());
                while (str::lower(name).starts_with("_xlfn.") || str::lower(name).starts_with("_xlws.")) {
                    name.erase(0, 6);
                }
            } else {
                name = function(number).name;
            }
            // (A1,B2) as one argument needs its brackets, which are a token of their own
            out.push_back(name + "(" + str::join(args, ",") + ")");
        } else if (base == 0x23) {
            const size_t n = k == 12 ? u32(d, i) : u16(d, i);
            i += k == 5 ? 14 : 4;
            if (n < 1 || n > names.size()) {
                throw Unreadable("name");
            }
            out.push_back(names[n - 1]);
        } else if (base == 0x24 || base == 0x2C) {
            need(i + cell_size());
            out.push_back(one(moved(corner(d, i), home, base == 0x2C)));
            i += cell_size();
        } else if (base == 0x25 || base == 0x2D) {
            need(i + 2 * cell_size());
            const auto [a, b] = area(d, i);
            out.push_back(show(moved(a, home, base == 0x2D), moved(b, home, base == 0x2D)));
            i += 2 * cell_size();
        } else if (base >= 0x26 && base <= 0x28) {
            i += 6;
            if (base == 0x26 && k != 5) {  // a list of areas lies after the formula
                const size_t n = k == 12 ? u32(extra, ex) : u16(extra, ex);
                ex += k == 12 ? 4 + 16 * n : 2 + 8 * n;
            }
        } else if (base == 0x29 || base == 0x2E || base == 0x2F) {
            i += 2;
        } else if (base == 0x2A) {
            out.emplace_back("#REF!");
            i += cell_size();
        } else if (base == 0x2B) {
            out.emplace_back("#REF!");
            i += 2 * cell_size();
        } else if (base == 0x39) {
            int n = 0;
            size_t name = 0;
            if (k == 5) {
                n = std::abs(s16(d, i));
                name = u16(d, i + 10);
                i += 24;
            } else {
                n = u16(d, i);
                name = k == 8 ? u16(d, i + 2) : u32(d, i + 2);
                i += 6;
            }
            const auto got = externals.find({n, static_cast<int>(name)});
            if (got != externals.end()) {
                out.push_back(got->second);
            } else if (static_cast<size_t>(n) < places.size() &&
                       places[static_cast<size_t>(n)].what == Span::own && name >= 1 &&
                       name <= names.size()) {
                out.push_back(names[name - 1]);
            } else {
                throw Unreadable("name of another file");
            }
        } else if (base >= 0x3A && base <= 0x3D) {
            std::string head;
            if (k == 5) {  // the sheet is written in the reference itself
                const int first = s16(d, i + 10), last = s16(d, i + 12);
                const auto known = [&](int n) { return n >= 0 && static_cast<size_t>(n) < sheets.size(); };
                head = s16(d, i) >= 0 ? "[1]Sheet!"
                       : known(first) && known(last)
                           ? prefix(sheets[static_cast<size_t>(first)], sheets[static_cast<size_t>(last)])
                           : "#REF!";
                i += 14;
            } else {
                head = base < 0x3C ? prefix(u16(d, i)) : "#REF!";
                i += 2;
            }
            std::string ref;
            if (base == 0x3A || base == 0x3C) {
                need(i + cell_size());
                ref = one(moved(corner(d, i), home, near));
                i += cell_size();
            } else {
                need(i + 2 * cell_size());
                const auto [a, b] = area(d, i);
                ref = show(moved(a, home, near), moved(b, home, near));
                i += 2 * cell_size();
            }
            out.push_back(base >= 0x3C || head == "#REF!" ? "#REF!" : head + ref);
        } else {
            throw Unreadable("token " + std::to_string(t));
        }
    }
    if (out.size() != 1) {
        throw Unreadable("parts");
    }
    return "=" + out[0];
}

}  // namespace dornix::biff
