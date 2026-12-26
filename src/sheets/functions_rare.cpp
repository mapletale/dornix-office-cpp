// Distributions, matrices, databases on a sheet, bonds, complex numbers, units.
#include <algorithm>
#include <array>
#include <complex>
#include <cstdlib>
#include <map>
#include <set>
#include <tuple>

#include "function_parts.h"
#include "numfmt.h"
#include "str.h"

namespace dornix::fn {
namespace {

using enum Takes;
using Matrix = std::vector<std::vector<double>>;

double floor_of(const Args& a, size_t i) {
    return std::floor(num(a, i));
}
bool flag(const Args& a, size_t i) {
    return num(a, i) != 0;
}

// ---------------------------------------------------------------- matrices
struct Solved {
    std::optional<Matrix> x;  // nothing if there is no single answer
    double determinant = 0;
};
// Gauss: x where a*x = b
Solved solve_rows(const Matrix& a, const Matrix& b) {
    const size_t n = a.size();
    Matrix m = a;
    double size = 0;
    for (size_t i = 0; i < n; ++i) {
        for (const double v : a[i]) {
            size = std::max(size, std::fabs(v));
        }
        m[i].insert(m[i].end(), b[i].begin(), b[i].end());
    }
    size = size == 0 ? 1 : size;
    double det = 1;
    for (size_t i = 0; i < n; ++i) {
        size_t p = i;
        for (size_t k = i; k < n; ++k) {
            if (std::fabs(m[k][i]) > std::fabs(m[p][i])) {
                p = k;
            }
        }
        if (std::fabs(m[p][i]) <= 1e-14 * size) {
            return {};
        }
        if (p != i) {
            std::swap(m[i], m[p]);
            det = -det;
        }
        const double d = m[i][i];
        det *= d;
        for (double& v : m[i]) {
            v /= d;
        }
        for (size_t k = 0; k < n; ++k) {
            const double q = m[k][i];
            if (k != i && q != 0) {
                for (size_t j = 0; j < m[k].size(); ++j) {
                    m[k][j] -= q * m[i][j];
                }
            }
        }
    }
    for (auto& row : m) {
        row.erase(row.begin(), row.begin() + static_cast<long>(n));
    }
    return {std::move(m), det};
}
Matrix identity(size_t n) {
    Matrix m(n, std::vector<double>(n, 0));
    for (size_t i = 0; i < n; ++i) {
        m[i][i] = 1;
    }
    return m;
}
Value array_of(const Matrix& m) {
    Rows out;
    for (const auto& row : m) {
        out.emplace_back(row.begin(), row.end());
    }
    return make_array(std::move(out));
}
Matrix square(const Value& v) {
    Matrix m = matrix(v);
    need(!m.empty() && m.size() == m[0].size(), Err::value);
    return m;
}

// ---------------------------------------------------------------- bases
double from_digits(const Value& v, int radix) {  // ten digits of a two's complement
    const std::string s = str::upper(str::trim(to_text(v)));
    if (s.empty()) {
        return 0;
    }
    need(s.size() <= 10);
    double n = 0;
    for (const char c : s) {
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : 99;
        need(d < radix);
        n = n * radix + d;
    }
    const double all = std::pow(radix, 10);
    return n >= all / 2 ? n - all : n;
}
std::string to_digits(double v, int radix, const Args& a) {
    const double half = radix == 2 ? 512 : std::pow(radix, 10) / 2;
    v = std::trunc(v);
    need(v >= -half && v < half);
    const bool minus = v < 0;
    v += minus ? 2 * half : 0;
    std::string s;
    do {
        s.insert(s.begin(), "0123456789ABCDEF"[static_cast<int>(std::fmod(v, radix))]);
        v = std::floor(v / radix);
    } while (v > 0);
    if (a.size() > 1 && !minus) {
        const double n = int_of(a, 1);
        need(static_cast<double>(s.size()) <= n && n <= 10);
        s = str::zfill(s, static_cast<size_t>(n));
    }
    return s;
}

// ---------------------------------------------------------------- distributions
double log_gamma(double x) {
#if defined(_WIN32)
    return std::lgamma(x);
#else
    int sign = 0;  // lgamma() of the C library writes to a global variable
    return lgamma_r(x, &sign);
#endif
}
double log_beta(double a, double b) {
    return log_gamma(a) + log_gamma(b) - log_gamma(a + b);
}

// The regularized incomplete beta function
double beta_part(double x, double a, double b) {
    if (x <= 0) {
        return 0;
    }
    if (x >= 1) {
        return 1;
    }
    if (x > (a + 1) / (a + b + 2)) {
        return 1 - beta_part(1 - x, b, a);
    }
    const double front = std::exp(a * std::log(x) + b * std::log1p(-x) - log_beta(a, b)) / a;
    constexpr double kTiny = 1e-300;
    double f = 1, c = 1, d = 0;
    for (int i = 0; i < 2000; ++i) {
        const double m = i / 2;
        const double t = i == 0       ? 1
                         : i % 2 == 0 ? m * (b - m) * x / ((a + 2 * m - 1) * (a + 2 * m))
                                      : -(a + m) * (a + b + m) * x / ((a + 2 * m) * (a + 2 * m + 1));
        d = 1 + t * d;
        d = 1 / (std::fabs(d) > kTiny ? d : kTiny);
        c = 1 + t / c;
        c = std::fabs(c) > kTiny ? c : kTiny;
        f *= c * d;
        if (std::fabs(1 - c * d) < 1e-15) {
            break;
        }
    }
    return front * (f - 1);
}

double gamma_front(double a, double x) {
    return std::exp(-x + a * std::log(x) - log_gamma(a));
}
double gamma_tail(double a, double x) {
    double b = x + 1 - a;
    double c = 1e300, d = 1 / b, h = d;
    for (int i = 1; i < 10000; ++i) {
        const double t = -i * (i - a);
        b += 2;
        d = t * d + b;
        d = 1 / (d == 0 ? 1e-300 : d);
        c = b + t / c;
        c = c == 0 ? 1e-300 : c;
        h *= c * d;
        if (std::fabs(c * d - 1) < 1e-16) {
            break;
        }
    }
    return h * gamma_front(a, x);
}
// The regularized lower incomplete gamma function
double gamma_part(double a, double x) {
    if (x <= 0) {
        return 0;
    }
    if (x >= a + 1) {
        return 1 - gamma_tail(a, x);
    }
    double term = 1 / a, total = term, n = a;
    for (int i = 0; i < 10000; ++i) {
        term *= x / ++n;
        total += term;
        if (term < total * 1e-16) {
            break;
        }
    }
    return total * gamma_front(a, x);
}
double gamma_upper(double a, double x) {
    return x <= 0 ? 1 : x < a + 1 ? 1 - gamma_part(a, x) : gamma_tail(a, x);
}

// x where the growing cdf(x) = p; high < low: look for it
template <typename Cdf>
double inverse(const Cdf& cdf, double p, double low, double high) {
    if (high < low) {
        high = std::max(1.0, low + 1);
        while (cdf(high) < p) {
            high = high * 2 + 1;
            need(high < 1e300);
        }
    }
    for (int i = 0; i < 400; ++i) {
        const double m = (low + high) / 2;
        if (m == low || m == high) {
            break;
        }
        (cdf(m) < p ? low : high) = m;
    }
    return (low + high) / 2;
}

double phi(double z) {
    return std::erfc(-z / std::sqrt(2.0)) / 2;
}
double t_tail(double x, double n) {  // P(T > x) for x >= 0
    return beta_part(n / (n + x * x), n / 2, 0.5) / 2;
}
double f_tail(double x, double a, double b) {
    return beta_part(b / (b + a * x), b / 2, a / 2);
}
double binomial(double k, double n, double p) {
    if (p == 0 || p == 1) {
        return k == n * p ? 1 : 0;
    }
    return std::exp(log_gamma(n + 1) - log_gamma(k + 1) - log_gamma(n - k + 1) + k * std::log(p) +
                    (n - k) * std::log1p(-p));
}
double gamma_dist(double x, double a, double b, bool cumulative) {
    need(x >= 0 && a > 0 && b > 0);
    if (cumulative) {
        return gamma_part(a, x / b);
    }
    if (x == 0) {
        need(a >= 1);
        return a > 1 ? 0 : 1 / b;
    }
    return std::exp((a - 1) * std::log(x) - x / b - a * std::log(b) - log_gamma(a));
}
double gamma_inverse(double p, double a, double b) {
    need(p >= 0 && p < 1 && a > 0 && b > 0);
    return p == 0 ? 0 : b * inverse([a](double x) { return gamma_part(a, x); }, p, 0, -1);
}
double t_inverse(double p, double n) {
    need(p > 0 && p <= 1 && n >= 1);
    return inverse([n](double x) { return -2 * t_tail(x, n); }, -p, 0, -1);
}
double t_dist(double x, double n, bool cumulative) {
    need(n >= 1);
    if (cumulative) {
        return x >= 0 ? 1 - t_tail(x, n) : t_tail(-x, n);
    }
    return std::exp(-log_beta(n / 2, 0.5) - (n + 1) / 2 * std::log1p(x * x / n)) / std::sqrt(n);
}
double t_tails(double x, double n, double tails) {
    need(x >= 0 && n >= 1 && (tails == 1 || tails == 2));
    return tails * t_tail(x, n);
}
double f_inverse(double p, double a, double b) {
    need(p > 0 && p <= 1 && a >= 1 && b >= 1);
    return inverse([a, b](double x) { return -f_tail(x, a, b); }, -p, 0, -1);
}
std::vector<double> sample(const Value& v) {
    auto n = numbers_of(v);
    need(n.size() > 1, Err::div0);
    return n;
}
double deviation(const std::vector<double>& v) {
    return std::sqrt(variance(v, true));
}

// ---------------------------------------------------------------- lines through points
struct Known {
    std::vector<double> y;
    Matrix x;  // of each y
    bool row = false;
};
Known known(const Args& a) {
    Known k;
    const ArrPtr ys = table(a[0]);
    const Matrix m = matrix(a[0]);
    k.row = ys->height() == 1 && ys->width() > 1;
    for (const auto& row : m) {
        k.y.insert(k.y.end(), row.begin(), row.end());
    }
    if (!given(a, 1)) {
        for (size_t i = 0; i < k.y.size(); ++i) {
            k.x.push_back({static_cast<double>(i + 1)});
        }
        return k;
    }
    const Matrix x = matrix(a[1]);
    if (x.size() * x[0].size() == k.y.size()) {
        for (const auto& row : x) {
            for (const double v : row) {
                k.x.push_back({v});
            }
        }
    } else if (k.row) {
        k.x.resize(x[0].size());
        for (const auto& row : x) {
            for (size_t j = 0; j < row.size(); ++j) {
                k.x[j].push_back(row[j]);
            }
        }
    } else {
        k.x = x;
    }
    need(k.x.size() == k.y.size(), Err::ref);
    return k;
}

double dot(const std::vector<double>& a, const std::vector<double>& b) {
    std::vector<double> parts;
    for (size_t i = 0; i < a.size(); ++i) {
        parts.push_back(a[i] * b[i]);
    }
    return exact_sum(parts);
}

struct Fit {
    std::vector<double> b;
    double c;
    Matrix left;
};
// The least squares: coefficients of each x and the constant
Fit fit(const std::vector<double>& y, const Matrix& rows, bool constant) {
    const size_t k = rows[0].size();
    double my = 0;
    std::vector<double> mx(k, 0);
    if (constant) {  // from the means the sums keep more digits
        my = mean(y);
        for (size_t j = 0; j < k; ++j) {
            mx[j] = sum_of(rows, [j](const auto& r) { return r[j]; }) / static_cast<double>(rows.size());
        }
    }
    Matrix columns(k);
    std::vector<double> t;
    for (size_t i = 0; i < rows.size(); ++i) {
        need(rows[i].size() == k, Err::ref);
        for (size_t j = 0; j < k; ++j) {
            columns[j].push_back(rows[i][j] - mx[j]);
        }
        t.push_back(y[i] - my);
    }
    Matrix left(k, std::vector<double>(k)), right(k, std::vector<double>(1));
    for (size_t i = 0; i < k; ++i) {
        for (size_t j = 0; j < k; ++j) {
            left[i][j] = dot(columns[i], columns[j]);
        }
        right[i][0] = dot(columns[i], t);
    }
    std::vector<double> b(k, 0);
    if (const auto out = solve_rows(left, right).x) {
        for (size_t i = 0; i < k; ++i) {
            b[i] = (*out)[i][0];
        }
    } else {  // columns that repeat others get zeros
        std::vector<size_t> keep;
        const auto part = [&](const std::vector<size_t>& which) {
            Matrix l, r;
            for (const size_t p : which) {
                l.emplace_back();
                for (const size_t q : which) {
                    l.back().push_back(left[p][q]);
                }
                r.push_back(right[p]);
            }
            return solve_rows(l, r).x;
        };
        for (size_t j = 0; j < k; ++j) {
            auto more = keep;
            more.push_back(j);
            if (part(more)) {
                keep = more;
            }
        }
        if (!keep.empty()) {
            const auto x = part(keep);
            for (size_t i = 0; i < keep.size(); ++i) {
                b[keep[i]] = (*x)[i][0];
            }
        }
    }
    return {b, my - dot(b, mx), left};
}

void take_logs(std::vector<double>& y) {
    for (double& v : y) {
        need(v > 0);
        v = std::log(v);
    }
}
bool has_constant(const Args& a, size_t i) {
    return !given(a, i) || to_number(one(a[i])) != 0;
}

Value line_statistics(const Args& a, bool power) {
    Known data = known(a);
    if (power) {
        take_logs(data.y);
    }
    const bool constant = has_constant(a, 2);
    const Fit f = fit(data.y, data.x, constant);
    const size_t k = f.b.size();
    std::vector<Value> first;
    for (size_t i = k; i-- > 0;) {
        first.emplace_back(power ? std::exp(f.b[i]) : f.b[i]);
    }
    first.emplace_back(power ? (constant ? std::exp(f.c) : 1.0) : f.c);
    if (!given(a, 3) || to_number(one(a[3])) == 0) {
        return make_array({std::move(first)});
    }
    const double n = static_cast<double>(data.y.size());
    std::vector<double> off, all;
    const double m = constant ? mean(data.y) : 0;
    for (size_t i = 0; i < data.y.size(); ++i) {
        const double e = data.y[i] - f.c - dot(f.b, data.x[i]);
        off.push_back(e * e);
        all.push_back((data.y[i] - m) * (data.y[i] - m));
    }
    const double res = exact_sum(off), total = exact_sum(all);
    const double free = n - static_cast<double>(k) - (constant ? 1 : 0);
    const double var = free > 0 ? res / free : 0;
    const auto inv = solve_rows(f.left, identity(k)).x;
    std::vector<Value> se;
    double means = 0;
    if (inv) {
        std::vector<double> mx(k);
        for (size_t j = 0; j < k; ++j) {
            mx[j] = sum_of(data.x, [j](const auto& r) { return r[j]; }) / n;
        }
        for (size_t i = 0; i < k; ++i) {
            means += mx[i] * dot((*inv)[i], mx);
        }
    }
    for (size_t i = k; i-- > 0;) {
        se.emplace_back(inv ? std::sqrt(std::max(0.0, var * (*inv)[i][i])) : 0.0);
    }
    se.push_back(constant ? Value(std::sqrt(std::max(0.0, var * (1 / n + means)))) : Value(Err::na));
    Rows out = {first,
                se,
                {total != 0 ? 1 - res / total : 1.0, std::sqrt(var)},
                {var != 0 ? Value((total - res) / static_cast<double>(k) / var) : Value(Err::num), free},
                {total - res, res}};
    for (auto& row : out) {
        row.resize(k + 1, Err::na);
    }
    return make_array(std::move(out));
}

Value trend(const Args& a, bool power) {
    Known data = known(a);
    if (power) {
        take_logs(data.y);
    }
    const Fit f = fit(data.y, data.x, has_constant(a, 3));
    Matrix points;
    size_t h = 0, w = 0;
    if (!given(a, 2)) {
        points = data.x;
        h = static_cast<size_t>(table(a[0])->height());
        w = static_cast<size_t>(table(a[0])->width());
    } else {
        const Matrix m = matrix(a[2]);
        if (f.b.size() == 1) {
            for (const auto& row : m) {
                for (const double v : row) {
                    points.push_back({v});
                }
            }
            h = m.size();
            w = m[0].size();
        } else {
            if (data.row) {
                points.resize(m[0].size());
                for (const auto& row : m) {
                    for (size_t j = 0; j < row.size(); ++j) {
                        points[j].push_back(row[j]);
                    }
                }
            } else {
                points = m;
            }
            h = data.row ? 1 : points.size();
            w = data.row ? points.size() : 1;
        }
    }
    Rows out(h);
    for (size_t i = 0; i < points.size(); ++i) {
        need(points[i].size() == f.b.size(), Err::ref);
        const double v = f.c + dot(f.b, points[i]);
        out[i / w].emplace_back(power ? std::exp(v) : v);
    }
    return make_array(std::move(out));
}

// ---------------------------------------------------------------- databases on a sheet
std::string head_of(const Value& v) {
    return str::lower(str::trim(v.is_text() ? v.text() : v.is_error() || v.empty() ? "" : to_text(v)));
}

// Values of the field in the records that fit any row of the conditions
std::vector<Value> records(const Args& a) {
    const ArrPtr base = table(a[0]), cond = table(a[2]);
    std::vector<std::string> heads;
    for (int k = 0; k < base->width(); ++k) {
        heads.push_back(head_of(base->at(0, k)));
    }
    int field = -1;
    if (const Value f = one(a[1]); f.is_text()) {
        const auto found = std::find(heads.begin(), heads.end(), head_of(f));
        need(found != heads.end(), Err::value);
        field = static_cast<int>(found - heads.begin());
    } else if (!f.empty()) {
        const double n = whole(to_number(f));
        need(n >= 1 && n <= base->width(), Err::value);
        field = static_cast<int>(n) - 1;
    }
    using Test = std::pair<int, std::function<bool(const Value&)>>;
    std::vector<std::vector<Test>> tests;
    for (int i = 1; i < std::min(cond->height(), 10000); ++i) {
        std::vector<Test> line;
        for (int k = 0; k < cond->width(); ++k) {
            Value c = cond->at(i, k);
            if (c.blank()) {
                continue;
            }
            const auto found = std::find(heads.begin(), heads.end(), head_of(cond->at(0, k)));
            if (found == heads.end()) {
                need(c.is_bool(), Err::value);  // a formula instead of a condition
                line.emplace_back(-1, [yes = c.boolean()](const Value&) { return yes; });
                continue;
            }
            if (c.is_text() && std::string_view("<>=").find(c.text()[0]) == std::string_view::npos &&
                c.text().back() != '*') {
                c = c.text() + "*";  // a text means "begins with"
            }
            line.emplace_back(static_cast<int>(found - heads.begin()), criterion(c));
        }
        tests.push_back(std::move(line));
    }
    const Range* r = range_of(a[0]);
    const int last = r != nullptr ? r->used().r2 - r->area.r1 : base->height() - 1;
    std::vector<Value> out;
    for (int i = 1; i <= last; ++i) {
        const bool fits = std::any_of(tests.begin(), tests.end(), [&](const auto& line) {
            return std::all_of(line.begin(), line.end(), [&](const Test& t) {
                return t.second(t.first < 0 ? Value() : base->at(i, t.first));
            });
        });
        if (fits) {
            out.push_back(field < 0 ? Value(1) : base->at(i, field));
        }
    }
    return out;
}

// ---------------------------------------------------------------- bonds: how days are counted
int basis(const Args& a, size_t i) {
    const double b = i < a.size() ? floor_of(a, i) : 0;
    need(b >= 0 && b <= 4);
    return static_cast<int>(b);
}
double days_between(double a, double b, int k) {
    return k == 0 ? days360(a, b, false) : k == 4 ? days360(a, b, true) : std::floor(b) - std::floor(a);
}

struct Coupons {
    double previous, next, left;  // days, days, how many are left
};
Coupons coupons(double settlement, double maturity, double freq) {
    const double s = std::floor(settlement), m = std::floor(maturity);
    need((freq == 1 || freq == 2 || freq == 4) && s < m);
    const bool end = (day_of(m) + 1).day == 1;
    for (int n = 1; n < 5000; ++n) {
        const double d = edate(m, -12 / freq * n, end);
        if (d <= s) {
            return {d, n == 1 ? m : edate(m, -12 / freq * (n - 1), end), static_cast<double>(n)};
        }
    }
    fail(Err::num);
}
double period(const Coupons& c, double freq, int k) {
    return k == 1 ? c.next - c.previous : (k == 3 ? 365 : 360) / freq;
}
double days_to_next(const Coupons& c, double s, double freq, int k) {
    return k == 0 || k == 4 ? period(c, freq, k) - days_between(c.previous, std::floor(s), k)
                            : c.next - std::floor(s);
}

double bond_price(double s, double m, double rate, double y, double red, double f, int k) {
    const Coupons c = coupons(s, m, f);
    const double e = period(c, f, k), a = days_between(c.previous, std::floor(s), k);
    const double dsc = days_to_next(c, s, f, k), pay = 100 * rate / f;
    if (c.left == 1) {
        return (red + pay) / (1 + dsc / e * y / f) - pay * a / e;
    }
    const double q = 1 + y / f;
    std::vector<double> flows = {red / std::pow(q, c.left - 1 + dsc / e)};
    for (double i = 0; i < c.left; ++i) {
        flows.push_back(pay / std::pow(q, i + dsc / e));
    }
    return exact_sum(flows) - pay * a / e;
}

double duration(const Args& a) {
    const double s = num(a, 0), c = num(a, 2), y = num(a, 3), f = floor_of(a, 4);
    const int k = basis(a, 5);
    need(c >= 0 && y >= 0);
    const Coupons n = coupons(s, num(a, 1), f);
    const double w = days_to_next(n, s, f, k) / period(n, f, k), q = 1 + y / f, pay = 100 * c / f;
    std::vector<double> timed, flows;
    for (double i = 0; i < n.left; ++i) {
        const double v = (pay + (i == n.left - 1 ? 100 : 0)) / std::pow(q, i + w);
        flows.push_back(v);
        timed.push_back(v * (i + w));
    }
    return exact_sum(timed) / exact_sum(flows) / f;
}

double bill(const Args& a) {
    const double days = floor_of(a, 1) - floor_of(a, 0);
    need(days > 0 && days <= 366);
    return days;
}

struct Amort {
    double cost, salvage, per, rate, part;
};
Amort amort(const Args& a) {
    const Amort x{num(a, 0), num(a, 3), int_of(a, 4), num(a, 5),
                  year_part(num(a, 1), num(a, 2), basis(a, 6))};
    need(x.cost >= x.salvage && x.salvage >= 0 && x.per >= 0 && x.per < 100000 && x.rate > 0);
    return x;
}

// ---------------------------------------------------------------- complex numbers
using Complex = std::complex<double>;
struct Lettered {
    Complex z;
    char letter = 0;
};

Lettered read_complex(const Value& v) {
    if (v.is_number()) {
        return {v.number()};
    }
    const std::string s = str::replace(str::trim(to_text(v)), " ", "");
    if (s.empty()) {
        return {};
    }
    Lettered out;
    size_t i = 0;
    bool real = false;
    while (i < s.size()) {
        const size_t from = i;
        i += s[i] == '+' || s[i] == '-' ? 1 : 0;
        const size_t digits = i;
        bool point = false;
        while (i < s.size() && (str::is_digits(s.substr(i, 1)) || (s[i] == '.' && !point))) {
            point = point || s[i] == '.';
            ++i;
        }
        if (i > digits && i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
            size_t k = i + 1;
            k += k < s.size() && (s[k] == '+' || s[k] == '-') ? 1 : 0;
            if (k < s.size() && str::is_digits(s.substr(k, 1))) {
                while (k < s.size() && str::is_digits(s.substr(k, 1))) {
                    ++k;
                }
                i = k;
            }
        }
        const std::string part = s.substr(from, i - from);
        if (i < s.size() && (s[i] == 'i' || s[i] == 'j') && i + 1 == s.size()) {
            out.letter = s[i++];
            const auto n = str::number(i - 1 == digits ? part + "1" : part);
            need(n.has_value());
            out.z.imag(*n);
            return out;
        }
        const auto n = str::number(part);
        need(!real && i > digits && n.has_value());
        out.z.real(*n);
        real = true;
    }
    return out;
}

std::string show_part(double x) {
    std::string s = str::upper(str::format("%.15g", x));
    return str::replace(str::replace(s, "E+0", "E+"), "E-0", "E-");
}
Value show_complex(Complex z, char letter) {
    const double a = std::fabs(z.real()) < 1e-300 ? 0 : finite(z.real());
    const double b = std::fabs(z.imag()) < 1e-300 ? 0 : finite(z.imag());
    if (b == 0) {
        return show_part(a);
    }
    const std::string im = (b == 1    ? ""
                            : b == -1 ? "-"
                                      : show_part(b)) +
                           std::string(1, letter == 0 ? 'i' : letter);
    return a == 0 ? im : show_part(a) + (b > 0 ? "+" : "") + im;
}

// ---------------------------------------------------------------- Bessel functions
template <typename Fn>
double integral(const Fn& f, double a, double b, int n = 2000) {
    const double h = (b - a) / n;
    std::vector<double> parts = {f(a), f(b)};
    for (int i = 1; i < n; ++i) {
        parts.push_back((i % 2 == 1 ? 4 : 2) * f(a + i * h));
    }
    return h / 3 * exact_sum(parts);
}

double bessel_y(double x, int k) {
    return integral([&](double t) { return std::sin(x * std::sin(t) - k * t); }, 0, kPi) / kPi -
           integral(
               [&](double t) {
                   return (std::exp(k * t) + (k % 2 == 0 ? 1 : -1) * std::exp(-k * t)) *
                          std::exp(-x * std::sinh(t));
               },
               0, std::asinh(750 / x), 6000) /
               kPi;
}

// ---------------------------------------------------------------- units
struct Unit {
    std::string kind;
    double size = 0;
    bool prefixes = false;
};
const std::map<std::string, Unit>& units() {
    static const std::map<std::string, Unit> all = [] {
        const std::vector<std::pair<const char*, const char*>> table = {
            {"mass",
             "*g 1|sg 14593.9029372064|lbm 453.59237|*u 1.66053100460465e-24|ozm 28.349523125|grain "
             "0.06479891|"
             "cwt 45359.237|shweight 45359.237|uk_cwt 50802.34544|lcwt 50802.34544|hweight 50802.34544|"
             "stone 6350.29318|ton 907184.74|uk_ton 1016046.9088|LTON 1016046.9088|brton 1016046.9088"},
            {"length",
             "*m 1|mi 1609.344|Nmi 1852|in 0.0254|ft 0.3048|yd 0.9144|*ang 1e-10|ell 1.143|"
             "*ly 9.46073047258080e15|*parsec 3.08567758128155e16|*pc 3.08567758128155e16|"
             "Picapt 0.000352777777777778|Pica 0.000352777777777778|pica 0.00423333333333333|"
             "survey_mi 1609.34721869444"},
            {"time", "yr 31557600|day 86400|d 86400|hr 3600|mn 60|min 60|*sec 1|*s 1"},
            {"pressure",
             "*Pa 1|*p 1|*atm 101325|*at 101325|*mmHg 133.322|psi 6894.75729316836|Torr 133.322368421053"},
            {"force", "*N 1|*dyn 1e-5|*dy 1e-5|lbf 4.4482216152605|*pond 0.00980665"},
            {"energy",
             "*J 1|*e 1e-7|*c 4.184|*cal 4.1868|*eV 1.602176487e-19|*ev 1.602176487e-19|HPh 2684519.53769617|"
             "hh 2684519.53769617|*Wh 3600|*wh 3600|flb 1.3558179483314|BTU 1055.05585262|btu 1055.05585262"},
            {"power", "HP 745.69987158227|h 745.69987158227|PS 735.49875|*W 1|*w 1"},
            {"magnet", "*T 1|*ga 0.0001"},
            {"volume",
             "tsp 0.00492892159375|tspm 0.005|tbs 0.01478676478125|oz 0.0295735295625|cup 0.2365882365|"
             "pt 0.473176473|us_pt 0.473176473|uk_pt 0.56826125|qt 0.946352946|uk_qt 1.1365225|"
             "gal 3.785411784|uk_gal 4.54609|*l 1|*L 1|*lt 1|ang3 1e-27|ang^3 1e-27|barrel 158.987294928|"
             "bushel 35.23907016688|ft3 28.316846592|ft^3 28.316846592|in3 0.016387064|in^3 0.016387064|"
             "m3 1000|m^3 1000|mi3 4168181825440.58|yd3 764.554857984|yd^3 764.554857984|GRT 2831.6846592|"
             "regton 2831.6846592|MTON 1132.67386368"},
            {"area",
             "uk_acre 4046.8564224|us_acre 4046.87260987425|*ar 100|ft2 0.09290304|ft^2 0.09290304|*ha 10000|"
             "in2 0.00064516|in^2 0.00064516|m2 1|m^2 1|Morgen 2500|mi2 2589988.110336|mi^2 2589988.110336|"
             "Nmi2 3429904|yd2 0.83612736|yd^2 0.83612736"},
            {"data", "*bit 1|*byte 8"},
            {"speed",
             "admkn 0.514773333333333|kn 0.514444444444444|*m/h 0.000277777777777778|"
             "*m/hr 0.000277777777777778|mph 0.44704|*m/s 1|*m/sec 1"}};
        std::map<std::string, Unit> out;
        for (const auto& [kind, list] : table) {
            for (const std::string& part : str::split(list, '|')) {
                const auto w = str::words(part);
                const bool star = w[0][0] == '*';
                out[star ? w[0].substr(1) : w[0]] = {kind, str::to_double(w[1]), star};
            }
        }
        return out;
    }();
    return all;
}

Unit unit(const std::string& name) {
    static const std::map<std::string, double> kPrefixes = {
        {"Y", 1e24}, {"Z", 1e21}, {"E", 1e18},  {"P", 1e15},  {"T", 1e12},  {"G", 1e9},   {"M", 1e6},
        {"k", 1e3},  {"h", 1e2},  {"da", 1e1},  {"e", 1e1},   {"d", 1e-1},  {"c", 1e-2},  {"m", 1e-3},
        {"u", 1e-6}, {"n", 1e-9}, {"p", 1e-12}, {"f", 1e-15}, {"a", 1e-18}, {"z", 1e-21}, {"y", 1e-24}};
    const auto& all = units();
    if (const auto found = all.find(name); found != all.end()) {
        return found->second;
    }
    for (const size_t n : {size_t{2}, size_t{1}}) {
        if (name.size() <= n) {
            continue;
        }
        const auto found = all.find(name.substr(n));
        if (found == all.end()) {
            continue;
        }
        Unit u = found->second;
        const auto prefix = kPrefixes.find(name.substr(0, n));
        if (u.prefixes && prefix != kPrefixes.end()) {
            u.size *= prefix->second;
            return u;
        }
        const std::vector<std::string> kBinary = {"ki", "Mi", "Gi", "Ti", "Pi"};
        const auto binary = std::find(kBinary.begin(), kBinary.end(), name.substr(0, n));
        if (u.kind == "data" && binary != kBinary.end()) {
            u.size *= std::pow(1024, binary - kBinary.begin() + 1);
            return u;
        }
    }
    fail(Err::na);
}

// Kelvins = x * first + second
const std::map<std::string, std::pair<double, double>> kHeat = {{"C", {1, 273.15}},
                                                                {"cel", {1, 273.15}},
                                                                {"F", {5.0 / 9, 459.67 * 5 / 9}},
                                                                {"fah", {5.0 / 9, 459.67 * 5 / 9}},
                                                                {"K", {1, 0}},
                                                                {"kel", {1, 0}},
                                                                {"Rank", {5.0 / 9, 0}},
                                                                {"Reau", {1.25, 273.15}}};

}  // namespace

// Wichura's algorithm AS241
double normal_inverse(double p) {
    need(p > 0 && p < 1);
    const auto ratio = [](double r, const std::array<double, 8>& a, const std::array<double, 7>& b) {
        double x = a[0], y = b[0];
        for (size_t i = 1; i < 8; ++i) {
            x = x * r + a[i];
        }
        for (size_t i = 1; i < 7; ++i) {
            y = y * r + b[i];
        }
        return x / (y * r + 1);
    };
    const double q = p - 0.5;
    if (std::fabs(q) <= 0.425) {
        const double r = 0.180625 - q * q;
        return q * ratio(r,
                         {2.5090809287301226727e+3, 3.3430575583588128105e+4, 6.7265770927008700853e+4,
                          4.5921953931549871457e+4, 1.3731693765509461125e+4, 1.9715909503065514427e+3,
                          1.3314166789178437745e+2, 3.3871328727963666080e+0},
                         {5.2264952788528545610e+3, 2.8729085735721942674e+4, 3.9307895800092710610e+4,
                          2.1213794301586595867e+4, 5.3941960214247511077e+3, 6.8718700749205790830e+2,
                          4.2313330701600911252e+1});
    }
    double r = std::sqrt(-std::log(q <= 0 ? p : 1 - p));
    double x = 0;
    if (r <= 5) {
        r -= 1.6;
        x = ratio(r,
                  {7.74545014278341407640e-4, 2.27238449892691845833e-2, 2.41780725177450611770e-1,
                   1.27045825245236838258e+0, 3.64784832476320460504e+0, 5.76949722146069140550e+0,
                   4.63033784615654529590e+0, 1.42343711074968357734e+0},
                  {1.05075007164441684324e-9, 5.47593808499534494600e-4, 1.51986665636164571966e-2,
                   1.48103976427480074590e-1, 6.89767334985100004550e-1, 1.67638483018380384940e+0,
                   2.05319162663775882187e+0});
    } else {
        r -= 5;
        x = ratio(r,
                  {2.01033439929228813265e-7, 2.71155556874348757815e-5, 1.24266094738807843860e-3,
                   2.65321895265761230930e-2, 2.96560571828504891230e-1, 1.78482653991729133580e+0,
                   5.46378491116411436990e+0, 6.65790464350110377720e+0},
                  {2.04426310338993978564e-15, 1.42151175831644588870e-7, 1.84631831751005468180e-5,
                   7.86869131145613259100e-4, 1.48753612908506148525e-2, 1.36929880922735805310e-1,
                   5.99832206555887937690e-1});
    }
    return q < 0 ? -x : x;
}

void add_distributions(Table& def) {
    def("BINOMDIST BINOM.DIST", "successes, trials, probability, cumulative", "stat", values,
        [](const Args& a) -> Value {
            const double k = floor_of(a, 0), n = floor_of(a, 1), p = num(a, 2);
            need(k >= 0 && k <= n && p >= 0 && p <= 1 && k < 1e7);
            if (!flag(a, 3)) {
                return binomial(k, n, p);
            }
            std::vector<double> parts;
            for (double i = 0; i <= k; ++i) {
                parts.push_back(binomial(i, n, p));
            }
            return std::min(1.0, exact_sum(parts));
        });
    def("CRITBINOM BINOM.INV", "trials, probability, criterion", "stat", values, [](const Args& a) -> Value {
        const double n = floor_of(a, 0), p = num(a, 1), alpha = num(a, 2);
        need(n >= 0 && n < 1e7 && p >= 0 && p <= 1 && alpha >= 0 && alpha <= 1);
        double total = 0;
        for (double k = 0; k <= n; ++k) {
            total += binomial(k, n, p);
            if (total >= alpha - 1e-15) {
                return k;
            }
        }
        return n;
    });
    def("NEGBINOMDIST", "failures, successes, probability", "stat", values, [](const Args& a) -> Value {
        const double f = floor_of(a, 0), s = floor_of(a, 1), p = num(a, 2);
        need(f >= 0 && s >= 1 && p > 0 && p < 1);
        return std::exp(log_gamma(f + s) - log_gamma(f + 1) - log_gamma(s) + s * std::log(p) +
                        f * std::log1p(-p));
    });
    def("HYPGEOMDIST", "successes, sample, all_successes, all", "stat", values, [](const Args& a) -> Value {
        const double x = floor_of(a, 0), n = floor_of(a, 1), m = floor_of(a, 2), all = floor_of(a, 3);
        need(std::max(0.0, n + m - all) <= x && x <= std::min(n, m) && n >= 0 && n <= all && m >= 0 &&
             m <= all);
        const auto lc = [](double p, double q) {
            return log_gamma(p + 1) - log_gamma(q + 1) - log_gamma(p - q + 1);
        };
        return std::exp(lc(m, x) + lc(all - m, n - x) - lc(all, n));
    });
    def("POISSON POISSON.DIST", "events, mean, cumulative", "stat", values, [](const Args& a) -> Value {
        const double k = floor_of(a, 0), m = num(a, 1);
        need(k >= 0 && m >= 0);
        if (m == 0) {
            return k == 0 || flag(a, 2) ? 1 : 0;
        }
        return flag(a, 2) ? gamma_upper(k + 1, m) : std::exp(k * std::log(m) - m - log_gamma(k + 1));
    });
    def("EXPONDIST EXPON.DIST", "x, lambda, cumulative", "stat", values, [](const Args& a) -> Value {
        const double x = num(a, 0), k = num(a, 1);
        need(x >= 0 && k > 0);
        return flag(a, 2) ? -std::expm1(-k * x) : k * std::exp(-k * x);
    });
    def("WEIBULL WEIBULL.DIST", "x, alpha, beta, cumulative", "stat", values, [](const Args& args) -> Value {
        const double x = num(args, 0), a = num(args, 1), b = num(args, 2);
        need(x >= 0 && a > 0 && b > 0);
        const double t = std::pow(x / b, a);
        return flag(args, 3) ? -std::expm1(-t) : a / std::pow(b, a) * std::pow(x, a - 1) * std::exp(-t);
    });
    def("GAMMADIST GAMMA.DIST", "x, alpha, beta, cumulative", "stat", values,
        [](const Args& a) -> Value { return gamma_dist(num(a, 0), num(a, 1), num(a, 2), flag(a, 3)); });
    def("GAMMAINV GAMMA.INV", "probability, alpha, beta", "stat", values,
        [](const Args& a) -> Value { return gamma_inverse(num(a, 0), num(a, 1), num(a, 2)); });
    def.simple("GAMMALN GAMMALN.PRECISE", "x", [](double x) { return need(x > 0), log_gamma(x); }, "stat");
    def.simple(
        "GAMMA", "x", [](double x) { return need(x > 0 || x != std::floor(x)), std::tgamma(x); }, "stat");
    def("BETADIST", "x, alpha, beta, [from], [to]", "stat", values, [](const Args& args) -> Value {
        const double x = num(args, 0), a = num(args, 1), b = num(args, 2), low = num(args, 3, 0),
                     high = num(args, 4, 1);
        need(a > 0 && b > 0 && low <= x && x <= high && low < high);
        return beta_part((x - low) / (high - low), a, b);
    });
    def("BETAINV BETA.INV", "probability, alpha, beta, [from], [to]", "stat", values,
        [](const Args& args) -> Value {
            const double p = num(args, 0), a = num(args, 1), b = num(args, 2), low = num(args, 3, 0),
                         high = num(args, 4, 1);
            need(p > 0 && p <= 1 && a > 0 && b > 0 && low < high);
            return low + (high - low) * inverse([a, b](double x) { return beta_part(x, a, b); }, p, 0, 1);
        });
    def("CHIDIST CHISQ.DIST.RT", "x, freedom", "stat", values, [](const Args& a) -> Value {
        need(num(a, 0) >= 0 && num(a, 1) >= 1);
        return gamma_upper(floor_of(a, 1) / 2, num(a, 0) / 2);
    });
    def("CHIINV CHISQ.INV.RT", "probability, freedom", "stat", values, [](const Args& a) -> Value {
        const double p = num(a, 0), n = floor_of(a, 1);
        need(p > 0 && p <= 1 && n >= 1);
        return 2 * inverse([n](double x) { return -gamma_upper(n / 2, x); }, -p, 0, -1);
    });
    def("CHISQ.DIST", "x, freedom, cumulative", "stat", values,
        [](const Args& a) -> Value { return gamma_dist(num(a, 0), floor_of(a, 1) / 2, 2, flag(a, 2)); });
    def("CHISQ.INV", "probability, freedom", "stat", values,
        [](const Args& a) -> Value { return gamma_inverse(num(a, 0), floor_of(a, 1) / 2, 2); });
    def("CHITEST CHISQ.TEST", "actual, expected", "stat", refs, [](const Args& a) -> Value {
        const ArrPtr t = table(a[0]);
        const auto p = pairs(a[0], a[1]);
        need(p.size() > 1, Err::na);
        const double x = sum_of(p, [](const auto& v) {
            need(v.second != 0, Err::div0);
            return (v.first - v.second) * (v.first - v.second) / v.second;
        });
        const double h = t->height(), w = t->width();
        return gamma_upper((h > 1 && w > 1 ? (h - 1) * (w - 1) : h * w - 1) / 2, x / 2);
    });
    def("TDIST", "x, freedom, tails", "stat", values,
        [](const Args& a) -> Value { return t_tails(num(a, 0), floor_of(a, 1), floor_of(a, 2)); });
    def("TINV T.INV.2T", "probability, freedom", "stat", values,
        [](const Args& a) -> Value { return t_inverse(num(a, 0), floor_of(a, 1)); });
    def("T.DIST", "x, freedom, cumulative", "stat", values,
        [](const Args& a) -> Value { return t_dist(num(a, 0), floor_of(a, 1), flag(a, 2)); });
    def("T.DIST.2T", "x, freedom", "stat", values,
        [](const Args& a) -> Value { return t_tails(num(a, 0), floor_of(a, 1), 2); });
    def("T.DIST.RT", "x, freedom", "stat", values,
        [](const Args& a) -> Value { return 1 - t_dist(num(a, 0), floor_of(a, 1), true); });
    def("T.INV", "probability, freedom", "stat", values, [](const Args& a) -> Value {
        const double p = num(a, 0), n = floor_of(a, 1);
        need(p > 0 && p < 1);
        return p < 0.5 ? -t_inverse(2 * p, n) : p > 0.5 ? t_inverse(2 * (1 - p), n) : 0;
    });
    def("FDIST F.DIST.RT", "x, freedom1, freedom2", "stat", values, [](const Args& a) -> Value {
        need(num(a, 0) >= 0 && num(a, 1) >= 1 && num(a, 2) >= 1);
        return f_tail(num(a, 0), floor_of(a, 1), floor_of(a, 2));
    });
    def("FINV F.INV.RT", "probability, freedom1, freedom2", "stat", values,
        [](const Args& a) -> Value { return f_inverse(num(a, 0), floor_of(a, 1), floor_of(a, 2)); });
    def("F.INV", "probability, freedom1, freedom2", "stat", values,
        [](const Args& a) -> Value { return f_inverse(1 - num(a, 0), floor_of(a, 1), floor_of(a, 2)); });
    def("FTEST F.TEST", "array, array", "stat", refs, [](const Args& args) -> Value {
        const auto a = sample(args[0]), b = sample(args[1]);
        const double v = variance(a, true), w = variance(b, true);
        need(v != 0 && w != 0, Err::div0);
        const double p = f_tail(v / w, static_cast<double>(a.size() - 1), static_cast<double>(b.size() - 1));
        return 2 * std::min(p, 1 - p);
    });
    def("TTEST T.TEST", "array, array, tails, type", "stat", refs, [](const Args& args) -> Value {
        const double tails = std::floor(one_num(args, 2)), kind = std::floor(one_num(args, 3));
        need((tails == 1 || tails == 2) && kind >= 1 && kind <= 3);
        double t = 0, n = 0;
        if (kind == 1) {
            std::vector<double> d;
            for (const auto& [x, y] : pairs(args[0], args[1])) {
                d.push_back(x - y);
            }
            need(d.size() > 1, Err::div0);
            n = static_cast<double>(d.size()) - 1;
            t = mean(d) / std::sqrt(variance(d, true) / (n + 1));
        } else {
            const auto a = sample(args[0]), b = sample(args[1]);
            const double v = variance(a, true), w = variance(b, true);
            const double p = static_cast<double>(a.size()), q = static_cast<double>(b.size());
            double s = 0;
            if (kind == 2) {
                n = p + q - 2;
                s = std::sqrt(((p - 1) * v + (q - 1) * w) / n * (1 / p + 1 / q));
            } else {
                s = std::sqrt(v / p + w / q);
                n = std::pow(v / p + w / q, 2) /
                    (std::pow(v / p, 2) / (p - 1) + std::pow(w / q, 2) / (q - 1));
            }
            t = (mean(a) - mean(b)) / s;
        }
        return tails * t_tail(std::fabs(finite(t)), n);
    });
    def("ZTEST Z.TEST", "array, value, [deviation]", "stat", refs, [](const Args& a) -> Value {
        const auto v = numbers_of(a[0]);
        need(!v.empty(), Err::na);
        double s = 0;
        if (given(a, 2)) {
            s = one_num(a, 2);
        } else {
            need(v.size() > 1, Err::value);
            s = deviation(v);
        }
        return 1 - phi((mean(v) - one_num(a, 1)) / (s / std::sqrt(static_cast<double>(v.size()))));
    });
    def("CONFIDENCE CONFIDENCE.NORM", "alpha, deviation, size", "stat", values, [](const Args& a) -> Value {
        const double alpha = num(a, 0), s = num(a, 1), n = floor_of(a, 2);
        need(alpha > 0 && alpha < 1 && s > 0 && n >= 1);
        return -normal_inverse(alpha / 2) * s / std::sqrt(n);
    });
    def("CONFIDENCE.T", "alpha, deviation, size", "stat", values, [](const Args& a) -> Value {
        return t_inverse(num(a, 0), std::floor(num(a, 2) - 1)) * num(a, 1) / std::sqrt(floor_of(a, 2));
    });
    def("LOGNORMDIST", "x, mean, deviation", "stat", values, [](const Args& a) -> Value {
        need(num(a, 0) > 0 && num(a, 2) > 0);
        return phi((std::log(num(a, 0)) - num(a, 1)) / num(a, 2));
    });
    def("LOGINV LOGNORM.INV", "probability, mean, deviation", "stat", values, [](const Args& a) -> Value {
        need(num(a, 2) > 0);
        return std::exp(num(a, 1) + num(a, 2) * normal_inverse(num(a, 0)));
    });
    def.simple("FISHER", "x", [](double x) { return need(std::fabs(x) < 1), std::atanh(x); }, "stat");
    def.simple("FISHERINV", "y", [](double y) { return std::tanh(y); }, "stat");
    def("KURT", "number, ...", "stat", refs, [](const Args& a) -> Value {
        const auto v = numbers(a);
        const double n = static_cast<double>(v.size());
        need(n > 3, Err::div0);
        const double m = mean(v), s = deviation(v);
        need(s != 0, Err::div0);
        return n * (n + 1) / ((n - 1) * (n - 2) * (n - 3)) *
                   sum_of(v, [&](double x) { return std::pow((x - m) / s, 4); }) -
               3 * (n - 1) * (n - 1) / ((n - 2) * (n - 3));
    });
    def("SKEW", "number, ...", "stat", refs, [](const Args& a) -> Value {
        const auto v = numbers(a);
        const double n = static_cast<double>(v.size());
        need(n > 2, Err::div0);
        const double m = mean(v), s = deviation(v);
        need(s != 0, Err::div0);
        return n / ((n - 1) * (n - 2)) * sum_of(v, [&](double x) { return std::pow((x - m) / s, 3); });
    });
    for (const auto& [name, is_sample, root] : {std::tuple("STDEVA", true, true),
                                                {"STDEVPA", false, true},
                                                {"VARA", true, false},
                                                {"VARPA", false, false}}) {
        def(name, "value, ...", "stat", refs, [is_sample = is_sample, root = root](const Args& a) -> Value {
            const auto v = numbers_a(a);
            need(v.size() >= (is_sample ? 2u : 1u), Err::div0);
            const double x = variance(v, is_sample);
            return root ? std::sqrt(x) : x;
        });
    }
    def("TRIMMEAN", "range, share", "stat", refs, [](const Args& a) -> Value {
        auto v = numbers_of(a[0]);
        const double p = one_num(a, 1);
        need(!v.empty() && p >= 0 && p < 1);
        std::sort(v.begin(), v.end());
        const auto k = static_cast<long>(static_cast<double>(v.size()) * p / 2 + 1e-9);
        return mean({v.begin() + k, v.end() - k});
    });
    def("PERCENTRANK PERCENTRANK.INC", "range, x, [digits]", "stat", refs, [](const Args& a) -> Value {
        auto v = numbers_of(a[0]);
        const double x = one_num(a, 1), digits = std::floor(one_num(a, 2, 3));
        need(!v.empty() && digits >= 1);
        std::sort(v.begin(), v.end());
        need(v.front() <= x && x <= v.back(), Err::na);
        if (v.size() == 1) {
            return 1;
        }
        const auto found = std::lower_bound(v.begin(), v.end(), x);
        double p = static_cast<double>(found - v.begin());
        if (*found != x) {
            p += -1 + (x - *(found - 1)) / (*found - *(found - 1));
        }
        p /= static_cast<double>(v.size() - 1);
        return std::floor(p * std::pow(10, digits) + 1e-9) / std::pow(10, digits);
    });
    def("PROB", "values, probabilities, from, [to]", "stat", refs, [](const Args& a) -> Value {
        const double lo = one_num(a, 2), hi = given(a, 3) ? one_num(a, 3) : lo;
        const auto p = pairs(a[0], a[1]);
        const double all =
            sum_of(p, [](const auto& v) { return need(v.second >= 0 && v.second <= 1), v.second; });
        need(std::fabs(all - 1) < 1e-6);
        return sum_of(p, [&](const auto& v) { return lo <= v.first && v.first <= hi ? v.second : 0; });
    });
    def("FREQUENCY", "values, limits", "stat", refs, [](const Args& a) -> Value {
        const auto limits = numbers_of(a[1]);
        std::map<double, long> counts;
        for (const double x : limits) {
            counts[x] = 0;
        }
        long over = 0;
        for (const double x : numbers_of(a[0])) {
            const auto bin = counts.lower_bound(x);
            ++(bin == counts.end() ? over : bin->second);
        }
        Rows out;
        for (const double x : limits) {
            out.push_back({counts[x]});
            counts[x] = 0;
        }
        out.push_back({over});
        return make_array(std::move(out));
    });
    def("LINEST", "known_y, [known_x], [constant], [statistics]", "stat", refs,
        [](const Args& a) { return line_statistics(a, false); });
    def("LOGEST", "known_y, [known_x], [constant], [statistics]", "stat", refs,
        [](const Args& a) { return line_statistics(a, true); });
    def("TREND", "known_y, [known_x], [new_x], [constant]", "stat", refs,
        [](const Args& a) { return trend(a, false); });
    def("GROWTH", "known_y, [known_x], [new_x], [constant]", "stat", refs,
        [](const Args& a) { return trend(a, true); });
    def("STEYX", "known_y, known_x", "stat", refs, [](const Args& a) -> Value {
        const auto p = pairs(a[0], a[1]);
        need(p.size() > 2, Err::div0);
        std::vector<double> y;
        Matrix rows;
        for (const auto& [v, x] : p) {
            y.push_back(v);
            rows.push_back({x});
        }
        const Fit f = fit(y, rows, true);
        const double off =
            sum_of(p, [&](const auto& v) { return std::pow(v.first - f.c - f.b[0] * v.second, 2); });
        return std::sqrt(off / static_cast<double>(p.size() - 2));
    });

    const auto database = [&](const char* name, size_t least, double (*fn)(const std::vector<double>&)) {
        def(name, "table, field, conditions", "stat", refs, [least, fn](const Args& a) -> Value {
            std::vector<double> v;
            for (const Value& x : records(a)) {
                if (x.is_error()) {
                    fail(x.error());
                }
                if (x.is_number()) {
                    v.push_back(x.number());
                }
            }
            need(v.size() >= least, Err::div0);
            return fn(v);
        });
    };
    database("DSUM", 0, exact_sum);
    database("DCOUNT", 0, [](const auto& v) { return static_cast<double>(v.size()); });
    database("DAVERAGE", 1, mean);
    database("DMAX", 0, [](const auto& v) { return v.empty() ? 0 : *std::max_element(v.begin(), v.end()); });
    database("DMIN", 0, [](const auto& v) { return v.empty() ? 0 : *std::min_element(v.begin(), v.end()); });
    database("DPRODUCT", 0, [](const auto& v) {
        double p = v.empty() ? 0 : 1;
        for (const double x : v) {
            p *= x;
        }
        return p;
    });
    database("DSTDEV", 2, deviation);
    database("DSTDEVP", 1, [](const auto& v) { return std::sqrt(variance(v, false)); });
    database("DVAR", 2, [](const auto& v) { return variance(v, true); });
    database("DVARP", 1, [](const auto& v) { return variance(v, false); });
    def("DCOUNTA", "table, field, conditions", "stat", refs, [](const Args& a) -> Value {
        const auto v = records(a);
        return static_cast<long>(
            std::count_if(v.begin(), v.end(), [](const Value& x) { return !x.empty(); }));
    });
    def("DGET", "table, field, conditions", "lookup", refs, [](const Args& a) -> Value {
        const auto v = records(a);
        need(!v.empty(), Err::value);
        need(v.size() == 1);
        return one(v[0]);
    });
}

void add_engineering(Table& def) {
    def.simple("ASINH", "number", [](double x) { return std::asinh(x); });
    def.simple("ACOSH", "number", [](double x) { return std::acosh(x); });
    def.simple("ATANH", "number", [](double x) { return std::atanh(x); });
    def.simple("SQRTPI", "number", [](double x) { return std::sqrt(x * kPi); });
    def.simple("SEC", "number", [](double x) { return 1 / std::cos(x); });
    def.simple("CSC", "number", [](double x) { return 1 / std::sin(x); });
    def.simple("COT", "number", [](double x) { return 1 / std::tan(x); });
    def.simple("SECH", "number", [](double x) { return 1 / std::cosh(x); });
    def.simple("CSCH", "number", [](double x) { return 1 / std::sinh(x); });
    def.simple("COTH", "number", [](double x) { return 1 / std::tanh(x); });
    def.simple("ACOT", "number", [](double x) { return kPi / 2 - std::atan(x); });
    def.simple("ACOTH", "number", [](double x) { return std::atanh(1 / x); });
    def.simple("FACTDOUBLE", "number", [](double x) {
        double n = std::floor(x), out = 1;
        need(n >= -1 && n <= 300);
        for (; n > 1; n -= 2) {
            out *= n;
        }
        return out;
    });
    def("MULTINOMIAL", "number, ...", "math", refs, [](const Args& a) -> Value {
        double out = 1, n = 0;
        for (const double x : numbers(a)) {
            const double k = std::floor(x);
            need(k >= 0 && k < 1e6);
            for (double i = 1; i <= k; ++i) {
                out = out * ++n / i;
                out = out < 1e15 ? std::round(out) : out;
            }
        }
        return out;
    });
    def("SERIESSUM", "x, power, step, coefficients", "math", refs, [](const Args& a) -> Value {
        const double x = one_num(a, 0), m = one_num(a, 2);
        double n = one_num(a, 1) - m;
        return finite(sum_of(numbers_of(a[3]), [&](double c) { return c * std::pow(x, n += m); }));
    });
    const auto two = [&](const char* name, double (*fn)(double, double)) {
        def(name, "x, y", "math", refs, [fn](const Args& a) -> Value {
            const ArrPtr p = table(a[0]), q = table(a[1]);
            need(p->height() == q->height() && p->width() == q->width(), Err::na);
            return finite(sum_of(pairs(a[0], a[1]), [fn](const auto& v) { return fn(v.first, v.second); }));
        });
    };
    two("SUMXMY2", [](double x, double y) { return (x - y) * (x - y); });
    two("SUMX2MY2", [](double x, double y) { return x * x - y * y; });
    two("SUMX2PY2", [](double x, double y) { return x * x + y * y; });

    def("MMULT", "array, array", "math", refs, [](const Args& args) -> Value {
        const Matrix a = matrix(args[0]), b = matrix(args[1]);
        need(!a.empty() && a[0].size() == b.size() && !b.empty(), Err::value);
        Matrix out(a.size());
        for (size_t j = 0; j < b[0].size(); ++j) {
            std::vector<double> column;
            for (const auto& row : b) {
                column.push_back(row[j]);
            }
            for (size_t i = 0; i < a.size(); ++i) {
                out[i].push_back(dot(a[i], column));
            }
        }
        return array_of(out);
    });
    def("MDETERM", "array", "math", refs, [](const Args& a) -> Value {
        const Matrix m = square(a[0]);
        return solve_rows(m, Matrix(m.size())).determinant;
    });
    def("MINVERSE", "array", "math", refs, [](const Args& a) -> Value {
        const Matrix m = square(a[0]);
        const auto x = solve_rows(m, identity(m.size())).x;
        need(x.has_value());
        return array_of(*x);
    });
    def("MUNIT", "size", "math", values, [](const Args& a) -> Value {
        const double n = int_of(a, 0);
        need(n > 0 && n <= 1000, Err::value);
        return array_of(identity(static_cast<size_t>(n)));
    });

    const std::vector<std::pair<std::string, int>> kBases = {{"BIN", 2}, {"OCT", 8}, {"HEX", 16}};
    for (const auto& [a, p] : kBases) {
        def(("DEC2" + a).c_str(), "number, [places]", "math", values,
            [radix = p](const Args& x) -> Value { return to_digits(num(x, 0), radix, x); });
        def((a + "2DEC").c_str(), "text", "math", values,
            [radix = p](const Args& x) -> Value { return from_digits(x[0], radix); });
        for (const auto& [b, q] : kBases) {
            if (a != b) {
                def((a + "2" + b).c_str(), "text, [places]", "math", values,
                    [from = p, to = q](const Args& x) -> Value {
                        return to_digits(from_digits(x[0], from), to, x);
                    });
            }
        }
    }
    def.simple("ERFC ERFC.PRECISE", "x", [](double x) { return std::erfc(x); });
    def("ERF ERF.PRECISE", "from, [to]", "math", values, [](const Args& a) -> Value {
        return a.size() < 2 ? std::erf(num(a, 0)) : std::erf(num(a, 1)) - std::erf(num(a, 0));
    });
    def("DELTA", "number, [number]", "math", values,
        [](const Args& a) -> Value { return num(a, 0) == num(a, 1, 0) ? 1 : 0; });
    def("GESTEP", "number, [step]", "math", values,
        [](const Args& a) -> Value { return num(a, 0) >= num(a, 1, 0) ? 1 : 0; });

    // complex numbers
    def("COMPLEX", "real, imaginary, [letter]", "math", values, [](const Args& a) -> Value {
        const std::string letter = a.size() > 2 ? to_text(a[2]) : "i";
        need(letter == "i" || letter == "j", Err::value);
        return show_complex({num(a, 0), num(a, 1)}, letter[0]);
    });
    const auto part = [&](const char* name, double (*fn)(const Complex&)) {
        def(name, "complex", "math", values,
            [fn](const Args& a) -> Value { return fn(read_complex(a[0]).z); });
    };
    part("IMREAL", [](const Complex& z) { return z.real(); });
    part("IMAGINARY", [](const Complex& z) { return z.imag(); });
    part("IMABS", [](const Complex& z) { return std::abs(z); });
    part("IMARGUMENT", [](const Complex& z) { return need(z != 0.0, Err::div0), std::arg(z); });
    const auto turned = [&](const char* name, Complex (*fn)(const Complex&)) {
        def(name, "complex", "math", values, [fn](const Args& a) -> Value {
            const Lettered x = read_complex(a[0]);
            return show_complex(fn(x.z), x.letter);
        });
    };
    turned("IMCONJUGATE", [](const Complex& z) { return std::conj(z); });
    turned("IMSQRT", [](const Complex& z) { return std::sqrt(z); });
    turned("IMEXP", [](const Complex& z) { return std::exp(z); });
    turned("IMSIN", [](const Complex& z) { return std::sin(z); });
    turned("IMCOS", [](const Complex& z) { return std::cos(z); });
    turned("IMTAN", [](const Complex& z) { return std::tan(z); });
    turned("IMSINH", [](const Complex& z) { return std::sinh(z); });
    turned("IMCOSH", [](const Complex& z) { return std::cosh(z); });
    turned("IMLN", [](const Complex& z) { return need(z != 0.0), std::log(z); });
    turned("IMLOG10", [](const Complex& z) { return need(z != 0.0), std::log10(z); });
    turned("IMLOG2", [](const Complex& z) { return need(z != 0.0), std::log(z) / std::log(2.0); });
    def("IMPOWER", "complex, power", "math", values, [](const Args& a) -> Value {
        const Lettered x = read_complex(a[0]);
        const double n = num(a, 1);
        need(x.z != 0.0 || n > 0);
        return show_complex(x.z == 0.0 ? x.z : std::polar(std::pow(std::abs(x.z), n), std::arg(x.z) * n),
                            x.letter);
    });
    def("IMSUB", "complex, complex", "math", values, [](const Args& a) -> Value {
        const Lettered x = read_complex(a[0]), y = read_complex(a[1]);
        return show_complex(x.z - y.z, x.letter != 0 ? x.letter : y.letter);
    });
    def("IMDIV", "complex, complex", "math", values, [](const Args& a) -> Value {
        const Lettered x = read_complex(a[0]), y = read_complex(a[1]);
        need(y.z != 0.0);
        return show_complex(x.z / y.z, x.letter != 0 ? x.letter : y.letter);
    });
    for (const bool product : {false, true}) {
        def(product ? "IMPRODUCT" : "IMSUM", "complex, ...", "math", refs, [product](const Args& a) -> Value {
            Complex out = product ? 1 : 0;
            char letter = 0;
            each(a, 0, [&](const Value& v) {
                if (!v.empty()) {
                    const Lettered x = read_complex(one(v));
                    letter = letter != 0 ? letter : x.letter;
                    out = product ? out * x.z : out + x.z;
                }
            });
            return show_complex(out, letter);
        });
    }

    const auto bessel = [&](const char* name, bool positive, double (*fn)(double, int)) {
        def(name, "x, order", "math", values, [positive, fn](const Args& a) -> Value {
            const double x = num(a, 0), n = floor_of(a, 1);
            need(n >= 0 && n < 10000 && (!positive || x > 0));
            return finite(fn(x, static_cast<int>(n)));
        });
    };
    bessel("BESSELJ", false, [](double x, int n) {
        return integral([&](double t) { return std::cos(n * t - x * std::sin(t)); }, 0, kPi) / kPi;
    });
    bessel("BESSELI", false, [](double x, int n) {
        return integral([&](double t) { return std::exp(x * std::cos(t)) * std::cos(n * t); }, 0, kPi) / kPi;
    });
    bessel("BESSELK", true, [](double x, int n) {
        return integral([&](double t) { return std::exp(-x * std::cosh(t)) * std::cosh(n * t); }, 0,
                        std::acosh(750 / x + 1), 4000);
    });
    bessel("BESSELY", true, [](double x, int n) {
        double a = bessel_y(x, 0), b = bessel_y(x, 1);
        for (int k = 1; k < n; ++k) {
            a = std::exchange(b, 2 * k / x * b - a);
        }
        return n == 0 ? a : b;
    });

    def("CONVERT", "number, from_unit, to_unit", "math", values, [](const Args& a) -> Value {
        const std::string from = to_text(a[1]), to = to_text(a[2]);
        const auto p = kHeat.find(from), q = kHeat.find(to);
        if (p != kHeat.end() || q != kHeat.end()) {
            need(p != kHeat.end() && q != kHeat.end(), Err::na);
            return (num(a, 0) * p->second.first + p->second.second - q->second.second) / q->second.first;
        }
        const Unit u = unit(from), v = unit(to);
        need(u.kind == v.kind, Err::na);
        return num(a, 0) * u.size / v.size;
    });

    // ------------------------------------------------------------ money
    def("ISPMT", "rate, period, periods, present", "money", values, [](const Args& a) -> Value {
        need(num(a, 2) != 0, Err::div0);
        return num(a, 3) * num(a, 0) * (num(a, 1) / num(a, 2) - 1);
    });
    def("MIRR", "values, finance_rate, reinvest_rate", "money", refs, [](const Args& a) -> Value {
        const auto v = numbers_of(a[0]);
        const double finance = one_num(a, 1), again = one_num(a, 2), n = static_cast<double>(v.size());
        double i = 0, j = 0;
        const double plus = sum_of(v, [&](double x) { return std::max(x, 0.0) / std::pow(1 + again, i++); });
        const double minus =
            sum_of(v, [&](double x) { return std::min(x, 0.0) / std::pow(1 + finance, j++); });
        need(plus != 0 && minus != 0 && n > 1, Err::div0);
        return std::pow(-plus * std::pow(1 + again, n) / (minus * (1 + again)), 1 / (n - 1)) - 1;
    });
    def("FVSCHEDULE", "present, rates", "money", refs, [](const Args& a) -> Value {
        double out = one_num(a, 0);
        for (const double r : numbers_of(a[1])) {
            out *= 1 + r;
        }
        return out;
    });
    def("DB", "cost, salvage, life, period, [months]", "money", values, [](const Args& a) -> Value {
        const double cost = num(a, 0), salvage = num(a, 1), life = int_of(a, 2), per = int_of(a, 3),
                     months = int_of(a, 4, 12);
        need(cost >= 0 && salvage >= 0 && life > 0 && per >= 1 && per <= life + (months < 12 ? 1 : 0) &&
             months >= 1 && months <= 12 && per < 1e6);
        if (cost == 0) {
            return 0;
        }
        const double rate = std::nearbyint((1 - std::pow(salvage / cost, 1 / life)) * 1000) / 1000;
        double part_ = cost * rate * months / 12, total = part_;
        for (double i = 2; i <= per; ++i) {
            part_ = (cost - total) * rate * (i == life + 1 ? (12 - months) / 12 : 1);
            total += part_;
        }
        return part_;
    });
    def("VDB", "cost, salvage, life, from, to, [factor], [no_switch]", "money", values,
        [](const Args& args) -> Value {
            const double cost = num(args, 0), salvage = num(args, 1), life = num(args, 2), a = num(args, 3),
                         b = num(args, 4);
            const double factor = num(args, 5, 2);
            const bool keep = num(args, 6, 0) != 0;
            need(a >= 0 && a <= b && b <= life && life > 0 && life < 1e6 && cost >= 0 && salvage >= 0 &&
                 factor > 0);
            double left = cost, out = 0;
            std::optional<double> linear;
            for (double i = 0; i < std::ceil(b); ++i) {
                double part_ = 0;
                if (!linear) {
                    part_ = std::min(left * factor / life, std::max(0.0, left - salvage));
                    const double straight = std::max(0.0, left - salvage) / (life - i);
                    if (!keep && straight > part_) {
                        linear = part_ = straight;
                    }
                } else {
                    part_ = *linear;
                }
                out += part_ * std::max(0.0, std::min(b, i + 1) - std::max(a, i));
                left -= part_;
            }
            return out;
        });
    for (const bool principal : {false, true}) {
        def(principal ? "CUMPRINC" : "CUMIPMT", "rate, periods, present, from, to, type", "money", values,
            [principal](const Args& a) -> Value {
                const double rate = num(a, 0), n = num(a, 1), pv = num(a, 2), first = num(a, 3),
                             last = num(a, 4), kind = num(a, 5);
                need(rate > 0 && n > 0 && pv > 0 && first >= 1 && first <= last && last <= n &&
                     (kind == 0 || kind == 1) && n < 1e6);
                std::vector<double> parts;
                for (double i = std::ceil(first); i <= std::trunc(last); ++i) {
                    const auto [part_, pay] = interest(rate, i, n, pv, 0, kind);
                    parts.push_back(principal ? pay - part_ : part_);
                }
                return exact_sum(parts);
            });
    }
    for (const bool back : {false, true}) {
        def(back ? "DOLLARFR" : "DOLLARDE", "price, fraction", "money", values,
            [back](const Args& a) -> Value {
                const double x = num(a, 0), n = floor_of(a, 1);
                need(n >= 0);
                need(n != 0, Err::div0);
                const double whole_ = std::trunc(x),
                             power = std::pow(10, std::ceil(n > 1 ? std::log10(n) : 1));
                return whole_ + (back ? (x - whole_) * n / power : (x - whole_) * power / n);
            });
    }
    def("TBILLPRICE", "settlement, maturity, discount", "money", values, [](const Args& a) -> Value {
        const double out = 100 * (1 - num(a, 2) * bill(a) / 360);
        need(num(a, 2) > 0 && out > 0);
        return out;
    });
    def("TBILLYIELD", "settlement, maturity, price", "money", values, [](const Args& a) -> Value {
        const double p = num(a, 2);
        need(p > 0);
        return (100 - p) / p * 360 / bill(a);
    });
    def("TBILLEQ", "settlement, maturity, discount", "money", values, [](const Args& a) -> Value {
        const double d = num(a, 2), n = bill(a);
        need(d > 0);
        if (n <= 182) {
            return 365 * d / (360 - d * n);
        }
        const double p = (100 - d * 100 * n / 360) / 100, y = n / (n == 366 ? 366 : 365);
        return (-2 * y + 2 * std::sqrt(y * y - (2 * y - 1) * (1 - 1 / p))) / (2 * y - 1);
    });
    const auto discounted = [&](const char* names, const char* args, double (*fn)(double, double, double)) {
        def(names, args, "money", values, [fn](const Args& a) -> Value {
            return finite(fn(num(a, 2), num(a, 3), year_part(num(a, 0), num(a, 1), basis(a, 4))));
        });
    };
    discounted("DISC", "settlement, maturity, price, redemption, [basis]",
               [](double p, double r, double t) { return (r - p) / r / t; });
    discounted("INTRATE", "settlement, maturity, investment, redemption, [basis]",
               [](double p, double r, double t) { return (r - p) / p / t; });
    discounted("RECEIVED", "settlement, maturity, investment, discount, [basis]",
               [](double p, double d, double t) { return p / (1 - d * t); });
    discounted("PRICEDISC", "settlement, maturity, discount, redemption, [basis]",
               [](double d, double r, double t) { return r * (1 - d * t); });
    discounted("YIELDDISC", "settlement, maturity, price, redemption, [basis]",
               [](double p, double r, double t) { return (r / p - 1) / t; });
    def("ACCRINTM", "issue, settlement, rate, [par], [basis]", "money", values, [](const Args& a) -> Value {
        return num(a, 3, 1000) * num(a, 2) * year_part(num(a, 0), num(a, 1), basis(a, 4));
    });
    for (const bool yield : {false, true}) {
        def(yield ? "YIELDMAT" : "PRICEMAT",
            yield ? "settlement, maturity, issue, rate, price, [basis]"
                  : "settlement, maturity, issue, rate, yield, [basis]",
            "money", values, [yield](const Args& a) -> Value {
                const double s = num(a, 0), m = num(a, 1), i = num(a, 2), r = num(a, 3), x = num(a, 4);
                const int k = basis(a, 5);
                const double im = year_part(i, m, k), sm = year_part(s, m, k), si = year_part(i, s, k);
                return yield ? ((1 + im * r) / (x / 100 + si * r) - 1) / sm
                             : (100 + im * r * 100) / (1 + sm * x) - si * r * 100;
            });
    }
    const auto coupon = [&](const char* name, double (*fn)(const Coupons&, double, double, int)) {
        def(name, "settlement, maturity, frequency, [basis]", "money", values, [fn](const Args& a) -> Value {
            const double f = floor_of(a, 2);
            const int k = basis(a, 3);
            return fn(coupons(num(a, 0), num(a, 1), f), num(a, 0), f, k);
        });
    };
    coupon("COUPPCD", [](const Coupons& c, double, double, int) { return c.previous; });
    coupon("COUPNCD", [](const Coupons& c, double, double, int) { return c.next; });
    coupon("COUPNUM", [](const Coupons& c, double, double, int) { return c.left; });
    coupon("COUPDAYBS", [](const Coupons& c, double s, double, int k) {
        return days_between(c.previous, std::floor(s), k);
    });
    coupon("COUPDAYS", [](const Coupons& c, double, double f, int k) { return period(c, f, k); });
    coupon("COUPDAYSNC",
           [](const Coupons& c, double s, double f, int k) { return days_to_next(c, s, f, k); });
    def("PRICE", "settlement, maturity, rate, yield, redemption, frequency, [basis]", "money", values,
        [](const Args& a) -> Value {
            need(num(a, 2) >= 0 && num(a, 3) >= 0 && num(a, 4) > 0);
            return bond_price(num(a, 0), num(a, 1), num(a, 2), num(a, 3), num(a, 4), floor_of(a, 5),
                              basis(a, 6));
        });
    def("YIELD", "settlement, maturity, rate, price, redemption, frequency, [basis]", "money", values,
        [](const Args& a) -> Value {
            const double rate = num(a, 2), p = num(a, 3), red = num(a, 4), f = floor_of(a, 5);
            const int k = basis(a, 6);
            need(rate >= 0 && p > 0 && red > 0);
            return solve([&](double y) { return bond_price(num(a, 0), num(a, 1), rate, y, red, f, k) - p; },
                         std::max(rate, 0.05), -0.99, 100);
        });
    def("DURATION", "settlement, maturity, coupon, yield, frequency, [basis]", "money", values,
        [](const Args& a) -> Value { return duration(a); });
    def("MDURATION", "settlement, maturity, coupon, yield, frequency, [basis]", "money", values,
        [](const Args& a) -> Value { return duration(a) / (1 + num(a, 3) / floor_of(a, 4)); });
    def("ACCRINT", "issue, first, settlement, rate, par, frequency, [basis], [method]", "money", values,
        [](const Args& a) -> Value {
            const double rate = num(a, 3), par = given(a, 4) ? num(a, 4) : 1000, f = floor_of(a, 5);
            need(rate > 0 && par > 0 && (f == 1 || f == 2 || f == 4) && num(a, 0) < num(a, 2));
            return par * rate * year_part(num(a, 0), num(a, 2), basis(a, 6));
        });
    def("AMORLINC", "cost, bought, first, salvage, period, rate, [basis]", "money", values,
        [](const Args& a) -> Value {
            const Amort x = amort(a);
            const double zero = x.cost * x.rate * x.part, each_ = x.cost * x.rate;
            return x.per == 0
                       ? std::min(zero, x.cost - x.salvage)
                       : std::max(0.0, std::min(each_, x.cost - x.salvage - zero - each_ * (x.per - 1)));
        });
    def("AMORDEGRC", "cost, bought, first, salvage, period, rate, [basis]", "money", values,
        [](const Args& a) -> Value {
            const Amort x = amort(a);
            const double life = 1 / x.rate;
            const double rate = x.rate * (life < 3 ? 1 : life < 5 ? 1.5 : life <= 6 ? 2 : 2.5);
            double cost = x.cost, value = std::floor(x.part * rate * cost + 0.5);
            cost -= value;
            double rest = cost - x.salvage;
            for (double i = 0; i < x.per; ++i) {
                value = std::floor(rate * cost + 0.5);
                rest -= value;
                if (rest < 0) {
                    return x.per - i <= 1 ? std::floor(cost * 0.5 + 0.5) : 0;
                }
                cost -= value;
            }
            return value;
        });
}

}  // namespace dornix::fn
