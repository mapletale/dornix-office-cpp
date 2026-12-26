#include "options.h"

#include <cstdlib>
#include <variant>

#include "config.h"
#include "paths.h"
#include "str.h"
#ifdef _WIN32
#include <windows.h>
#endif

namespace dornix {
namespace {

struct Setting {
    const char32_t* key;
    std::variant<std::string Options::*, bool Options::*, int Options::*> member;
};
constexpr Setting kSettings[] = {
    {U"currency", &Options::currency},
    {U"decimal", &Options::decimal},
    {U"local_functions", &Options::local_functions},
    {U"first_weekday", &Options::first_weekday},
    {U"reminders", &Options::reminders},
    {U"calendar", &Options::calendar},
    {U"contacts", &Options::contacts},
};

}  // namespace

Options Options::load() {
    Options out;
    const Json data = config::load("office.json");
    for (const Setting& setting : kSettings) {
        const Json* value = data.find(setting.key);
        if (value == nullptr) {
            continue;
        }
        if (const auto* text = std::get_if<std::string Options::*>(&setting.member);
            text && value->string()) {
            out.*(*text) = narrow(*value->string());
        } else if (const auto* flag = std::get_if<bool Options::*>(&setting.member);
                   flag && value->boolean()) {
            out.*(*flag) = *value->boolean();
        } else if (const auto* number = std::get_if<int Options::*>(&setting.member);
                   number && value->integer()) {
            out.*(*number) = static_cast<int>(*value->integer() % 7);
        }
    }
    if (out.decimal != "." && out.decimal != ",") {
        out.decimal.clear();
    }
    out.first_weekday = (out.first_weekday + 7) % 7;
    return out;
}

void Options::save() const {
    Json::Object out;
    for (const Setting& setting : kSettings) {
        if (const auto* text = std::get_if<std::string Options::*>(&setting.member)) {
            out.emplace_back(setting.key, wide(this->*(*text)));
        } else if (const auto* flag = std::get_if<bool Options::*>(&setting.member)) {
            out.emplace_back(setting.key, this->*(*flag));
        } else {
            out.emplace_back(setting.key, this->*std::get<int Options::*>(setting.member));
        }
    }
    config::save("office.json", out);
}

std::filesystem::path Options::personal_file(const std::string& chosen, const char* name) {
    if (!chosen.empty()) {
        return paths::expand_user(paths::from_text(wide(chosen)));
    }
#ifdef _WIN32
    return paths::variable("APPDATA").value_or(paths::home()) / "dornix-office" / name;
#else
    return paths::variable("XDG_DATA_HOME").value_or(paths::home() / ".local" / "share") / "dornix-office" /
           name;
#endif
}

std::string first_language() {
    if (paths::find(config::file("config.json"))) {
        return "";
    }
    std::vector<std::string> names;
#ifdef _WIN32
    const int id = GetUserDefaultUILanguage() & 0x3ff;
    names.emplace_back(id == LANG_RUSSIAN ? "ru" : id == LANG_FRENCH ? "fr" : "en");
#endif
    for (const char* variable : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        const char* value = std::getenv(variable);
        names.emplace_back(value != nullptr ? value : "");
    }
    for (const std::string& name : names) {
        if (!name.empty()) {
            const std::string code = name.substr(0, 2);
            return code == "ru" || code == "fr" ? code : "en";
        }
    }
    return "en";
}

}  // namespace dornix
