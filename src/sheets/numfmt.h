// Numbers, dates and money: reading what was typed, showing by an Excel number format.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "dates.h"
#include "value.h"

namespace dornix::numfmt {

constexpr double kMaxSerial = 2958466;  // 31.12.9999

// From the settings of the office; empty: by the language
void configure(const std::string& decimal, const std::string& currency);
char decimal_mark();
std::string group_mark();
std::string currency();
// The number format for money: $1,234.50, but 1 234,50 ₽. An empty symbol: the usual one.
std::string currency_code(const std::string& symbol = "", int digits = 2);

// Dates as numbers of days since 30.12.1899
double to_serial(const dates::Date& d);
double to_serial(const dates::DateTime& t);
double to_serial(const dates::Time& t);
std::optional<dates::DateTime> from_serial(double n);  // nothing: there is no such day

std::optional<double> parse_number(std::string_view text);  // also 1 234,56 and 1,234.56
struct Input {
    Value value;
    std::string format;  // a number format, or empty
};
Input parse_input(std::string_view text);  // what a person typed into a cell; not for formulas
bool is_true_word(std::string_view upper);
bool is_false_word(std::string_view upper);

bool is_date_code(const std::string& code);
std::string general(double v, int width = 0);  // width 0: any
std::string precise(double v);                 // for editing, without the noise of binary fractions
std::string bool_text(bool v);

// The format as styles of OpenDocument; empty for the usual one
std::string to_odf(const std::string& code, const std::string& name);

struct Shown {
    std::string text;
    std::string color;  // a name, or empty
};
Shown show(const Value& v, const std::string& code = "", int width = 0);

// Round the number as it is written in decimal digits. fixed(2.345, 2) is "2.35".
enum class Round { half, up, down };
std::string fixed(double v, int digits, Round how = Round::half);
double round_to(double v, int digits, Round how = Round::half);

std::vector<std::pair<std::string, std::string>> presets();  // (code, name) for the menu

}  // namespace dornix::numfmt
