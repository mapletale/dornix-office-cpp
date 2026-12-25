#include "home.h"

#include <algorithm>
#include <array>

#include "dates.h"
#include "i18n.h"
#include "open_up.h"
#include "paths.h"
#include "reminders.h"
#include "templates.h"

namespace dornix {
namespace {

constexpr int kColumns = 3;  // of tiles
constexpr const char* kCurrencies[] = {"₽", "€", "$", "£", "₴", "₸", "Br", "₾", "֏", "₺", "¥", "CHF", "zł"};

// By the name only: the list is drawn often, and a file may be on a slow disk.
const char* program_of(const std::filesystem::path& file) {
    const std::string ext = ext_of(file);
    if (ext == ".fb2" || ext == ".epub") {
        return "read_book";
    }
    switch (formats::program_by_name(ext)) {
        case formats::Program::sheets: return "sheets";
        case formats::Program::base: return "base";
        case formats::Program::slides: return "slides";
        case formats::Program::calendar: return "calendar";
        case formats::Program::contacts: return "contacts";
        default: return "writer";
    }
}

}  // namespace

Home::Home(Office& office) : App(office) {
    for (const ProgramInfo& info : all_programs()) {
        command(std::string("p_") + info.name, [this, name = info.name] { office_.start(name, *this); });
        bind(info.key, std::string("p_") + info.name);
    }
    command("templates", [this] { choose_template(*this); });
    command("read_book", [this] {
        if (const auto file = ui().choose_file({say("Open book"), paths::current_folder()})) {
            office_.read_book(*file);
        }
    });
    command("window_list", [this] { open_windows(); });
    command("decimal", [this] {
        const std::string& now = office_.options.decimal;
        choose_option(_s("Decimal point or comma"),
                      {_s("As usual in the language of the interface"), "1234.56", "1234,56"},
                      now == "." ? 1 : now == "," ? 2 : 0, [this](size_t i) {
                          office_.options.decimal = i == 1 ? "." : i == 2 ? "," : "";
                      });
    });
    command("currency", [this] {
        std::vector<std::string> labels{_s("As usual in the language of the interface")};
        size_t now = 0;
        for (const char* symbol : kCurrencies) {
            now = office_.options.currency == symbol ? labels.size() : now;
            labels.emplace_back(symbol);
        }
        choose_option(_s("Currency"), labels, now,
                      [this](size_t i) { office_.options.currency = i == 0 ? "" : kCurrencies[i - 1]; });
    });
    command("first_day", [this] {
        constexpr std::array kDays{0, 6, 5};
        const auto now = std::find(kDays.begin(), kDays.end(), office_.options.first_weekday);
        choose_option(_s("First day of the week"), {_s("Monday"), _s("Sunday"), _s("Saturday")},
                      now == kDays.end() ? 0 : static_cast<size_t>(now - kDays.begin()),
                      [this, kDays](size_t i) { office_.options.first_weekday = kDays[i]; });
    });
    command("toggle_reminders", [this] {
        office_.options.reminders = !office_.options.reminders;
        office_.save_options();
    });
    for (const auto& [key, name] : {std::pair("F9", "templates"), {"C-n", "templates"}, {"C-w", "exit_office"},
                                    {"M-x", "exit_office"}, {"C-q", "exit_office"}, {"S-F10", "exit_office"},
                                    {"C-f", "recent"}, {"C-s", "p_writer"}}) {
        bind(key, name);
    }
    ready();
}

bool Home::is_available(const std::string& name) const {
    static const std::set<std::string> kNeedDocument{"undo", "redo",    "save",     "save_as",  "close",
                                                     "print", "password", "next_doc", "prev_doc", "new",
                                                     "home", "quit"};
    return !kNeedDocument.contains(name) && (!name.starts_with("p_") || program_info(name.substr(2)) != nullptr);
}

void Home::settings_changed() {
    items_.clear();
    for (const ProgramInfo& info : all_programs()) {
        items_.push_back({info.name, _s(info.title), _s(info.about), _s(info.what), info.key, true});
    }
    items_.push_back({"templates", _s("Templates"), _s("Ready documents: letter, resume, budget, invoice, loan..."),
                      _s("Ready documents"), "F9", false});
    items_.push_back({"calc", _s("Calculator"), _s("With a history; the answer goes to the clipboard"),
                      _s("With a history"), "Alt+=", false});
    items_.push_back({"read_book", _s("Book reader"), _s("FB2, EPUB, DOCX, ODT, TXT, HTML, Markdown"), "FB2, EPUB", "",
                      false});
    App::settings_changed();
}

std::vector<FunctionKey> Home::function_keys() const {
    return {{"1", N_("Help"), "help"},        {"2", "DED", "p_writer"},         {"3", N_("Open"), "open"},
            {"4", N_("Sheets"), "p_sheets"},  {"5", N_("Cards"), "p_base"},     {"6", N_("Slides"), "p_slides"},
            {"7", N_("Dates"), "p_calendar"}, {"8", N_("People"), "p_contacts"}, {"9", N_("Samples"), "templates"},
            {"10", N_("Menu"), "menu"}};
}

std::vector<MenuRows> Home::menus() const {
    MenuRows view{N_("&View"), view_rows()};
    view.rows.insert(view.rows.end(), {{},
                                       {N_("&Decimal point or comma..."), "", "decimal"},
                                       {N_("C&urrency..."), "", "currency"},
                                       {N_("First day of the &week..."), "", "first_day"},
                                       {N_("&Reminders"), "", "toggle_reminders"}});
    return {{N_("&File"),
             {{N_("&New from a template..."), "F9", "templates"},
              {N_("&Open..."), "F3", "open"},
              {N_("&Recent files..."), "", "recent"},
              {N_("Open &book..."), "", "read_book"},
              {},
              {N_("Open &windows..."), "M-0", "window_list"},
              {},
              {N_("E&xit Dornix Office"), "M-x", "exit_office"}}},
            {N_("&Programs"),
             {{N_("Dornix &Editor (DED)"), "F2", "p_writer"},
              {N_("&Spreadsheet"), "F4", "p_sheets"},
              {N_("&Database"), "F5", "p_base"},
              {N_("&Presentation"), "F6", "p_slides"},
              {N_("&Calendar"), "F7", "p_calendar"},
              {N_("C&ontacts"), "F8", "p_contacts"},
              {},
              {N_("C&alculator..."), "M-=", "calc"}}},
            std::move(view),
            help_menu()};
}

bool Home::is_checked(const std::string& name) const {
    return name == "toggle_reminders" && office_.options.reminders;
}

// ================================================================ drawing
std::optional<Screen::Place> Home::draw_body(const Ui::Box& box) {
    for (int i = 0; i < box.height; ++i) {
        ui().screen().fill(box.row + i, 0, box.width, style(Role::text));
    }
    zones_.clear();
    recent_ = office_.state.recent();
    tiles_ = box.width >= 80 && box.height >= 19;
    if (tiles_) {
        const int top = draw_tiles(box);
        const int left = std::max(36, box.width * 2 / 5);
        draw_today({box.row + top, 0, box.height - top, left});
        draw_recent({box.row + top, left, box.height - top, box.width - left});
        return std::nullopt;
    }
    const bool wide = box.width >= 70;
    const int left = wide ? std::max(33, std::min(38, box.width * 2 / 5)) : box.width;
    draw_list({box.row, 0, box.height, left});
    if (wide) {
        const int lines = static_cast<int>(today_lines(office_).size());
        const int height = std::min(std::max(5, lines + 2), std::max(5, box.height / 2));
        draw_today({box.row, left, height, box.width - left});
        draw_recent({box.row + height, left, box.height - height, box.width - left});
    }
    return std::nullopt;
}

void Home::draw_box(const Ui::Box& box, const std::string& title, bool focused) {
    const Palette::Border& line = palette().border();
    const Style& border = style(focused ? Role::linenum_cur : Role::special);
    const Text edge(static_cast<size_t>(std::max(0, box.width - 2)), line.horizontal);
    Screen& screen = ui().screen();
    screen.put(box.row, box.col, line.top_left + edge + line.top_right, border);
    for (int row = box.row + 1; row < box.row + box.height - 1; ++row) {
        screen.put(row, box.col, Text(1, line.vertical), border);
        screen.put(row, box.col + box.width - 1, Text(1, line.vertical), border);
    }
    screen.put(box.row + box.height - 1, box.col, line.bottom_left + edge + line.bottom_right, border);
    const std::string text = " " + str::clip(title, box.width - 6) + " ";
    put(ui(), box.row, box.col + (box.width - str::width(text)) / 2, text,
        focused ? style(Role::linenum_cur) : palette().syntax(Syntax::tag, false));
}

// How many documents the program has open, * - not saved
std::string Home::open_mark(const std::string& name) const {
    Program* program = office_.running_program(name);
    const auto all = program != nullptr ? program->documents() : std::vector<Opened>();
    if (all.empty()) {
        return "";
    }
    const bool changed = std::any_of(all.begin(), all.end(), [](const Opened& d) { return d.modified; });
    return "●" + (all.size() > 1 ? std::to_string(all.size()) : "") + (changed ? "*" : "");
}

int Home::draw_tiles(const Ui::Box& box) {
    const int air = box.height >= 30 ? 1 : 0;  // empty lines around a tile, if there is room
    const int step = 4 + air;
    const int height = 3 * step + 2 + air;
    draw_box({box.row, 0, height, box.width}, _s("Programs"), pane_ == kPrograms);
    const int more = (box.width - 80) / 3;  // the first column has the longest name
    const Style plain = style(Role::text);
    for (size_t i = 0; i < items_.size(); ++i) {
        const Item& item = items_[i];
        const int column = static_cast<int>(i) % kColumns;
        const int left = 1 + (column == 0 ? 0 : 28 + more + (column - 1) * (25 + more));
        const int width = (column == 0 ? 27 : 24) + more;
        const int row = box.row + 1 + air + static_cast<int>(i) / kColumns * step;
        const bool on = i == chosen_[0] && pane_ == kPrograms;
        const Style& chosen = style(Role::list_sel);
        for (int k = 0; k < 3; ++k) {
            ui().screen().fill(row + k, left, width, on ? chosen : plain);
            zones_.push_back({row + k, left, left + width, kPrograms, i});
        }
        draw_icon(ui(), row, left, item.name);
        const int text = left + kIconWidth + 1;
        const int room = width - kIconWidth - 1;
        put(ui(), row, text, item.title, on ? chosen : palette().syntax(Syntax::tag, false), room);
        put(ui(), row + 1, text, item.what, on ? chosen : style(Role::special), room);
        const std::string key = std::to_string(i + 1) + (item.key.empty() ? "" : " · " + item.key);
        const int used = put(ui(), row + 2, text, key, on ? chosen : style(Role::linenum), room);
        put(ui(), row + 2, text + used + 2, open_mark(item.name), on ? chosen : mix(palette(), Hue::green),
            room - used - 2);
    }
    put(ui(), box.row + height - 2, 2,
        pane_ == kPrograms ? items_[chosen_[0]].about : _s("Enter - open   Del - remove from the list"),
        style(Role::special), box.width - 4);
    return height;
}

// The programs one under another: for a small window
void Home::draw_list(const Ui::Box& box) {
    draw_box(box, _s("Programs"), pane_ == kPrograms);
    const int count = static_cast<int>(items_.size());
    const int first = std::max(0, std::min(static_cast<int>(chosen_[0]) - (box.height - 3), count - (box.height - 2)));
    int row = box.row + 1;
    for (int i = first; i < count && row < box.row + box.height - 1; ++i, ++row) {
        const Item& item = items_[static_cast<size_t>(i)];
        const bool on = static_cast<size_t>(i) == chosen_[0] && pane_ == kPrograms;
        const Style& look = style(on ? Role::list_sel : Role::text);
        ui().screen().fill(row, 1, box.width - 2, look);
        put(ui(), row, 2, std::to_string(i + 1), on ? look : style(Role::linenum));
        draw_small_icon(ui(), row, 4, item.name);
        put(ui(), row, 9, item.title, look, box.width - 11);
        const std::string mark = open_mark(item.name);
        put(ui(), row, box.width - 2 - str::width(mark), mark, on ? look : mix(palette(), Hue::green));
        zones_.push_back({row, 1, box.width - 1, kPrograms, static_cast<size_t>(i)});
    }
    if (pane_ == kPrograms) {
        const auto lines = str::wrap(items_[chosen_[0]].about, box.width - 6);
        const int height = static_cast<int>(lines.size());
        if (height < box.row + box.height - 1 - row) {
            for (int i = 0; i < height; ++i) {
                put(ui(), box.row + box.height - 1 - height + i, 3, lines[static_cast<size_t>(i)], style(Role::special));
            }
        }
    }
}

void Home::draw_today(const Ui::Box& box) {
    const dates::Date now = dates::today();
    draw_box(box, _s("Today") + ", " + long_date(now), false);
    std::vector<TodayLine> lines = today_lines(office_);
    std::vector<TodayLine> folded;
    for (const TodayLine& line : lines) {
        for (const std::string& part : str::wrap(line.text, box.width - 4)) {
            folded.push_back({part, line.color});
        }
    }
    const int rows = box.height - 2;
    if (std::ssize(folded) <= rows) {
        lines = std::move(folded);
    }
    const int count = static_cast<int>(lines.size());
    for (int i = 0; i < std::min(rows, count); ++i) {
        TodayLine line = lines[static_cast<size_t>(i)];
        if (i == rows - 1 && count > rows) {
            line = {str::say("and %d more...", count - i), Hue::gray};
        }
        put(ui(), box.row + 1 + i, box.col + 2, str::clip(line.text, box.width - 4), mix(palette(), line.color));
        zones_.push_back({box.row + 1 + i, box.col + 1, box.col + box.width - 1, kToday, 0});
    }
}

void Home::draw_recent(const Ui::Box& box) {
    draw_box(box, _s("Recent files"), pane_ == kRecent);
    const Index rows = box.height - 2;
    const Index count = std::ssize(recent_);
    Index chosen = std::clamp<Index>(static_cast<Index>(chosen_[1]), 0, std::max<Index>(0, count - 1));
    chosen_[1] = static_cast<size_t>(chosen);
    top_ = std::clamp<Index>(top_, 0, std::max<Index>(0, count - rows));
    top_ = std::clamp(top_, std::max<Index>(0, chosen - rows + 1), chosen);
    if (recent_.empty()) {
        const auto lines = str::wrap(_s("Files that you open or save will be listed here. "
                                        "F9 - ready templates, F3 - open a file."),
                                     box.width - 6);
        for (Index i = 0; i < std::min(rows, std::ssize(lines)); ++i) {
            put(ui(), box.row + 1 + static_cast<int>(i), box.col + 3, lines[static_cast<size_t>(i)], style(Role::special));
        }
        return;
    }
    int width = 0;
    for (const auto& file : recent_) {
        width = std::max(width, str::width(narrow(paths::base_name(file))));
    }
    width = std::min(width, (box.width - 10) * 3 / 5);
    for (Index i = top_; i < std::min(top_ + rows, count); ++i) {
        const auto& file = recent_[static_cast<size_t>(i)];
        const bool on = pane_ == kRecent && i == chosen;
        const Style& look = style(on ? Role::list_sel : Role::text);
        const int row = box.row + 1 + static_cast<int>(i - top_);
        ui().screen().fill(row, box.col + 1, box.width - 2, look);
        draw_small_icon(ui(), row, box.col + 1, program_of(file));
        put(ui(), row, box.col + 6, str::pad(narrow(paths::base_name(file)), width), look);
        put(ui(), row, box.col + 8 + width,
            str::clip(narrow(paths::shorten_home(paths::to_text(file.parent_path()))), box.width - 10 - width),
            on ? look : style(Role::linenum));
        zones_.push_back({row, box.col + 1, box.col + box.width - 1, kRecent, static_cast<size_t>(i)});
    }
}

Text Home::status_left(int /*width*/) const {
    return say("Enter - start   Tab - recent files   1-9 - program   F10 - menu");
}

// ================================================================ keys
bool Home::on_key(const Event& event) {
    const std::string& key = event.key;
    const size_t count = pane_ == kPrograms ? items_.size() : recent_.size();
    size_t& chosen = chosen_[pane_];
    if (tiles_ && pane_ == kPrograms && (key == "Up" || key == "Down" || key == "Left" || key == "Right")) {
        const int to = static_cast<int>(chosen) + (key == "Up"     ? -kColumns
                                                   : key == "Down" ? kColumns
                                                   : key == "Left" ? -1
                                                                   : 1);
        if (to >= 0 && to < static_cast<int>(count)) {
            chosen = static_cast<size_t>(to);
        } else if (key == "Down" && !recent_.empty()) {
            pane_ = kRecent;  // the files are below the programs
        }
    } else if (tiles_ && key == "Up" && pane_ == kRecent && chosen == 0) {
        pane_ = kPrograms;
    } else if (key == "Up" || key == "Down") {
        chosen = count == 0 ? 0 : (chosen + (key == "Down" ? 1 : count - 1)) % count;
    } else if (key == "Home" || key == "PgUp") {
        chosen = 0;
    } else if (key == "End" || key == "PgDn") {
        chosen = count == 0 ? 0 : count - 1;
    } else if (key == "Tab" || key == "S-Tab" || key == "Left" || key == "Right") {
        pane_ = pane_ == kPrograms && !recent_.empty() ? kRecent : kPrograms;
    } else if (key == "Enter") {
        go();
    } else if (key == "Del" && pane_ == kRecent && count > 0) {
        office_.state.forget(recent_[chosen]);
        recent_ = office_.state.recent();
        pane_ = recent_.empty() ? kPrograms : kRecent;
    } else if (event.character >= U'1' && event.character <= U'9') {
        if (const size_t i = event.character - U'1'; i < items_.size()) {
            pane_ = kPrograms;
            chosen_[0] = i;
            go();
        }
    } else {
        return false;
    }
    return true;
}

void Home::on_mouse(const Mouse& mouse) {
    if (mouse.action == Mouse::Action::wheel_up || mouse.action == Mouse::Action::wheel_down) {
        Event event;
        event.key = mouse.action == Mouse::Action::wheel_up ? "Up" : "Down";
        on_key(event);
        return;
    }
    if (mouse.action != Mouse::Action::press || mouse.button != 1) {
        return;
    }
    for (const Zone& zone : zones_) {
        if (zone.row != mouse.row || mouse.col < zone.begin || mouse.col >= zone.end) {
            continue;
        }
        if (zone.pane == kToday) {
            execute("p_calendar");
            return;
        }
        pane_ = zone.pane;
        chosen_[zone.pane] = zone.index;
        draw();
        go();
        return;
    }
}

void Home::go() {
    if (pane_ == kRecent) {
        const auto file = recent_[chosen_[1]];
        if (!paths::find(file)) {
            message(say("File not found: %s", paths::to_text(file)), true);
            return;
        }
        office_.open(file, *this);
        return;
    }
    const Item& item = items_[chosen_[0]];
    execute(item.is_program ? "p_" + item.name : item.name);
}

void Home::open_windows() {
    std::vector<std::string> items;
    std::vector<std::pair<Program*, size_t>> places;
    for (Program* program : office_.running_programs()) {
        const auto all = program->documents();
        for (size_t i = 0; i < all.size(); ++i) {
            items.push_back(str::pad(_s(program_info(program->name())->title), 20) + (all[i].modified ? "  * " : "    ") +
                            narrow(all[i].name));
            places.emplace_back(program, i);
        }
    }
    if (items.empty()) {
        message(_s("Nothing is open yet"));
        return;
    }
    if (const auto i = choose_one(ui(), _s("Windows"), items)) {
        places[*i].first->show_document(places[*i].second);
        leave(places[*i].first);
    }
}

void Home::choose_option(const std::string& title, const std::vector<std::string>& labels, size_t now,
                         const std::function<void(size_t)>& set) {
    if (const auto i = choose_one(ui(), title, labels, now)) {
        set(*i);
        office_.save_options();
    }
}

}  // namespace dornix
