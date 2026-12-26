// Events and tasks: reading and writing iCalendar files, repetition.
#pragma once

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "dates.h"
#include "file_doc.h"
#include "vobject.h"

namespace dornix {

// A day, or a time in the time zone of this computer
struct When {
    dates::Date date;
    std::optional<dates::Time> time = std::nullopt;
    auto operator<=>(const When&) const = default;

    dates::DateTime at(const dates::Time& usual = {}) const { return {date, time.value_or(usual)}; }
    std::string text() const;                                 // as iCalendar writes it: 20261225T120000
    static std::optional<When> parse(std::string_view text);  // "…Z" becomes local time
};
When operator+(const When& start, long long seconds);

struct Item {  // an event or a task
    struct Dated {
        std::string name;
        When when;
        vobject::Line line;  // with its time zone
        bool operator==(const Dated&) const = default;
    };
    std::string uid = {};
    bool task = false;
    std::string title = {};
    std::optional<When> start = {};  // of a task: when it is due
    std::optional<When> end = {};    // after the last day, or the time
    std::string place = {}, notes = {}, category = {};
    std::string rule = {};             // RRULE
    std::vector<When> skip = {};       // of the repeated ones
    std::optional<When> instead = {};  // this record stands for that one of a series
    std::optional<int> alarm = {};     // minutes before the start
    bool done = false;
    std::optional<dates::DateTime> finished = {};
    int priority = 0;
    std::vector<vobject::Node> extra = {};  // what we do not know
    std::vector<Dated> dates = {};          // as they were in the file
    bool birthday = false;                  // comes from the contacts

    bool all_day() const { return !start || !start->time; }
    long long length() const;  // in seconds; whole days for an event of whole days
};
using ItemPtr = std::shared_ptr<const Item>;
std::string new_uid();

constexpr long long kDaySeconds = 86400;
constexpr const char* kDayCodes[] = {"MO", "TU", "WE", "TH", "FR", "SA", "SU"};

std::map<std::string, std::string> parse_rule(const std::string& text);
// Starts of the event that touch the days from lo up to hi (not including it)
std::vector<When> occurrences(const Item& item, const dates::Date& lo, const dates::Date& hi);

class Agenda final : public FileDoc {
  public:
    struct Entry {
        When start;
        int number;  // below zero: from elsewhere (birthdays)
        ItemPtr item;
    };
    using Days = std::map<dates::Date, std::vector<Entry>>;
    using Numbered = std::vector<std::pair<int, ItemPtr>>;

    std::map<int, ItemPtr> items;

    std::string usual_ext() const override { return ".ics"; }
    void load(ByteView data, const std::string& ext) override;
    Bytes dump(const std::string& ext) override;
    bool is_empty() const override { return items.empty(); }
    void changed() override { cache_.clear(); }

    int add(Item item);  // inside of an Edit
    void set(int number, Item item) { put(items, number, std::make_shared<const Item>(std::move(item))); }
    void erase(int number) { put(items, number, std::nullopt); }

    Numbered tasks() const;  // open ones first
    // Events for the days from lo up to hi, those of several days on each of them
    const Days& between(const dates::Date& lo, const dates::Date& hi) const;
    Days between(const dates::Date& lo, const dates::Date& hi, const Numbered& more) const;

  private:
    std::vector<vobject::Node> extra_;
    int last_ = 0;
    mutable std::map<std::pair<dates::Date, dates::Date>, Days> cache_;
};

}  // namespace dornix
