// Commands of the calendar: events, tasks, import and export; what other programs show of it.
#include <algorithm>
#include <set>

#include "calendar.h"
#include "contacts.h"
#include "html_page.h"
#include "reminders.h"
#include "workbook.h"

namespace dornix {
namespace {

using dates::Date;
using dates::DateTime;
using dates::Time;

constexpr int kNoAlarm = -1000000;
constexpr int kAlarms[] = {0, 5, 10, 15, 30, 60, 120, 1440, 2880, 10080};

std::string alarm_name(int minutes) {
    return minutes == 0          ? _s("at the time of the event")
           : minutes % 1440 == 0 ? str::say("days before: %d", minutes / 1440)
           : minutes % 60 == 0   ? str::say("hours before: %d", minutes / 60)
                                 : str::say("minutes before: %d", minutes);
}

void alarm_field(Form& form, const std::optional<int>& now) {
    Form::Items items{{std::to_string(kNoAlarm), _s("no")}};
    for (const int minutes : kAlarms) {
        items.emplace_back(std::to_string(minutes), alarm_name(minutes));
    }
    const std::string value = std::to_string(now.value_or(kNoAlarm));
    if (now &&
        std::none_of(items.begin(), items.end(), [&](const auto& item) { return item.first == value; })) {
        items.emplace_back(value, alarm_name(*now));
    }
    form.choice("alarm", _s("Re&mind:"), std::move(items), value);
}

std::optional<int> alarm_of(const Form& form) {
    const int minutes = static_cast<int>(str::to_int(form["alarm"], kNoAlarm));
    return minutes == kNoAlarm ? std::nullopt : std::optional(minutes);
}

std::string without(const std::string& rule, std::initializer_list<const char*> keys) {
    std::vector<std::string> parts = str::split(rule, ';');
    std::erase_if(parts, [&](const std::string& part) {
        return std::any_of(keys.begin(), keys.end(), [&](const char* key) {
            return str::upper(part).starts_with(std::string(key) + "=");
        });
    });
    return str::join(parts, ";");
}

std::shared_ptr<const Agenda> own_agenda(Office& office) {
    return std::dynamic_pointer_cast<const Agenda>(
        peek(office, "calendar", Calendar::kAbout, [] { return std::make_shared<Agenda>(); }));
}

}  // namespace

void Calendar::add_commands() {
    for (const auto& [name, view] :
         std::initializer_list<std::pair<const char*, View>>{{"month", View::month},
                                                             {"week", View::week},
                                                             {"day", View::day},
                                                             {"list", View::list},
                                                             {"tasks", View::tasks}}) {
        command(name, [this, view = view] { set_view(view); });
    }
    command("today", [this] {
        inside_ = false;
        go(dates::today());
    });
    command("goto", [this] {
        if (const auto day = pick_date(ui(), day_)) {
            inside_ = false;
            go(*day);
        }
    });
    command("new", [this] { new_event(); });
    command("new_task", [this] { new_task(); });
    command("edit", [this] { edit(); });
    command("delete", [this] { erase(); });
    command("duplicate", [this] { duplicate(); });
    command("done", [this] { mark_done(); });
    command("clean", [this] { clean(); });
    command("find", [this] { find(); });
    command("copy", [this] {
        std::string text;
        if (const auto now = current()) {
            const Item& item = *now->item;
            std::vector<std::string> lines{item.title, item.place, item.notes};
            if (now->start) {
                const std::string time =
                    now->start->time && !item.task ? dates::show(*now->start->time) + " " : "";
                lines[0] = dates::show(now->start->date) + " " + time + item.title;
            }
            std::erase(lines, "");
            text = str::join(lines, "\n");
        } else {
            text = as_text();
        }
        set_clip(text);
        message(_s("Copied"));
    });
    command("import", [this] { import(); });
    command("export", [this] {
        export_as(_s("Export"), {{".csv", "CSV"}, {".html", "HTML"}}, [&](const std::string& ext) {
            return ext == ".csv" ? csv_of(table()) : html_of(_s("Calendar"), table());
        });
    });
}

// ================================================================ forms
std::vector<Text> Calendar::categories() const {
    std::set<std::string> found;
    for (const auto& [number, item] : agenda().items) {
        if (!item->category.empty()) {
            found.insert(item->category);
        }
    }
    return wide_all({found.begin(), found.end()});
}

std::optional<Item> Calendar::event_form(const std::string& title, const Item& item) {
    Form::Items rules{{"", _s("no")},
                      {"FREQ=DAILY", _s("every day")},
                      {"FREQ=WEEKLY;BYDAY=MO,TU,WE,TH,FR", _s("on working days")},
                      {"FREQ=WEEKLY", _s("every week")},
                      {"FREQ=WEEKLY;INTERVAL=2", _s("every two weeks")},
                      {"FREQ=MONTHLY", _s("every month")},
                      {"FREQ=YEARLY", _s("every year")}};
    auto parts = parse_rule(item.rule);
    const auto until = When::parse(parts["UNTIL"]);
    std::string rule = without(item.rule, {"UNTIL"});
    if (parts["FREQ"] == "WEEKLY" && parts["BYDAY"] == kDayCodes[dates::weekday(item.start->date)]) {
        rule = without(rule, {"BYDAY"});
    }
    if (std::none_of(rules.begin(), rules.end(), [&](const auto& known) { return known.first == rule; })) {
        rules.emplace_back(rule, str::say("as in the file: %s", rule));
    }
    const Date first = item.start->date;
    const Date last = !item.end ? first : item.all_day() ? item.end->date + -1 : item.end->date;
    Form form(ui(), title, 70);
    form.edit("title", _s("&What:"), item.title)
        .date("day", _s("&Date:"), first, true)
        .edit("begins", _s("&Begins at (empty - all day):"),
              item.all_day() ? "" : dates::show(*item.start->time))
        .edit("ends", _s("&Ends at:"), item.all_day() || !item.end ? "" : dates::show(*item.end->time))
        .date("last", _s("&Last day:"), last != first ? std::optional(last) : std::nullopt)
        .choice("rule", _s("&Repeat:"), std::move(rules), rule)
        .date("until", _s("Repeat &until:"), until ? std::optional(until->date) : std::nullopt);
    alarm_field(form, item.alarm);
    form.edit("place", _s("&Place:"), item.place)
        .edit("category", _s("&Category:"), item.category, categories())
        .text("notes", _s("&Notes:"), item.notes, 4);
    form.verify([](const Form& typed) -> std::string {
        if (typed.trimmed("title").empty()) {
            return _s("What is it about?");
        }
        for (const char* name : {"begins", "ends"}) {
            if (!typed.trimmed(name).empty() && !dates::parse_time(typed[name])) {
                return str::say("This is not a time: %s", typed[name]);
            }
        }
        return typed.day("last") && *typed.day("last") < *typed.day("day")
                   ? _s("The last day is before the first one")
                   : "";
    });
    if (!form.run()) {
        return std::nullopt;
    }
    Item out = item;
    const Date day = *form.day("day");
    const Date until_day = form.day("last").value_or(day);
    const auto begins = dates::parse_time(form["begins"]);
    const auto ends = dates::parse_time(form["ends"]);
    if (!begins) {
        out.start = When{day};
        out.end = When{until_day + 1};
    } else {
        out.start = When{day, begins};
        const bool had_no_end = !item.all_day() && !item.end && until_day == day;
        out.end = ends         ? std::optional(When{until_day, ends})
                  : had_no_end ? std::nullopt
                               : std::optional(*out.start + 3600);
        if (out.end && *out.end < *out.start) {
            out.end = *out.end + kDaySeconds;
        }
    }
    out.title = form.trimmed("title");
    out.rule = form["rule"];
    if (const auto end_day = form.day("until"); end_day && !out.rule.empty()) {
        out.rule += ";UNTIL=" + When{*end_day}.text();
    }
    out.alarm = alarm_of(form);
    out.place = form.trimmed("place");
    out.category = form.trimmed("category");
    out.notes = str::trim_end(form["notes"]);
    return out;
}

std::optional<Item> Calendar::task_form(const std::string& title, const Item& item) {
    Form form(ui(), title, 66);
    form.edit("title", _s("&What:"), item.title)
        .date("day", _s("&Date:"), item.start ? std::optional(item.start->date) : std::nullopt)
        .choice("priority", _s("&Importance:"), {{"0", _s("usual")}, {"1", _s("high")}, {"9", _s("low")}},
                item.priority > 0 && item.priority < 5 ? "1"
                : item.priority > 5                    ? "9"
                                                       : "0");
    alarm_field(form, item.alarm);
    form.edit("category", _s("&Category:"), item.category, categories())
        .check("done", _s("D&one"), item.done)
        .text("notes", _s("&Notes:"), item.notes, 4);
    form.verify(
        [](const Form& typed) { return typed.trimmed("title").empty() ? _s("What is it about?") : ""; });
    if (!form.run()) {
        return std::nullopt;
    }
    Item out = item;
    const auto day = form.day("day");
    if (!day) {
        out.start.reset();
    } else if (!item.start || item.start->date != *day) {  // a task from another program may have a time
        out.start = When{*day};
    }
    out.title = form.trimmed("title");
    out.priority = static_cast<int>(str::to_int(form["priority"]));
    out.alarm = alarm_of(form);
    out.category = form.trimmed("category");
    out.notes = str::trim_end(form["notes"]);
    out.done = form.on("done");
    out.finished = out.done ? std::optional(item.finished.value_or(dates::now())) : std::nullopt;
    return out;
}

// ================================================================ events and tasks
void Calendar::new_event() {
    Item item;
    item.start = When{day_};
    item.end = When{day_ + 1};
    if (auto made = event_form(_s("New event"), item)) {
        go(made->start->date);
        add_item(std::move(*made));
    }
}

void Calendar::new_task() {
    Item item;
    item.task = true;
    if (view_ != View::list && view_ != View::tasks) {
        item.start = When{day_};
    }
    if (auto made = task_form(_s("New task"), item)) {
        add_item(std::move(*made));
    }
}

Calendar::Which Calendar::ask_which(const std::string& title, const Item& item) {
    if (item.rule.empty()) {
        return Which::all;
    }
    const int answer =
        ui().ask({wide(title),
                  say("\"%s\" is repeated. Which ones?", item.title),
                  {say("&Only this one"), say("This and &later"), say("&All"), say("&Cancel")}});
    return answer == 0 ? Which::one : answer == 1 ? Which::next : answer == 2 ? Which::all : Which::none;
}

bool Calendar::may_change(const Item& item) {
    if (item.birthday) {
        message(_s("Birthdays come from the contacts, change them there"));
    }
    return !item.birthday;
}

bool Calendar::step_inside() {
    inside_ = !walks() && !records(day_).empty();
    chosen_ = 0;
    return inside_;
}

// End a series before this one.
void Calendar::cut(int number, const Item& item, const When& start) {
    if (start == *item.start) {
        agenda().erase(number);
        return;
    }
    Item shorter = item;
    shorter.rule = without(item.rule, {"UNTIL", "COUNT"}) + ";UNTIL=" + When{start.date + -1}.text();
    agenda().set(number, std::move(shorter));
}

void Calendar::edit() {
    const auto now = current();
    if (!now) {
        if (!step_inside()) {
            new_event();
        }
        return;
    }
    const Item& item = *now->item;
    if (!may_change(item)) {
        return;
    }
    const auto replace = [&](Item made) {
        const Agenda::Edit edit(agenda());
        agenda().set(now->number, std::move(made));
    };
    if (item.task) {
        if (auto made = task_form(_s("Task"), item)) {
            replace(std::move(*made));
            select(now->number);
        }
        return;
    }
    const Which which = ask_which(_s("Event"), item);
    if (which == Which::none) {
        return;
    }
    if (which == Which::all) {
        if (auto made = event_form(_s("Event"), item)) {
            if (made->rule.empty()) {
                go(made->start->date);
            }
            replace(std::move(*made));
            select(now->number);
        }
        return;
    }
    Item part = item;
    part.start = now->start;
    part.end = item.end ? std::optional(*now->start + item.length()) : std::nullopt;
    part.rule = which == Which::one ? "" : item.rule;
    part.skip.clear();
    part.dates.clear();
    auto made = event_form(_s("Event"), part);
    if (!made) {
        return;
    }
    const Date day = made->start->date;
    int number = 0;
    {
        const Agenda::Edit edit(agenda());
        if (which == Which::one) {
            made->instead = now->start;
            made->rule.clear();
        } else {
            cut(now->number, item, *now->start);
            made->uid.clear();
        }
        number = agenda().add(std::move(*made));
    }
    go(day);
    select(number);
}

void Calendar::erase() {
    const auto now = current();
    if (!now) {
        if (step_inside()) {
            message(_s("Choose what to delete"));
        }
        return;
    }
    const Item& item = *now->item;
    if (!may_change(item)) {
        return;
    }
    const Which which = item.task ? Which::all : ask_which(_s("Delete"), item);
    if (which == Which::none) {
        return;
    }
    const std::map<int, ItemPtr> before = agenda().items;
    const Agenda::Edit edit(agenda());
    if (which == Which::one) {
        Item without_one = item;
        without_one.skip.push_back(*now->start);
        agenda().set(now->number, std::move(without_one));
    } else if (which == Which::next) {
        cut(now->number, item, *now->start);
    } else {
        agenda().erase(now->number);
    }
    for (const auto& [number, other] : before) {
        if (other->uid != item.uid || number == now->number) {
            continue;
        }
        if (which == Which::all && other->instead && !item.instead) {  // it stood for a day of this series
            agenda().erase(number);
        } else if (item.instead && !other->rule.empty()) {  // the day must not come back from the series
            Item series = *other;
            series.skip.push_back(*item.instead);
            agenda().set(number, std::move(series));
        }
    }
    message(str::say("Deleted: %s   Ctrl+Z - undo", item.title));
}

void Calendar::duplicate() {
    const auto now = current();
    if (!now || !may_change(*now->item)) {
        return;
    }
    Item like = *now->item;
    like.uid.clear();
    like.rule.clear();
    like.skip.clear();
    like.instead.reset();
    like.dates.clear();
    like.start = now->start;
    if (like.start && like.end) {
        like.end = *like.start + now->item->length();
    }
    auto made = like.task ? task_form(_s("New task"), like) : event_form(_s("New event"), like);
    if (made) {
        if (made->start) {
            go(made->start->date);
        }
        add_item(std::move(*made));
    }
}

void Calendar::mark_done() {
    const auto now = current();
    if (!now) {
        return;
    }
    if (!now->item->task) {
        message(_s("Only tasks can be done, events pass by themselves"));
        return;
    }
    Item item = *now->item;
    item.done = !item.done;
    item.finished = item.done ? std::optional(dates::now()) : std::nullopt;
    {
        const Agenda::Edit edit(agenda());
        agenda().set(now->number, std::move(item));
    }
    if (view_ != View::tasks) {
        select(now->number);
    }
}

void Calendar::clean() {
    std::vector<int> done;
    for (const auto& [number, item] : agenda().items) {
        if (item->task && item->done) {
            done.push_back(number);
        }
    }
    if (done.empty()) {
        message(_s("No tasks are done yet"));
    } else if (confirm(ui(), _s("Tasks"), str::say("Delete %d done task(s)?", done.size()))) {
        const Agenda::Edit edit(agenda());
        for (const int number : done) {
            agenda().erase(number);
        }
    }
}

void Calendar::find() {
    const auto typed = ui().prompt(say("Search"), say("&Find:"), wide(last_find_));
    if (!typed || typed->empty()) {
        return;
    }
    last_find_ = narrow(*typed);
    std::vector<std::pair<int, ItemPtr>> found;
    for (const auto& [number, item] : agenda().items) {
        for (const std::string& text : {item->title, item->place, item->notes, item->category}) {
            if (str::contains_same(text, last_find_)) {
                found.emplace_back(number, item);
                break;
            }
        }
    }
    if (found.empty()) {
        fail(str::say("Not found: %s", last_find_));
        return;
    }
    const auto day = [](const ItemPtr& item) { return item->start ? item->start->date : Date{9999, 12, 31}; };
    std::stable_sort(found.begin(), found.end(),
                     [&](const auto& a, const auto& b) { return day(a.second) > day(b.second); });
    std::vector<std::string> items;
    for (const auto& [number, item] : found) {
        const std::string place = item->place.empty() ? "" : " (" + item->place + ")";
        items.push_back(str::pad(item->start ? dates::show(item->start->date) : "", 10) + "  " + item->title +
                        place);
    }
    const auto i = choose_one(ui(), _s("Search"), items);
    if (!i) {
        return;
    }
    const auto& [number, item] = found[*i];
    if (item->task || !item->start) {
        set_view(View::tasks);
    } else {
        if (view_ == View::tasks) {
            set_view(View::month);
        }
        go(item->start->date);
    }
    select(number);
}

// ================================================================ import and export
void Calendar::import() {
    const auto file = ui().choose_file({say("Import into my calendar"), folder()});
    Agenda other;
    if (!file || !read(other, *file)) {
        return;
    }
    begin();
    std::set<std::pair<std::string, std::optional<When>>> mine;
    for (const auto& [number, item] : agenda().items) {
        mine.emplace(item->uid, item->instead);
    }
    int added = 0;
    {
        const Agenda::Edit edit(agenda());
        for (const auto& [number, item] : other.items) {
            if (!mine.contains({item->uid, item->instead})) {
                agenda().add(*item);
                ++added;
            }
        }
    }
    message(added > 0 ? str::say("Added to the calendar: %d", added)
                      : _s("Everything from this file is in the calendar already"));
}

std::vector<std::vector<std::string>> Calendar::table() const {
    std::vector<std::vector<std::string>> out{
        {_s("Date"), _s("Time"), _s("What"), _s("Place"), _s("Category"), _s("Notes")}};
    const auto put = [&](const std::string& day, const std::string& time, const Item& item) {
        out.push_back({day, time, item.title, item.place, item.category, item.notes});
    };
    if (view_ == View::tasks) {
        for (const Row& r : rows()) {
            put(r.start ? dates::show(r.start->date) : "", r.item->done ? _s("done") : "", *r.item);
        }
        return out;
    }
    Date first = day_;
    Date end = day_ + 1;
    if (view_ == View::month) {
        first.day = 1;
        end = dates::add_months(first, 1);
    } else if (view_ == View::week) {
        first = week().front();
        end = first + 7;
    } else if (view_ == View::list) {
        end = first + 366;
    }
    for (const auto& [day, entries] : found(first, end, true)) {
        for (const Agenda::Entry& e : entries) {
            std::string time;
            if (e.start.time && !e.item->task) {
                const long long length = e.item->length();
                time = dates::show(*e.start.time) +
                       (length > 0 ? "–" + dates::show(*(e.start + length).time) : "");
            }
            put(dates::show(day), time, *e.item);
        }
    }
    return out;
}

std::string Calendar::as_text() {
    std::vector<std::vector<std::string>> all = table();
    for (std::vector<std::string>& row : all) {
        row.pop_back();  // the notes
    }
    return month_name(day_.month) + " " + std::to_string(day_.year) + "\n" + framed(all);
}

// ================================================================ for the home screen
std::string long_date(const Date& day) {
    const std::string weekday = weekday_name(dates::weekday(day));
    return (dates::month_first() ? weekday : str::lower(weekday)) + ", " + month_day(day);
}

std::vector<TodayLine> today_lines(Office& office) {
    const DateTime now = dates::now();
    const auto own = own_agenda(office);
    const Agenda none;
    std::vector<TodayLine> out;
    for (const auto& [day, entries] :
         (own ? *own : none).between(now.date, now.date + 1, birthdays(office))) {
        for (const Agenda::Entry& e : entries) {
            const Item& item = *e.item;
            const bool timed = e.start.time.has_value();
            const bool is_past = timed && dates::add_seconds(e.start.at(), item.length()) < now;
            const std::string time = timed && e.start.date == day ? dates::show(*e.start.time) + "  " : "";
            out.push_back({time + item.title + (item.place.empty() ? "" : " (" + item.place + ")"),
                           item.birthday ? Hue::magenta
                           : is_past     ? Hue::gray
                                         : Hue::none});
        }
    }
    for (const auto& [number, item] : own ? own->tasks() : Agenda::Numbered()) {
        if (!item->done && item->start && item->start->date <= now.date) {
            out.push_back({"[ ] " + item->title, item->start->date < now.date ? Hue::red : Hue::yellow});
        }
    }
    if (out.empty()) {
        out.push_back({_s("Nothing is planned. F7 - calendar"), Hue::gray});
    }
    return out;
}

// Those whose time has come in the last minutes
std::vector<Reminder> due_reminders(Office& office) {
    constexpr long long kLate = 15 * 60;
    constexpr Time kMorning{9, 0, 0};  // for what has no time
    const auto own = own_agenda(office);
    if (!own) {
        return {};
    }
    const DateTime now = dates::now();
    long long ahead = 0;
    std::vector<std::pair<When, ItemPtr>> found;
    for (const auto& [number, item] : own->items) {
        ahead = std::max<long long>(ahead, item->alarm.value_or(0));
        if (item->task && !item->done && item->start) {
            found.emplace_back(*item->start, item);
        }
    }
    const Date end = dates::add_seconds(now, ahead * 60).date + 2;
    for (const auto& [day, entries] : own->between(now.date + -1, end)) {
        for (const Agenda::Entry& e : entries) {
            if (e.start.date == day) {
                found.emplace_back(e.start, e.item);
            }
        }
    }
    std::vector<Reminder> out;
    for (const auto& [start, item] : found) {
        if (!item->alarm) {
            continue;
        }
        const DateTime at = start.at(kMorning);
        const DateTime from = dates::add_seconds(at, -*item->alarm * 60LL);
        if (from <= now && now < std::max(dates::add_seconds(from, kLate), at)) {
            std::string text =
                item->title + "\n" + dates::show(at.date) + (start.time ? " " + dates::show(at.time) : "");
            text += item->place.empty() ? "" : "\n" + item->place;
            out.push_back({item->uid + " " + start.text(), text});
        }
    }
    return out;
}

}  // namespace dornix
