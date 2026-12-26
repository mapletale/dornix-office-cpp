#include "dates.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <vector>

#include "i18n.h"
#include "paths.h"
#include "str.h"

namespace dornix::dates {
namespace {

// A small reader of typed text
struct Scan {
    std::string_view s;
    size_t at = 0;

    // From low to high digits, as many as there are
    std::optional<int> number(size_t low, size_t high) {
        size_t n = 0;
        int v = 0;
        while (n < high && at + n < s.size() && s[at + n] >= '0' && s[at + n] <= '9') {
            v = v * 10 + (s[at + n] - '0');
            ++n;
        }
        if (n < low) {
            return std::nullopt;
        }
        at += n;
        return v;
    }
    bool take(char c) {
        if (at < s.size() && s[at] == c) {
            ++at;
            return true;
        }
        return false;
    }
    bool take_any(std::string_view of) {
        size_t n = 0;
        while (at < s.size() && of.find(s[at]) != of.npos) {
            ++at;
            ++n;
        }
        return n > 0;
    }
    char peek() const { return at < s.size() ? s[at] : '\0'; }
    bool end() const { return at == s.size(); }
    bool digit() const { return peek() >= '0' && peek() <= '9'; }
};

constexpr const char* kMonths[] = {"january", "february", "march",     "april",   "may",      "june",
                                   "july",    "august",   "september", "october", "november", "december"};

std::optional<int> month_name(Scan& in) {
    size_t n = in.at;
    while (n < in.s.size() && ((in.s[n] | 32) >= 'a' && (in.s[n] | 32) <= 'z')) {
        ++n;
    }
    const std::string word = str::lower(in.s.substr(in.at, n - in.at));
    for (int i = 0; i < 12; ++i) {
        const std::string name = kMonths[i];
        if (word == name || word == name.substr(0, 3) || (i == 8 && word == "sept")) {
            in.at = n;
            return i + 1;
        }
    }
    return std::nullopt;
}

std::optional<Date> valid(int y, int m, int d) {
    const Date out{y, m, d};
    return is_valid(out) ? std::optional(out) : std::nullopt;
}

// "1-Feb-2020", "Feb 1, 2020"
std::optional<std::optional<Date>> in_words(std::string_view s) {
    Scan a{s};
    if (const auto d = a.number(1, 2); d && (a.take('-') || a.take(' '))) {
        const auto m = month_name(a);
        if (m && a.take_any("-, ")) {
            const size_t before = a.at;
            const auto y = a.number(2, 4);
            if (y && a.end() && (a.at - before == 2 || a.at - before == 4)) {
                return valid(full_year(*y), *m, *d);
            }
        }
        return std::nullopt;
    }
    Scan b{s};
    if (const auto m = month_name(b)) {
        b.take('.');
        if (b.take(' ')) {
            const auto d = b.number(1, 2);
            b.take(',');
            if (d && b.take_any(" ")) {
                const auto y = b.number(4, 4);
                if (y && b.end()) {
                    return valid(full_year(*y), *m, *d);
                }
            }
        }
    }
    return std::nullopt;
}

}  // namespace

bool is_leap(int y) {
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

int days_in(int y, int m) {
    constexpr int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return m == 2 && is_leap(y) ? 29 : kDays[m - 1];
}

bool is_valid(const Date& d) {
    return d.year >= 1 && d.year <= 9999 && d.month >= 1 && d.month <= 12 && d.day >= 1 &&
           d.day <= days_in(d.year, d.month);
}

bool is_valid(const Time& t) {
    return t.hour >= 0 && t.hour < 24 && t.minute >= 0 && t.minute < 60 && t.second >= 0 && t.second < 60;
}

long to_days(const Date& d) {
    const long y = d.month <= 2 ? d.year - 1 : d.year;
    const long era = (y >= 0 ? y : y - 399) / 400;
    const long yoe = y - era * 400;
    const long doy = (153 * (d.month + (d.month > 2 ? -3 : 9)) + 2) / 5 + d.day - 1;
    return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

Date from_days(long n) {
    n += 719468;
    const long era = (n >= 0 ? n : n - 146096) / 146097;
    const long doe = n - era * 146097;
    const long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const long mp = (5 * doy + 2) / 153;
    const int m = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
    return {static_cast<int>(yoe + era * 400 + (m <= 2 ? 1 : 0)), m,
            static_cast<int>(doy - (153 * mp + 2) / 5 + 1)};
}

int weekday(const Date& d) {
    return static_cast<int>(((to_days(d) + 3) % 7 + 7) % 7);
}

IsoWeek iso_week(const Date& d) {
    const int w = weekday(d);
    const Date thursday = d + (3 - w);
    return {thursday.year, static_cast<int>((thursday - Date{thursday.year, 1, 1}) / 7) + 1, w + 1};
}

Date add_months(const Date& d, long months) {
    const long n = d.year * 12L + d.month - 1 + months;
    const int y = static_cast<int>(n / 12);
    const int m = static_cast<int>(n % 12) + 1;
    return {y, m, std::min(d.day, days_in(y, m))};
}

DateTime add_seconds(const DateTime& t, long long seconds) {
    long long n = t.time.seconds() + seconds;
    long long days = n / 86400;
    n %= 86400;
    if (n < 0) {
        n += 86400;
        --days;
    }
    const int s = static_cast<int>(n);
    return {t.date + static_cast<long>(days), {s / 3600, s / 60 % 60, s % 60}};
}

long long seconds_between(const DateTime& a, const DateTime& b) {
    return (b.date - a.date) * 86400LL + b.time.seconds() - a.time.seconds();
}

namespace {

constexpr DateTime kEpoch{{1970, 1, 1}, {}};

DateTime local(std::time_t when) {
    const std::tm t = paths::local_time(when);
    return {{t.tm_year + 1900, t.tm_mon + 1, t.tm_mday}, {t.tm_hour, t.tm_min, std::min(t.tm_sec, 59)}};
}

}  // namespace

DateTime now() {
    return local(std::time(nullptr));
}

DateTime from_utc(const DateTime& t) {
    return local(static_cast<std::time_t>(seconds_between(kEpoch, t)));
}

DateTime to_utc(const DateTime& t) {
    std::tm parts{};
    parts.tm_year = t.date.year - 1900;
    parts.tm_mon = t.date.month - 1;
    parts.tm_mday = t.date.day;
    parts.tm_hour = t.time.hour;
    parts.tm_min = t.time.minute;
    parts.tm_sec = t.time.second;
    parts.tm_isdst = -1;
    const std::time_t when = std::mktime(&parts);
    return when == -1 ? t : add_seconds(kEpoch, when);
}

Date today() {
    return now().date;
}

bool month_first() {
    return std::string_view(language()) == "en";
}

std::string date_code() {
    return month_first() ? "mm/dd/yyyy" : std::string_view(language()) == "fr" ? "dd/mm/yyyy" : "dd.mm.yyyy";
}

std::string show(const Date& d) {
    if (month_first()) {
        return str::format("%02d/%02d/%04d", d.month, d.day, d.year);
    }
    return str::format(std::string_view(language()) == "fr" ? "%02d/%02d/%04d" : "%02d.%02d.%04d", d.day,
                       d.month, d.year);
}

std::string show(const Time& t) {
    return str::format("%02d:%02d", t.hour, t.minute);
}

std::string iso(const Date& d) {
    return str::format("%04d-%02d-%02d", d.year, d.month, d.day);
}

int full_year(int y) {
    return y >= 100 ? y : y + (y < 50 ? 2000 : 1900);
}

std::optional<Date> parse_date(std::string_view text, bool need_year) {
    const std::string s = str::trim(text);
    {
        Scan in{s};
        const auto y = in.number(4, 4);
        if (y && in.take('-')) {
            const auto m = in.number(1, 2);
            if (m && in.take('-')) {
                const auto d = in.number(1, 2);
                if (d && in.end()) {
                    return valid(*y, *m, *d);
                }
            }
        }
    }
    if (const auto words = in_words(s)) {
        return *words;
    }
    Scan in{s};
    const auto a = in.number(1, 2);
    const char mark = in.peek();
    if (!a || (mark != '.' && mark != '/' && mark != '-')) {
        return std::nullopt;
    }
    in.take(mark);
    const auto b = in.number(1, 2);
    if (!b) {
        return std::nullopt;
    }
    std::optional<int> year;
    if (in.peek() == mark) {
        Scan more = in;
        more.take(mark);
        const size_t before = more.at;
        const auto y = more.number(2, 4);
        if (y && more.at - before != 3) {
            year = y;
            in = more;
        }
    }
    in.take('.');
    if (!in.end() || (!year && need_year)) {
        return std::nullopt;
    }
    int d = *a, m = *b;
    if (mark == '/' && month_first()) {
        std::swap(d, m);
    }
    return valid(year ? full_year(*year) : today().year, m, d);
}

std::optional<Time> parse_time(std::string_view text) {
    const std::string s = str::lower(str::trim(text));
    Scan in{s};
    const auto h = in.number(1, 2);
    if (!h) {
        return std::nullopt;
    }
    Time t{*h, 0, 0};
    const bool clock = in.peek() == ':' || in.peek() == '.';
    if (clock) {
        ++in.at;
        const auto m = in.number(2, 2);
        if (!m) {
            return std::nullopt;
        }
        t.minute = *m;
        if (in.peek() == ':') {
            ++in.at;
            const auto sec = in.number(2, 2);
            if (!sec) {
                return std::nullopt;
            }
            t.second = *sec;
        }
    } else if (in.end()) {
        return is_valid(t) ? std::optional(t) : std::nullopt;
    }
    in.take_any(" \t");
    char half = 0;
    if (in.peek() == 'a' || in.peek() == 'p') {
        half = in.peek();
        ++in.at;
        in.take('m');
    }
    if (!in.end() || (!clock && half == 0)) {
        return std::nullopt;
    }
    if (half != 0) {
        if (t.hour < 1 || t.hour > 12) {
            return std::nullopt;
        }
        t.hour = t.hour % 12 + (half == 'p' ? 12 : 0);
    }
    return is_valid(t) ? std::optional(t) : std::nullopt;
}

std::string format(const DateTime& t, std::string_view how) {
    std::string out;
    for (size_t i = 0; i < how.size(); ++i) {
        if (how[i] != '%' || i + 1 == how.size()) {
            out += how[i];
            continue;
        }
        switch (how[++i]) {
            case 'Y':
                out += str::format("%04d", t.date.year);
                break;
            case 'm':
                out += str::format("%02d", t.date.month);
                break;
            case 'd':
                out += str::format("%02d", t.date.day);
                break;
            case 'H':
                out += str::format("%02d", t.time.hour);
                break;
            case 'M':
                out += str::format("%02d", t.time.minute);
                break;
            case 'S':
                out += str::format("%02d", t.time.second);
                break;
            case 'y':
                out += str::format("%02d", t.date.year % 100);
                break;
            default:
                out += how[i];
        }
    }
    return out;
}

}  // namespace dornix::dates
