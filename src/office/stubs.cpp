#include "converter.h"
#include "templates.h"
#include "reminders.h"
namespace dornix {
void choose_template(App&) {}
Bytes convert(ByteView, std::string, const std::string&, const std::filesystem::path&) { return {}; }
int convert_file(const std::filesystem::path&, const std::filesystem::path&) { return 1; }
std::vector<Reminder> due_reminders(Office&) { return {}; }
std::vector<TodayLine> today_lines(Office&) { return {{"-", Hue::gray}}; }
std::string long_date(const dates::Date& d) { return dates::show(d); }
std::string office_help(const std::string&) { return ""; }
}
