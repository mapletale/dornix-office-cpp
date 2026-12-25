// Dates: the calendar, dates as people type them and as the interface shows them.
#pragma once

#include <compare>
#include <optional>
#include <string>
#include <string_view>

namespace dornix::dates {

struct Date {
    int year = 1970, month = 1, day = 1;
    auto operator<=>(const Date&) const = default;
};
struct Time {
    int hour = 0, minute = 0, second = 0;
    auto operator<=>(const Time&) const = default;
    int seconds() const { return hour * 3600 + minute * 60 + second; }
};
struct DateTime {
    Date date;
    Time time;
    auto operator<=>(const DateTime&) const = default;
};

bool is_leap(int year);
int days_in(int year, int month);
bool is_valid(const Date& d);  // years 1..9999
bool is_valid(const Time& t);
long to_days(const Date& d);  // since 1.1.1970
Date from_days(long n);
inline long operator-(const Date& a, const Date& b) {
    return to_days(a) - to_days(b);
}
inline Date operator+(const Date& d, long days) {
    return from_days(to_days(d) + days);
}
int weekday(const Date& d);  // Monday is 0
struct IsoWeek {
    int year, week, day;
};
IsoWeek iso_week(const Date& d);
// The same day some months later; 31 becomes the last day of a shorter month.
Date add_months(const Date& d, long months);
DateTime add_seconds(const DateTime& t, long long seconds);
long long seconds_between(const DateTime& a, const DateTime& b);  // from a to b

DateTime now();
DateTime from_utc(const DateTime& t);  // the time of this computer
DateTime to_utc(const DateTime& t);
Date today();

bool month_first();       // 12/25/2026 in English, 25.12.2026 in Russian and French
std::string date_code();  // the usual date format, as a spreadsheet writes it
std::string show(const Date& d);
std::string show(const Time& t);  // hours and minutes
std::string iso(const Date& d);   // 2026-12-25
int full_year(int y);             // 26 is 2026, 85 is 1985

// need_year: a date without a year is not accepted.
std::optional<Date> parse_date(std::string_view text, bool need_year = false);
std::optional<Time> parse_time(std::string_view text);

// "%d.%m.%Y %H:%M" and the like, only numbers
std::string format(const DateTime& t, std::string_view how);

}  // namespace dornix::dates
