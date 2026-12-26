#include "agenda.h"

#include <algorithm>
#include <cstdlib>
#include <random>
#include <set>
#include <tuple>

#include "str.h"

namespace dornix {
namespace {

using dates::Date;
using dates::DateTime;
using dates::Time;
using vobject::Component;
using vobject::Line;
using vobject::Node;
using Rule = std::map<std::string, std::string>;

constexpr long long kMinute = 60;

std::string part_of(const Rule& rule, const char* key) {
    const auto found = rule.find(key);
    return found == rule.end() ? "" : found->second;
}

std::vector<int> numbers(const Rule& rule, const char* key) {
    std::vector<int> out;
    for (const std::string& part : str::split(part_of(rule, key), ',')) {
        const std::string digits = part.starts_with('+') || part.starts_with('-') ? part.substr(1) : part;
        if (str::is_digits(digits) && digits.size() < 9) {
            const int n = static_cast<int>(str::to_int(digits));
            out.push_back(part.starts_with('-') ? -n : n);
        }
    }
    return out;
}

template <typename T>
bool has(const std::vector<T>& all, const T& one) {
    return std::find(all.begin(), all.end(), one) != all.end();
}

int day_number(std::string_view code) {
    const auto found = std::find(std::begin(kDayCodes), std::end(kDayCodes), code);
    return found == std::end(kDayCodes) ? -1 : static_cast<int>(found - std::begin(kDayCodes));
}

// Those of the days that BYDAY names: "MO,-1FR"
std::vector<Date> by_weekday(const std::vector<Date>& days, const std::string& by) {
    std::set<Date> out;
    for (const std::string& typed : str::split(by, ',')) {
        const std::string part = str::trim(typed);
        const int weekday = part.size() < 2 ? -1 : day_number(std::string_view(part).substr(part.size() - 2));
        if (weekday < 0) {
            continue;
        }
        std::vector<Date> found;
        std::copy_if(days.begin(), days.end(), std::back_inserter(found),
                     [&](const Date& d) { return dates::weekday(d) == weekday; });
        if (part.size() == 2) {
            out.insert(found.begin(), found.end());
            continue;
        }
        const std::string place =
            part.substr(part.starts_with('+') ? 1 : 0, part.size() - 2 - (part.starts_with('+') ? 1 : 0));
        const long long n = str::integer(place).value_or(0);
        const long long count = std::ssize(found);
        if (n != 0 && std::llabs(n) <= count) {
            out.insert(found[static_cast<size_t>(n > 0 ? n - 1 : count + n)]);
        }
    }
    return {out.begin(), out.end()};
}

std::vector<Date> days_of(int year, int month) {
    std::vector<Date> out;
    for (int d = 1; d <= dates::days_in(year, month); ++d) {
        out.push_back({year, month, d});
    }
    return out;
}

// Days of the month that the rule names, or the day it started on
std::vector<Date> month_days(int year, int month, const Rule& rule, const Date& start) {
    const std::string by = part_of(rule, "BYDAY");
    const std::vector<int> wanted = numbers(rule, "BYMONTHDAY");
    const std::vector<Date> all = days_of(year, month);
    if (!wanted.empty()) {
        std::vector<Date> found = by.empty() ? all : by_weekday(all, by);
        std::erase_if(found, [&](const Date& d) {
            return !has(wanted, d.day) && !has(wanted, d.day - static_cast<int>(all.size()) - 1);
        });
        return found;
    }
    if (!by.empty()) {
        return by_weekday(all, by);
    }
    return start.day <= std::ssize(all) ? std::vector<Date>{{year, month, start.day}} : std::vector<Date>{};
}

// Goes over the days, weeks, months or years of a rule.
class Periods {
  public:
    Periods(const Date& start, const Rule& rule)
        : start_(start),
          rule_(rule),
          frequency_(part_of(rule, "FREQ")),
          months_(numbers(rule, "BYMONTH")),
          by_(part_of(rule, "BYDAY")) {
        const std::vector<int> interval = numbers(rule, "INTERVAL");
        step_ = interval.empty() ? 1 : std::max(1, interval[0]);
        if (frequency_ == "WEEKLY") {
            const int first = std::max(0, day_number(part_of(rule, "WKST")));
            at_ = start + -((dates::weekday(start) - first + 7) % 7);
            for (const std::string& code : str::split(by_, ',')) {
                if (const int day = day_number(code); day >= 0) {
                    weekdays_.push_back(day);
                }
            }
            if (weekdays_.empty()) {
                weekdays_.push_back(dates::weekday(start));
            }
        } else if (frequency_ == "MONTHLY") {
            at_ = {start.year, start.month, 1};
        } else if (frequency_ == "YEARLY") {
            at_ = {start.year, 1, 1};
        } else {
            at_ = start;
        }
    }

    bool is_known() const {
        return frequency_ == "DAILY" || frequency_ == "WEEKLY" || frequency_ == "MONTHLY" ||
               frequency_ == "YEARLY";
    }
    const Date& at() const { return at_; }

    std::vector<Date> days() const {
        const auto in_month = [&](const Date& d) { return months_.empty() || has(months_, d.month); };
        std::vector<Date> out;
        if (frequency_ == "DAILY") {
            const std::vector<int> wanted = numbers(rule_, "BYMONTHDAY");
            if (in_month(at_) && (wanted.empty() || has(wanted, at_.day)) &&
                (by_.empty() || !by_weekday({at_}, by_).empty())) {
                out.push_back(at_);
            }
        } else if (frequency_ == "WEEKLY") {
            for (int i = 0; i < 7; ++i) {
                const Date d = at_ + i;
                if (has(weekdays_, dates::weekday(d)) && in_month(d)) {
                    out.push_back(d);
                }
            }
        } else if (frequency_ == "MONTHLY") {
            if (in_month(at_)) {
                out = month_days(at_.year, at_.month, rule_, start_);
            }
        } else if (!by_.empty() && months_.empty() && part_of(rule_, "BYMONTHDAY").empty()) {
            std::vector<Date> year;
            for (int month = 1; month <= 12; ++month) {
                const std::vector<Date> all = days_of(at_.year, month);
                year.insert(year.end(), all.begin(), all.end());
            }
            out = by_weekday(year, by_);
        } else {
            const std::set<int> wanted =
                months_.empty() ? std::set<int>{start_.month} : std::set<int>(months_.begin(), months_.end());
            for (const int month : wanted) {
                if (month >= 1 && month <= 12) {
                    const std::vector<Date> found = month_days(at_.year, month, rule_, start_);
                    out.insert(out.end(), found.begin(), found.end());
                }
            }
        }
        return out;
    }

    void next() {
        at_ = frequency_ == "DAILY"     ? at_ + step_
              : frequency_ == "WEEKLY"  ? at_ + 7L * step_
              : frequency_ == "MONTHLY" ? dates::add_months(at_, step_)
                                        : Date{at_.year + step_, 1, 1};
    }

  private:
    Date start_;
    const Rule& rule_;
    std::string frequency_;
    std::vector<int> months_;
    std::string by_;
    std::vector<int> weekdays_;
    int step_ = 1;
    Date at_;
};

Date last_day(const When& start, long long length, bool all_day) {
    return all_day      ? start.date + static_cast<long>(std::max(1LL, length / kDaySeconds) - 1)
           : length > 0 ? dates::add_seconds(start.at(), length - 1).date
                        : start.date;
}

// ================================================================ values
std::optional<int> digits(std::string_view s, size_t at, size_t count) {
    if (at + count > s.size() || !str::is_digits(s.substr(at, count))) {
        return std::nullopt;
    }
    return static_cast<int>(str::to_int(s.substr(at, count)));
}

struct Moment {
    When when;
    bool utc = false;
};

std::optional<Moment> parse_moment(std::string_view typed) {
    const std::string s = str::replace(str::replace(str::trim(typed), "-", ""), ":", "");
    const auto y = digits(s, 0, 4), m = digits(s, 4, 2), d = digits(s, 6, 2);
    if (!y || !m || !d || !dates::is_valid(Date{*y, *m, *d})) {
        return std::nullopt;
    }
    Moment out{{{*y, *m, *d}}};
    if (s.size() == 8) {
        return out;
    }
    const auto h = digits(s, 9, 2), min = digits(s, 11, 2);
    const auto sec = digits(s, 13, 2);
    const size_t end = sec ? 15 : 13;
    if (s[8] != 'T' || !h || !min || (s.size() != end && !(s.size() == end + 1 && s[end] == 'Z'))) {
        return std::nullopt;
    }
    out.when.time = Time{*h, *min, std::min(59, sec.value_or(0))};
    out.utc = s.size() > end;
    return dates::is_valid(*out.when.time) ? std::optional(out) : std::nullopt;
}

// "P1DT2H30M" in seconds
std::optional<long long> parse_length(std::string_view typed) {
    std::string s = str::upper(str::trim(typed));
    const bool negative = s.starts_with('-');
    if (negative || s.starts_with('+')) {
        s.erase(0, 1);
    }
    if (!s.starts_with('P')) {
        return std::nullopt;
    }
    long long out = 0, number = -1;
    bool in_time = false;
    for (const char c : s.substr(1)) {
        if (c >= '0' && c <= '9') {
            number = std::min(std::max(number, 0LL) * 10 + (c - '0'), 100'000'000LL);
            continue;
        }
        if (c == 'T' && !in_time && number < 0) {
            in_time = true;
            continue;
        }
        const long long unit = in_time ? (c == 'H'   ? 3600
                                          : c == 'M' ? 60
                                          : c == 'S' ? 1
                                                     : 0)
                                       : (c == 'W'   ? 7 * kDaySeconds
                                          : c == 'D' ? kDaySeconds
                                                     : 0);
        if (unit == 0 || number < 0) {
            return std::nullopt;
        }
        out += unit * number;
        number = -1;
    }
    return number >= 0 ? std::nullopt : std::optional(negative ? -out : out);
}

// Time zones as the file describes them
class Zones {
  public:
    explicit Zones(const Component& calendar) {
        for (const Node& node : calendar.content) {
            if (const Component* zone = node.component("VTIMEZONE")) {
                add(*zone);
            }
        }
    }

    // The time of this computer. A zone that is not described is taken for ours.
    When local(const Moment& moment, const std::string& zone) const {
        if (!moment.when.time) {
            return moment.when;
        }
        DateTime utc = moment.when.at();
        if (!moment.utc) {
            const auto found = zones_.find(zone);
            if (found == zones_.end()) {
                return moment.when;
            }
            utc = dates::add_seconds(utc, -offset(found->second, zone, utc));
        }
        const DateTime out = dates::from_utc(utc);
        return {out.date, out.time};
    }

  private:
    struct Part {  // standard or summer time
        Item begins;
        long long offset;
    };

    static std::optional<long long> parse_offset(const std::string& text) {
        const auto h = digits(text, 1, 2), m = digits(text, 3, 2);
        if (!h || !m || (text[0] != '+' && text[0] != '-')) {
            return std::nullopt;
        }
        return (text[0] == '-' ? -1 : 1) * (*h * 3600LL + *m * kMinute + digits(text, 5, 2).value_or(0));
    }

    void add(const Component& zone) {
        std::string id;
        std::vector<Part> parts;
        for (const Node& node : zone.content) {
            if (const Line* line = node.line()) {
                id = line->name == "TZID" ? line->value : id;
                continue;
            }
            Part part{};
            std::optional<long long> offset;
            for (const Node& inner : node.component()->content) {
                const Line* line = inner.line();
                if (line == nullptr) {
                    continue;
                }
                if (line->name == "TZOFFSETTO") {
                    offset = parse_offset(str::trim(line->value));
                } else if (line->name == "RRULE") {
                    part.begins.rule = line->value;
                } else if (line->name == "DTSTART") {
                    if (const auto moment = parse_moment(line->value)) {
                        part.begins.start = moment->when;
                    }
                }
            }
            if (offset && part.begins.start) {
                part.offset = *offset;
                parts.push_back(std::move(part));
            }
        }
        if (!id.empty() && !parts.empty()) {
            zones_[id] = std::move(parts);
        }
    }

    long long offset(const std::vector<Part>& parts, const std::string& zone, const DateTime& t) const {
        auto& changes = changes_[{zone, t.date.year}];  // until the end of this year
        if (changes.empty()) {
            for (const Part& part : parts) {
                changes[part.begins.start->at()] = part.offset;
                for (const When& when :
                     occurrences(part.begins, part.begins.start->date, {t.date.year + 1, 1, 2})) {
                    changes[when.at()] = part.offset;
                }
            }
        }
        const auto after = changes.upper_bound(t);
        return after == changes.begin() ? after->second : std::prev(after)->second;
    }

    std::map<std::string, std::vector<Part>> zones_;
    mutable std::map<std::pair<std::string, int>, std::map<DateTime, long long>> changes_;
};

// ================================================================ reading
// Minutes before the start, or nothing if the alarm is something else
std::optional<int> read_alarm(const Component& alarm) {
    const Line* trigger = nullptr;
    for (const Node& node : alarm.content) {
        const Line* line = node.line();
        if (line == nullptr) {
            continue;
        }
        const std::string action = str::upper(line->value);
        if (line->name == "TRIGGER") {
            trigger = line;
        } else if (line->name == "ACTION" ? action != "DISPLAY" && action != "AUDIO"
                                          : line->name != "DESCRIPTION") {
            return std::nullopt;
        }
    }
    if (trigger == nullptr || trigger->param("RELATED") != nullptr) {
        return std::nullopt;
    }
    const auto length = parse_length(trigger->value);
    if (!length) {
        return std::nullopt;
    }
    const long long before = -*length;
    return static_cast<int>(before >= 0 ? before / kMinute : (before - kMinute + 1) / kMinute);
}

std::optional<Item> read_item(const Component& component, const Zones& zones) {
    Item out;
    out.task = component.name == "VTODO";
    std::optional<long long> length;
    for (const Node& node : component.content) {
        const Line* line = node.line();
        if (line == nullptr) {
            const Component* alarm = out.alarm ? nullptr : node.component("VALARM");
            out.alarm = alarm != nullptr ? read_alarm(*alarm) : out.alarm;
            if (alarm == nullptr || !out.alarm) {
                out.extra.push_back(node);
            }
            continue;
        }
        const std::string& name = line->name;
        const std::string& value = line->value;
        const auto* zone = line->param("TZID");
        const auto when = [&](std::string_view text) -> std::optional<When> {
            const auto moment = parse_moment(text);
            return moment ? std::optional(
                                zones.local(*moment, zone != nullptr && !zone->empty() ? zone->front() : ""))
                          : std::nullopt;
        };
        if (name == "UID") {
            out.uid = value;
        } else if (name == "SUMMARY") {
            out.title = str::replace(vobject::unescape(value), "\n", " ");
        } else if (name == "DTSTART" || name == "DTEND" || name == "DUE" || name == "RECURRENCE-ID") {
            const auto found = when(value);
            if (!found) {
                continue;
            }
            out.dates.push_back({name, *found, *line});
            if (name == "RECURRENCE-ID") {
                out.instead = found;
            } else if (name == (out.task ? "DUE" : "DTSTART")) {
                out.start = found;
            } else if (name == "DTEND") {
                out.end = found;
            } else {
                out.extra.push_back(node);
            }
        } else if (name == "DURATION") {
            length = parse_length(value);
        } else if (name == "LOCATION") {
            out.place = str::replace(vobject::unescape(value), "\n", ", ");
        } else if (name == "DESCRIPTION") {
            out.notes = vobject::unescape(value);
        } else if (name == "CATEGORIES") {
            out.category = str::join(vobject::split(value, ','), ", ");
        } else if (name == "RRULE") {
            out.rule = value;
        } else if (name == "EXDATE") {
            for (const std::string& part : str::split(value, ',')) {
                if (const auto found = when(part)) {
                    out.skip.push_back(*found);
                }
            }
        } else if (name == "STATUS") {
            const std::string status = str::upper(value);
            out.done = status == "COMPLETED";
            if (!out.done && status != "NEEDS-ACTION") {
                out.extra.push_back(node);
            }
        } else if (name == "COMPLETED") {
            const auto found = when(value);
            out.finished = found ? std::optional(found->at()) : std::nullopt;
            out.done = true;
        } else if (name == "PRIORITY") {
            out.priority = str::is_digits(value) ? static_cast<int>(std::min(9LL, str::to_int(value, 9))) : 0;
        } else if (name != "PERCENT-COMPLETE" && name != "DTSTAMP" && name != "LAST-MODIFIED") {
            out.extra.push_back(node);
        }
    }
    if (!out.task && !out.start) {
        return std::nullopt;
    }
    if (out.uid.empty()) {
        out.uid = new_uid();
    }
    if (length && !out.end && out.start) {
        out.end = *out.start + (out.all_day() ? std::max(*length, kDaySeconds) : *length);
    }
    if (out.end && (!out.start || out.end->time.has_value() != out.start->time.has_value())) {
        out.end.reset();
    }
    return out;
}

// ================================================================ writing
std::string stamp(const DateTime& t) {
    return dates::format(dates::to_utc(t), "%Y%m%dT%H%M%SZ");
}

Line date_line(const std::string& name, const When& when) {
    Line line{name, when.text()};
    if (!when.time) {
        line.params = {{"VALUE", {"DATE"}}};
    }
    return line;
}

Component write_item(const Item& item) {
    using vobject::escape;
    Component out{
        item.task ? "VTODO" : "VEVENT",
        {Line{"UID", item.uid}, Line{"DTSTAMP", stamp(dates::now())}, Line{"SUMMARY", escape(item.title)}}};
    const auto put = [&](const std::string& name, const std::string& value) {
        out.content.emplace_back(Line{name, value});
    };
    const auto put_date = [&](const std::string& name, const std::optional<When>& when) {
        if (!when) {
            return;
        }
        const auto same = std::find_if(item.dates.rbegin(), item.dates.rend(),
                                       [&](const Item::Dated& d) { return d.name == name; });
        out.content.emplace_back(same != item.dates.rend() && same->when == *when ? same->line
                                                                                  : date_line(name, *when));
    };
    if (item.task) {
        put_date("DUE", item.start);
        put("STATUS", item.done ? "COMPLETED" : "NEEDS-ACTION");
        if (item.done) {
            put("COMPLETED", stamp(item.finished.value_or(dates::now())));
        }
        if (item.priority > 0) {
            put("PRIORITY", std::to_string(item.priority));
        }
    } else {
        put_date("DTSTART", item.start);
        put_date("DTEND", item.end);
    }
    put_date("RECURRENCE-ID", item.instead);
    if (!item.place.empty()) {
        put("LOCATION", escape(item.place));
    }
    if (!item.notes.empty()) {
        put("DESCRIPTION", escape(item.notes));
    }
    if (!item.category.empty()) {
        std::vector<std::string> parts;
        for (const std::string& part : str::split(item.category, ',')) {
            parts.push_back(escape(str::trim(part)));
        }
        put("CATEGORIES", str::join(parts, ","));
    }
    if (!item.rule.empty()) {
        put("RRULE", item.rule);
    }
    for (const When& when : item.skip) {
        out.content.emplace_back(date_line("EXDATE", when));
    }
    out.content.insert(out.content.end(), item.extra.begin(), item.extra.end());
    if (item.alarm) {
        out.content.emplace_back(Component{
            "VALARM",
            {Line{"ACTION", "DISPLAY"}, Line{"DESCRIPTION", escape(item.title)},
             Line{"TRIGGER", str::format("%sPT%dM", *item.alarm >= 0 ? "-" : "", std::abs(*item.alarm))}}});
    }
    return out;
}

using Replaced = std::map<std::string, std::set<When>>;

void collect(Agenda::Days& out, const Date& lo, const Date& hi, int number, const ItemPtr& item,
             const Replaced& replaced) {
    if (item->task || !item->start) {
        return;
    }
    const auto hidden = item->instead ? replaced.end() : replaced.find(item->uid);
    const long long length = item->length();
    for (const When& start : occurrences(*item, lo, hi)) {
        if (hidden != replaced.end() && hidden->second.contains(start)) {
            continue;
        }
        const Date last = std::min(last_day(start, length, item->all_day()), hi + -1);
        for (Date d = std::max(start.date, lo); d <= last; d = d + 1) {
            out[d].push_back({start, number, item});
        }
    }
}

void sort_days(Agenda::Days& days) {
    for (auto& [day, entries] : days) {
        std::stable_sort(entries.begin(), entries.end(), [](const Agenda::Entry& a, const Agenda::Entry& b) {
            const auto key = [](const Agenda::Entry& e) {
                const auto time = e.start.time.value_or(Time{});
                return std::tuple(!e.item->all_day(), time.hour, time.minute, str::lower(e.item->title));
            };
            return key(a) < key(b);
        });
    }
}

}  // namespace

std::string When::text() const {
    const std::string day = str::format("%04d%02d%02d", date.year, date.month, date.day);
    return time ? day + str::format("T%02d%02d%02d", time->hour, time->minute, time->second) : day;
}

std::optional<When> When::parse(std::string_view text) {
    const auto moment = parse_moment(text);
    if (!moment) {
        return std::nullopt;
    }
    return Zones(Component{}).local(*moment, "");
}

When operator+(const When& start, long long seconds) {
    if (!start.time) {
        return {start.date + static_cast<long>(seconds / kDaySeconds)};
    }
    const DateTime out = dates::add_seconds(start.at(), seconds);
    return {out.date, out.time};
}

long long Item::length() const {
    const long long least = all_day() ? kDaySeconds : 0;
    return start && end ? std::max(least, dates::seconds_between(start->at(), end->at())) : least;
}

std::string new_uid() {
    std::random_device random;
    return str::format("%08x%08x%08x", random(), random(), random()) + "@dornix";
}

std::map<std::string, std::string> parse_rule(const std::string& text) {
    Rule out;
    for (const std::string& part : str::split(str::upper(text), ';')) {
        const size_t eq = part.find('=');
        if (!str::is_blank(part)) {
            out[str::trim(part.substr(0, eq))] = eq == part.npos ? "" : str::trim(part.substr(eq + 1));
        }
    }
    return out;
}

std::vector<When> occurrences(const Item& item, const Date& lo, const Date& hi) {
    constexpr int kMostPeriods = 60000;
    if (!item.start) {
        return {};
    }
    const When& start = *item.start;
    const Date& first = start.date;
    const long days = last_day(start, item.length(), item.all_day()) - first + 1;
    const auto touches = [&](const Date& d) { return d < hi && d + days > lo; };
    const std::vector<When> once = touches(first) ? std::vector<When>{start} : std::vector<When>{};
    if (item.rule.empty()) {
        return once;
    }
    const Rule rule = parse_rule(item.rule);
    Periods periods(first, rule);
    if (!periods.is_known()) {
        return once;
    }
    const std::vector<int> count = numbers(rule, "COUNT");
    auto until = When::parse(part_of(rule, "UNTIL"));
    if (until && item.all_day()) {
        until->time.reset();
    } else if (until && !until->time) {
        until->time = Time{23, 59, 59};
    }
    const std::set<When> skip(item.skip.begin(), item.skip.end());
    const std::vector<int> places = numbers(rule, "BYSETPOS");
    std::vector<When> out;
    int n = 0;
    for (int i = 0; i <= kMostPeriods && periods.at() < hi && periods.at().year <= 9999;
         ++i, periods.next()) {
        std::vector<Date> found = periods.days();
        if (!places.empty()) {
            std::set<Date> chosen;
            for (const int place : places) {
                if (place != 0 && std::abs(place) <= std::ssize(found)) {
                    chosen.insert(
                        found[static_cast<size_t>(place > 0 ? place - 1 : std::ssize(found) + place)]);
                }
            }
            found.assign(chosen.begin(), chosen.end());
        }
        for (const Date& d : found) {
            if (d < first) {
                continue;
            }
            const When when{d, start.time};
            if (until && when > *until) {
                return out;
            }
            ++n;
            if (touches(d) && !skip.contains(when)) {
                out.push_back(when);
            }
            if (!count.empty() && n >= count[0]) {
                return out;
            }
        }
    }
    return out;
}

// ================================================================ the document
void Agenda::load(ByteView data, const std::string& /*ext*/) {
    std::map<int, ItemPtr> found;
    std::vector<Node> extra;
    bool is_calendar = str::is_blank(data);
    const std::vector<Node> top = is_calendar ? std::vector<Node>() : vobject::read(data);
    for (const Node& node : top) {
        const Component* calendar = node.component("VCALENDAR");
        if (calendar == nullptr) {
            continue;
        }
        is_calendar = true;
        const Zones zones(*calendar);
        for (const Node& inner : calendar->content) {
            const Component* component = inner.component();
            if (component != nullptr && (component->name == "VEVENT" || component->name == "VTODO")) {
                if (auto item = read_item(*component, zones)) {
                    found.emplace_hint(found.end(), static_cast<int>(found.size()) + 1,
                                       std::make_shared<const Item>(std::move(*item)));
                    continue;
                }
            }
            const Line* line = inner.line();
            if (line == nullptr || (line->name != "VERSION" && line->name != "PRODID")) {
                extra.push_back(inner);
            }
        }
    }
    if (!is_calendar) {
        throw FormatError("BEGIN:VCALENDAR?");
    }
    items = std::move(found);
    extra_ = std::move(extra);
    last_ = static_cast<int>(items.size());
    cache_.clear();
}

Bytes Agenda::dump(const std::string& /*ext*/) {
    Component calendar{"VCALENDAR", {Line{"VERSION", "2.0"}, Line{"PRODID", "-//Dornix//Dornix Office//EN"}}};
    calendar.content.insert(calendar.content.end(), extra_.begin(), extra_.end());
    for (const auto& [number, item] : items) {
        calendar.content.emplace_back(write_item(*item));
    }
    return vobject::write({std::move(calendar)});
}

int Agenda::add(Item item) {
    if (item.uid.empty()) {
        item.uid = new_uid();
    }
    set(++last_, std::move(item));
    return last_;
}

Agenda::Numbered Agenda::tasks() const {
    Numbered out;
    std::copy_if(items.begin(), items.end(), std::back_inserter(out),
                 [](const auto& entry) { return entry.second->task; });
    const auto key = [](const std::pair<int, ItemPtr>& entry) {
        const Item& item = *entry.second;
        return std::tuple(item.done, item.start ? item.start->date : Date{9999, 12, 31},
                          item.priority > 0 ? item.priority : 5, str::lower(item.title));
    };
    std::stable_sort(out.begin(), out.end(), [&](const auto& a, const auto& b) { return key(a) < key(b); });
    return out;
}

const Agenda::Days& Agenda::between(const Date& lo, const Date& hi) const {
    constexpr size_t kMostCached = 30;
    const auto found = cache_.find({lo, hi});
    if (found != cache_.end()) {
        return found->second;
    }
    if (cache_.size() > kMostCached) {
        cache_.clear();
    }
    Replaced replaced;
    for (const auto& [number, item] : items) {
        if (item->instead) {
            replaced[item->uid].insert(*item->instead);
        }
    }
    Days& days = cache_[{lo, hi}];
    for (const auto& [number, item] : items) {
        collect(days, lo, hi, number, item, replaced);
    }
    sort_days(days);
    return days;
}

Agenda::Days Agenda::between(const Date& lo, const Date& hi, const Numbered& more) const {
    Days days;
    for (const auto& [number, item] : more) {
        collect(days, lo, hi, number, item, {});
    }
    sort_days(days);
    for (const auto& [day, entries] : between(lo, hi)) {
        std::vector<Entry>& all = days[day];
        all.insert(all.end(), entries.begin(), entries.end());
    }
    return days;
}

}  // namespace dornix
