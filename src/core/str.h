// Work with UTF-8 strings. The programs of the office keep their data in UTF-8; the windows and the
// text editor use Text (one element is one character).
#pragma once

#include <concepts>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "bytes.h"
#include "i18n.h"

namespace dornix {

Text wide(std::string_view utf8);
std::string narrow(TextView text);

// The translated string.
inline std::string _s(const char* english) {
    return tr(english);
}

namespace str {

// snprintf() into a string. Only for numbers and short pieces.
#if defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
std::string format(const char* how, ...);

// Translate and put values in, as say().
template <typename... Values>
std::string say(const char* text, const Values&... values) {
    return narrow(dornix::say(text, values...));
}

std::string lower(std::string_view s);
std::string upper(std::string_view s);
bool same(std::string_view a, std::string_view b);  // in any case
std::string trim(std::string_view s);               // spaces of any kind
std::string trim(std::string_view s, std::string_view bytes);
std::string trim_start(std::string_view s, std::string_view bytes = " \t\r\n");
std::string trim_end(std::string_view s, std::string_view bytes = " \t\r\n");
bool is_blank(std::string_view s);
std::vector<std::string> split(std::string_view s, char at);
std::vector<std::string> split(std::string_view s, std::string_view at);
std::vector<std::string> words(std::string_view s);  // between spaces and line ends
std::string join(const std::vector<std::string>& parts, std::string_view between);
std::string replace(std::string_view s, std::string_view what, std::string_view with);
std::string repeat(std::string_view s, long times);
std::string zfill(std::string s, size_t width);
bool is_digits(std::string_view s);                                                   // ASCII, at least one
size_t length(std::string_view s);                                                    // characters
std::string part(std::string_view s, size_t from, size_t count = std::string::npos);  // characters
int width(std::string_view s);                                                        // columns of the screen
// Exactly this wide: cut with "…" or filled with spaces.
std::string pad(std::string_view s, int columns, bool right = false);
std::string clip(std::string_view s, int columns);
std::vector<std::string> wrap(std::string_view s, int columns);

// The whole text as a number with a decimal point; nothing if it is something else.
std::optional<double> number(std::string_view s);
std::optional<long long> integer(std::string_view s);
long long to_int(std::string_view s, long long otherwise = 0);
double to_double(std::string_view s, double otherwise = 0);
// The shortest text that gives the same number: "0.1", "1e+22" as Python writes it.
std::string shortest(double v);
std::string hex(std::string_view bytes);
// XML and HTML: & < > and, for attributes, "
std::string escape(std::string_view s, bool quotes = true);
bool contains(std::string_view s, std::string_view what);
bool contains_same(std::string_view s, std::string_view what);  // in any case
std::string base64(std::string_view bytes);
std::string from_base64(std::string_view text);

}  // namespace str
}  // namespace dornix
