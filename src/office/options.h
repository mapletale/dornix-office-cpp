// Settings of the office itself: office.json. The theme, language, mouse and so on are in config.json.
#pragma once

#include <filesystem>
#include <string>

namespace dornix {

struct Options {
    std::string currency;         // empty: by the interface language
    std::string decimal;          // "." or ","; empty: by the interface language
    bool local_functions = true;  // =СУММ(A1:A5) instead of =SUM(A1:A5) in the Russian interface
    int first_weekday = 0;        // 0: Monday, 6: Sunday
    bool reminders = true;
    std::string calendar;  // another calendar file, for example in a synchronised folder
    std::string contacts;

    static Options load();
    void save() const;
    // The file of the personal calendar or address book. name: "calendar.ics"
    static std::filesystem::path personal_file(const std::string& chosen, const char* name);
};

// On the very first start speak the language of the system if we know it. Empty: not the first start.
std::string first_language();

}  // namespace dornix
