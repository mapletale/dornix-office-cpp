#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "function_parts.h"
#include "numfmt.h"
#include "str.h"
#include "unicode.h"

namespace dornix {
namespace fn {

void Table::add(const char* names, const char* args, const char* group, Func f) {
    f.args = args;
    bool endless = false;
    for (const std::string& part : str::split(args, ',')) {
        const std::string a = str::trim(part);
        if (a == "...") {
            endless = true;
        } else if (!a.empty()) {
            f.high += 1;
            f.low += a[0] == '[' ? 0 : 1;
        }
    }
    if (endless) {
        f.high = 255;
    }
    f.group = group;
    for (const std::string& name : str::words(names)) {
        f.name = name;
        all_[name] = f;
        f.group.clear();  // other names are not listed
    }
}

void Table::operator()(const char* names, const char* args, const char* group, Takes takes,
                       std::function<Value(const Args&)> fn) {
    Func f;
    f.refs = takes == Takes::refs;
    f.fn = std::move(fn);
    add(names, args, group, std::move(f));
}

void Table::lazy(const char* names, const char* args, const char* group,
                 std::function<Value(Engine&, const Sheet&, const Nodes&)> fn) {
    Func f;
    f.lazy = std::move(fn);
    add(names, args, group, std::move(f));
}

void Table::simple(const char* names, const char* args, std::function<double(double)> fn, const char* group) {
    (*this)(names, args, group, Takes::values,
            [fn = std::move(fn)](const Args& a) -> Value { return finite(fn(num(a, 0))); });
}

double whole(double v) {
    need(std::fabs(v) < 1e300);
    return std::trunc(v);
}

Value one(const Value& v) {
    Value x = v.is_array() ? v.array()->first() : v;
    if (x.is_error()) {
        fail(x.error());
    }
    return x;
}

double one_num(const Args& a, size_t i, double usual) {
    if (i >= a.size()) {
        return usual;
    }
    const Value v = one(a[i]);
    return v.empty() ? usual : to_number(v);
}

Value arg(Engine& eng, const Sheet& s, const Nodes& n, size_t i) {
    return n[i] == nullptr ? Value() : eng.ev(*n[i], s);
}

std::vector<double> numbers(const Args& a, size_t from, size_t to) {
    std::vector<double> out;
    for (size_t i = from; i < std::min(to, a.size()); ++i) {
        if (a[i].is_array()) {
            a[i].array()->each([&](const Value& v) {
                if (v.is_number()) {
                    out.push_back(v.number());
                } else if (v.is_error()) {
                    fail(v.error());
                }
            });
        } else {
            out.push_back(to_number(a[i]));
        }
    }
    return out;
}

std::vector<double> numbers_of(const Value& v) {
    return numbers({v});
}

std::vector<double> numbers_a(const Args& a) {
    std::vector<double> out;
    each(a, 0, [&](const Value& v) {
        if (v.is_error()) {
            fail(v.error());
        }
        if (!v.empty()) {
            out.push_back(v.is_text() ? 0 : to_number(v));
        }
    });
    return out;
}

void each(const Args& a, size_t from, const std::function<void(const Value&)>& visit) {
    for (size_t i = from; i < a.size(); ++i) {
        if (a[i].is_array()) {
            a[i].array()->each(visit);
        } else {
            visit(a[i]);
        }
    }
}

ArrPtr table(const Value& v) {
    return v.is_array() ? v.array() : std::make_shared<const Arr>(Rows{{v}});
}

std::vector<Value> column_of(const Value& v) {
    const ArrPtr a = table(v);
    need(a->width() <= 1 || a->height() <= 1, Err::na);
    if (a->width() == 1) {
        std::vector<Value> out;
        for (const auto& row : a->rows()) {
            out.push_back(row[0]);
        }
        return out;
    }
    return a->rows().empty() ? std::vector<Value>() : a->rows()[0];
}

namespace {
// All values of a range with the empty ones, row after row
std::vector<Value> every(const ArrPtr& a) {
    std::vector<Value> out;
    need(static_cast<double>(a->height()) * a->width() < 5e6);
    for (int i = 0; i < a->height(); ++i) {
        for (int j = 0; j < a->width(); ++j) {
            out.push_back(a->at(i, j));
        }
    }
    return out;
}
}  // namespace

std::vector<std::vector<double>> matrix(const Value& v) {
    const ArrPtr a = table(v);
    need(static_cast<double>(a->height()) * a->width() < 5e6);
    std::vector<std::vector<double>> out(static_cast<size_t>(a->height()));
    for (int i = 0; i < a->height(); ++i) {
        for (int j = 0; j < a->width(); ++j) {
            const Value x = a->at(i, j);
            if (x.is_error()) {
                fail(x.error());
            }
            need(x.is_number(), Err::value);
            out[static_cast<size_t>(i)].push_back(x.number());
        }
    }
    return out;
}

std::vector<std::pair<double, double>> pairs(const Value& x, const Value& y) {
    const ArrPtr a = table(x), b = table(y);
    need(static_cast<double>(a->height()) * a->width() == static_cast<double>(b->height()) * b->width(),
         Err::na);
    std::vector<Value> p, q;
    if (static_cast<double>(a->height()) * a->width() < 100000) {
        p = every(a);
        q = every(b);
    } else {
        for (const auto& [from, to] : {std::pair(&a, &p), std::pair(&b, &q)}) {
            for (const auto& row : (*from)->rows()) {
                to->insert(to->end(), row.begin(), row.end());
            }
        }
    }
    std::vector<std::pair<double, double>> out;
    for (size_t i = 0; i < std::min(p.size(), q.size()); ++i) {
        for (const Value* v : {&p[i], &q[i]}) {
            if (v->is_error()) {
                fail(v->error());
            }
        }
        if (p[i].is_number() && q[i].is_number()) {
            out.emplace_back(p[i].number(), q[i].number());
        }
    }
    return out;
}

// Shewchuk's algorithm: the parts keep what rounding would lose.
double exact_sum(const std::vector<double>& n) {
    std::vector<double> parts;
    for (double x : n) {
        size_t used = 0;
        for (double y : parts) {
            if (std::fabs(x) < std::fabs(y)) {
                std::swap(x, y);
            }
            const double hi = x + y;
            const double lo = y - (hi - x);
            if (lo != 0) {
                parts[used++] = lo;
            }
            x = hi;
        }
        parts.resize(used);
        parts.push_back(x);
    }
    if (parts.empty()) {
        return 0;
    }
    size_t i = parts.size();
    double hi = parts[--i];
    double lo = 0;
    while (i > 0) {
        const double x = hi;
        const double y = parts[--i];
        hi = x + y;
        lo = y - (hi - x);
        if (lo != 0) {
            break;
        }
    }
    if (i > 0 && ((lo < 0 && parts[i - 1] < 0) || (lo > 0 && parts[i - 1] > 0))) {
        const double y = lo * 2;
        const double x = hi + y;
        if (y == x - hi) {
            hi = x;
        }
    }
    return hi;
}

double mean(const std::vector<double>& n) {
    return exact_sum(n) / static_cast<double>(n.size());
}

double variance(const std::vector<double>& n, bool sample) {
    const double m = mean(n);
    // The second sum takes away the rounding of the average
    const double squares = sum_of(n, [m](double x) { return (x - m) * (x - m); });
    const double off = sum_of(n, [m](double x) { return x - m; });
    const double count = static_cast<double>(n.size());
    return std::max(0.0, squares - off * off / count) / (sample ? count - 1 : count);
}

// ---------------------------------------------------------------- mathematics
namespace {

double step(double x, double by, double (*how)(double)) {
    if (by == 0) {
        return 0;
    }
    const double q = std::strtod(str::format("%.13g", x / by).c_str(), nullptr);
    return finite(std::strtod(str::format("%.15g", how(q) * by).c_str(), nullptr));
}

double combinations(double n, double k) {
    need(k >= 0 && k <= n && n <= 10000);
    k = std::min(k, n - k);
    double out = 1;
    for (double i = 1; i <= k; ++i) {
        out = out * (n - k + i) / i;
        if (out < 1e15) {
            out = std::round(out);
        }
    }
    return finite(out);
}

double factorial(double x) {
    need(x >= 0 && x <= 170);
    double out = 1;
    for (double i = 2; i <= x; ++i) {
        out *= i;
    }
    return out;
}

double gcd(double a, double b) {
    while (b != 0) {
        a = std::fmod(a, b);
        std::swap(a, b);
    }
    return std::fabs(a);
}

constexpr char kDigits[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";

std::string in_base(double n, double radix, double length = 0) {
    need(n >= 0 && radix >= 2 && radix <= 36);
    std::string s;
    while (n >= 1) {
        s.insert(s.begin(), kDigits[static_cast<int>(std::fmod(n, radix))]);
        n = std::floor(n / radix);
    }
    return str::zfill(s.empty() ? "0" : s, static_cast<size_t>(std::clamp(length, 0.0, 255.0)));
}

double from_base(const std::string& text, double radix) {
    const std::string s = str::upper(str::trim(text));
    double v = 0;
    need(!s.empty() && radix >= 2 && radix <= 36);
    size_t i = s[0] == '-' || s[0] == '+' ? 1 : 0;
    need(i < s.size());
    for (; i < s.size(); ++i) {
        const char* d = s[i] == '\0' ? nullptr : std::strchr(kDigits, s[i]);
        need(d != nullptr && d - kDigits < radix);
        v = v * radix + static_cast<double>(d - kDigits);
    }
    return finite(s[0] == '-' ? -v : v);
}

const std::vector<std::pair<int, std::string>> kRoman = {
    {1000, "M"}, {900, "CM"}, {500, "D"}, {400, "CD"}, {100, "C"}, {90, "XC"}, {50, "L"},
    {40, "XL"},  {10, "X"},   {9, "IX"},  {5, "V"},    {4, "IV"},  {1, "I"}};

// Shorter forms: 499 is LDVLIV, XDIX, VDIV or ID
std::string roman(int n, int form) {
    std::map<int, std::string, std::greater<>> all(kRoman.begin(), kRoman.end());
    const std::vector<std::vector<std::pair<int, std::string>>> more = {
        {{495, "VD"}, {45, "VL"}, {95, "VC"}, {450, "LD"}, {950, "LM"}},
        {{490, "XD"}, {99, "IC"}, {49, "IL"}, {990, "XM"}},
        {{995, "VM"}},
        {{499, "ID"}, {999, "IM"}}};
    for (int k = 0; k < form; ++k) {
        for (const auto& [v, s] : more[static_cast<size_t>(k)]) {
            all[v] = s;
        }
    }
    std::string out;
    for (const auto& [v, s] : all) {
        out += str::repeat(s, n / v);
        n %= v;
    }
    return out;
}

double random() {
    static uint64_t state =
        static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count()) | 1;
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return static_cast<double>(state >> 11) * 0x1.0p-53;
}

}  // namespace

void add_math(Table& def) {
    using enum Takes;
    def("SUM", "number, ...", "math", refs, [](const Args& a) -> Value { return exact_sum(numbers(a)); });
    def("PRODUCT", "number, ...", "math", refs, [](const Args& a) -> Value {
        const auto n = numbers(a);
        double p = 1;
        for (const double x : n) {
            p *= x;
        }
        return n.empty() ? 0 : p;
    });
    def("SUMPRODUCT", "array, ...", "math", refs, [](const Args& a) -> Value {
        std::vector<ArrPtr> all;
        size_t h = 0, w = 0;
        for (const Value& v : a) {
            all.push_back(table(v));
            need(all.back()->height() == all[0]->height() && all.back()->width() == all[0]->width(),
                 Err::value);
            const Rows& rows = all.back()->rows();
            h = all.size() == 1 ? rows.size() : std::min(h, rows.size());
            const size_t wide_ = rows.empty() ? 0 : rows[0].size();
            w = all.size() == 1 ? wide_ : std::min(w, wide_);
        }
        std::vector<double> sums;
        for (size_t i = 0; i < h; ++i) {
            for (size_t j = 0; j < w; ++j) {
                double p = 1;
                for (const ArrPtr& x : all) {
                    const Value& v = x->rows()[i][j];
                    if (v.is_error()) {
                        fail(v.error());
                    }
                    p *= v.is_number() ? v.number() : all.size() == 1 && v.is_bool() && v.boolean() ? 1 : 0;
                }
                sums.push_back(p);
            }
        }
        return exact_sum(sums);
    });
    def("SUMSQ", "number, ...", "math", refs,
        [](const Args& a) -> Value { return sum_of(numbers(a), [](double x) { return x * x; }); });

    def.simple("ABS", "number", [](double x) { return std::fabs(x); });
    def.simple("SQRT", "number", [](double x) { return std::sqrt(x); });
    def.simple("EXP", "number", [](double x) { return std::exp(x); });
    def.simple("LN", "number", [](double x) { return std::log(x); });
    def.simple("LOG10", "number", [](double x) { return std::log10(x); });
    def("PI", "", "math", values, [](const Args&) -> Value { return kPi; });
    def.simple("SIN", "angle", [](double x) { return std::sin(x); });
    def.simple("COS", "angle", [](double x) { return std::cos(x); });
    def.simple("TAN", "angle", [](double x) { return std::tan(x); });
    def.simple("ASIN", "number", [](double x) { return std::asin(x); });
    def.simple("ACOS", "number", [](double x) { return std::acos(x); });
    def.simple("ATAN", "number", [](double x) { return std::atan(x); });
    def.simple("SINH", "number", [](double x) { return std::sinh(x); });
    def.simple("COSH", "number", [](double x) { return std::cosh(x); });
    def.simple("TANH", "number", [](double x) { return std::tanh(x); });
    def.simple("DEGREES", "angle", [](double x) { return x * (180 / kPi); });
    def.simple("RADIANS", "angle", [](double x) { return x * (kPi / 180); });
    def.simple("SIGN", "number", [](double x) { return x > 0 ? 1.0 : x < 0 ? -1.0 : 0.0; });
    def.simple("INT", "number", [](double x) { return std::floor(x); });
    def("ATAN2", "x, y", "math", values, [](const Args& a) -> Value {
        const double x = num(a, 0), y = num(a, 1);
        need(x != 0 || y != 0, Err::div0);
        return std::atan2(y, x);
    });
    def("LOG", "number, [base]", "math", values, [](const Args& a) -> Value {
        const double x = num(a, 0), base = num(a, 1, 10);
        need(x > 0 && base > 0);
        need(base != 1, Err::div0);
        return base == 10 ? std::log10(x) : std::log(x) / std::log(base);
    });
    def("POWER", "number, power", "math", values, [](const Args& a) -> Value {
        const double x = num(a, 0), y = num(a, 1);
        need(x != 0 || y >= 0, Err::div0);
        return finite(std::pow(x, y));
    });
    const auto rounding = [&](const char* name, const char* args, numfmt::Round how) {
        def(name, args, "math", values, [how](const Args& a) -> Value {
            const double digits = int_of(a, 1, 0);
            return numfmt::round_to(num(a, 0), static_cast<int>(std::clamp(digits, -1000.0, 1000.0)), how);
        });
    };
    rounding("ROUND", "number, digits", numfmt::Round::half);
    rounding("ROUNDUP", "number, digits", numfmt::Round::up);
    rounding("ROUNDDOWN", "number, digits", numfmt::Round::down);
    rounding("TRUNC", "number, [digits]", numfmt::Round::down);
    def("MROUND", "number, step", "math", values, [](const Args& a) -> Value {
        need(num(a, 0) * num(a, 1) >= 0);
        return step(num(a, 0), num(a, 1), [](double q) { return std::floor(q + 0.5); });
    });
    def("CEILING CEILING.MATH", "number, [step]", "math", values, [](const Args& a) -> Value {
        return step(num(a, 0), std::fabs(num(a, 1, 1)), [](double q) { return std::ceil(q); });
    });
    def("FLOOR FLOOR.MATH", "number, [step]", "math", values, [](const Args& a) -> Value {
        return step(num(a, 0), std::fabs(num(a, 1, 1)), [](double q) { return std::floor(q); });
    });
    def("MOD", "number, divisor", "math", values, [](const Args& a) -> Value {
        const double x = num(a, 0), b = num(a, 1);
        need(b != 0, Err::div0);
        const double r = x - b * std::floor(x / b);
        return std::fabs(r) < 1e-14 * std::fabs(b) || std::fabs(r - b) < 1e-14 * std::fabs(b) ? 0 : r;
    });
    def("QUOTIENT", "number, divisor", "math", values, [](const Args& a) -> Value {
        need(num(a, 1) != 0, Err::div0);
        return std::trunc(num(a, 0) / num(a, 1));
    });
    def.simple("EVEN", "number", [](double x) { return std::copysign(std::ceil(std::fabs(x) / 2) * 2, x); });
    def.simple("ODD", "number", [](double x) {
        const double n = std::ceil(std::fabs(x));
        return std::copysign(std::fmod(n, 2) != 0 ? n : n + 1, x);
    });
    def("GCD", "number, ...", "math", refs, [](const Args& a) -> Value {
        double g = 0;
        for (const double x : numbers(a)) {
            g = gcd(g, whole(x));
        }
        return g;
    });
    def("LCM", "number, ...", "math", refs, [](const Args& a) -> Value {
        double m = 1;
        for (const double v : numbers(a)) {
            const double x = whole(v);
            if (x == 0) {
                return 0;
            }
            m = std::fabs(m / gcd(m, x) * x);
        }
        return m;
    });
    def("FACT", "number", "math", values, [](const Args& a) -> Value { return factorial(int_of(a, 0)); });
    def("COMBIN", "number, chosen", "math", values,
        [](const Args& a) -> Value { return combinations(int_of(a, 0), int_of(a, 1)); });
    def("PERMUT", "number, chosen", "math", values, [](const Args& a) -> Value {
        const double n = int_of(a, 0), k = int_of(a, 1);
        need(k >= 0 && k <= n && n <= 10000);
        double out = 1;
        for (double i = n - k + 1; i <= n; ++i) {
            out *= i;
        }
        return out;
    });
    def("RAND", "", "math", values, [](const Args&) -> Value { return random(); });
    def("RANDBETWEEN", "from, to", "math", values, [](const Args& a) -> Value {
        const double lo = std::ceil(num(a, 0)), hi = std::floor(num(a, 1));
        need(lo <= hi);
        return lo + std::floor(random() * (hi - lo + 1));
    });
    def("ROMAN", "number, [form]", "math", values, [](const Args& a) -> Value {
        const double n = int_of(a, 0);
        need(n >= 0 && n < 4000, Err::value);
        double form = 0;
        if (a.size() > 1) {
            form = a[1].is_bool() ? (a[1].boolean() ? 0 : 4) : int_of(a, 1);
        }
        need(form >= 0 && form <= 4, Err::value);
        return roman(static_cast<int>(n), static_cast<int>(form));
    });
    def("ARABIC", "text", "math", values, [](const Args& a) -> Value {
        std::string s = str::upper(str::trim(to_text(a[0])));
        double n = 0;
        while (!s.empty()) {
            const auto r = std::find_if(kRoman.begin(), kRoman.end(),
                                        [&](const auto& x) { return s.starts_with(x.second); });
            need(r != kRoman.end(), Err::value);
            n += r->first;
            s.erase(0, r->second.size());
        }
        return n;
    });
    def("BASE", "number, radix, [length]", "math", values,
        [](const Args& a) -> Value { return in_base(int_of(a, 0), int_of(a, 1), int_of(a, 2, 0)); });
    def("DECIMAL", "text, radix", "math", values,
        [](const Args& a) -> Value { return from_base(to_text(a[0]), int_of(a, 1)); });
    def.lazy(
        "SUBTOTAL", "function, range, ...", "math", [](Engine& eng, const Sheet& s, const Nodes& n) -> Value {
            // Hidden (filtered) rows and other subtotals do not count.
            const int which = static_cast<int>(whole(to_number(arg(eng, s, n, 0))));
            constexpr const char* kNames[] = {"AVERAGE", "COUNT",  "COUNTA", "MAX", "MIN", "PRODUCT",
                                              "STDEV",   "STDEVP", "SUM",    "VAR", "VARP"};
            need(which % 100 >= 1 && which % 100 <= 11 && which / 100 <= 1 && which > 0, Err::value);
            std::vector<Value> found;
            for (size_t i = 1; i < n.size(); ++i) {
                need(n[i] != nullptr, Err::value);
                const Value v = eng.ref(*n[i], s);
                const Range* area = range_of(v);
                need(area != nullptr, Err::value);
                const Area2 u = area->used();
                for (int r = u.r1; r <= u.r2; ++r) {
                    if (area->sheet.hidden_rows.contains(r)) {
                        continue;
                    }
                    for (int c = u.c1; c <= u.c2; ++c) {
                        const Cell* cell = area->sheet.cell(r, c);
                        if (cell != nullptr && !(cell->v.is_text() &&
                                                 str::upper(cell->v.text().substr(0, 10)) == "=SUBTOTAL(")) {
                            found.push_back(eng.value(area->sheet, r, c));
                        }
                    }
                }
            }
            return function(kNames[which % 100 - 1])->fn({make_array({std::move(found)})});
        });
}

// ---------------------------------------------------------------- conditions
bool has_wild(const std::string& pattern) {
    return pattern.find_first_of("*?~") != pattern.npos;
}

namespace {

// A pattern with * and ? taken apart
struct Wild {
    struct Step {
        enum { letter, any_one, any_many } kind;
        char32_t ch;
    };
    std::vector<Step> steps;

    explicit Wild(const std::string& pattern) {
        const Text t = unicode::lower(wide(pattern));
        for (size_t i = 0; i < t.size(); ++i) {
            if (t[i] == U'~' && i + 1 < t.size() &&
                (t[i + 1] == U'*' || t[i + 1] == U'?' || t[i + 1] == U'~')) {
                steps.push_back({Step::letter, t[++i]});
            } else if (t[i] == U'*') {
                steps.push_back({Step::any_many, 0});
            } else if (t[i] == U'?') {
                steps.push_back({Step::any_one, 0});
            } else {
                steps.push_back({Step::letter, t[i]});
            }
        }
    }
    // text: in small letters. to_end: the whole rest must fit.
    bool match(TextView text, size_t from, bool to_end) const {
        size_t s = 0, i = from, star = steps.size() + 1, mark = 0;
        while (true) {
            if (s == steps.size()) {
                if (!to_end || i == text.size()) {
                    return true;
                }
            } else if (steps[s].kind == Step::any_many) {
                star = ++s;
                mark = i;
                continue;
            } else if (i < text.size() && (steps[s].kind == Step::any_one || steps[s].ch == text[i])) {
                ++s;
                ++i;
                continue;
            }
            if (star > steps.size() || mark >= text.size()) {
                return false;
            }
            s = star;
            i = ++mark;
        }
    }
};

bool holds(const std::string& op, int r) {
    return op == "="    ? r == 0
           : op == "<>" ? r != 0
           : op == "<"  ? r < 0
           : op == ">"  ? r > 0
           : op == "<=" ? r <= 0
                        : r >= 0;
}

}  // namespace

bool wild_match(const std::string& pattern, const std::string& text) {
    return Wild(pattern).match(unicode::lower(wide(text)), 0, true);
}

namespace {

// Where in the text the pattern begins; -1: nowhere
long wild_search(const std::string& pattern, const std::string& text, size_t start) {
    const Wild w(pattern);
    const Text t = unicode::lower(wide(text));
    for (size_t i = start; i <= t.size(); ++i) {
        if (w.match(t, i, false)) {
            return static_cast<long>(i);
        }
    }
    return -1;
}

// Calls visit(i, j) for the places where all the conditions hold.
void matching(const Args& a, size_t from, const Range* or_table, int* height, int* width,
              const std::function<void(size_t, size_t)>& visit) {
    (void)or_table;
    std::vector<ArrPtr> areas;
    std::vector<std::function<bool(const Value&)>> tests;
    need((a.size() - from) % 2 == 0, Err::value);
    for (size_t i = from; i < a.size(); i += 2) {
        areas.push_back(table(a[i]));
        tests.push_back(criterion(a[i + 1]));
        need(areas.back()->height() == areas[0]->height() && areas.back()->width() == areas[0]->width(),
             Err::value);
    }
    const int h = areas[0]->height(), w = areas[0]->width();
    // where the cells of the first range end, the others may go on
    size_t n = static_cast<size_t>(*height), m = static_cast<size_t>(*width);
    for (const ArrPtr& x : areas) {
        n = std::max(n, x->rows().size());
        m = std::max(m, x->rows().empty() ? 0 : x->rows()[0].size());
    }
    static const Value kNothing;
    for (size_t i = 0; i < std::min<size_t>(n, static_cast<size_t>(h)); ++i) {
        for (size_t j = 0; j < std::min<size_t>(m, static_cast<size_t>(w)); ++j) {
            bool ok = true;
            for (size_t k = 0; ok && k < areas.size(); ++k) {
                const Rows& rows = areas[k]->rows();
                ok = tests[k](i < rows.size() && j < rows[i].size() ? rows[i][j] : kNothing);
            }
            if (ok) {
                visit(i, j);
            }
        }
    }
}

// Numbers of "values" where the conditions hold
std::vector<double> picked(const Value& values, const Args& conditions, size_t from) {
    ArrPtr v = table(values);
    const ArrPtr first = table(conditions[from]);
    if (const auto* r = dynamic_cast<const Range*>(v.get());
        r != nullptr && (r->height() != first->height() || r->width() != first->width())) {
        v = std::make_shared<Range>(
            r->engine, r->sheet,
            Area2{r->area.r1, r->area.c1, r->area.r1 + first->height() - 1, r->area.c1 + first->width() - 1});
    }
    const Rows& rows = v->rows();
    int h = static_cast<int>(rows.size()), w = rows.empty() ? 0 : static_cast<int>(rows[0].size());
    std::vector<double> out;
    matching(conditions, from, nullptr, &h, &w, [&](size_t i, size_t j) {
        if (i < rows.size() && j < rows[i].size()) {
            const Value& x = rows[i][j];
            if (x.is_error()) {
                fail(x.error());
            }
            if (x.is_number()) {
                out.push_back(x.number());
            }
        }
    });
    return out;
}

double countif(const Value& where, const Value& condition) {
    const ArrPtr a = table(where);
    const auto test = criterion(condition);
    double n = 0;
    a->each([&](const Value& v) { n += test(v) ? 1 : 0; });
    if (const auto* r = dynamic_cast<const Range*>(a.get()); r != nullptr && test(Value())) {
        // empty cells outside of the used part count too
        const Area2 u = r->used();
        double filled = 0;
        n = 0;
        for (const auto& [p, cell] : r->sheet.cells) {
            if (u.contains(p.r, p.c)) {
                ++filled;
                n += test(r->engine.value(r->sheet, p.r, p.c)) ? 1 : 0;
            }
        }
        n += static_cast<double>(r->height()) * r->width() - filled;
    }
    return n;
}

double average(const std::vector<double>& n) {
    need(!n.empty(), Err::div0);
    return mean(n);
}

struct Line {
    double mx, my, sxx, syy, sxy, n;
};
Line line_of(const Value& ys, const Value& xs) {
    const auto p = pairs(ys, xs);
    need(!p.empty(), Err::div0);
    Line l{};
    l.n = static_cast<double>(p.size());
    l.mx = sum_of(p, [](const auto& q) { return q.second; }) / l.n;
    l.my = sum_of(p, [](const auto& q) { return q.first; }) / l.n;
    l.sxx = sum_of(p, [&](const auto& q) { return (q.second - l.mx) * (q.second - l.mx); });
    l.syy = sum_of(p, [&](const auto& q) { return (q.first - l.my) * (q.first - l.my); });
    l.sxy = sum_of(p, [&](const auto& q) { return (q.second - l.mx) * (q.first - l.my); });
    return l;
}
double slope(const Value& ys, const Value& xs) {
    const Line l = line_of(ys, xs);
    need(l.sxx != 0, Err::div0);
    return l.sxy / l.sxx;
}
double intercept(const Value& ys, const Value& xs) {
    const Line l = line_of(ys, xs);
    need(l.sxx != 0, Err::div0);
    return l.my - l.mx * l.sxy / l.sxx;
}
double correlation(const Value& ys, const Value& xs) {
    const Line l = line_of(ys, xs);
    need(l.sxx != 0 && l.syy != 0, Err::div0);
    return l.sxy / std::sqrt(l.sxx * l.syy);
}

double kth(const Args& a, bool largest) {
    auto n = numbers_of(a[0]);
    std::sort(n.begin(), n.end());
    if (largest) {
        std::reverse(n.begin(), n.end());
    }
    const double k = std::ceil(one_num(a, 1));
    need(k >= 1 && k <= static_cast<double>(n.size()));
    return n[static_cast<size_t>(k) - 1];
}

double percentile(const Value& v, double p) {
    auto n = numbers_of(v);
    std::sort(n.begin(), n.end());
    need(!n.empty() && p >= 0 && p <= 1);
    const double i = p * static_cast<double>(n.size() - 1);
    const auto k = static_cast<size_t>(i);
    return k + 1 >= n.size() ? n[k] : n[k] + (n[k + 1] - n[k]) * (i - static_cast<double>(k));
}

}  // namespace

void add_statistics(Table& def) {
    using enum Takes;
    const auto stat = [&](const char* names, double (*fn)(const std::vector<double>&), size_t least) {
        def(names, "number, ...", "stat", refs, [fn, least](const Args& a) -> Value {
            const auto n = numbers(a);
            need(n.size() >= least, Err::div0);
            return finite(fn(n));
        });
    };
    stat("AVERAGE", mean, 1);
    stat("STDEV STDEV.S", [](const auto& n) { return std::sqrt(variance(n, true)); }, 2);
    stat("STDEVP STDEV.P", [](const auto& n) { return std::sqrt(variance(n, false)); }, 1);
    stat("VAR VAR.S", [](const auto& n) { return variance(n, true); }, 2);
    stat("VARP VAR.P", [](const auto& n) { return variance(n, false); }, 1);
    stat(
        "AVEDEV",
        [](const auto& n) {
            const double m = mean(n);
            return sum_of(n, [m](double x) { return std::fabs(x - m); }) / static_cast<double>(n.size());
        },
        1);
    stat("DEVSQ", [](const auto& n) { return variance(n, false) * static_cast<double>(n.size()); }, 1);
    def("MEDIAN", "number, ...", "stat", refs, [](const Args& a) -> Value {
        auto n = numbers(a);
        need(!n.empty());
        std::sort(n.begin(), n.end());
        const size_t k = n.size() / 2;
        return n.size() % 2 == 1 ? n[k] : (n[k - 1] + n[k]) / 2;
    });
    def("MODE MODE.SNGL", "number, ...", "stat", refs, [](const Args& a) -> Value {
        const auto n = numbers(a);
        std::map<double, int> count;
        int best = 0;
        for (const double x : n) {
            best = std::max(best, ++count[x]);
        }
        need(best >= 2, Err::na);
        return *std::find_if(n.begin(), n.end(), [&](double x) { return count[x] == best; });
    });
    stat(
        "GEOMEAN",
        [](const auto& n) {
            need(*std::min_element(n.begin(), n.end()) > 0);
            return std::exp(sum_of(n, [](double x) { return std::log(x); }) / static_cast<double>(n.size()));
        },
        0);
    stat(
        "HARMEAN",
        [](const auto& n) {
            need(*std::min_element(n.begin(), n.end()) > 0);
            return static_cast<double>(n.size()) / sum_of(n, [](double x) { return 1 / x; });
        },
        0);
    for (const char* name : {"GEOMEAN", "HARMEAN"}) {
        def.all()[name].fn = [fn = def.all()[name].fn](const Args& a) {
            need(!numbers(a).empty());
            return fn(a);
        };
    }
    const auto largest = [](std::vector<double> n) {
        return n.empty() ? 0 : *std::max_element(n.begin(), n.end());
    };
    const auto smallest = [](std::vector<double> n) {
        return n.empty() ? 0 : *std::min_element(n.begin(), n.end());
    };
    def("MAX", "number, ...", "stat", refs, [=](const Args& a) -> Value { return largest(numbers(a)); });
    def("MIN", "number, ...", "stat", refs, [=](const Args& a) -> Value { return smallest(numbers(a)); });
    def("MAXA", "value, ...", "stat", refs, [=](const Args& a) -> Value { return largest(numbers_a(a)); });
    def("MINA", "value, ...", "stat", refs, [=](const Args& a) -> Value { return smallest(numbers_a(a)); });
    def("COUNTA", "value, ...", "stat", refs, [](const Args& a) -> Value {
        long n = 0;
        each(a, 0, [&](const Value& v) { n += v.empty() ? 0 : 1; });
        return n;
    });
    def("AVERAGEA", "value, ...", "stat", refs, [](const Args& a) -> Value { return average(numbers_a(a)); });
    def("COUNT", "value, ...", "stat", refs, [](const Args& a) -> Value {
        long n = 0;
        for (const Value& x : a) {
            if (x.is_array()) {
                x.array()->each([&](const Value& v) { n += v.is_number() ? 1 : 0; });
                continue;
            }
            try {
                to_number(x);
                ++n;
            } catch (const XlError&) {  // not a number
            }
        }
        return n;
    });
    def("COUNTBLANK", "range", "stat", refs, [](const Args& a) -> Value {
        const ArrPtr t = table(a[0]);
        double n = static_cast<double>(t->height()) * t->width();
        t->each([&](const Value& v) { n -= v.blank() ? 0 : 1; });
        return n;
    });
    def("LARGE", "range, k", "stat", refs, [](const Args& a) -> Value { return kth(a, true); });
    def("SMALL", "range, k", "stat", refs, [](const Args& a) -> Value { return kth(a, false); });
    def("RANK RANK.EQ", "number, range, [ascending]", "stat", refs, [](const Args& a) -> Value {
        const double x = one_num(a, 0);
        const auto n = numbers_of(a[1]);
        const bool up = one_num(a, 2) != 0;
        need(std::find(n.begin(), n.end(), x) != n.end(), Err::na);
        return 1 + static_cast<long>(
                       std::count_if(n.begin(), n.end(), [&](double v) { return up ? v < x : v > x; }));
    });
    def("PERCENTILE PERCENTILE.INC", "range, share", "stat", refs,
        [](const Args& a) -> Value { return percentile(a[0], one_num(a, 1)); });
    def("QUARTILE QUARTILE.INC", "range, quarter", "stat", refs,
        [](const Args& a) -> Value { return percentile(a[0], std::floor(one_num(a, 1)) / 4); });
    def("CORREL PEARSON", "range1, range2", "stat", refs,
        [](const Args& a) -> Value { return correlation(a[0], a[1]); });
    def("SLOPE", "known_y, known_x", "stat", refs, [](const Args& a) -> Value { return slope(a[0], a[1]); });
    def("INTERCEPT", "known_y, known_x", "stat", refs,
        [](const Args& a) -> Value { return intercept(a[0], a[1]); });
    def("RSQ", "known_y, known_x", "stat", refs, [](const Args& a) -> Value {
        const double r = correlation(a[0], a[1]);
        return r * r;
    });
    def("FORECAST", "x, known_y, known_x", "stat", refs,
        [](const Args& a) -> Value { return intercept(a[1], a[2]) + slope(a[1], a[2]) * one_num(a, 0); });
    def("COVAR", "range1, range2", "stat", refs, [](const Args& a) -> Value {
        const Line l = line_of(a[0], a[1]);
        return l.sxy / l.n;
    });
    const auto normal = [](double x, double m, double dev, bool cumulative) {
        need(dev > 0);
        const double z = (x - m) / dev;
        return cumulative ? (1 + std::erf(z / std::sqrt(2.0))) / 2
                          : std::exp(-z * z / 2) / dev / std::sqrt(2 * kPi);
    };
    def("NORMDIST NORM.DIST", "x, mean, deviation, cumulative", "stat", values,
        [=](const Args& a) -> Value { return normal(num(a, 0), num(a, 1), num(a, 2), to_bool(a[3])); });
    def("NORMINV NORM.INV", "probability, mean, deviation", "stat", values, [](const Args& a) -> Value {
        const double p = num(a, 0);
        need(p > 0 && p < 1 && num(a, 2) > 0);
        return num(a, 1) + num(a, 2) * normal_inverse(p);
    });
    def("NORMSDIST", "z", "stat", values,
        [=](const Args& a) -> Value { return normal(num(a, 0), 0, 1, true); });
    def("NORMSINV NORM.S.INV", "probability", "stat", values, [](const Args& a) -> Value {
        need(num(a, 0) > 0 && num(a, 0) < 1);
        return normal_inverse(num(a, 0));
    });
    def("STANDARDIZE", "x, mean, deviation", "stat", values, [](const Args& a) -> Value {
        const double x = num(a, 0), m = num(a, 1), d = num(a, 2);
        need(d > 0, Err::div0);
        return (x - m) / d;
    });

    def("SUMIF", "range, condition, [sum_range]", "math", refs,
        [](const Args& a) -> Value { return exact_sum(picked(given(a, 2) ? a[2] : a[0], {a[0], a[1]}, 0)); });
    def("SUMIFS", "sum_range, range, condition, ...", "math", refs,
        [](const Args& a) -> Value { return exact_sum(picked(a[0], a, 1)); });
    def("COUNTIF", "range, condition", "stat", refs,
        [](const Args& a) -> Value { return countif(a[0], a[1]); });
    def("COUNTIFS", "range, condition, ...", "stat", refs, [](const Args& a) -> Value {
        if (a.size() == 2) {
            return countif(a[0], a[1]);
        }
        long n = 0;
        int h = 0, w = 0;
        matching(a, 0, nullptr, &h, &w, [&](size_t, size_t) { ++n; });
        return n;
    });
    def("AVERAGEIF", "range, condition, [average_range]", "stat", refs,
        [](const Args& a) -> Value { return average(picked(given(a, 2) ? a[2] : a[0], {a[0], a[1]}, 0)); });
    def("AVERAGEIFS", "average_range, range, condition, ...", "stat", refs,
        [](const Args& a) -> Value { return average(picked(a[0], a, 1)); });
    def("MAXIFS", "max_range, range, condition, ...", "stat", refs,
        [=](const Args& a) -> Value { return largest(picked(a[0], a, 1)); });
    def("MINIFS", "min_range, range, condition, ...", "stat", refs,
        [=](const Args& a) -> Value { return smallest(picked(a[0], a, 1)); });
}

// ---------------------------------------------------------------- logic and texts
namespace {

Value safe(Engine& eng, const Sheet& s, const Nodes& n, size_t i) {
    if (i >= n.size()) {
        return false;
    }
    try {
        return arg(eng, s, n, i);
    } catch (const XlError& e) {
        return make_array({{Value(e.code)}});
    }
}

Value good(const Value& v) {
    if (v.is_error()) {
        fail(v.error());
    }
    return v;
}

Value if_error(Engine& eng, const Sheet& s, const Nodes& n, bool only_na) {
    Value v;
    try {
        v = arg(eng, s, n, 0);
    } catch (const XlError& e) {
        if (only_na && e.code != Err::na) {
            throw;
        }
        return arg(eng, s, n, 1);
    }
    if (v.is_array()) {
        return broadcast(
            [only_na](const std::vector<Value>& x) {
                return good(x[0].is_error() && (!only_na || x[0].error() == Err::na) ? x[1] : x[0]);
            },
            {v, safe(eng, s, n, 1)});
    }
    return v;
}

std::vector<bool> bools(const Args& a) {
    std::vector<bool> out;
    for (const Value& x : a) {
        if (x.is_array()) {
            x.array()->each([&](const Value& v) {
                if (!v.empty() && !v.is_text()) {
                    out.push_back(to_bool(good(v)));
                }
            });
        } else {
            out.push_back(to_bool(x));
        }
    }
    need(!out.empty(), Err::value);
    return out;
}

size_t count_of(const Args& a, size_t i, double usual = 1) {
    const double n = int_of(a, i, usual);
    need(n >= 0, Err::value);
    return static_cast<size_t>(std::min(n, 1e9));
}
size_t start_of(const Args& a, size_t i) {
    const double n = int_of(a, i, 1);
    need(n >= 1, Err::value);
    return static_cast<size_t>(std::min(n, 1e9)) - 1;
}

// In Russian Excel a year is written as "ГГГГ" and a decimal point as a comma.
std::string local_code(std::string code) {
    for (const auto& [a, b] : std::vector<std::pair<const char*, const char*>>{{"Д", "d"},
                                                                               {"М", "m"},
                                                                               {"Г", "y"},
                                                                               {"ч", "h"},
                                                                               {"с", "s"},
                                                                               {"д", "d"},
                                                                               {"м", "m"},
                                                                               {"г", "y"}}) {
        code = str::replace(code, a, b);
    }
    if (numfmt::decimal_mark() == ',' && code.find('.') == code.npos) {
        if (!code.ends_with("#,##0")) {
            const size_t comma = code.rfind(',');
            if (comma != code.npos && comma > 0 && comma + 1 < code.size() &&
                (code[comma - 1] == '0' || code[comma - 1] == '#') &&
                code.find_first_not_of("0#", comma + 1) == code.npos) {
                code[comma] = '.';
            }
        }
        code = str::replace(str::replace(code, "# ##0", "#,##0"), "#\u00a0##0", "#,##0");
    }
    return code;
}

std::string map_letters(const std::string& s, char32_t (*change)(char32_t)) {
    Text t = wide(s);
    for (char32_t& c : t) {
        c = change(c);
    }
    return narrow(t);
}

}  // namespace

void add_logic_and_text(Table& def) {
    using enum Takes;
    def.lazy("IF", "test, then, [else]", "logic", [](Engine& eng, const Sheet& s, const Nodes& n) -> Value {
        const Value t = arg(eng, s, n, 0);
        if (t.is_array() && !(t.array()->height() == 1 && t.array()->width() == 1)) {
            return broadcast(
                [](const std::vector<Value>& v) { return good(to_bool(good(v[0])) ? v[1] : v[2]); },
                {t, safe(eng, s, n, 1), safe(eng, s, n, 2)});
        }
        const bool yes = to_bool(one(t));
        if (!yes && n.size() < 3) {
            return false;
        }
        const Value v = arg(eng, s, n, yes ? 1 : 2);
        return v.empty() ? Value(0) : v;
    });
    def.lazy("IFS", "test, value, ...", "logic", [](Engine& eng, const Sheet& s, const Nodes& n) -> Value {
        for (size_t i = 0; i + 1 < n.size(); i += 2) {
            if (to_bool(one(arg(eng, s, n, i)))) {
                return arg(eng, s, n, i + 1);
            }
        }
        fail(Err::na);
    });
    def.lazy("SWITCH", "value, case, result, ...", "logic",
             [](Engine& eng, const Sheet& s, const Nodes& n) -> Value {
                 const Value v = one(arg(eng, s, n, 0));
                 for (size_t i = 1; i + 1 < n.size(); i += 2) {
                     if (compare(v, one(arg(eng, s, n, i))) == 0) {
                         return arg(eng, s, n, i + 1);
                     }
                 }
                 if (n.size() % 2 == 0) {
                     return arg(eng, s, n, n.size() - 1);
                 }
                 fail(Err::na);
             });
    def.lazy("IFERROR", "value, if_error", "logic",
             [](Engine& e, const Sheet& s, const Nodes& n) { return if_error(e, s, n, false); });
    def.lazy("IFNA", "value, if_na", "logic",
             [](Engine& e, const Sheet& s, const Nodes& n) { return if_error(e, s, n, true); });
    def("AND", "test, ...", "logic", refs, [](const Args& a) -> Value {
        const auto b = bools(a);
        return std::find(b.begin(), b.end(), false) == b.end();
    });
    def("OR", "test, ...", "logic", refs, [](const Args& a) -> Value {
        const auto b = bools(a);
        return std::find(b.begin(), b.end(), true) != b.end();
    });
    def("XOR", "test, ...", "logic", refs, [](const Args& a) -> Value {
        const auto b = bools(a);
        return std::count(b.begin(), b.end(), true) % 2 == 1;
    });
    def("NOT", "test", "logic", values, [](const Args& a) -> Value { return !to_bool(a[0]); });
    def("TRUE", "", "logic", values, [](const Args&) -> Value { return true; });
    def("FALSE", "", "logic", values, [](const Args&) -> Value { return false; });

    def("LEN LENB", "text", "text", values,
        [](const Args& a) -> Value { return str::length(to_text(a[0])); });
    def("LOWER", "text", "text", values, [](const Args& a) -> Value { return str::lower(to_text(a[0])); });
    def("UPPER", "text", "text", values, [](const Args& a) -> Value { return str::upper(to_text(a[0])); });
    def("TRIM", "text", "text", values, [](const Args& a) -> Value {
        std::vector<std::string> out;
        for (std::string& p : str::split(to_text(a[0]), ' ')) {
            if (!p.empty()) {
                out.push_back(std::move(p));
            }
        }
        return str::join(out, " ");
    });
    def("CLEAN", "text", "text", values, [](const Args& a) -> Value {
        std::string s = to_text(a[0]);
        std::erase_if(s, [](char c) { return static_cast<unsigned char>(c) < 32; });
        return s;
    });
    def("T", "value", "text", values,
        [](const Args& a) -> Value { return a[0].is_text() ? a[0] : Value(""); });
    def("PROPER", "text", "text", values, [](const Args& a) -> Value {
        Text t = wide(to_text(a[0]));
        bool inside = false;
        for (char32_t& c : t) {
            const bool letter = unicode::is_letter(c);
            if (letter) {
                c = inside ? unicode::to_lower(c) : unicode::to_upper(c);
            }
            inside = letter;
        }
        return narrow(t);
    });
    def("LEFT LEFTB", "text, [count]", "text", values,
        [](const Args& a) -> Value { return str::part(to_text(a[0]), 0, count_of(a, 1)); });
    def("RIGHT RIGHTB", "text, [count]", "text", values, [](const Args& a) -> Value {
        const std::string s = to_text(a[0]);
        const size_t all = str::length(s), n = count_of(a, 1);
        return str::part(s, all - std::min(all, n));
    });
    def("MID MIDB", "text, start, count", "text", values, [](const Args& a) -> Value {
        const size_t start = start_of(a, 1);
        return str::part(to_text(a[0]), start, count_of(a, 2));
    });
    def("CONCATENATE", "text, ...", "text", values, [](const Args& a) -> Value {
        std::string out;
        for (const Value& v : a) {
            out += to_text(v);
        }
        return out;
    });
    def("CONCAT", "text, ...", "text", refs, [](const Args& a) -> Value {
        std::string out;
        each(a, 0, [&](const Value& v) { out += to_text(v); });
        return out;
    });
    def("TEXTJOIN", "separator, skip_empty, text, ...", "text", refs, [](const Args& a) -> Value {
        std::vector<std::string> parts;
        const std::string between = to_text(one(a[0]));
        const bool skip = to_bool(one(a[1]));
        each(a, 2, [&](const Value& v) {
            std::string s = to_text(v);
            if (!skip || !s.empty()) {
                parts.push_back(std::move(s));
            }
        });
        return str::join(parts, between);
    });
    def("REPT", "text, times", "text", values, [](const Args& a) -> Value {
        const std::string s = to_text(a[0]);
        const size_t n = count_of(a, 1);
        need(str::length(s) * n <= 32767, Err::value);
        return s.empty() ? s : str::repeat(s, static_cast<long>(n));
    });
    def("FIND FINDB", "what, text, [start]", "text", values, [](const Args& a) -> Value {
        const Text s = wide(to_text(a[1]));
        const size_t at = s.find(wide(to_text(a[0])), start_of(a, 2));
        need(at != s.npos, Err::value);
        return at + 1;
    });
    def("SEARCH SEARCHB", "what, text, [start]", "text", values, [](const Args& a) -> Value {
        const long at = wild_search(to_text(a[0]), to_text(a[1]), start_of(a, 2));
        need(at >= 0, Err::value);
        return at + 1;
    });
    def("SUBSTITUTE", "text, old, new, [which]", "text", values, [](const Args& a) -> Value {
        const std::string s = to_text(a[0]), old = to_text(a[1]), now = to_text(a[2]);
        if (old.empty()) {
            return s;
        }
        if (!given(a, 3)) {
            return str::replace(s, old, now);
        }
        const double which = int_of(a, 3);
        need(which >= 1, Err::value);
        size_t at = s.find(old);
        for (double i = 1; i < which && at != s.npos; ++i) {
            at = s.find(old, at + old.size());
        }
        return at == s.npos ? s : s.substr(0, at) + now + s.substr(at + old.size());
    });
    def("REPLACE REPLACEB", "text, start, count, new", "text", values, [](const Args& a) -> Value {
        const std::string s = to_text(a[0]);
        const size_t i = start_of(a, 1);
        return str::part(s, 0, i) + to_text(a[3]) + str::part(s, i + count_of(a, 2));
    });
    def("TEXT", "value, format", "text", values, [](const Args& a) -> Value {
        Value v = a[0].empty() ? Value(0) : a[0];
        if (v.is_text()) {
            const Value n = numfmt::parse_input(v.text()).value;
            v = n.is_number() ? n : v;
        }
        return numfmt::show(v, local_code(to_text(a[1]))).text;
    });
    def("VALUE", "text", "text", values, [](const Args& a) -> Value { return num(a, 0); });
    def("NUMBERVALUE", "text, [decimal], [group]", "text", values, [](const Args& a) -> Value {
        std::string s = str::replace(to_text(a[0]), " ", "");
        const std::string point = a.size() > 1 ? to_text(a[1]) : ".",
                          group = a.size() > 2 ? to_text(a[2]) : ",";
        s = str::replace(str::replace(s, group, ""), point, ".");
        const auto v = str::number(s);
        need(v.has_value(), Err::value);
        return finite(*v);
    });
    def("FIXED", "number, [digits], [no_groups]", "text", values, [](const Args& a) -> Value {
        const int d = static_cast<int>(std::clamp(int_of(a, 1, 2), -300.0, 127.0));
        const bool simple = a.size() > 2 && to_bool(a[2]);
        return numfmt::show(
                   numfmt::round_to(num(a, 0), d),
                   (simple ? "0" : "#,##0") + (d > 0 ? "." + std::string(static_cast<size_t>(d), '0') : ""))
            .text;
    });
    def("DOLLAR USDOLLAR", "number, [digits]", "text", values, [](const Args& a) -> Value {
        const int d = static_cast<int>(std::clamp(int_of(a, 1, 2), -300.0, 127.0));
        return numfmt::show(numfmt::round_to(num(a, 0), d), numfmt::currency_code("", std::max(0, d))).text;
    });
    def("CHAR UNICHAR", "code", "text", values, [](const Args& a) -> Value {
        const double n = int_of(a, 0);
        need(n > 0 && n < 0x110000 && !(n >= 0xd800 && n < 0xe000), Err::value);
        return narrow(Text(1, static_cast<char32_t>(n)));
    });
    def("CODE UNICODE", "text", "text", values, [](const Args& a) -> Value {
        const Text t = wide(to_text(a[0]));
        need(!t.empty(), Err::value);
        return static_cast<long>(t[0]);
    });
    def("EXACT", "text1, text2", "text", values,
        [](const Args& a) -> Value { return to_text(a[0]) == to_text(a[1]); });
    def("ASC", "text", "text", values, [](const Args& a) -> Value {
        return map_letters(to_text(a[0]), [](char32_t c) -> char32_t {
            return c >= 0xFF01 && c <= 0xFF5E ? c - 0xFEE0 : c == 0x3000 ? U' ' : c;
        });
    });
    def("DBCS JIS", "text", "text", values, [](const Args& a) -> Value {
        return map_letters(to_text(a[0]), [](char32_t c) -> char32_t {
            return c >= 0x21 && c <= 0x7E ? c + 0xFEE0 : c == U' ' ? char32_t{0x3000} : c;
        });
    });
    def("PHONETIC", "text", "text", values, [](const Args& a) -> Value { return to_text(a[0]); });
}

}  // namespace fn

std::function<bool(const Value&)> criterion(const Value& condition) {
    const Value cond = condition.is_array() ? condition.array()->first() : condition;
    if (cond.is_error()) {
        return [cond](const Value& v) { return v == cond; };
    }
    std::string op = "=";
    Value val = cond;
    if (cond.is_text()) {
        const std::string& s = cond.text();
        size_t n = 0;
        for (const std::string_view x : {"<=", ">=", "<>", "<", ">", "="}) {
            if (s.starts_with(x)) {
                op = x;
                n = x.size();
                break;
            }
        }
        const std::string rest = s.substr(n);
        if (rest.empty() && n > 0) {
            if (op == "=") {
                return [](const Value& v) { return v.empty(); };
            }
            if (op == "<>") {
                return [](const Value& v) { return !v.empty(); };
            }
        }
        val = rest;
        if (!rest.empty()) {
            const Value typed = numfmt::parse_input(rest).value;
            if (typed.is_number() || typed.is_bool()) {
                val = typed;
            }
        }
    }
    if (val.empty()) {
        val = 0;
    }
    if (val.is_text()) {
        if (op == "=" || op == "<>") {
            const bool equal = op == "=";
            if (val.text().empty()) {
                return [equal](const Value& v) { return v.blank() == equal; };
            }
            if (fn::has_wild(val.text())) {
                return [equal, w = std::make_shared<fn::Wild>(val.text())](const Value& v) {
                    return (v.is_text() && w->match(unicode::lower(wide(v.text())), 0, true)) == equal;
                };
            }
            return [equal, low = str::lower(val.text())](const Value& v) {
                return (v.is_text() && str::lower(v.text()) == low) == equal;
            };
        }
        return [op, val](const Value& v) { return v.is_text() && fn::holds(op, compare(v, val)); };
    }
    return [op, val](const Value& v) {
        if (val.is_bool() ? !v.is_bool() : !v.is_number()) {
            if (v.is_text() && val.is_number() && op == "=") {
                return numfmt::parse_number(v.text()) == val.number();
            }
            return op == "<>";
        }
        return fn::holds(op, compare(v, val));
    };
}

}  // namespace dornix
