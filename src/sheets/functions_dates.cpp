// Dates, looking up, information, money.
#include <algorithm>
#include <set>

#include "function_parts.h"
#include "numfmt.h"
#include "str.h"

namespace dornix::fn {

using dates::Date;

dates::DateTime moment(double v) {
    const auto t = numfmt::from_serial(v);
    need(t.has_value());
    return *t;
}

double days360(double a_, double b_, bool european) {
    const Date a = day_of(a_), b = day_of(b_);
    const double base = (b.year - a.year) * 360 + (b.month - a.month) * 30;
    const int d1 = std::min(a.day, 30);
    const int d2 = european ? std::min(b.day, 30) : b.day == 31 && d1 == 30 ? 30 : b.day;
    return base + d2 - d1;
}

double year_part(double a, double b, int basis) {
    if (a > b) {
        std::swap(a, b);
    }
    const Date x = day_of(a), y = day_of(b);
    const double n = static_cast<double>(y - x);
    if (basis == 0 || basis == 4) {
        return days360(a, b, false) / 360;
    }
    if (basis == 1) {
        double days = 0;
        for (int k = x.year; k <= y.year; ++k) {
            days += dates::is_leap(k) ? 366 : 365;
        }
        return n / (days / (y.year - x.year + 1));
    }
    return n / (basis == 2 ? 360 : 365);
}

double edate(double d, double months, bool end_of_month) {
    const Date day = day_of(d);
    need(std::fabs(months) < 200000);
    const double n = day.year * 12.0 + day.month - 1 + std::trunc(months);
    need(n >= 1900 * 12 && n < 10000 * 12);
    Date out = dates::add_months({day.year, day.month, 1}, static_cast<long>(months));
    const int last = dates::days_in(out.year, out.month);
    out.day = end_of_month ? last : std::min(day.day, last);
    return numfmt::to_serial(out);
}

namespace {

double datedif(const Date& a, const Date& b, const std::string& unit) {
    need(a <= b);
    const int months = (b.year - a.year) * 12 + b.month - a.month - (b.day < a.day ? 1 : 0);
    if (unit == "D") {
        return static_cast<double>(b - a);
    }
    if (unit == "M") {
        return months;
    }
    if (unit == "Y") {
        return months / 12;
    }
    if (unit == "YM") {
        return months % 12;
    }
    if (unit == "MD") {
        if (b.day >= a.day) {
            return b.day - a.day;
        }
        Date before = Date{b.year, b.month, 1} + -1;
        before.day = std::min(a.day, before.day);
        return static_cast<double>(b - before);
    }
    if (unit == "YD") {
        Date start{b.year, a.month, a.day};
        if (!dates::is_valid(start)) {
            start = {b.year, 3, 1};
        }
        if (start > b) {
            start = {b.year - 1, start.month, std::min(start.day, start.month == 2 ? 28 : start.day)};
        }
        return static_cast<double>(b - start);
    }
    fail(Err::num);
}

std::set<double> holidays(const Args& a, size_t i) {
    std::set<double> out;
    if (given(a, i)) {
        for (const double d : numbers_of(a[i])) {
            out.insert(std::floor(d));
        }
    }
    return out;
}

bool works(double serial) {  // serial % 7: 0 Saturday, 1 Sunday
    return std::fmod(serial, 7) > 1;
}

}  // namespace

void add_dates(Table& def) {
    using enum Takes;
    def("TODAY", "", "date", values, [](const Args&) -> Value { return numfmt::to_serial(dates::today()); });
    def("NOW", "", "date", values, [](const Args&) -> Value { return numfmt::to_serial(dates::now()); });
    def.simple("YEAR", "date", [](double d) -> double { return day_of(d).year; }, "date");
    def.simple("MONTH", "date", [](double d) -> double { return day_of(d).month; }, "date");
    def.simple("DAY", "date", [](double d) -> double { return day_of(d).day; }, "date");
    def.simple("HOUR", "time", [](double d) -> double { return moment(d).time.hour; }, "date");
    def.simple("MINUTE", "time", [](double d) -> double { return moment(d).time.minute; }, "date");
    def.simple("SECOND", "time", [](double d) -> double { return moment(d).time.second; }, "date");
    def.simple(
        "ISOWEEKNUM", "date", [](double d) -> double { return dates::iso_week(day_of(d)).week; }, "date");
    def("DATE", "year, month, day", "date", values, [](const Args& a) -> Value {
        double y = int_of(a, 0), m = int_of(a, 1);
        const double d = int_of(a, 2);
        y += y >= 0 && y < 1900 ? 1900 : 0;
        y += std::floor((m - 1) / 12);
        m -= 12 * std::floor((m - 1) / 12);
        need(y >= 1900 && y <= 9999);
        const double n = numfmt::to_serial(Date{static_cast<int>(y), static_cast<int>(m), 1}) + d - 1;
        need(n >= 0 && n < numfmt::kMaxSerial);
        return n;
    });
    def("TIME", "hour, minute, second", "date", values, [](const Args& a) -> Value {
        const double t = (int_of(a, 0) * 3600 + int_of(a, 1) * 60 + int_of(a, 2)) / 86400;
        return t - std::floor(t);
    });
    def.simple("DATEVALUE", "text", [](double v) { return std::floor(v); }, "date");
    def.simple("TIMEVALUE", "text", [](double v) { return v - std::floor(v); }, "date");
    def("DAYS", "end, start", "date", values,
        [](const Args& a) -> Value { return std::floor(num(a, 0)) - std::floor(num(a, 1)); });
    def("WEEKDAY", "date, [type]", "date", values, [](const Args& a) -> Value {
        const int w = dates::weekday(day_of(num(a, 0)));
        const int kind = static_cast<int>(int_of(a, 1, 1));
        if (kind == 1) {
            return (w + 1) % 7 + 1;
        }
        if (kind == 2 || kind == 3) {
            return w + (kind == 2 ? 1 : 0);
        }
        need(kind >= 11 && kind <= 17);
        return (w - (kind - 11) + 7) % 7 + 1;
    });
    def("WEEKNUM", "date, [type]", "date", values, [](const Args& a) -> Value {
        const Date d = day_of(num(a, 0));
        const int kind = static_cast<int>(int_of(a, 1, 1));
        if (kind == 21) {
            return dates::iso_week(d).week;
        }
        const int first = kind == 1 || kind == 17 ? 6 : kind == 2 ? 0 : ((kind - 11) % 7 + 7) % 7;
        const Date january{d.year, 1, 1};
        return (d - january + (dates::weekday(january) - first + 7) % 7) / 7 + 1;
    });
    def("EDATE", "date, months", "date", values,
        [](const Args& a) -> Value { return edate(num(a, 0), int_of(a, 1), false); });
    def("EOMONTH", "date, months", "date", values,
        [](const Args& a) -> Value { return edate(num(a, 0), int_of(a, 1), true); });
    def("DATEDIF", "start, end, unit", "date", values, [](const Args& a) -> Value {
        return datedif(day_of(num(a, 0)), day_of(num(a, 1)), str::upper(to_text(a[2])));
    });
    def("DAYS360", "start, end, [european]", "date", values,
        [](const Args& a) -> Value { return days360(num(a, 0), num(a, 1), num(a, 2, 0) != 0); });
    def("YEARFRAC", "start, end, [basis]", "date", values, [](const Args& a) -> Value {
        return year_part(num(a, 0), num(a, 1), static_cast<int>(int_of(a, 2, 0)));
    });
    def("NETWORKDAYS", "start, end, [holidays]", "date", refs, [](const Args& args) -> Value {
        double a = std::floor(one_num(args, 0)), b = std::floor(one_num(args, 1));
        const int sign = a <= b ? 1 : -1;
        if (a > b) {
            std::swap(a, b);
        }
        need(a >= 0 && b < 1e9);
        const double weeks = std::floor((b - a + 1) / 7), rest = b - a + 1 - weeks * 7;
        double n = weeks * 5;
        for (double i = 0; i < rest; ++i) {
            n += works(a + i) ? 1 : 0;
        }
        for (const double d : holidays(args, 2)) {
            n -= a <= d && d <= b && works(d) ? 1 : 0;
        }
        return sign * n;
    });
    def("WORKDAY", "start, days, [holidays]", "date", refs, [](const Args& a) -> Value {
        double d = std::floor(one_num(a, 0)), n = whole(one_num(a, 1));
        const auto free = holidays(a, 2);
        const double step = n >= 0 ? 1 : -1;
        need(std::fabs(n) <= 1000000);
        while (n != 0) {
            d += step;
            need(d >= 0);
            if (works(d) && !free.contains(d)) {
                n -= step;
            }
        }
        return d;
    });
}

// ---------------------------------------------------------------- looking up
namespace {

int kind_of(const Value& v) {
    return v.is_number() || v.empty() ? 0 : v.is_text() ? 1 : v.is_bool() ? 2 : 3;
}
bool same_kind(const Value& a, const Value& b) {
    return !a.empty() && kind_of(a) == kind_of(b);
}

// The index of a value, or -1. approx: sorted values, the last one that is not greater.
long find_value(const Value& what, const std::vector<Value>& vals, bool approx) {
    if (what.is_error()) {
        fail(what.error());
    }
    const long n = static_cast<long>(vals.size());
    if (!approx) {
        const bool wild = what.is_text() && has_wild(what.text());
        const std::string low = what.is_text() ? str::lower(what.text()) : "";
        for (long i = 0; i < n; ++i) {
            const Value& v = vals[static_cast<size_t>(i)];
            if (v.empty() || v.is_error()) {
                continue;
            }
            if (what.is_text()
                    ? v.is_text() && (wild ? wild_match(what.text(), v.text()) : str::lower(v.text()) == low)
                    : same_kind(v, what) && compare(v, what) == 0) {
                return i;
            }
        }
        return -1;
    }
    long lo = 0, hi = n - 1, best = -1;
    while (lo <= hi) {
        const long mid = (lo + hi) / 2;
        long j = mid;
        while (j <= hi && !same_kind(vals[static_cast<size_t>(j)], what)) {  // skip cells of another type
            ++j;
        }
        if (j > hi) {
            hi = mid - 1;
        } else if (compare(vals[static_cast<size_t>(j)], what) <= 0) {
            best = j;
            lo = j + 1;
        } else {
            hi = mid - 1;
        }
    }
    return best;
}

Value get(const ArrPtr& a, double i, double j) {
    need(i >= 0 && i < a->height() && j >= 0 && j < a->width(), Err::ref);
    if (dynamic_cast<const Range*>(a.get()) == nullptr) {
        need(i < static_cast<double>(a->rows().size()), Err::ref);
    }
    return one(a->at(static_cast<int>(i), static_cast<int>(j)));
}

// The first column or row. Only it is calculated: the rest of the table may need this very cell.
std::vector<Value> edge_of(const ArrPtr& a, bool across) {
    std::vector<Value> out;
    if (const auto* r = dynamic_cast<const Range*>(a.get())) {
        const Area2 u = r->used();
        const int n = across ? u.width() : u.height();
        for (int i = 0; i < n; ++i) {
            out.push_back(across ? r->at(0, i) : r->at(i, 0));
        }
        return out;
    }
    for (int i = 0; i < (across ? a->width() : a->height()); ++i) {
        out.push_back(across ? a->at(0, i) : a->at(i, 0));
    }
    return out;
}

Value table_lookup(const Args& a, bool across) {
    const ArrPtr t = table(a[1]);
    const double line = std::floor(one_num(a, 2));
    need(line >= 1, Err::value);
    need(line <= (across ? t->height() : t->width()), Err::ref);
    const bool approx = a.size() < 4 ? true : a[3].empty() ? false : to_bool(one(a[3]));
    const long i = find_value(one(a[0]), edge_of(t, across), approx);
    need(i >= 0, Err::na);
    const auto k = static_cast<double>(i);
    return across ? get(t, line - 1, k) : get(t, k, line - 1);
}

Value vector_get(const Value& v, long i) {
    const ArrPtr a = table(v);
    const auto k = static_cast<double>(i);
    return a->width() == 1 ? get(a, k, 0) : get(a, 0, k);
}

long xfind(const Value& what, const std::vector<Value>& vals, int mode, int search) {
    const long n = static_cast<long>(vals.size());
    const bool wild = mode == 2 && what.is_text() && has_wild(what.text());
    long best = -1;
    for (long k = 0; k < n; ++k) {
        const long i = search < 0 ? n - 1 - k : k;
        const Value& v = vals[static_cast<size_t>(i)];
        if ((v.empty() && !what.empty()) || v.is_error()) {
            continue;
        }
        if (wild) {
            if (v.is_text() && wild_match(what.text(), v.text())) {
                return i;
            }
            continue;
        }
        if (!same_kind(v, what)) {
            continue;
        }
        const int r = compare(v, what);
        if (r == 0) {
            return i;
        }
        if ((mode == -1 && r < 0 && (best < 0 || compare(v, vals[static_cast<size_t>(best)]) > 0)) ||
            (mode == 1 && r > 0 && (best < 0 || compare(v, vals[static_cast<size_t>(best)]) < 0))) {
            best = i;
        }
    }
    return best;
}

const Range& range_arg(const Value& v) {
    const Range* r = range_of(v);
    need(r != nullptr, Err::value);
    return *r;
}
Value make_range(const Range& like, const Area2& a) {
    return ArrPtr(std::make_shared<Range>(like.engine, like.sheet, a));
}

const Cell* formula_cell(const Value& v) {
    const Range& r = range_arg(v);
    const Cell* cell = r.sheet.cell(r.area.r1, r.area.c1);
    return cell != nullptr && cell->is_formula() ? cell : nullptr;
}

// "R1C1" or "R[-1]C[2]" as "A1"
std::string from_r1c1(const std::string& text, int r0, int c0) {
    const std::string s = str::upper(str::trim(text));
    size_t i = 0;
    const auto line = [&](char letter, int here) {
        need(i < s.size() && s[i] == letter, Err::ref);
        ++i;
        const bool relative = i < s.size() && s[i] == '[';
        i += relative ? 1 : 0;
        const size_t from = i;
        while (i < s.size() && (str::is_digits(s.substr(i, 1)) || (relative && i == from && s[i] == '-'))) {
            ++i;
        }
        const std::string n = s.substr(from, i - from);
        if (relative) {
            need(i < s.size() && s[i] == ']', Err::ref);
            ++i;
        }
        const int v = static_cast<int>(str::to_int(n));
        return n.empty() || relative ? here + v : v - 1;
    };
    const int r = line('R', r0);
    const int c = line('C', c0);
    need(i == s.size() && r >= 0 && c >= 0, Err::ref);
    return cell_name(r, c);
}

}  // namespace

void add_lookup(Table& def) {
    using enum Takes;
    for (const bool column : {false, true}) {
        def.lazy(column ? "COLUMN" : "ROW", "[cell]", "lookup",
                 [column](Engine& eng, const Sheet& s, const Nodes& n) -> Value {
                     if (n.empty() || n[0] == nullptr) {
                         const auto* at = eng.where();
                         return at == nullptr ? 1 : (column ? at->c : at->r) + 1;
                     }
                     const Value v = eng.ref(*n[0], s);
                     const Area2 a = range_arg(v).area;
                     if (column) {
                         std::vector<Value> row;
                         for (int c = a.c1; c <= a.c2; ++c) {
                             row.emplace_back(c + 1);
                         }
                         return row.size() == 1 ? row[0] : make_array({std::move(row)});
                     }
                     if (a.height() == 1) {
                         return a.r1 + 1;
                     }
                     Rows rows;
                     for (int r = a.r1; r <= std::min(a.r2, a.r1 + 99999); ++r) {
                         rows.push_back({r + 1});
                     }
                     return make_array(std::move(rows));
                 });
    }
    def("ROWS", "range", "lookup", refs, [](const Args& a) -> Value { return table(a[0])->height(); });
    def("COLUMNS", "range", "lookup", refs, [](const Args& a) -> Value { return table(a[0])->width(); });
    def("ADDRESS", "row, column, [type], [a1], [sheet]", "lookup", values, [](const Args& a) -> Value {
        const double r = int_of(a, 0), c = int_of(a, 1), kind = int_of(a, 2, 1);
        need(r >= 1 && r <= kMaxRows && c >= 1 && c <= kMaxCols && kind >= 1 && kind <= 4, Err::value);
        const std::string s = std::string(kind == 1 || kind == 3 ? "$" : "") +
                              col_name(static_cast<int>(c) - 1) + (kind <= 2 ? "$" : "") +
                              std::to_string(static_cast<int>(r));
        return given(a, 4) ? quote_sheet(to_text(a[4])) + "!" + s : s;
    });
    def.lazy("CHOOSE", "index, value, ...", "lookup",
             [](Engine& eng, const Sheet& s, const Nodes& n) -> Value {
                 const double i = whole(to_number(arg(eng, s, n, 0)));
                 need(i >= 1 && i < static_cast<double>(n.size()), Err::value);
                 const NodePtr& k = n[static_cast<size_t>(i)];
                 return k == nullptr ? Value(0) : eng.ref(*k, s);
             });
    def("VLOOKUP", "value, table, column, [approximate]", "lookup", refs,
        [](const Args& a) { return table_lookup(a, false); });
    def("HLOOKUP", "value, table, row, [approximate]", "lookup", refs,
        [](const Args& a) { return table_lookup(a, true); });
    def("LOOKUP", "value, range, [result_range]", "lookup", refs, [](const Args& a) -> Value {
        const ArrPtr t = table(a[1]);
        if (!given(a, 2) && t->width() > 1 && t->height() > 1) {
            const bool across = t->width() > t->height();
            const long i = find_value(one(a[0]), edge_of(t, across), true);
            need(i >= 0, Err::na);
            const auto k = static_cast<double>(i);
            return across ? get(t, t->height() - 1, k) : get(t, k, t->width() - 1);
        }
        const long i = find_value(one(a[0]), column_of(a[1]), true);
        need(i >= 0, Err::na);
        return vector_get(given(a, 2) ? a[2] : a[1], i);
    });
    def("MATCH", "value, range, [type]", "lookup", refs, [](const Args& a) -> Value {
        const auto vals = column_of(a[1]);
        const double kind = a.size() < 3 ? 1 : one_num(a, 2);
        const Value what = one(a[0]);
        long i = -1;
        if (kind >= 0) {
            i = find_value(what, vals, kind > 0);
        } else {
            for (size_t j = 0; j < vals.size(); ++j) {
                if (same_kind(vals[j], what)) {
                    if (compare(vals[j], what) < 0) {
                        break;
                    }
                    i = static_cast<long>(j);
                }
            }
        }
        need(i >= 0, Err::na);
        return i + 1;
    });
    def("XLOOKUP", "value, range, result_range, [if_not_found], [match], [search]", "lookup", refs,
        [](const Args& a) -> Value {
            const long i = xfind(one(a[0]), column_of(a[1]), static_cast<int>(one_num(a, 4)),
                                 static_cast<int>(one_num(a, 5, 1)));
            if (i < 0) {
                need(given(a, 3), Err::na);
                return one(a[3]);
            }
            const ArrPtr res = table(a[2]);
            if (table(a[1])->width() == 1 && res->width() > 1) {
                need(static_cast<size_t>(i) < res->rows().size(), Err::ref);
                return make_array({res->rows()[static_cast<size_t>(i)]});
            }
            return vector_get(a[2], i);
        });
    def("XMATCH", "value, range, [match], [search]", "lookup", refs, [](const Args& a) -> Value {
        const long i = xfind(one(a[0]), column_of(a[1]), static_cast<int>(one_num(a, 2)),
                             static_cast<int>(one_num(a, 3, 1)));
        need(i >= 0, Err::na);
        return i + 1;
    });
    def("INDEX", "range, row, [column], [area]", "lookup", refs, [](const Args& a) -> Value {
        need(std::floor(one_num(a, 3, 1)) == 1, Err::ref);
        const ArrPtr t = table(a[0]);
        double r = whole(one_num(a, 1)), c = 0;
        if (!given(a, 2)) {
            if (t->height() == 1 && t->width() > 1) {
                c = r;
                r = 1;
            } else {
                c = t->width() > 1 ? 0 : 1;
            }
        } else {
            c = whole(one_num(a, 2));
        }
        need(r >= 0 && c >= 0, Err::value);
        need(r <= t->height() && c <= t->width(), Err::ref);
        const int y = static_cast<int>(r) - 1, x = static_cast<int>(c) - 1;
        if (const auto* range = dynamic_cast<const Range*>(t.get())) {
            Area2 at = range->area;
            if (y >= 0) {
                at.r1 = at.r2 = at.r1 + y;
            }
            if (x >= 0) {
                at.c1 = at.c2 = at.c1 + x;
            }
            return make_range(*range, at);
        }
        Rows out;
        for (int i = 0; i < t->height(); ++i) {
            if (y < 0 || i == y) {
                const auto& row = t->rows()[static_cast<size_t>(i)];
                out.push_back(x < 0 ? row : std::vector<Value>{row[static_cast<size_t>(x)]});
            }
        }
        return make_array(std::move(out));
    });
    def("OFFSET", "cell, rows, columns, [height], [width]", "lookup", refs, [](const Args& a) -> Value {
        const Range& at = range_arg(a[0]);
        const double r = at.area.r1 + whole(one_num(a, 1)), c = at.area.c1 + whole(one_num(a, 2));
        const double h = given(a, 3) ? whole(one_num(a, 3)) : at.height();
        const double w = given(a, 4) ? whole(one_num(a, 4)) : at.width();
        need(r >= 0 && c >= 0 && h >= 1 && w >= 1 && r + h <= kMaxRows && c + w <= kMaxCols, Err::ref);
        const int y = static_cast<int>(r), x = static_cast<int>(c);
        return make_range(at, {y, x, y + static_cast<int>(h) - 1, x + static_cast<int>(w) - 1});
    });
    def.lazy(
        "INDIRECT", "text, [a1_style]", "lookup", [](Engine& eng, const Sheet& s, const Nodes& n) -> Value {
            std::string text = to_text(one(arg(eng, s, n, 0)));
            if (n.size() > 1 && n[1] != nullptr && to_number(one(arg(eng, s, n, 1))) == 0) {
                const size_t bang = text.rfind('!');
                const std::string head = bang == text.npos ? "" : text.substr(0, bang + 1);
                const auto* at = eng.where();
                std::vector<std::string> parts;
                for (const std::string& p : str::split(text.substr(head.size()), ':')) {
                    parts.push_back(from_r1c1(p, at == nullptr ? 0 : at->r, at == nullptr ? 0 : at->c));
                }
                text = head + str::join(parts, ":");
            }
            NodePtr tree;
            try {
                tree = parse(text);
            } catch (const FormulaError&) {
                fail(Err::ref);
            }
            need(tree->kind == Node::cell || tree->kind == Node::range || tree->kind == Node::name, Err::ref);
            return eng.ref(*tree, s);
        });
    def("TRANSPOSE", "range", "lookup", refs, [](const Args& a) -> Value {
        const ArrPtr source = table(a[0]);
        const Rows& rows = source->rows();
        Rows out(rows.empty() ? 0 : rows[0].size());
        for (const auto& row : rows) {
            for (size_t j = 0; j < out.size(); ++j) {
                out[j].push_back(row[j]);
            }
        }
        return make_array(std::move(out));
    });
    def("HYPERLINK", "address, [name]", "lookup", values,
        [](const Args& a) -> Value { return given(a, 1) ? a[1] : Value(to_text(a[0])); });

    const auto info = [&](const char* name, bool (*test)(const Value&)) {
        def.lazy(name, "value", "info", [test](Engine& eng, const Sheet& s, const Nodes& n) -> Value {
            Value v;
            try {
                v = arg(eng, s, n, 0);
                v = v.is_array() ? v.array()->first() : v;
            } catch (const XlError& e) {
                v = e.code;
            }
            return test(v);
        });
    };
    info("ISBLANK", [](const Value& v) { return v.empty(); });
    info("ISNUMBER", [](const Value& v) { return v.is_number(); });
    info("ISTEXT", [](const Value& v) { return v.is_text(); });
    info("ISNONTEXT", [](const Value& v) { return !v.is_text(); });
    info("ISLOGICAL", [](const Value& v) { return v.is_bool(); });
    info("ISERROR", [](const Value& v) { return v.is_error(); });
    info("ISERR", [](const Value& v) { return v.is_error() && v.error() != Err::na; });
    info("ISNA", [](const Value& v) { return v.is_error() && v.error() == Err::na; });
    const auto of_error = [&](const char* name, double (*fn)(const Value&)) {
        def.lazy(name, "value", "info", [fn](Engine& eng, const Sheet& s, const Nodes& n) -> Value {
            Value v;
            try {
                v = arg(eng, s, n, 0);
                v = v.is_array() ? v.array()->first() : v;
            } catch (const XlError& e) {
                v = e.code;
            }
            return fn(v);
        });
    };
    of_error("TYPE", [](const Value& v) -> double {
        return v.is_error() ? 16 : v.is_bool() ? 4 : v.is_text() ? 2 : 1;
    });
    of_error("ERROR.TYPE", [](const Value& v) -> double {
        need(v.is_error(), Err::na);
        switch (v.error()) {
            case Err::null:
                return 1;
            case Err::div0:
                return 2;
            case Err::value:
                return 3;
            case Err::ref:
                return 4;
            case Err::name:
                return 5;
            case Err::num:
                return 6;
            case Err::na:
                return 7;
            default:
                fail(Err::na);
        }
    });
    def("ISEVEN", "number", "info", values,
        [](const Args& a) -> Value { return std::fmod(int_of(a, 0), 2) == 0; });
    def("ISODD", "number", "info", values,
        [](const Args& a) -> Value { return std::fmod(int_of(a, 0), 2) != 0; });
    def("N", "value", "info", values, [](const Args& a) -> Value { return a[0].is_text() ? 0 : num(a, 0); });
    def("NA", "", "info", values, [](const Args&) -> Value { fail(Err::na); });
    def("ISFORMULA", "cell", "info", refs,
        [](const Args& a) -> Value { return formula_cell(a[0]) != nullptr; });
    def("FORMULATEXT", "cell", "info", refs, [](const Args& a) -> Value {
        const Cell* c = formula_cell(a[0]);
        need(c != nullptr, Err::na);
        return c->v;
    });
    def("CELL", "what, cell", "info", refs, [](const Args& a) -> Value {
        const std::string what = str::lower(to_text(one(a[0])));
        const Range& r = range_arg(a[1]);
        const auto is = [&](std::initializer_list<const char*> names) {
            return std::find(names.begin(), names.end(), what) != names.end();
        };
        if (is({"address", "adresse", "адрес"})) {
            return "$" + col_name(r.area.c1) + "$" + std::to_string(r.area.r1 + 1);
        }
        if (is({"row", "ligne", "строка"})) {
            return r.area.r1 + 1;
        }
        if (is({"col", "colonne", "столбец"})) {
            return r.area.c1 + 1;
        }
        if (is({"contents", "contenu", "содержимое"})) {
            return one(a[1]);
        }
        need(is({"type", "тип"}), Err::value);
        const Value v = r.first();
        return v.empty() ? "b" : v.is_text() ? "l" : "v";
    });
    def.lazy("ISREF", "value", "info", [](Engine& eng, const Sheet& s, const Nodes& n) -> Value {
        try {
            return n[0] != nullptr && range_of(eng.ref(*n[0], s)) != nullptr;
        } catch (const XlError&) {
            return false;
        }
    });
    def.lazy("AREAS", "range", "lookup", [](Engine& eng, const Sheet& s, const Nodes& n) -> Value {
        need(n[0] != nullptr, Err::value);
        if (n[0]->kind == Node::areas) {
            return n[0]->kids.size();
        }
        need(range_of(eng.ref(*n[0], s)) != nullptr, Err::value);
        return 1;
    });
    def("INFO", "text", "info", values, [](const Args& a) -> Value {
        const std::string what = str::lower(to_text(a[0]));
        if (what == "numfile") {
            return 1;
        }
        need(what == "recalc" || what == "system" || what == "release", Err::value);
        return what == "recalc" ? "Automatic" : what == "system" ? "pcdos" : "16.0";
    });
}

// ---------------------------------------------------------------- money
namespace {

// ((1+rate)^n, what one payment of 1 is worth at the end)
std::pair<double, double> annuity(double rate, double n, double kind) {
    if (rate == 0) {
        return {1, n};
    }
    const double q = std::pow(1 + rate, n);
    return {q, (1 + rate * kind) * (q - 1) / rate};
}

double future(double rate, double n, double pmt, double pv, double kind) {
    const auto [q, s] = annuity(rate, n, kind);
    return finite(-(pv * q + pmt * s));
}

double npv_at(const std::vector<double>& v, double r, double scale) {
    double i = 0;
    return sum_of(v, [&](double x) { return x / scale / std::pow(1 + r, i++); });
}

double largest_size(const std::vector<double>& v) {
    double m = 0;
    for (const double x : v) {
        m = std::max(m, std::fabs(x));
    }
    return m;
}
void need_both_signs(const std::vector<double>& v) {
    need(!v.empty() && *std::min_element(v.begin(), v.end()) < 0 &&
         *std::max_element(v.begin(), v.end()) > 0);
}

double by_dates(const std::vector<double>& v, const std::vector<double>& d, double r, double scale) {
    std::vector<double> parts;
    for (size_t i = 0; i < v.size(); ++i) {
        parts.push_back(v[i] / scale / std::pow(1 + r, (d[i] - d[0]) / 365));
    }
    return exact_sum(parts);
}

}  // namespace

double annuity_payment(double rate, double n, double pv, double fv, double kind) {
    const auto [q, s] = annuity(rate, n, kind);
    need(s != 0);
    return finite(-(pv * q + fv) / s);
}

std::pair<double, double> interest(double rate, double per, double n, double pv, double fv, double kind) {
    need(per >= 1 && per <= n);
    const double pay = annuity_payment(rate, n, pv, fv, kind);
    if (per == 1 && kind != 0) {
        return {0, pay};
    }
    const double i = future(rate, per - 1, pay, pv, kind) * rate;
    return {kind != 0 ? i / (1 + rate) : i, pay};
}

void add_money(Table& def) {
    using enum Takes;
    def("PMT", "rate, periods, present, [future], [type]", "money", values, [](const Args& a) -> Value {
        return annuity_payment(num(a, 0), num(a, 1), num(a, 2), num(a, 3, 0), num(a, 4, 0));
    });
    def("FV", "rate, periods, payment, [present], [type]", "money", values, [](const Args& a) -> Value {
        return future(num(a, 0), num(a, 1), num(a, 2), num(a, 3, 0), num(a, 4, 0));
    });
    def("PV", "rate, periods, payment, [future], [type]", "money", values, [](const Args& a) -> Value {
        const auto [q, s] = annuity(num(a, 0), num(a, 1), num(a, 4, 0));
        return finite(-(num(a, 3, 0) + num(a, 2) * s) / q);
    });
    def("NPER", "rate, payment, present, [future], [type]", "money", values, [](const Args& a) -> Value {
        const double rate = num(a, 0), pmt = num(a, 1), pv = num(a, 2), fv = num(a, 3, 0),
                     kind = num(a, 4, 0);
        if (rate == 0) {
            need(pmt != 0);
            return -(pv + fv) / pmt;
        }
        const double x = pmt * (1 + rate * kind) / rate;
        need(pv + x != 0 && (x - fv) / (pv + x) > 0);
        return std::log((x - fv) / (pv + x)) / std::log(1 + rate);
    });
    def("IPMT", "rate, period, periods, present, [future], [type]", "money", values,
        [](const Args& a) -> Value {
            return finite(
                interest(num(a, 0), num(a, 1), num(a, 2), num(a, 3), num(a, 4, 0), num(a, 5, 0)).first);
        });
    def("PPMT", "rate, period, periods, present, [future], [type]", "money", values,
        [](const Args& a) -> Value {
            const auto [i, pay] =
                interest(num(a, 0), num(a, 1), num(a, 2), num(a, 3), num(a, 4, 0), num(a, 5, 0));
            return finite(pay - i);
        });
    def("RATE", "periods, payment, present, [future], [type], [guess]", "money", values,
        [](const Args& a) -> Value {
            const double n = num(a, 0), pmt = num(a, 1), pv = num(a, 2), fv = num(a, 3, 0),
                         kind = num(a, 4, 0);
            const double scale = std::max({std::fabs(pv), std::fabs(fv), std::fabs(pmt), 1.0});
            return solve(
                [&](double rate) {
                    const auto [q, s] = annuity(rate, n, kind);
                    return (pv * q + pmt * s + fv) / scale;
                },
                num(a, 5, 0.1));
        });
    def("NPV", "rate, value, ...", "money", refs, [](const Args& a) -> Value {
        const double rate = one_num(a, 0);
        need(rate != -1, Err::div0);
        double i = 0;
        return finite(sum_of(numbers(a, 1), [&](double v) { return v / std::pow(1 + rate, ++i); }));
    });
    def("IRR", "values, [guess]", "money", refs, [](const Args& a) -> Value {
        const auto v = numbers_of(a[0]);
        need_both_signs(v);
        const double scale = largest_size(v);
        return solve([&](double r) { return npv_at(v, r, scale); }, one_num(a, 1, 0.1));
    });
    def("XNPV", "rate, values, dates", "money", refs, [](const Args& a) -> Value {
        const auto v = numbers_of(a[1]), d = numbers_of(a[2]);
        need(v.size() == d.size() && !v.empty());
        return finite(by_dates(v, d, one_num(a, 0), 1));
    });
    def("XIRR", "values, dates, [guess]", "money", refs, [](const Args& a) -> Value {
        const auto v = numbers_of(a[0]), d = numbers_of(a[1]);
        need(v.size() == d.size());
        need_both_signs(v);
        const double scale = largest_size(v);
        return solve([&](double r) { return by_dates(v, d, r, scale); }, one_num(a, 2, 0.1));
    });
    def("SLN", "cost, salvage, life", "money", values, [](const Args& a) -> Value {
        need(num(a, 2) != 0, Err::div0);
        return (num(a, 0) - num(a, 1)) / num(a, 2);
    });
    def("SYD", "cost, salvage, life, period", "money", values, [](const Args& a) -> Value {
        const double n = num(a, 2), per = num(a, 3);
        need(per >= 1 && per <= n);
        return (num(a, 0) - num(a, 1)) * (n - per + 1) * 2 / (n * (n + 1));
    });
    def("DDB", "cost, salvage, life, period, [factor]", "money", values, [](const Args& a) -> Value {
        const double s = num(a, 1), n = num(a, 2), per = num(a, 3), factor = num(a, 4, 2);
        need(n > 0 && per >= 1 && per <= n && per <= 100000);
        double left = num(a, 0), part = 0;
        for (double i = 0; i < std::trunc(per); ++i) {
            part = std::min(left * factor / n, std::max(0.0, left - s));
            left -= part;
        }
        return part;
    });
    def("EFFECT", "rate, periods", "money", values, [](const Args& a) -> Value {
        need(num(a, 1) >= 1);
        const double n = int_of(a, 1);
        return std::pow(1 + num(a, 0) / n, n) - 1;
    });
    def("NOMINAL", "rate, periods", "money", values, [](const Args& a) -> Value {
        need(num(a, 1) >= 1);
        const double n = int_of(a, 1);
        return (std::pow(1 + num(a, 0), 1 / n) - 1) * n;
    });
}

}  // namespace dornix::fn

namespace dornix {

// Newton first, then halving.
double solve(const std::function<double(double)>& f, double guess, double low, double high) {
    const auto good = [](double v) { return !std::isnan(v) && !std::isinf(v); };
    const auto at = [&](double x) {
        try {
            return f(x);
        } catch (const XlError&) {
            return std::nan("");
        }
    };
    double x = guess;
    for (int i = 0; i < 60; ++i) {
        const double y = at(x);
        const double d = (at(x + 1e-7) - at(x - 1e-7)) / 2e-7;
        if (!good(y) || !good(d)) {
            break;
        }
        if (std::fabs(y) < 1e-11) {
            return x;
        }
        if (d == 0) {
            break;
        }
        const double step = y / d;
        x -= step;
        if (x <= low || std::isnan(x)) {
            break;
        }
        if (std::fabs(step) < 1e-12 * std::max(1.0, std::fabs(x))) {
            return x;
        }
    }
    bool have = false;
    double a = 0, ya = 0;
    for (const double p :
         {low + 0.0001, -0.9, -0.5, -0.1, 0.0001, 0.05, 0.2, 0.5, 1.0, 3.0, 10.0, 100.0, 1000.0, high}) {
        const double y = at(p);
        if (!good(y)) {
            have = false;
            continue;
        }
        if (have && ya * y <= 0) {
            double b = p;
            for (int i = 0; i < 200; ++i) {
                const double m = (a + b) / 2;
                const double ym = at(m);
                if (ya * ym <= 0) {
                    b = m;
                } else {
                    a = m;
                    ya = ym;
                }
            }
            return (a + b) / 2;
        }
        have = true;
        a = p;
        ya = y;
    }
    fail(Err::num);
}

}  // namespace dornix
