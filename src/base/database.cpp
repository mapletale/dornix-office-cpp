#include "database.h"

#include <algorithm>
#include <set>

#include "formula.h"
#include "paths.h"
#include "sheetio.h"
#include "unicode.h"

namespace dornix {
namespace {

// Ready databases
}  // namespace

std::vector<Sample> samples() {
    const auto text = [](const char* name) { return CardField{.name = _s(name)}; };
    const auto of = [](const char* name, const char* type, const char* usual = "") {
        return CardField{.name = _s(name), .type = type, .usual = usual};
    };
    const auto choice = [](const char* name, std::initializer_list<const char*> items) {
        CardField f{.name = _s(name), .type = "choice"};
        for (const char* item : items) {
            f.choices.push_back(_s(item));
        }
        return f;
    };
    const auto formula = [](const char* name, const std::string& code) {
        return CardField{.name = _s(name), .type = "formula", .formula = code, .digits = 2};
    };
    const auto ref = [](const char* name) { return "[" + _s(name) + "]"; };
    return {
        {_s("Empty"), {text(N_("Name"))}},
        {_s("Things at home"),
         {text(N_("Thing")),
          choice(N_("Room"), {N_("Kitchen"), N_("Living room"), N_("Bedroom"), N_("Storeroom")}),
          of(N_("Bought"), "date"), of(N_("Price"), "money"), of(N_("Count"), "number", "1"),
          formula(N_("Cost"), ref("Price") + "*" + ref("Count")), of(N_("Warranty until"), "date"),
          of(N_("Notes"), "memo")}},
        {_s("Library"),
         {text(N_("Title")), text(N_("Author")), of(N_("Year"), "number"),
          choice(N_("Genre"),
                 {N_("Novel"), N_("Detective"), N_("Fantasy"), N_("Science"), N_("Poetry"), N_("Children")}),
          of(N_("Read"), "bool"), of(N_("Mark"), "number"), text(N_("Lent to")), of(N_("Notes"), "memo")}},
        {_s("Income and spending"),
         {of(N_("Date"), "date", "="), text(N_("What")),
          choice(N_("Category"), {N_("Food"), N_("Home"), N_("Transport"), N_("Health"), N_("Clothes"),
                                  N_("Leisure"), N_("Salary")}),
          of(N_("Income"), "money"), of(N_("Spending"), "money"), of(N_("Notes"), "memo")}},
        {_s("Customers and orders"),
         {of(N_("Number"), "number"), of(N_("Date"), "date", "="), text(N_("Customer")), text(N_("Phone")),
          text(N_("Order")), of(N_("Sum"), "money"), of(N_("Paid"), "money"),
          formula(N_("Left to pay"), ref("Sum") + "-" + ref("Paid")),
          choice(N_("Status"), {N_("new"), N_("in work"), N_("ready"), N_("closed")}),
          of(N_("Notes"), "memo")}},
        {_s("Members of a club"),
         {text(N_("Last name")), text(N_("First name")), of(N_("Birthday"), "date"), text(N_("Phone")),
          text(N_("Email")), of(N_("Joined"), "date", "="), of(N_("Fee is paid"), "bool"),
          of(N_("Notes"), "memo")}},
        {_s("Recipes"),
         {text(N_("Dish")),
          choice(N_("Kind"), {N_("soup"), N_("main course"), N_("salad"), N_("dessert"), N_("drink")}),
          of(N_("Minutes"), "number"), of(N_("Portions"), "number"), of(N_("Products"), "memo"),
          of(N_("How to cook"), "memo")}},
    };
}

namespace {

bool is_one_of(const std::string& key, std::initializer_list<const char*> keys) {
    return std::any_of(keys.begin(), keys.end(), [&](const char* k) { return key == k; });
}

std::string type_name(const std::string& type) {
    for (const auto& [id, name] : field_types()) {
        if (id == type) {
            return name;
        }
    }
    return type;
}

}  // namespace

Database::Database(Office& office) : App(office) {
    for (const auto& [key, name] :
         std::initializer_list<std::pair<const char*, const char*>>{{"F4", "card"},
                                                                    {"F5", "filter"},
                                                                    {"F6", "sort"},
                                                                    {"F8", "delete"},
                                                                    {"F9", "report"},
                                                                    {"Ins", "add"},
                                                                    {"C-d", "duplicate"},
                                                                    {"C-g", "goto"},
                                                                    {"Del", "clear"},
                                                                    {"S-F5", "filter_by"},
                                                                    {"C-F2", "next_doc"}}) {
        bind(key, name);
    }
    add_commands();
    ready();
}

void Database::begin() {
    if (docs_.empty()) {
        new_database();
    }
}

// Start with a choice of ready fields.
void Database::new_database() {
    const auto d = std::make_shared<Cards>();
    add(d);
    const std::vector<Sample> all = samples();
    std::vector<std::string> items;
    for (const Sample& sample : all) {
        std::vector<std::string> names;
        for (size_t i = 0; i < std::min<size_t>(sample.fields.size(), 5); ++i) {
            names.push_back(sample.fields[i].name);
        }
        items.push_back(sample.name + (names.size() > 1 ? "   " + str::join(names, ", ") : ""));
    }
    if (const auto i = choose_one(ui(), _s("New database"), items); i && *i > 0) {
        d->fields = all[*i].fields;
        d->title = all[*i].name;
    }
}

void Database::home() {
    r_ = top_ = 0;
    c_ = left_ = 0;
    edit_.reset();
}

void Database::doc_changed() {
    home();
}

void Database::reloaded(FileDoc& /*old*/, FileDoc& /*fresh*/) {
    home();
}

void Database::on_leave() {
    if (edit_ && !finish()) {
        edit_.reset();
    }
}

std::vector<FunctionKey> Database::function_keys() const {
    return {{"1", N_("Help"), "help"},   {"2", N_("Save"), "save"},     {"3", N_("Open"), "open"},
            {"4", N_("Card"), "card"},   {"5", N_("Filter"), "filter"}, {"6", N_("Sort"), "sort"},
            {"7", N_("Search"), "find"}, {"8", N_("Delete"), "delete"}, {"9", N_("Report"), "report"},
            {"10", N_("Menu"), "menu"}};
}

std::vector<MenuRows> Database::menus() const {
    MenuRows view{N_("&View"), {{N_("&Card"), "F4", "card"}, {}}};
    const std::vector<MenuRow> common = view_rows();
    view.rows.insert(view.rows.end(), common.begin(), common.end());
    return {file_menu({{N_("&Import a table (CSV, XLSX, ODS, DBF)..."), "", "import"},
                       {N_("Expor&t to CSV, XLSX, HTML..."), "", "export"}}),
            {N_("&Edit"),
             {{N_("&Undo"), "C-z", "undo"},
              {N_("&Redo"), "C-y", "redo"},
              {},
              {N_("&Copy"), "C-c", "copy"},
              {N_("&Paste"), "C-v", "paste"},
              {N_("Copy the whole r&ecord"), "", "copy_record"},
              {},
              {N_("&Find text..."), "F7", "find"},
              {N_("Find &next"), "S-F7", "find_next"},
              {N_("&Go to record..."), "C-g", "goto"}}},
            {N_("&Records"),
             {{N_("&New record"), "Ins", "add"},
              {N_("&Duplicate"), "C-d", "duplicate"},
              {N_("De&lete"), "F8", "delete"},
              {},
              {N_("&Filter..."), "F5", "filter"},
              {N_("Only with the same &value"), "S-F5", "filter_by"},
              {N_("Show &all"), "", "show_all"},
              {N_("&Sort..."), "F6", "sort"},
              {},
              {N_("Remember the filter and the &order..."), "", "keep_query"},
              {N_("&Remembered filters..."), "", "queries"},
              {},
              {N_("Fill the field in all shown re&cords..."), "", "fill"}}},
            {N_("Fiel&ds"),
             {{N_("&New field..."), "", "new_field"},
              {N_("&Change the field..."), "", "edit_field"},
              {N_("&Move the field..."), "", "move_field"},
              {N_("&Delete the field"), "", "delete_field"},
              {},
              {N_("&Hide in the list"), "", "hide"},
              {N_("&Show hidden"), "", "unhide"},
              {N_("&Width..."), "", "width"},
              {},
              {N_("&List of fields..."), "", "fields"}}},
            {N_("Re&ports"),
             {{N_("&New report..."), "", "new_report"},
              {N_("&Ready reports..."), "F9", "report"},
              {N_("&Totals of the field"), "", "totals"}}},
            std::move(view),
            window_menu(),
            help_menu()};
}

bool Database::is_checked(const std::string& name) const {
    return name == "card"     ? card_
           : !has_doc()       ? false
           : name == "filter" ? !cards().query.tests.empty()
           : name == "sort"   ? !cards().query.order.empty()
                              : false;
}

// ================================================================ data
std::optional<int> Database::number() const {
    const std::vector<int>& all = rows();
    return all.empty()
               ? std::nullopt
               : std::optional(all[static_cast<size_t>(std::clamp<Index>(r_, 0, std::ssize(all) - 1))]);
}

std::vector<size_t> Database::visible() const {
    std::vector<size_t> out;
    for (size_t i = 0; i < cards().fields.size(); ++i) {
        if (!cards().fields[i].hidden) {
            out.push_back(i);
        }
    }
    return out.empty() ? std::vector<size_t>{0} : out;
}

std::vector<size_t> Database::reachable() const {
    if (!card_) {
        return visible();
    }
    std::vector<size_t> out(cards().fields.size());
    for (size_t i = 0; i < out.size(); ++i) {
        out[i] = i;
    }
    return out;
}

// Signs of the order and of the filter for the heading
std::string Database::mark_of(const std::string& name) const {
    std::string mark;
    for (const CardOrder& order : cards().query.order) {
        if (order.field == name) {
            mark = order.descending ? " ▼" : " ▲";
        }
    }
    const auto& tests = cards().query.tests;
    const bool is_tested =
        std::any_of(tests.begin(), tests.end(), [&](const CardTest& test) { return test.field == name; });
    return is_tested ? mark + " *" : mark;
}

int Database::width_of(size_t field) const {
    const CardField& f = cards().fields[field];
    if (f.width > 0) {
        return f.width;
    }
    int width = std::max(4, str::width(f.name + mark_of(f.name)));
    for (Index r = top_; r < std::min(top_ + 60, std::ssize(rows())); ++r) {
        const std::string text = cards().text(rows()[static_cast<size_t>(r)], field);
        width = std::max(width, str::width(text.substr(0, text.find('\n'))));
    }
    return std::min(width, 34) + 2;
}

std::string Database::as_text() {
    std::vector<bool> right;
    for (const CardField& f : cards().fields) {
        if (!f.hidden) {
            right.push_back(f.is_numeric());
        }
    }
    return framed(cards().list_table(), right);
}

// ================================================================ drawing
std::optional<Screen::Place> Database::draw_body(const Ui::Box& box) {
    c_ = std::min(c_, cards().fields.size() - 1);
    r_ = std::clamp<Index>(r_, 0, std::max<Index>(0, std::ssize(rows()) - 1));
    zones_.clear();
    cols_.clear();
    return card_ && !rows().empty() ? draw_card(box) : draw_list(box);
}

void Database::draw_heads(const Ui::Box& box) {
    Screen& screen = ui().screen();
    screen.fill(box.row, 0, box.width, style(Role::tabs));
    for (const auto& [i, x, width] : cols_) {
        const std::string& name = cards().fields[i].name;
        const std::string mark = mark_of(name);
        const int inner =
            x + width < box.width ? width - 1 : width;  // the last place is for the line between columns
        put(ui(), box.row, x,
            str::pad(" " + str::clip(name, std::max(1, width - 2 - str::width(mark))) + mark, inner),
            style(i == c_ ? Role::tab_active : Role::tabs));
        if (inner < width) {
            screen.put(box.row, x + inner, U"│", style(Role::tabs));
        }
    }
}

std::optional<Screen::Place> Database::draw_list(const Ui::Box& box) {
    Screen& screen = ui().screen();
    const Cards& d = cards();
    const Index total = std::ssize(rows());
    page_ = box.height - 1;
    top_ = std::max(r_ - page_ + 1, std::min(top_, r_));
    top_ = std::max<Index>(0, std::min(top_, total - page_));
    const std::vector<size_t> shown = visible();
    if (std::find(shown.begin(), shown.end(), c_) == shown.end()) {
        const auto distance = [&](size_t i) { return i > c_ ? i - c_ : c_ - i; };
        c_ = *std::min_element(shown.begin(), shown.end(),
                               [&](size_t a, size_t b) { return distance(a) < distance(b); });
    }
    const auto at = static_cast<size_t>(std::find(shown.begin(), shown.end(), c_) - shown.begin());
    left_ = std::min(left_, at);
    const int gutter = std::max(3, static_cast<int>(std::to_string(total).size())) + 1;
    std::vector<int> widths;
    for (const size_t i : shown) {
        widths.push_back(width_of(i));
    }
    const auto width_to_cursor = [&] {
        int width = gutter;
        for (size_t k = left_; k <= at; ++k) {
            width += widths[k];
        }
        return width;
    };
    while (left_ < at && width_to_cursor() > box.width) {
        ++left_;
    }
    int x = gutter;
    for (size_t k = left_; k < shown.size() && x < box.width; ++k) {
        cols_.push_back({shown[k], x, std::min(widths[k], box.width - x)});
        x += widths[k];
    }
    draw_heads(box);
    std::optional<Screen::Place> cursor;
    for (int k = 0; k < page_; ++k) {
        const int row = box.row + 1 + k;
        if (top_ + k >= total) {
            screen.fill(row, 0, box.width, style(Role::text));
            continue;
        }
        const int n = rows()[static_cast<size_t>(top_ + k)];
        const bool current = top_ + k == r_;
        const Style& base = style(current ? Role::curline : Role::text);
        screen.fill(row, 0, box.width, base);
        put(ui(), row, 0, str::pad(std::to_string(top_ + k + 1), gutter - 1, true),
            style(current ? Role::linenum_cur : Role::linenum));
        for (const auto& [i, col, width] : cols_) {
            const CardField& f = d.fields[i];
            const bool here = current && i == c_;
            const int inner = col + width < box.width ? width - 1 : width;
            if (inner < width) {
                screen.put(row, col + inner, U"│", style(current ? Role::special_cur : Role::eof));
            }
            if (here && edit_) {
                cursor = edit_->line.draw(screen, row, col, inner, style(Role::input_focus), true);
                continue;
            }
            const CardValue v = d.value(n, i);
            const std::string text =
                f.type == "bool" ? (v.is_no() ? "·" : "✓") : str::replace(f.show(v), "\n", " ¶ ");
            const Style& look = here ? style(Role::list_sel) : base;
            if (here) {
                screen.fill(row, col, inner, look);
            }
            put(ui(), row, col,
                v.number() != nullptr ? str::pad(text, width - 1, true) : " " + str::clip(text, width - 2),
                look, inner);
        }
        zones_.push_back({row, top_ + k, std::nullopt});
    }
    if (total == 0) {
        const std::string text = d.records.empty()
                                     ? _s("No records yet. Ins - a new record, F10 - menu: fields, import.")
                                     : _s("No record fits the filter. F5 - change it.");
        int row = box.row + 2;
        for (const std::string& line : str::wrap(text, box.width - 8)) {
            put(ui(), row++, 4, line, style(Role::special));
        }
    }
    return cursor;
}

std::optional<Screen::Place> Database::draw_card(const Ui::Box& box) {
    Screen& screen = ui().screen();
    const Cards& d = cards();
    const int n = *number();
    for (int k = 0; k < box.height; ++k) {
        screen.fill(box.row + k, 0, box.width, style(Role::text));
    }
    int names = 0;
    for (const CardField& f : d.fields) {
        names = std::max(names, str::width(f.name) + 3);
    }
    names = std::min(names, box.width / 3);
    const int width = std::min(80, box.width - names - 6);
    struct Row {
        size_t field;
        int line;  // of its value
        std::string text;
    };
    std::vector<Row> lines;
    bool single = true;  // every value takes one line
    for (size_t i = 0; i < d.fields.size(); ++i) {
        const std::string text =
            d.fields[i].type == "bool" ? (d.value(n, i).is_no() ? _s("no") : _s("yes")) : d.text(n, i);
        int line = 0;
        for (const std::string& part : str::split(text, '\n')) {
            std::vector<std::string> wrapped = str::wrap(part, std::max(1, width - 2));
            wrapped = wrapped.empty() ? std::vector<std::string>{""} : wrapped;
            for (const std::string& piece : wrapped) {
                lines.push_back({i, line++, piece});
            }
        }
        single = single && line == 1;
    }
    screen.fill(box.row, 0, box.width, style(Role::tabs));
    put(ui(), box.row, 2, str::say("Record %d of %d", r_ + 1, rows().size()), style(Role::tab_active));
    if (box.width > 70) {
        put(ui(), box.row, box.width - 26, "PgUp ◄  ► PgDn", style(Role::tabs));
    }
    int first = -1;
    int last = 0;
    for (int k = 0; k < std::ssize(lines); ++k) {
        if (lines[static_cast<size_t>(k)].field == c_) {
            first = first < 0 ? k : first;
            last = k;
        }
    }
    const int gap = std::ssize(lines) * 2 < box.height - 2 && single ? 2 : 1;
    const int room = std::max(1, (box.height - 2) / gap);
    const int top = std::max(0, std::min(std::max(0, last - room + 1), first));
    std::optional<Screen::Place> cursor;
    for (int k = 0; k < room && top + k < std::ssize(lines); ++k) {
        const auto& [i, line, text] = lines[static_cast<size_t>(top + k)];
        const CardField& f = d.fields[i];
        const int row = box.row + 2 + k * gap;
        const bool here = i == c_;
        if (line == 0) {
            put(ui(), row, 2, str::pad(f.name, names - 1), style(here ? Role::linenum_cur : Role::special));
        }
        zones_.push_back({row, r_, i});
        if (here && edit_ && line == 0) {
            cursor = edit_->line.draw(screen, row, names + 2, width, style(Role::input_focus), true);
            continue;
        }
        const Style& look = style(here ? Role::list_sel : f.is_formula() ? Role::text : Role::curline);
        screen.fill(row, names + 2, width, look);
        put(ui(), row, names + 3, text, look, width - 1);
    }
    return cursor;
}

std::vector<App::Part> Database::status_parts() const {
    if (!has_doc()) {
        return {};
    }
    std::vector<Part> out;
    if (!cards().query.tests.empty()) {
        out.push_back({say(" FILTER "), Role::status_acc});
    }
    out.push_back({say(" %d/%d ", rows().empty() ? 0 : r_ + 1, rows().size()), Role::status_hi});
    return out;
}

Text Database::status_left(int width) const {
    if (!has_doc()) {
        return {};
    }
    if (edit_) {
        return say("Enter - ready   Esc - leave it");
    }
    const CardField& f = field();
    const std::string about =
        "   " + f.name + ": " + type_name(f.type) + (f.is_formula() ? "  = " + cards().show_formula(f) : "");
    return App::status_left(std::max(10, width - str::width(about))) + wide(about);
}

// ================================================================ typing
void Database::start_edit(std::optional<Text> text) {
    if (!number()) {
        add_record();
    }
    const CardField f = field();
    const CardValue v = cards().value(*number(), c_);
    if (f.is_formula()) {
        message(_s("This field is calculated: Fields - Change the field"));
    } else if (f.type == "memo") {
        Form form(ui(), f.name, 76);
        form.text("text", _s("&Text:"), f.edit_text(v) + narrow(text.value_or(Text())), 12);
        if (form.run()) {
            const std::string typed = str::trim_end(form["text"]);
            store(typed.empty() ? CardValue() : CardValue(typed));
        }
    } else if (f.type == "bool") {
        store(CardValue(!text || *text == U" " ? v.is_no() : is_yes(narrow(*text))));
    } else if (f.type == "choice" && !text) {
        choose_value(v);
    } else if (f.type == "date" && !text) {
        if (const auto day = pick_date(ui(), v.date() != nullptr ? std::optional(*v.date()) : std::nullopt)) {
            store(*day);
        }
    } else {
        std::vector<Text> history;
        if (f.type == "text" && cards().records.size() < 5000) {
            std::set<std::string> known;
            for (const auto& [n, record] : cards().records) {
                if (const auto* value = (*record)[c_].text(); value != nullptr && known.size() < 500) {
                    known.insert(*value);
                }
            }
            history = wide_all({known.begin(), known.end()});
        }
        const bool has_history = !history.empty();
        LineEdit line(text ? *text : wide(f.edit_text(v)), std::move(history));
        line.keep_text();
        edit_ = Editing{std::move(line), has_history};
    }
}

void Database::choose_value(const CardValue& now) {
    const CardField f = field();
    std::vector<std::string> items{_s("(empty)")};
    size_t at = 0;
    for (const std::string& choice : f.choices) {
        at = now.text() != nullptr && *now.text() == choice ? items.size() : at;
        items.push_back(choice);
    }
    items.push_back(_s("Another..."));
    const auto i = choose_one(ui(), f.name, items, at, true);
    if (!i) {
        return;
    }
    if (*i + 1 < items.size()) {
        store(*i > 0 ? CardValue(items[*i]) : CardValue());
    } else if (const auto typed = ui().prompt(wide(f.name), say("&New value:")); typed && !typed->empty()) {
        store_choice(str::trim(narrow(*typed)));
    }
}

void Database::store_choice(std::string text) {
    CardField f = field();
    const int n = *number();
    {
        const Cards::Edit edit(cards());
        const auto same = std::find_if(f.choices.begin(), f.choices.end(),
                                       [&](const std::string& c) { return str::same(c, text); });
        if (same != f.choices.end()) {
            text = *same;
        } else if (!text.empty()) {
            f.choices.push_back(text);
            cards().set_field(c_, f);
        }
        cards().set(n, c_, text.empty() ? CardValue() : CardValue(text));
    }
    stay(n);
}

void Database::store(const CardValue& v) {
    const int n = *number();
    {
        const Cards::Edit edit(cards());
        cards().set(n, c_, v);
    }
    stay(n);
}

void Database::stay(int number) {
    const auto at = std::find(rows().begin(), rows().end(), number);
    if (at != rows().end()) {
        r_ = at - rows().begin();
    } else {
        message(_s("The record does not fit the filter any more"));
    }
}

bool Database::finish() {
    const std::string typed = narrow(edit_->line.text());
    const CardField& f = field();
    if (f.type == "choice") {
        std::string text = str::trim(typed);
        for (const std::string& choice : f.choices) {
            if (!text.empty() && str::lower(choice).starts_with(str::lower(text))) {
                text = choice;
                break;
            }
        }
        edit_.reset();
        store_choice(text);
        return true;
    }
    CardValue v;
    try {
        v = f.read(typed);
    } catch (const Misfit& error) {
        fail(error.what());
        return false;
    }
    edit_.reset();
    store(v);
    return true;
}

void Database::edit_key(const Event& event) {
    const std::string& key = event.key;
    if (event.kind == Event::Kind::paste) {
        Event line = event;
        std::replace(line.text.begin(), line.text.end(), U'\n', U' ');
        edit_->line.handle(line);
    } else if (key == "Esc") {
        edit_.reset();
    } else if (is_one_of(key, {"Enter", "Tab", "S-Tab"})) {
        if (finish()) {
            after(key);
        }
    } else if (key == "F4" && field().type == "date") {
        edit_.reset();
        start_edit();
    } else if (event.character == 0 && (is_one_of(key, {"F2", "C-s", "F10", "F6", "M-q", "F11", "C-F6", "M-x",
                                                        "C-q", "PgDn", "PgUp"}) ||
                                        (is_one_of(key, {"Down", "Up"}) && !edit_->has_history))) {
        if (finish()) {
            dispatch(event);
        }
    } else {
        Event other = event;
        if (key == "Down" || key == "Up") {  // through the values of other records
            other.key = "C-" + key;
        }
        edit_->line.handle(other);
    }
}

// ================================================================ keys
bool Database::on_key(const Event& event) {
    if (!has_doc()) {
        return false;
    }
    if (edit_) {
        edit_key(event);
        return true;
    }
    if (event.kind == Event::Kind::paste) {
        paste(narrow(event.text));
        return true;
    }
    const std::string& key = event.key;
    const std::vector<size_t> all = reachable();
    const auto found = std::find(all.begin(), all.end(), c_);
    const Index at = found == all.end() ? 0 : found - all.begin();
    const Index last = std::max<Index>(0, std::ssize(rows()) - 1);
    const auto to_field = [&](Index i) {
        c_ = all[static_cast<size_t>(std::clamp<Index>(i, 0, std::ssize(all) - 1))];
    };
    const bool may_add = r_ >= last && number() && is_filled(*number());
    const bool is_down = key == "Down" || key == "PgDn";
    if ((key == "Up" || key == "Down") && card_) {
        to_field(at + (is_down ? 1 : -1));
    } else if (is_one_of(key, {"Up", "Down", "PgUp", "PgDn"})) {
        if (is_down && may_add && (card_ || key == "Down")) {
            add_record();
        } else {
            const Index step = !card_ && (key == "PgDn" || key == "PgUp") ? page_ : 1;
            r_ = std::clamp<Index>(r_ + (is_down ? step : -step), 0, last);
        }
    } else if (key == "Left" || key == "Right") {
        to_field(at + (key == "Right" ? 1 : -1));
    } else if (key == "Home" || key == "End") {
        to_field(key == "Home" ? 0 : std::ssize(all) - 1);
    } else if (key == "C-Home" || key == "C-End") {
        r_ = key == "C-Home" ? 0 : last;
    } else if (key == "Tab" || key == "S-Tab") {
        after(key);
    } else if (key == "Enter") {
        start_edit();
    } else if (key == "Esc") {
        card_ = false;
    } else if (key == "Backspace") {
        execute("clear");
    } else if (event.character >= U' ') {
        start_edit(Text(1, event.character));
    } else {
        return false;
    }
    return true;
}

bool Database::is_filled(int number) const {
    const Cards::Values& row = *cards().records.at(number);
    return std::any_of(row.begin(), row.end(), [](const CardValue& v) { return !v.is_no(); });
}

// Enter goes down in the card and to the right in the list; after the last field a new record begins.
void Database::after(const std::string& key) {
    const std::vector<size_t> all = reachable();
    const auto found = std::find(all.begin(), all.end(), c_);
    const Index next = (found == all.end() ? 0 : found - all.begin()) + (key == "S-Tab" ? -1 : 1);
    if (next >= 0 && next < std::ssize(all)) {
        c_ = all[static_cast<size_t>(next)];
    } else if (next > 0) {
        c_ = all[0];
        if (r_ < std::ssize(rows()) - 1) {
            ++r_;
        } else if (number() && is_filled(*number())) {
            add_record();
        }
    }
}

void Database::on_mouse(const Mouse& mouse) {
    if (!has_doc()) {
        return;
    }
    if (mouse.action == Mouse::Action::wheel_up || mouse.action == Mouse::Action::wheel_down) {
        if (!edit_) {
            const Index step = (card_ ? 1 : 3) * (mouse.action == Mouse::Action::wheel_down ? 1 : -1);
            r_ = std::clamp<Index>(r_ + step, 0, std::max<Index>(0, std::ssize(rows()) - 1));
        }
    } else if (mouse.action == Mouse::Action::press && mouse.button == 1) {
        if (!edit_ || finish()) {
            press(mouse);
        }
    }
}

void Database::press(const Mouse& mouse) {
    const auto column = [&]() -> std::optional<size_t> {
        for (const auto& [i, x, width] : cols_) {
            if (x <= mouse.col && mouse.col < x + width) {
                return i;
            }
        }
        return std::nullopt;
    }();
    for (const Zone& zone : zones_) {
        if (zone.row == mouse.row) {
            const auto before = std::pair(r_, c_);
            r_ = std::clamp<Index>(zone.record, 0, std::max<Index>(0, std::ssize(rows()) - 1));
            c_ = zone.field ? *zone.field : column.value_or(c_);
            if (before == std::pair(r_, c_) && (zone.field || column)) {
                start_edit();
            }
            return;
        }
    }
    if (mouse.row == body_.row && column) {  // sort by it, the second time in the other direction
        c_ = *column;
        const std::string name = field().name;
        const auto& now = cards().query.order;
        CardQuery query = cards().query;
        query.order = {{name, !now.empty() && now[0] == CardOrder{name, false}}};
        set_query(query);
    }
}

void Database::on_calculated(const Text& answer) {
    paste(narrow(answer));
}

}  // namespace dornix
