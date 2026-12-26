#include "calendar.h"

#include <algorithm>

#include "contacts.h"

namespace dornix {
namespace {

using dates::Date;
using dates::DateTime;
using dates::Time;

constexpr const char* kViews[] = {"month", "week", "day", "list", "tasks"};

bool is_weekend(const Date& d) {
    return dates::weekday(d) >= 5;
}

std::string day_title(const Date& d) {
    return weekday_name(dates::weekday(d)) + ", " + dates::show(d);
}

// A record of a day in one line
std::string line_of(const Item& item, const std::optional<When>& start, const Date& day) {
    if (item.task) {
        return (item.done ? "[x] " : "[ ] ") + item.title;
    }
    return (start && start->time && start->date == day ? dates::show(*start->time) + " " : "") + item.title;
}

std::string with_place(const std::string& text, const Item& item, const char* space = " ") {
    return item.place.empty() ? text : text + space + "(" + item.place + ")";
}

}  // namespace

Calendar::Calendar(Office& office) : PersonalApp(office, kAbout) {
    for (const auto& [key, name] :
         std::initializer_list<std::pair<const char*, const char*>>{{"F4", "edit"},
                                                                    {"F5", "today"},
                                                                    {"F6", "new_task"},
                                                                    {"F8", "delete"},
                                                                    {"F9", "new"},
                                                                    {"Ins", "new"},
                                                                    {"Del", "delete"},
                                                                    {"C-d", "duplicate"},
                                                                    {"C-g", "goto"}}) {
        bind(key, name);
    }
    add_commands();
    ready();
}

std::vector<FunctionKey> Calendar::function_keys() const {
    return {{"1", N_("Help"), "help"},   {"2", N_("Save"), "save"},     {"3", N_("Open"), "open"},
            {"4", N_("Edit"), "edit"},   {"5", N_("Today"), "today"},   {"6", N_("Task"), "new_task"},
            {"7", N_("Search"), "find"}, {"8", N_("Delete"), "delete"}, {"9", N_("Event"), "new"},
            {"10", N_("Menu"), "menu"}};
}

std::vector<MenuRows> Calendar::menus() const {
    MenuRows view{N_("&View"),
                  {{N_("Mo&nth"), "", "month"},
                   {N_("&Week"), "", "week"},
                   {N_("&Day"), "", "day"},
                   {N_("What is a&head"), "", "list"},
                   {N_("Tas&ks"), "", "tasks"},
                   {}}};
    const std::vector<MenuRow> common = view_rows();
    view.rows.insert(view.rows.end(), common.begin(), common.end());
    return {{N_("&File"),
             {{N_("&Open another calendar..."), "F3", "open"},
              {N_("&Import into my calendar..."), "", "import"},
              {N_("Save &as..."), "S-F2", "save_as"},
              {N_("Encr&ypt with password..."), "", "password"},
              {N_("&Where my calendar is kept..."), "", "place"},
              {},
              {N_("&Export the list to CSV, HTML..."), "", "export"},
              {N_("&Print..."), "C-p", "print"},
              {},
              {N_("&Close window"), "C-w", "close"},
              {N_("E&xit"), "M-x", "quit"}}},
            {N_("&Edit"),
             {{N_("New &event..."), "F9", "new"},
              {N_("New &task..."), "F6", "new_task"},
              {},
              {N_("E&dit..."), "F4", "edit"},
              {N_("Dupl&icate"), "C-d", "duplicate"},
              {N_("De&lete"), "F8", "delete"},
              {N_("Task is do&ne"), "", "done"},
              {},
              {N_("&Undo"), "C-z", "undo"},
              {N_("&Redo"), "C-y", "redo"},
              {},
              {N_("&Copy as text"), "C-c", "copy"},
              {N_("Delete tasks that are done"), "", "clean"}}},
            {N_("&Search"),
             {{N_("&Find..."), "F7", "find"},
              {N_("&Today"), "F5", "today"},
              {N_("&Go to date..."), "C-g", "goto"}}},
            std::move(view),
            window_menu(),
            help_menu()};
}

bool Calendar::is_checked(const std::string& command) const {
    return command == kViews[static_cast<size_t>(view_)];
}

// ================================================================ data
Agenda::Days Calendar::found(const Date& lo, const Date& hi, bool tasks) const {
    Agenda::Days out = agenda().between(lo, hi, is_own(doc()) ? birthdays(office_) : Agenda::Numbered());
    if (tasks) {
        for (const auto& [number, item] : agenda().items) {
            if (item->task && item->start && lo <= item->start->date && item->start->date < hi) {
                out[item->start->date].push_back({*item->start, number, item});
            }
        }
    }
    return out;
}

// Of a day; tasks with this date come last.
std::vector<Calendar::Row> Calendar::records(const Date& day) const {
    std::vector<Row> out;
    for (const auto& [d, entries] : found(day, day + 1, true)) {
        for (const Agenda::Entry& e : entries) {
            out.push_back({d, e.number, e.item, e.start});
        }
    }
    return out;
}

std::vector<Calendar::Row> Calendar::rows() const {
    constexpr size_t kMost = 500;
    std::vector<Row> out;
    if (view_ == View::tasks) {
        for (const auto& [number, item] : agenda().tasks()) {
            out.push_back({item->start ? item->start->date : Date(), number, item, item->start});
        }
    } else if (view_ == View::list) {
        for (const auto& [day, entries] : found(day_, day_ + 366, true)) {
            for (const Agenda::Entry& e : entries) {
                if ((e.start.date == day || day == day_) && out.size() < kMost) {  // several days: only once
                    out.push_back({day, e.number, e.item, e.start});
                }
            }
        }
    } else {
        out = records(day_);
    }
    return out;
}

bool Calendar::walks() const {
    return inside_ || (view_ != View::month && view_ != View::week);
}

std::optional<Calendar::Row> Calendar::current() const {
    if (!walks()) {
        return std::nullopt;
    }
    const std::vector<Row> all = rows();
    return all.empty() ? std::nullopt : std::optional(all[std::min(chosen_, all.size() - 1)]);
}

std::vector<Date> Calendar::week() const {
    const Date first = day_ + -((dates::weekday(day_) - first_weekday() + 7) % 7);
    std::vector<Date> out;
    for (int i = 0; i < 7; ++i) {
        out.push_back(first + i);
    }
    return out;
}

// ================================================================ drawing
Style Calendar::item_style(const Item& item, Role base) const {
    Hue hue = Hue::none;
    if (item.birthday) {
        hue = Hue::magenta;
    } else if (item.done) {
        hue = Hue::gray;
    } else if (item.task) {
        hue = item.start && item.start->date < dates::today() ? Hue::red : Hue::yellow;
    } else if (!item.category.empty()) {
        constexpr Hue kHues[] = {Hue::green, Hue::cyan, Hue::blue, Hue::magenta, Hue::yellow};
        size_t sum = 0;
        for (const char32_t ch : wide(str::lower(item.category))) {
            sum += ch;
        }
        hue = kHues[sum % std::size(kHues)];
    } else if (item.all_day()) {
        hue = Hue::cyan;
    }
    return mix(palette(), hue, Hue::none, base);
}

Style Calendar::day_style(const Date& day, Role base) const {
    return day == dates::today() ? style(Role::status_acc)
           : is_weekend(day)     ? mix(palette(), Hue::red, Hue::none, base)
                                 : palette().syntax(Syntax::tag, base == Role::curline);
}

std::optional<Screen::Place> Calendar::draw_body(const Ui::Box& box) {
    for (int i = 0; i < box.height; ++i) {
        ui().screen().fill(box.row + i, 0, box.width, style(Role::text));
    }
    zones_.clear();
    draw_tabs(box.row, box.width);
    const Ui::Box rest{box.row + 1, 0, box.height - 1, box.width};
    switch (view_) {
        case View::month:
            draw_month_view(rest);
            break;
        case View::week:
            draw_week_view(rest);
            break;
        case View::day:
            draw_day_view(rest);
            break;
        case View::list:
            draw_list_view(rest);
            break;
        case View::tasks:
            draw_tasks_view(rest);
            break;
    }
    return std::nullopt;
}

void Calendar::draw_tabs(int row, int width) {
    ui().screen().fill(row, 0, width, style(Role::tabs));
    int col = 1;
    const std::string names[] = {_s("Month"), _s("Week"), _s("Day"), _s("Ahead"), _s("Tasks")};
    for (size_t i = 0; i < std::size(names); ++i) {
        const std::string text = " " + std::to_string(i + 1) + " " + names[i] + " ";
        zones_.push_back({Zone::view, row, col, col + str::width(text), {}, i});
        col += put(ui(), row, col, text,
                   style(i == static_cast<size_t>(view_) ? Role::tab_active : Role::tabs)) +
               1;
    }
    std::string title;
    if (view_ == View::month || view_ == View::list) {
        title = month_name(day_.month) + " " + std::to_string(day_.year);
    } else if (view_ == View::week) {
        const Date first = week().front();
        title = str::say("Week %d", dates::iso_week(first).week);
        const std::string whole = title + ", " + dates::show(first) + " – " + dates::show(first + 6);
        title = col + str::width(whole) + 2 < width ? whole : title;
    } else if (view_ == View::day) {
        title = day_title(day_);
    } else {
        const Agenda::Numbered tasks = agenda().tasks();
        title = str::say("Left to do: %d", std::count_if(tasks.begin(), tasks.end(),
                                                         [](const auto& t) { return !t.second->done; }));
    }
    if (const int size = str::width(title); col + size + 2 < width) {
        put(ui(), row, width - size - 2, title, style(Role::tab_mod));
    }
}

void Calendar::draw_month_view(const Ui::Box& box) {
    Screen& screen = ui().screen();
    const Date now = dates::today();
    const int side = box.width >= 100 ? std::min(44, box.width / 3) : 0;  // the records of the day are there
    const int grid = box.width - side;
    Date first{day_.year, day_.month, 1};
    first = first + -((dates::weekday(first) - first_weekday() + 7) % 7);
    const int weeks = (first + 35).month == day_.month ? 6 : 5;
    const int panel = side > 0 ? 0 : std::max(4, std::min(7, box.height - 1 - weeks * 2 - 1));
    const int height = std::max(1, (box.height - 1 - panel) / weeks);
    const int width = grid / 7;
    for (int i = 0; i < 7; ++i) {
        const Date d = first + i;
        const int weekday = dates::weekday(d);
        put(ui(), box.row, i * width + 1, width > 12 ? weekday_name(weekday) : weekday_short(weekday),
            is_weekend(d) ? mix(palette(), Hue::red) : palette().syntax(Syntax::tag, false), width - 1);
    }
    const Agenda::Days all = found(first, first + 7L * weeks, true);
    for (int i = 0; i < weeks * 7; ++i) {
        const Date d = first + i;
        const int row = box.row + 1 + i / 7 * height;
        const int col = i % 7 * width;
        const bool here = d == day_;
        const Role base = here ? Role::curline : Role::text;
        for (int k = 0; k < height && row + k < box.row + box.height; ++k) {
            screen.fill(row + k, col, width - 1, style(base));
            screen.put(row + k, col + width - 1, U"│", style(Role::eof));
            zones_.push_back({Zone::date, row + k, col, col + width, d, 0});
        }
        const auto on_day = all.find(d);
        const std::vector<Agenda::Entry> items =
            on_day == all.end() ? std::vector<Agenda::Entry>() : on_day->second;
        const Style number = here && !inside_                    ? style(Role::list_sel)
                             : d.month == day_.month || d == now ? day_style(d, base)
                                                                 : mix(palette(), Hue::gray, Hue::none, base);
        put(ui(), row, col + 1, str::format("%2d", d.day), number);
        if (height < 3) {  // no room for names: how many there are
            for (int k = 0; k < std::min<int>(width - 5, static_cast<int>(items.size())); ++k) {
                put(ui(), row, col + 4 + k, "●", item_style(*items[static_cast<size_t>(k)].item, base));
            }
            if (height == 2 && !items.empty()) {
                put(ui(), row + 1, col + 1, str::clip(line_of(*items[0].item, items[0].start, d), width - 2),
                    item_style(*items[0].item, base));
            }
            continue;
        }
        for (int k = 0; k < std::min<int>(height - 1, static_cast<int>(items.size())); ++k) {
            const Agenda::Entry& e = items[static_cast<size_t>(k)];
            const bool is_more = k == height - 2 && std::ssize(items) > height - 1;
            const std::string text =
                is_more ? "+" + std::to_string(std::ssize(items) - k) : line_of(*e.item, e.start, d);
            put(ui(), row + 1 + k, col + 1, str::clip(text, width - 2), item_style(*e.item, base));
        }
    }
    if (side > 0) {
        draw_panel({box.row, grid, box.height, side});
    } else {
        const int top = box.row + 1 + weeks * height;
        draw_panel({top, 0, box.row + box.height - top, box.width});
    }
}

// The records of the chosen day
void Calendar::draw_panel(const Ui::Box& box) {
    if (box.height < 3) {
        return;
    }
    draw_box(box, weekday_name(dates::weekday(day_)) + ", " + month_day(day_), inside_);
    const std::vector<Row> all = records(day_);
    if (all.empty()) {
        inside_ = false;
        put(ui(), box.row + 1, box.col + 2, _s("Free. Just type: 14:30 Dentist"), style(Role::special),
            box.width - 4);
        return;
    }
    chosen_ = std::min(chosen_, all.size() - 1);
    const Index room = box.height - 2;
    const Index count = std::ssize(all);
    const Index chosen = static_cast<Index>(chosen_);
    const Index top = inside_ ? std::max<Index>(0, std::min(chosen - room + 1, count - room)) : 0;
    for (Index i = top; i < std::min(top + room, count); ++i) {
        const Row& r = all[static_cast<size_t>(i)];
        const bool here = inside_ && i == chosen;
        const int row = box.row + 1 + static_cast<int>(i - top);
        const Style look = here ? style(Role::list_sel) : item_style(*r.item);
        std::string text = with_place(line_of(*r.item, r.start, day_), *r.item);
        if (!here && i == top + room - 1 && i + 1 < count) {
            text = str::say("and %d more...", count - i);
        }
        ui().screen().fill(row, box.col + 1, box.width - 2, here ? look : style(Role::text));
        put(ui(), row, box.col + 2, str::clip(text, box.width - 4), look);
        zones_.push_back(
            {Zone::row, row, box.col + 1, box.col + box.width - 1, day_, static_cast<size_t>(i)});
    }
}

void Calendar::draw_week_view(const Ui::Box& box) {
    Screen& screen = ui().screen();
    const std::vector<Date> days = week();
    const Agenda::Days all = found(days.front(), days.back() + 1, true);
    const int step = box.width / 7;
    const int end = box.row + box.height;
    for (int i = 0; i < 7; ++i) {
        const Date& d = days[static_cast<size_t>(i)];
        const int col = i * step;
        const int width = i < 6 ? step - 1 : box.width - col;
        const bool here = d == day_;
        const Role base = here ? Role::curline : Role::text;
        for (int row = box.row; row < end; ++row) {
            screen.fill(row, col, width, style(base));
            if (i < 6) {
                screen.put(row, col + width, U"│", style(Role::eof));
            }
            zones_.push_back({Zone::date, row, col, i < 6 ? col + step : box.width, d, 0});
        }
        const auto on_day = all.find(d);
        const std::vector<Agenda::Entry> items =
            on_day == all.end() ? std::vector<Agenda::Entry>() : on_day->second;
        if (here) {
            chosen_ = std::min(chosen_, items.empty() ? 0 : items.size() - 1);
            inside_ = inside_ && !items.empty();
        }
        const int weekday = dates::weekday(d);
        put(ui(), box.row, col + 1,
            (step > 14 ? weekday_name(weekday) : weekday_short(weekday)) + " " + std::to_string(d.day),
            here && !inside_ ? style(Role::list_sel) : day_style(d, base), width - 1);
        int row = box.row + 2;
        for (size_t k = 0; k < items.size(); ++k) {
            if (row >= end) {
                put(ui(), end - 1, col + 1, "…", style(Role::special));
                break;
            }
            const Agenda::Entry& e = items[k];
            const bool chosen = here && inside_ && k == chosen_;
            const Style look = chosen ? style(Role::list_sel) : item_style(*e.item, base);
            std::vector<std::string> lines = str::wrap(line_of(*e.item, e.start, d), std::max(4, width - 2));
            lines.resize(std::clamp<size_t>(lines.size(), 1, width > 12 ? 4 : 3));
            for (const std::string& line : lines) {
                if (row < end) {
                    screen.fill(row, col, width, chosen ? look : style(base));
                    put(ui(), row, col + 1, line, look, width - 1);
                    zones_.push_back({Zone::of_day, row++, col, col + width, d, k});
                }
            }
            row += box.height > 14 ? 1 : 0;
        }
    }
}

// Hours down the screen; what lasts for whole days is above them.
void Calendar::draw_day_view(const Ui::Box& box) {
    Screen& screen = ui().screen();
    const std::vector<Row> all = records(day_);
    chosen_ = std::min(chosen_, all.empty() ? 0 : all.size() - 1);
    int row = box.row;
    std::vector<size_t> timed;
    for (size_t i = 0; i < all.size(); ++i) {
        const Row& r = all[i];
        if (r.start->time && !r.item->task && r.start->date == day_) {
            timed.push_back(i);
        } else if (row < box.row + box.height / 2) {
            const bool here = i == chosen_;
            const Style look = here ? style(Role::list_sel) : item_style(*r.item);
            screen.fill(row, 0, box.width, here ? look : style(Role::text));
            put(ui(), row, 8, line_of(*r.item, r.start, day_), look, box.width - 9);
            zones_.push_back({Zone::row, row++, 0, box.width, day_, i});
        }
    }
    struct Hour {
        std::optional<int> hour;  // written on the left
        std::optional<size_t> index;
        int at;
    };
    std::vector<Hour> lines;
    int earliest = 8;
    Index wanted = 0;
    for (int hour = 0; hour < 24; ++hour) {
        bool is_first = true;
        for (const size_t i : timed) {
            if (all[i].start->time->hour == hour) {
                earliest = std::min(earliest, hour);
                wanted = i == chosen_ ? std::ssize(lines) : wanted;
                lines.push_back({is_first ? std::optional(hour) : std::nullopt, i, hour});
                is_first = false;
            }
        }
        if (is_first) {
            lines.push_back({hour, std::nullopt, hour});
        }
    }
    const Index first =
        std::find_if(lines.begin(), lines.end(), [&](const Hour& line) { return line.hour == earliest; }) -
        lines.begin();
    const Index room = box.row + box.height - row;
    const Index top =
        std::max<Index>(0, std::min(std::max(first, wanted - room + 1), std::ssize(lines) - room));
    const DateTime now = dates::now();
    for (Index k = 0; k < room && top + k < std::ssize(lines); ++k, ++row) {
        const auto& [hour, index, at] = lines[static_cast<size_t>(top + k)];
        if (hour) {
            const bool is_now = day_ == now.date && *hour == now.time.hour;
            put(ui(), row, 1, str::format("%02d:00", *hour),
                style(is_now ? Role::linenum_cur : Role::linenum));
        }
        screen.put(row, 7, U"│", style(Role::eof));
        if (!index) {
            const DateTime t{day_, {at, 0, 0}};
            for (const size_t i : timed) {  // does something go on at this time?
                const DateTime begins = all[i].start->at();
                if (begins < t && t < dates::add_seconds(begins, all[i].item->length())) {
                    put(ui(), row, 8, "┆", item_style(*all[i].item));
                    break;
                }
            }
            continue;
        }
        const Row& r = all[*index];
        const bool here = *index == chosen_;
        const Style look = here ? style(Role::list_sel) : item_style(*r.item);
        const When end = *r.start + r.item->length();
        const std::string time =
            dates::show(*r.start->time) + (end > *r.start ? "–" + dates::show(*end.time) : "");
        if (here) {
            screen.fill(row, 8, box.width - 8, look);
        }
        put(ui(), row, 8, with_place(" " + time + "  " + r.item->title, *r.item, "  "), look, box.width - 9);
        zones_.push_back({Zone::row, row, 0, box.width, day_, *index});
    }
}

void Calendar::draw_empty(const Ui::Box& box, const std::string& text) {
    int row = box.row + 1;
    for (const std::string& line : str::wrap(text, box.width - 6)) {
        put(ui(), row++, 3, line, style(Role::special));
    }
}

void Calendar::draw_list_view(const Ui::Box& box) {
    const std::vector<Row> all = rows();
    std::vector<TextLine> lines;
    for (size_t i = 0; i < all.size(); ++i) {
        const Row& r = all[i];
        if (i == 0 || r.day != all[i - 1].day) {
            if (i > 0) {
                lines.push_back({"", std::nullopt, {}});
            }
            lines.push_back({day_title(r.day), std::nullopt, day_style(r.day)});
        }
        lines.push_back(
            {with_place(line_of(*r.item, r.start, r.day), *r.item, "  "), i, item_style(*r.item)});
    }
    if (all.empty()) {
        draw_empty(box, _s("Nothing is planned for a year ahead. F9 - a new event."));
    } else {
        draw_lines(lines, box);
    }
}

void Calendar::draw_tasks_view(const Ui::Box& box) {
    const std::vector<Row> all = rows();
    const Date now = dates::today();
    std::vector<TextLine> lines;
    std::string last;
    for (size_t i = 0; i < all.size(); ++i) {
        const Item& item = *all[i].item;
        const std::string head = item.done                 ? _s("Done")
                                 : !item.start             ? _s("No date")
                                 : item.start->date < now  ? _s("Overdue")
                                 : item.start->date == now ? _s("Today")
                                                           : _s("Later");
        if (head != last) {
            if (i > 0) {
                lines.push_back({"", std::nullopt, {}});
            }
            lines.push_back({head, std::nullopt, palette().syntax(Syntax::tag, false)});
            last = head;
        }
        std::string text = std::string(item.done ? "[x] " : "[ ] ") +
                           (item.priority > 0 && item.priority < 5 ? "! " : "") + item.title;
        if (item.start && item.start->date != now) {
            text += "  · " + dates::show(item.start->date);
        }
        lines.push_back({text, i, item_style(item)});
    }
    if (all.empty()) {
        draw_empty(box, _s("No tasks. F6 - a new one, Space - done."));
    } else {
        draw_lines(lines, box);
    }
}

void Calendar::draw_lines(const std::vector<TextLine>& lines, const Ui::Box& box) {
    const Index count = std::ssize(lines);
    chosen_ = std::min(chosen_, rows().size() - 1);
    const Index at =
        std::find_if(lines.begin(), lines.end(), [&](const TextLine& line) { return line.row == chosen_; }) -
        lines.begin();
    top_ = std::max(at - box.height + 1, std::min(top_, std::max<Index>(0, at - 1)));
    top_ = std::max<Index>(0, std::min(top_, count - box.height));
    for (int k = 0; k < box.height && top_ + k < count; ++k) {
        const TextLine& line = lines[static_cast<size_t>(top_ + k)];
        const int row = box.row + k;
        if (!line.row) {
            put(ui(), row, 2, line.text, line.style);
            continue;
        }
        const Style look = line.row == chosen_ ? style(Role::list_sel) : line.style;
        if (line.row == chosen_) {
            ui().screen().fill(row, 0, box.width, look);
        }
        put(ui(), row, 5, str::clip(line.text, box.width - 6), look);
        zones_.push_back({Zone::row, row, 0, box.width, day_, *line.row});
    }
    if (count > box.height) {
        ui().draw_scrollbar(box.row, box.width - 1, box.height, top_, count);
    }
}

std::vector<App::Part> Calendar::status_parts() const {
    if (!has_doc()) {
        return {};
    }
    std::vector<Part> out;
    if (const auto now = current()) {
        if (!now->item->rule.empty()) {
            out.push_back({U" ↻ ", Role::status});
        }
        if (now->item->alarm) {
            out.push_back({U" ♪ ", Role::status});
        }
    }
    out.push_back({wide(" " + dates::show(day_) + " "), Role::status_hi});
    return out;
}

// ================================================================ keys
void Calendar::set_view(View view) {
    view_ = view;
    inside_ = false;
    chosen_ = 0;
    top_ = 0;
}

void Calendar::go(const Date& day) {
    if (dates::is_valid(day) && day.year > 1 && day.year < 9998) {
        day_ = day;
        chosen_ = 0;
    }
}

bool Calendar::on_key(const Event& event) {
    if (!has_doc()) {
        return false;
    }
    if (event.kind == Event::Kind::paste) {
        quick(str::replace(str::trim(narrow(event.text)), "\n", " "));
        return true;
    }
    const std::string& key = event.key;
    const bool by_rows = walks();
    if (key == "Up" || key == "Down") {
        const int step = key == "Down" ? 1 : -1;
        if (!by_rows) {
            go(day_ + 7L * step);
        } else if (inside_ && step < 0 && chosen_ == 0) {
            inside_ = false;
        } else {
            const Index last = std::max<Index>(0, std::ssize(rows()) - 1);
            chosen_ = static_cast<size_t>(std::clamp<Index>(static_cast<Index>(chosen_) + step, 0, last));
        }
    } else if (key == "Left" || key == "Right") {
        if (view_ != View::tasks) {
            inside_ = false;
            go(day_ + (key == "Right" ? 1 : -1));
        }
    } else if (key == "PgUp" || key == "PgDn") {
        const int step = key == "PgDn" ? 1 : -1;
        if (view_ == View::tasks) {
            const Index last = std::max<Index>(0, std::ssize(rows()) - 1);
            chosen_ =
                static_cast<size_t>(std::clamp<Index>(static_cast<Index>(chosen_) + 10 * step, 0, last));
        } else {
            go(view_ == View::month || view_ == View::list ? dates::add_months(day_, step)
                                                           : day_ + step * (view_ == View::week ? 7 : 1));
        }
    } else if (key == "Home") {
        execute("today");
    } else if (key == "End" && view_ != View::month && view_ != View::week) {
        chosen_ = static_cast<size_t>(std::max<Index>(0, std::ssize(rows()) - 1));
    } else if (key == "Tab" && (view_ == View::month || view_ == View::week)) {
        inside_ = !inside_ && !records(day_).empty();
        chosen_ = 0;
    } else if (key == "Esc") {
        inside_ = false;
    } else if (key == "Enter") {
        if (current()) {
            edit();
        } else if (by_rows || !step_inside()) {
            new_event();
        }
    } else if (event.character == U' ' && current()) {
        mark_done();
    } else if (event.character >= U'1' && event.character <= U'5') {
        choose_view(event.character);
    } else if (event.character > U' ') {
        ask_quick(Text(1, event.character));
    } else {
        return false;
    }
    return true;
}

// 1-5 switch the view; "14:30 Dentist" begins with a digit too, so look at the next key.
void Calendar::choose_view(char32_t digit) {
    const auto next = ui().read(std::chrono::milliseconds(350));
    if (next && next->kind == Event::Kind::key &&
        ((next->character >= U'0' && next->character <= U'9') || next->character == U':' ||
         next->character == U'.')) {
        ask_quick({digit, next->character});
        return;
    }
    set_view(static_cast<View>(digit - U'1'));
    if (next) {
        dispatch(*next);
    }
}

// One line is enough: "14:30-15:30 Dentist".
void Calendar::ask_quick(const Text& typed) {
    const bool is_task = view_ == View::tasks;
    Form form(ui(), is_task ? _s("New task") : month_day(day_));
    form.edit("text", is_task ? _s("&Task:") : _s("&Time and text:"), narrow(typed)).keep();
    if (form.run()) {
        quick(form.trimmed("text"));
    }
}

void Calendar::quick(const std::string& text) {
    if (text.empty()) {
        return;
    }
    Item item;
    item.title = text;
    if (view_ == View::tasks) {
        item.task = true;
        add_item(std::move(item));
        return;
    }
    item.start = When{day_};
    item.end = When{day_ + 1};
    // a time and maybe another one in front
    size_t at = text.find_first_not_of("0123456789:.");
    const auto begins = at == text.npos || text.find_first_of(":.") >= at
                            ? std::nullopt
                            : dates::parse_time(text.substr(0, at));
    if (begins) {
        std::string rest = str::trim(text.substr(at));
        std::optional<Time> ends;
        for (const char* dash : {"-", "–", "—"}) {
            if (rest.starts_with(dash)) {
                const std::string after = str::trim(rest.substr(std::string_view(dash).size()));
                at = std::min(after.size(), after.find_first_not_of("0123456789:."));
                ends = after.find_first_of(":.") < at ? dates::parse_time(after.substr(0, at)) : std::nullopt;
                rest = ends ? str::trim(after.substr(at)) : after;
                break;
            }
        }
        if (!rest.empty()) {
            item.title = rest;
            item.start = When{day_, begins};
            item.end = ends ? When{day_, ends} : *item.start + 3600;
            if (*item.end < *item.start) {
                item.end = *item.end + kDaySeconds;
            }
        }
    }
    add_item(std::move(item));
}

void Calendar::add_item(Item item) {
    const std::string title = item.title;
    int number = 0;
    {
        const Agenda::Edit edit(agenda());
        number = agenda().add(std::move(item));
    }
    select(number);
    message(str::say("Added: %s", title));
}

void Calendar::select(int number) {
    inside_ = view_ == View::month || view_ == View::week;
    const std::vector<Row> all = rows();
    const auto found = std::find_if(all.begin(), all.end(), [&](const Row& r) { return r.number == number; });
    if (found == all.end()) {
        inside_ = false;
    } else {
        chosen_ = static_cast<size_t>(found - all.begin());
    }
}

void Calendar::on_mouse(const Mouse& mouse) {
    if (!has_doc()) {
        return;
    }
    if (mouse.action == Mouse::Action::wheel_up || mouse.action == Mouse::Action::wheel_down) {
        const bool down = mouse.action == Mouse::Action::wheel_down;
        const bool by_pages = view_ == View::month || view_ == View::week;
        Event event;
        event.key = by_pages ? (down ? "PgDn" : "PgUp") : (down ? "Down" : "Up");
        on_key(event);
    } else if (mouse.action == Mouse::Action::press && mouse.button == 1) {
        click(mouse);
    }
}

void Calendar::click(const Mouse& mouse) {
    const auto found = std::find_if(zones_.rbegin(), zones_.rend(), [&](const Zone& zone) {
        return zone.line == mouse.row && zone.begin <= mouse.col && mouse.col < zone.end;
    });
    if (found == zones_.rend()) {
        return;
    }
    const Zone zone = *found;
    if (zone.what == Zone::view) {
        set_view(static_cast<View>(zone.index));
    } else if (zone.what == Zone::date) {
        const bool again = zone.day == day_ && !inside_;
        inside_ = false;
        go(zone.day);
        if (again && records(day_).empty()) {
            new_event();
        }
    } else if (zone.what == Zone::of_day) {
        const bool may_open = inside_ && zone.day == day_;
        const size_t before = chosen_;
        go(zone.day);
        chosen_ = before;
        hit(zone.index, may_open);
    } else {
        hit(zone.index, walks());
    }
}

void Calendar::hit(size_t index, bool may_open) {
    const bool same = chosen_ == index && may_open;
    chosen_ = index;
    inside_ = view_ == View::month || view_ == View::week;
    if (same) {
        draw();
        edit();
    }
}

}  // namespace dornix
