#include "str.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

#include "textutil.h"
#include "unicode.h"

namespace dornix {

Text wide(std::string_view utf8) {
    return unicode::from_utf8(utf8);
}
std::string narrow(TextView text) {
    return unicode::to_utf8(text);
}

namespace str {
namespace {

bool is_ascii(std::string_view s) {
    return std::all_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) < 0x80; });
}
bool is_continuation(char c) {
    return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
}

}  // namespace

std::string format(const char* how, ...) {
    char small[512];
    va_list values, again;
    va_start(values, how);
    va_copy(again, values);
    const int n = std::vsnprintf(small, sizeof small, how, values);
    va_end(values);
    std::string out;
    if (n >= static_cast<int>(sizeof small)) {
        out.resize(static_cast<size_t>(n) + 1);
        std::vsnprintf(out.data(), out.size(), how, again);
        out.pop_back();
    } else if (n > 0) {
        out.assign(small, static_cast<size_t>(n));
    }
    va_end(again);
    return out;
}

std::string lower(std::string_view s) {
    if (is_ascii(s)) {
        std::string out(s);
        for (char& c : out) {
            if (c >= 'A' && c <= 'Z') {
                c = static_cast<char>(c + 32);
            }
        }
        return out;
    }
    return narrow(unicode::lower(wide(s)));
}

std::string upper(std::string_view s) {
    if (is_ascii(s)) {
        std::string out(s);
        for (char& c : out) {
            if (c >= 'a' && c <= 'z') {
                c = static_cast<char>(c - 32);
            }
        }
        return out;
    }
    return narrow(unicode::upper(wide(s)));
}

bool same(std::string_view a, std::string_view b) {
    return a == b || lower(a) == lower(b);
}

std::string trim(std::string_view s) {
    if (is_ascii(s)) {
        constexpr std::string_view kSpaces = " \t\n\r\f\v\x1c\x1d\x1e\x1f";
        const size_t a = s.find_first_not_of(kSpaces);
        return a == s.npos ? "" : std::string(s.substr(a, s.find_last_not_of(kSpaces) - a + 1));
    }
    const Text text = wide(s);
    return narrow(textutil::strip(text));
}

std::string trim(std::string_view s, std::string_view bytes) {
    const size_t a = s.find_first_not_of(bytes);
    return a == s.npos ? "" : std::string(s.substr(a, s.find_last_not_of(bytes) - a + 1));
}

std::string trim_start(std::string_view s, std::string_view bytes) {
    const size_t a = s.find_first_not_of(bytes);
    return a == s.npos ? "" : std::string(s.substr(a));
}

std::string trim_end(std::string_view s, std::string_view bytes) {
    const size_t b = s.find_last_not_of(bytes);
    return b == s.npos ? "" : std::string(s.substr(0, b + 1));
}

bool is_blank(std::string_view s) {
    return trim(s).empty();
}

std::vector<std::string> split(std::string_view s, char at) {
    return split(s, std::string_view(&at, 1));
}

std::vector<std::string> split(std::string_view s, std::string_view at) {
    std::vector<std::string> out;
    size_t from = 0;
    for (size_t i = s.find(at); i != s.npos; i = s.find(at, from)) {
        out.emplace_back(s.substr(from, i - from));
        from = i + at.size();
    }
    out.emplace_back(s.substr(from));
    return out;
}

std::vector<std::string> words(std::string_view s) {
    std::vector<std::string> out;
    size_t i = 0;
    while (true) {
        i = s.find_first_not_of(" \t\r\n\f\v", i);
        if (i == s.npos) {
            return out;
        }
        const size_t end = std::min(s.find_first_of(" \t\r\n\f\v", i), s.size());
        out.emplace_back(s.substr(i, end - i));
        i = end;
    }
}

std::string join(const std::vector<std::string>& parts, std::string_view between) {
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) {
            out += between;
        }
        out += parts[i];
    }
    return out;
}

std::string replace(std::string_view s, std::string_view what, std::string_view with) {
    if (what.empty()) {
        return std::string(s);
    }
    std::string out;
    size_t from = 0;
    for (size_t i = s.find(what); i != s.npos; i = s.find(what, from)) {
        out += s.substr(from, i - from);
        out += with;
        from = i + what.size();
    }
    out += s.substr(from);
    return out;
}

std::string repeat(std::string_view s, long times) {
    std::string out;
    if (times > 0) {
        out.reserve(s.size() * static_cast<size_t>(times));
    }
    for (long i = 0; i < times; ++i) {
        out += s;
    }
    return out;
}

std::string zfill(std::string s, size_t width_) {
    if (s.size() < width_) {
        const size_t at = !s.empty() && (s[0] == '-' || s[0] == '+') ? 1 : 0;
        s.insert(at, width_ - s.size(), '0');
    }
    return s;
}

bool is_digits(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

size_t length(std::string_view s) {
    return static_cast<size_t>(std::count_if(s.begin(), s.end(), [](char c) { return !is_continuation(c); }));
}

std::string part(std::string_view s, size_t from, size_t count) {
    size_t i = 0;
    const auto skip = [&](size_t n) {
        while (n > 0 && i < s.size()) {
            ++i;
            while (i < s.size() && is_continuation(s[i])) {
                ++i;
            }
            --n;
        }
    };
    skip(from);
    const size_t begin = i;
    skip(count);
    return std::string(s.substr(begin, i - begin));
}

int width(std::string_view s) {
    if (is_ascii(s)) {
        return static_cast<int>(s.size());
    }
    return static_cast<int>(textutil::display_width(wide(s)));
}

std::string clip(std::string_view s, int columns) {
    if (width(s) <= columns) {
        return std::string(s);
    }
    if (columns <= 0) {
        return "";
    }
    Text out;
    int used = 0;
    for (const char32_t ch : wide(s)) {
        const int w = unicode::width(ch);
        if (used + w > columns - 1) {
            break;
        }
        out += ch;
        used += w;
    }
    return narrow(out + U'…');
}

std::string pad(std::string_view s, int columns, bool right) {
    std::string out = clip(s, columns);
    const std::string gap(static_cast<size_t>(std::max(0, columns - width(out))), ' ');
    return right ? gap + out : out + gap;
}

std::vector<std::string> wrap(std::string_view s, int columns) {
    std::vector<std::string> out;
    for (const std::string& line : split(s, '\n')) {
        const Text text = wide(line);
        const auto points = textutil::wrap_points(text, std::max(1, columns), 8);
        for (size_t i = 0; i < points.size(); ++i) {
            const size_t a = static_cast<size_t>(points[i]);
            const size_t b = i + 1 < points.size() ? static_cast<size_t>(points[i + 1]) : text.size();
            out.push_back(trim_end(narrow(TextView(text).substr(a, b - a)), " "));
        }
        if (points.empty()) {
            out.emplace_back();
        }
    }
    return out;
}

std::optional<double> number(std::string_view s) {
    const std::string t = trim(s);
    if (t.empty() || t.find_first_not_of("0123456789+-.eE") != t.npos) {
        return std::nullopt;
    }
    char* end = nullptr;
    const double v = std::strtod(t.c_str(), &end);
    if (end != t.c_str() + t.size()) {
        return std::nullopt;
    }
    return v;
}

std::optional<long long> integer(std::string_view s) {
    const std::string t = trim(s);
    std::string_view v = t;
    if (!v.empty() && v[0] == '+') {
        v.remove_prefix(1);
    }
    long long n = 0;
    const auto [end, error] = std::from_chars(v.data(), v.data() + v.size(), n);
    if (error != std::errc{} || end != v.data() + v.size()) {
        return std::nullopt;
    }
    return n;
}

long long to_int(std::string_view s, long long otherwise) {
    return integer(s).value_or(otherwise);
}
double to_double(std::string_view s, double otherwise) {
    return number(s).value_or(otherwise);
}

std::string shortest(double v) {
    if (std::isnan(v)) {
        return "nan";
    }
    if (std::isinf(v)) {
        return v < 0 ? "-inf" : "inf";
    }
    for (int digits = 15; digits < 17; ++digits) {
        const std::string s = format("%.*g", digits, v);
        if (std::strtod(s.c_str(), nullptr) == v) {
            const size_t e = s.find('e');
            if (e == s.npos || std::fabs(v) >= 1e16 || std::fabs(v) < 1e-4) {
                return s;
            }
            return format("%.0f", v);
        }
    }
    std::string s = format("%.17g", v);
    if (s.find('e') != s.npos && std::fabs(v) < 1e16 && std::fabs(v) >= 1e-4) {
        s = format("%.0f", v);
    }
    return s;
}

std::string hex(std::string_view bytes) {
    std::string out;
    for (const char c : bytes) {
        out += format("%02x", static_cast<unsigned char>(c));
    }
    return out;
}

std::string escape(std::string_view s, bool quotes) {
    std::string out;
    out.reserve(s.size());
    for (const char c : s) {
        switch (c) {
            case '&':
                out += "&amp;";
                break;
            case '<':
                out += "&lt;";
                break;
            case '>':
                out += "&gt;";
                break;
            case '"':
                quotes ? out += "&quot;" : out += c;
                break;
            default:
                // XML has no way to write the other control characters
                if (static_cast<unsigned char>(c) >= 32 || c == '\t' || c == '\n' || c == '\r') {
                    out += c;
                }
        }
    }
    return out;
}

bool contains(std::string_view s, std::string_view what) {
    return s.find(what) != s.npos;
}
bool contains_same(std::string_view s, std::string_view what) {
    return contains(lower(s), lower(what));
}

namespace {
constexpr char kBase64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
}

std::string base64(std::string_view bytes) {
    std::string out;
    for (size_t i = 0; i < bytes.size(); i += 3) {
        unsigned v = 0;
        for (size_t k = 0; k < 3; ++k) {
            v = v << 8 | (i + k < bytes.size() ? static_cast<unsigned char>(bytes[i + k]) : 0u);
        }
        for (size_t k = 0; k < 4; ++k) {
            out += i + k > bytes.size() ? '=' : kBase64[v >> (18 - 6 * k) & 63];
        }
    }
    return out;
}

std::string from_base64(std::string_view text) {
    std::string out;
    unsigned v = 0;
    int bits = 0;
    for (const char c : text) {
        const char* p = std::char_traits<char>::find(kBase64, 64, c);
        if (c == '=') {
            break;
        }
        if (p == nullptr) {
            continue;
        }
        v = v << 6 | static_cast<unsigned>(p - kBase64);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += static_cast<char>(v >> bits & 0xFF);
        }
    }
    return out;
}

}  // namespace str
}  // namespace dornix
