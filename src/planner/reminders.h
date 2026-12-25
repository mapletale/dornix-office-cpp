// What other programs show of the calendar.
#pragma once

#include <string>
#include <vector>

#include "colors.h"
#include "dates.h"

namespace dornix {

class Office;

struct Reminder {
    std::string key;  // the same for the same event
    std::string text;
};
std::vector<Reminder> due_reminders(Office& office);

// Today for the home screen: events, birthdays, tasks.
struct TodayLine {
    std::string text;
    Hue color;
};
std::vector<TodayLine> today_lines(Office& office);
std::string long_date(const dates::Date& day);  // "Friday, 25 December 2026"

}  // namespace dornix
