#include <algorithm>
#include <set>

#include "function_parts.h"
#include "str.h"

namespace dornix {
namespace {

#include "function_names.inc"

Names read_names(const char* list) {
    Names out;
    for (const std::string& pair : str::split(list, '|')) {
        const size_t gap = pair.find(' ');
        out[pair.substr(0, gap)] = pair.substr(gap + 1);
    }
    return out;
}

}  // namespace

const std::map<std::string, Func>& functions() {
    static const std::map<std::string, Func> all = [] {
        std::map<std::string, Func> out;
        fn::Table def(out);
        fn::add_math(def);
        fn::add_statistics(def);
        fn::add_logic_and_text(def);
        fn::add_dates(def);
        fn::add_lookup(def);
        fn::add_money(def);
        fn::add_distributions(def);
        fn::add_engineering(def);
        return out;
    }();
    return all;
}

const Func* function(const std::string& name) {
    const auto& all = functions();
    const auto found = all.find(name);
    return found == all.end() ? nullptr : &found->second;
}

const std::vector<std::string>& function_groups() {
    static const std::vector<std::string> all = {"math", "stat",   "logic", "text",
                                                 "date", "lookup", "money", "info"};
    return all;
}

const Names& local_function_names(std::string_view lang) {
    static const Names ru = read_names(kRussian), fr = read_names(kFrench), none;
    return lang == "ru" ? ru : lang == "fr" ? fr : none;
}

const Names& english_function_names() {
    static const Names all = [] {
        Names out;
        for (const char* lang : {"ru", "fr"}) {  // names of any language are understood in every one
            for (const auto& [english, local] : local_function_names(lang)) {
                out.emplace(local, english);
                out.emplace(str::replace(local, "Ё", "Е"), english);
            }
        }
        for (const auto& [name, f] : functions()) {  // an English name always means itself
            out.erase(name);
        }
        return out;
    }();
    return all;
}

bool is_new_function(const std::string& name) {
    static const std::set<std::string> all = [] {
        const auto w = str::words(kNewIn2010);
        return std::set<std::string>(w.begin(), w.end());
    }();
    return all.contains(name);
}

}  // namespace dornix
