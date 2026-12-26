#include "contacts.h"

#include <algorithm>
#include <set>
#include <tuple>

#include "file_store.h"
#include "html_page.h"
#include "paths.h"
#include "sheetio.h"
#include "unicode.h"
#include "workbook.h"

namespace dornix {
namespace {

using dates::Date;

struct Birthday {
    Date date;
    bool no_year;
};

// "5.12.1980", "5.12" or "12/05"
std::optional<Birthday> parse_birthday(const std::string& typed) {
    constexpr int kLeapYear = 2000;
    const std::string text = str::trim(typed);
    if (auto d = dates::parse_date(text, true)) {
        const bool short_year = text.find(std::to_string(d->year)) == text.npos;
        if (*d > dates::today() && d->year >= 2000 && short_year) {  // "12.05.31" is 1931
            d->year -= 100;
        }
        return Birthday{*d, false};
    }
    const size_t mark = text.find_first_of("./");
    if (mark == text.npos) {
        return std::nullopt;
    }
    const auto d =
        dates::parse_date(str::trim_end(text, "./") + text[mark] + std::to_string(kLeapYear), true);
    return d ? std::optional(Birthday{*d, true}) : std::nullopt;
}

// The next one, today or later
Date next_birthday(const Date& born, const Date& today) {
    const Date d = dates::add_months(born, 12L * (today.year - born.year));
    return d < today ? dates::add_months(born, 12L * (today.year + 1 - born.year)) : d;
}

std::string age_text(const Person& p) {
    if (p.no_year) {
        return "";
    }
    const Date now = dates::today();
    const int age = now.year - p.birthday->year -
                    (std::pair(now.month, now.day) < std::pair(p.birthday->month, p.birthday->day) ? 1 : 0);
    return age >= 0 && age < 130 ? " (" + str::say("age: %d", age) + ")" : "";
}

std::string last_digits(const std::string& phone) {
    const std::string digits = only_digits(phone);
    return digits.substr(digits.size() - std::min<size_t>(10, digits.size()));
}

// The same record in two files has the same key.
std::string key_of(const Person& p) {
    std::set<std::string> phones, emails;
    for (const Person::Contact& c : p.phones) {
        phones.insert(last_digits(c.value));
    }
    for (const Person::Contact& c : p.emails) {
        emails.insert(str::lower(c.value));
    }
    return str::lower(p.shown()) + "\n" + str::join({phones.begin(), phones.end()}, " ") + "\n" +
           str::join({emails.begin(), emails.end()}, " ");
}

}  // namespace

const Agenda::Numbered& birthdays(Office& office) {
    static Agenda::Numbered items;
    static std::weak_ptr<const FileDoc> from;
    static long edits = -1;
    static std::string made_in;
    const auto doc = peek(office, "contacts", Contacts::kAbout, [] { return std::make_shared<Book>(); });
    if (doc == from.lock() && doc && doc->edits() == edits && made_in == language()) {
        return items;
    }
    items.clear();
    from = doc;
    edits = doc ? doc->edits() : -1;
    made_in = language();
    if (const auto* book = dynamic_cast<const Book*>(doc.get())) {
        for (const auto& [number, person] : book->people) {
            if (person->birthday) {
                Item item;
                item.uid = "birthday-" + std::to_string(number);
                item.title = str::say("Birthday: %s", person->full());
                item.start = When{*person->birthday};
                item.rule = "FREQ=YEARLY";
                item.birthday = true;
                items.emplace_back(-number, std::make_shared<const Item>(std::move(item)));
            }
        }
    }
    return items;
}

Contacts::Contacts(Office& office) : PersonalApp(office, kAbout) {
    for (const auto& [key, name] :
         std::initializer_list<std::pair<const char*, const char*>>{{"F4", "edit"},
                                                                    {"F5", "groups"},
                                                                    {"F6", "letter"},
                                                                    {"F8", "delete"},
                                                                    {"F9", "new"},
                                                                    {"Ins", "new"},
                                                                    {"Del", "delete"},
                                                                    {"C-d", "duplicate"}}) {
        bind(key, name);
    }
    add_commands();
    ready();
}

std::vector<FunctionKey> Contacts::function_keys() const {
    return {{"1", N_("Help"), "help"},   {"2", N_("Save"), "save"},     {"3", N_("Open"), "open"},
            {"4", N_("Edit"), "edit"},   {"5", N_("Group"), "groups"},  {"6", N_("Letter"), "letter"},
            {"7", N_("Search"), "find"}, {"8", N_("Delete"), "delete"}, {"9", N_("New"), "new"},
            {"10", N_("Menu"), "menu"}};
}

std::vector<MenuRows> Contacts::menus() const {
    return {{N_("&File"),
             {{N_("&Open another address book..."), "F3", "open"},
              {N_("&Import vCard or CSV into my contacts..."), "", "import"},
              {N_("Save &as..."), "S-F2", "save_as"},
              {N_("Encr&ypt with password..."), "", "password"},
              {N_("&Where my contacts are kept..."), "", "place"},
              {},
              {N_("&Export to CSV, HTML..."), "", "export"},
              {N_("&Labels for envelopes..."), "", "labels"},
              {N_("&Print..."), "C-p", "print"},
              {},
              {N_("&Close window"), "C-w", "close"},
              {N_("E&xit"), "M-x", "quit"}}},
            {N_("&Edit"),
             {{N_("&New contact..."), "F9", "new"},
              {N_("&Edit..."), "F4", "edit"},
              {N_("Dupl&icate"), "C-d", "duplicate"},
              {N_("&Delete"), "F8", "delete"},
              {},
              {N_("&Undo"), "C-z", "undo"},
              {N_("&Redo"), "C-y", "redo"},
              {},
              {N_("&Copy the card"), "C-c", "copy"},
              {N_("Copy the e&mail"), "", "copy_email"},
              {N_("Copy the &phone"), "", "copy_phone"},
              {N_("All emails of the &list"), "", "copy_emails"},
              {},
              {N_("&Join duplicates..."), "", "merge"}}},
            {N_("&Search"),
             {{N_("&Find..."), "F7", "find"},
              {N_("&Group..."), "F5", "groups"},
              {N_("&Birthdays ahead"), "", "birthdays"}}},
            {N_("&Tools"), {{N_("&Letter to the person"), "F6", "letter"}}},
            {N_("&View"), view_rows()},
            window_menu(),
            help_menu()};
}

// ================================================================ data
void Contacts::doc_changed() {
    chosen_.reset();
    query_.clear();
    group_.reset();
    top_ = 0;
}

std::vector<Book::Entry> Contacts::rows() const {
    const std::vector<std::string> words = str::words(str::lower(narrow(query_)));
    std::vector<Book::Entry> out;
    for (const Book::Entry& entry : book().sorted()) {
        const std::vector<std::string> own = group_ ? entry.person->groups() : std::vector<std::string>();
        if ((!group_ || std::find(own.begin(), own.end(), *group_) != own.end()) &&
            std::all_of(words.begin(), words.end(),
                        [&](const std::string& word) { return str::contains(entry.search, word); })) {
            out.push_back(entry);
        }
    }
    return out;
}

std::optional<Book::Entry> Contacts::current() const {
    const std::vector<Book::Entry> all = rows();
    const auto found =
        std::find_if(all.begin(), all.end(), [&](const Book::Entry& e) { return e.number == chosen_; });
    return all.empty() ? std::nullopt : std::optional(found == all.end() ? all.front() : *found);
}

// Labels and texts; a line without a label goes on with the one above.
std::vector<std::pair<std::string, std::string>> Contacts::card(const Person& p) const {
    std::vector<std::pair<std::string, std::string>> out;
    const auto put = [&](const std::string& label, const std::string& text) {
        if (!text.empty()) {
            out.emplace_back(label, text);
        }
    };
    const auto put_lines = [&](const std::string& label, const std::vector<std::string>& lines) {
        for (size_t i = 0; i < lines.size(); ++i) {
            out.emplace_back(i == 0 ? label : "", lines[i]);
        }
    };
    put(_s("Organization"), p.org == p.shown() ? "" : p.org);
    put(_s("Position"), p.job);
    for (const auto& [kind, value] : p.phones) {
        std::string label = _s("Phone");
        for (const auto& [id, name] : phone_kinds()) {
            label += !kind.empty() && id == kind ? ", " + name : "";
        }
        put(label, value);
    }
    for (const Person::Contact& email : p.emails) {
        put(_s("Email"), email.value);
    }
    put_lines(_s("Address"), p.address.lines());
    for (const Person::Another& another : p.more_addresses) {
        put(_s("Address"), str::join(another.address.lines(), ", "));
    }
    put(_s("Website"), p.url);
    if (p.birthday) {
        put(_s("Birthday"), p.birthday_text() + age_text(p));
    }
    put(_s("Group"), p.group);
    if (!p.notes.empty()) {
        put_lines(_s("Notes"), str::split(p.notes, '\n'));
    }
    return out;
}

// ================================================================ drawing
std::optional<Screen::Place> Contacts::draw_body(const Ui::Box& box) {
    Screen& screen = ui().screen();
    for (int i = 0; i < box.height; ++i) {
        screen.fill(box.row + i, 0, box.width, style(Role::text));
    }
    const std::vector<Book::Entry> all = rows();
    const auto now = current();
    const int width = std::clamp(box.width * 2 / 5, 24, 44);
    zones_.clear();

    screen.fill(box.row, 0, box.width, style(Role::input));  // what is typed
    const int col = put(ui(), box.row, 1, _s("Search:") + " ", style(Role::linenum_cur)) + 1;
    const std::string query = narrow(query_);
    put(ui(), box.row, col, query, style(Role::input), width);
    const std::string right = (group_ ? *group_ + "  " : "") + str::say("Contacts: %d", all.size());
    put(ui(), box.row, box.width - str::width(right) - 1, right, style(Role::special));
    const Screen::Place cursor{box.row, std::min(box.width - 1, col + str::width(query))};

    page_ = box.height - 1;
    const Index count = std::ssize(all);
    const auto at = std::find_if(all.begin(), all.end(),
                                 [&](const Book::Entry& e) { return now && e.number == now->number; }) -
                    all.begin();
    top_ = std::max(at - page_ + 1, std::min(top_, at));
    top_ = std::max<Index>(0, std::min(top_, count - page_));
    for (int i = 0; i < page_; ++i) {
        const int row = box.row + 1 + i;
        screen.put(row, width, U"│", style(Role::eof));
        if (top_ + i >= count) {
            continue;
        }
        const Book::Entry& entry = all[static_cast<size_t>(top_ + i)];
        const Style& look = style(top_ + i == at ? Role::list_sel : Role::text);
        screen.fill(row, 0, width, look);
        put(ui(), row, 1, str::clip(entry.person->shown(), width - 2), look);
        zones_.push_back({row, entry.number});
    }
    if (count > page_) {
        ui().draw_scrollbar(box.row + 1, width, page_, top_, count);
    }
    if (now) {
        draw_card(*now->person, {box.row + 2, width + 2, box.height - 2, box.width - width - 3});
        return cursor;
    }
    const std::string text =
        !query_.empty() || group_
            ? _s("Nothing found. Esc - all contacts")
            : _s("The address book is empty. F9 - a new contact, File - Import: vCard or CSV "
                 "from the phone or mail.");
    int row = box.row + 1;
    for (const std::string& line : str::wrap(text, width - 4)) {
        if (row < box.row + box.height) {
            put(ui(), row++, 2, line, style(Role::special));
        }
    }
    return cursor;
}

void Contacts::draw_card(const Person& person, const Ui::Box& box) {
    if (box.height < 3) {
        return;
    }
    const std::string name = person.full();
    put(ui(), box.row, box.col, str::clip(name.empty() ? person.shown() : name, box.width),
        palette().syntax(Syntax::tag, false));
    put(ui(), box.row + 1, box.col, str::repeat("─", box.width), style(Role::eof));
    const auto lines = card(person);
    int labels = 0;
    for (const auto& [label, text] : lines) {
        labels = std::max(labels, str::width(label));
    }
    labels = std::min(labels + 2, box.width / 2);
    int row = box.row + 2;
    const int end = box.row + box.height;
    for (const auto& [label, text] : lines) {
        if (row >= end) {
            break;
        }
        put(ui(), row, box.col, str::clip(label, labels - 1), style(Role::special));
        std::vector<std::string> wrapped = str::wrap(text, std::max(5, box.width - labels));
        wrapped.resize(std::max<size_t>(1, wrapped.size()));
        for (const std::string& line : wrapped) {
            if (row < end) {
                put(ui(), row, box.col + labels, line, style(Role::text));
            }
            ++row;
        }
    }
}

Text Contacts::status_left(int width) const {
    const Text hint = U"   " + say("Type to search   Enter - edit   F9 - new");
    return PersonalApp::status_left(std::max(10, width - static_cast<int>(textutil::display_width(hint)))) +
           hint;
}

// ================================================================ keys
void Contacts::move(Index step) {
    const std::vector<Book::Entry> all = rows();
    const auto now = current();
    if (now) {
        const auto at = std::find_if(all.begin(), all.end(),
                                     [&](const Book::Entry& e) { return e.number == now->number; }) -
                        all.begin();
        chosen_ = all[static_cast<size_t>(std::clamp<Index>(at + step, 0, std::ssize(all) - 1))].number;
    }
}

bool Contacts::on_key(const Event& event) {
    if (!has_doc()) {
        return false;
    }
    if (event.kind == Event::Kind::paste) {
        Text text = event.text;
        std::replace(text.begin(), text.end(), U'\n', U' ');
        query_ += textutil::strip(text);
        return true;
    }
    const std::string& key = event.key;
    const Index all = std::ssize(book().people);
    if (key == "Up" || key == "Down") {
        move(key == "Down" ? 1 : -1);
    } else if (key == "PgUp" || key == "PgDn") {
        move(key == "PgDn" ? page_ : -page_);
    } else if (key == "Home" || key == "End") {
        move(key == "End" ? all : -all);
    } else if (key == "Enter") {
        execute(current() ? "edit" : "new");
    } else if (key == "Backspace") {
        if (!query_.empty()) {
            query_.pop_back();
        }
    } else if (key == "Esc") {
        if (query_.empty()) {
            group_.reset();
        }
        query_.clear();
    } else if (event.character >= U' ') {
        if ((event.character != U' ' || !query_.empty()) && all > 0) {
            query_ += event.character;
        }
    } else {
        return false;
    }
    return true;
}

void Contacts::on_mouse(const Mouse& mouse) {
    if (mouse.action == Mouse::Action::wheel_up || mouse.action == Mouse::Action::wheel_down) {
        move(mouse.action == Mouse::Action::wheel_down ? 3 : -3);
        return;
    }
    if (mouse.action != Mouse::Action::press || mouse.button != 1) {
        return;
    }
    for (const Zone& zone : zones_) {
        if (zone.line == mouse.row) {
            const auto before = current();
            chosen_ = zone.number;
            if (ui().is_double_click(mouse.row, 0) && before && before->number == zone.number) {
                edit();
            }
            return;
        }
    }
}

// ================================================================ commands
void Contacts::add_commands() {
    command("new", [this] {
        Person like;
        like.group = group_.value_or("");
        add_person(like);
    });
    command("edit", [this] { edit(); });
    command("delete", [this] { erase(); });
    command("duplicate", [this] {
        if (const auto now = current()) {
            Person like = *now->person;
            like.uid.clear();
            like.extra.clear();
            add_person(like);
        }
    });
    command("find", [this] {
        query_.clear();
        message(_s("Type a name, a phone or a word from the notes"));
    });
    command("groups", [this] { choose_group(); });
    command("copy", [this] {
        if (const auto now = current()) {
            const Person& p = *now->person;
            std::string text = p.full().empty() ? p.shown() : p.full();
            for (const auto& [label, line] : card(p)) {
                text += "\n" + (label.empty() ? "  " : label + ": ") + line;
            }
            set_clip(text);
            message(_s("Copied"));
        }
    });
    command("copy_email", [this] {
        const auto now = current();
        copy_first(now ? now->person->emails : std::vector<Person::Contact>());
    });
    command("copy_phone", [this] {
        const auto now = current();
        copy_first(now ? now->person->phones : std::vector<Person::Contact>());
    });
    command("copy_emails", [this] {
        std::vector<std::string> all;
        for (const Book::Entry& entry : rows()) {
            if (!entry.person->emails.empty()) {
                all.push_back(entry.person->emails[0].value);
            }
        }
        set_clip(str::join(all, ", "));
        message(str::say("Copied emails: %d", all.size()));
    });
    command("birthdays", [this] { show_birthdays(); });
    command("import", [this] { import(); });
    command("merge", [this] { join_doubles(); });
    command("export", [this] { export_table(); });
    command("labels", [this] { make_labels(); });
    command("letter", [this] { write_letter(); });
}

std::vector<std::string> Contacts::groups() const {
    std::set<std::string> found;
    for (const auto& [number, person] : book().people) {
        for (const std::string& group : person->groups()) {
            found.insert(group);
        }
    }
    std::vector<std::string> out(found.begin(), found.end());
    std::stable_sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) {
        return str::lower(a) < str::lower(b);
    });
    return out;
}

void Contacts::choose_group() {
    std::vector<std::string> items = groups();
    if (items.empty()) {
        message(_s("There are no groups yet. Type the name of a group into a contact"));
        return;
    }
    items.insert(items.begin(), _s("All contacts"));
    const auto at = group_ ? std::find(items.begin() + 1, items.end(), *group_) : items.end();
    if (const auto i = choose_one(ui(), _s("Group"), items,
                                  at == items.end() ? 0 : static_cast<size_t>(at - items.begin()))) {
        group_ = *i > 0 ? std::optional(items[*i]) : std::nullopt;
    }
}

std::optional<Person> Contacts::form(const std::string& title, const Person& p) {
    std::vector<Person::Contact> phones = p.phones, emails = p.emails;
    for (const char* kind : {p.phones.empty() ? "cell" : "work", "home", ""}) {
        if (phones.size() < 3) {
            phones.push_back({kind, ""});
        }
    }
    emails.resize(std::max<size_t>(2, emails.size()));
    const std::string street = str::replace(p.address.street, "\n", ", ");
    Form form(ui(), title, 72);
    form.edit("last", _s("&Last name:"), p.last)
        .edit("first", _s("&First name:"), p.first)
        .edit("middle", _s("&Middle name:"), p.middle)
        .edit("org", _s("&Organization:"), p.org)
        .edit("job", _s("&Position:"), p.job);
    for (size_t i = 0; i < phones.size(); ++i) {
        std::string kind = _s("other");
        for (const auto& [id, name] : phone_kinds()) {
            kind = id == phones[i].kind ? name : kind;
        }
        form.edit("tel" + std::to_string(i), _s("Phone") + " (" + kind + "):", phones[i].value);
    }
    for (size_t i = 0; i < emails.size(); ++i) {
        form.edit("mail" + std::to_string(i), _s("Email") + (i > 0 ? " " + std::to_string(i + 1) : "") + ":",
                  emails[i].value);
    }
    form.edit("street", _s("&Street, house:"), street)
        .edit("city", _s("&City:"), p.address.city)
        .edit("region", _s("&Region:"), p.address.region)
        .edit("code", _s("Postal co&de:"), p.address.code)
        .edit("country", _s("Co&untry:"), p.address.country)
        .edit("url", _s("&Website:"), p.url)
        .edit("birthday", _s("&Birthday:"), p.birthday_text())
        .edit("group", _s("&Group:"), p.group, wide_all(groups()))
        .text("notes", _s("&Notes:"), p.notes, 3);
    const auto read = [&](const Form& typed) {
        Person out = p;
        out.last = typed.trimmed("last");
        out.first = typed.trimmed("first");
        out.middle = typed.trimmed("middle");
        if (std::tie(out.last, out.first, out.middle) != std::tie(p.last, p.first, p.middle)) {
            out.name.clear();
        }
        out.org = typed.trimmed("org");
        out.job = typed.trimmed("job");
        const auto contacts = [&](const std::vector<Person::Contact>& was, const std::string& name) {
            std::vector<Person::Contact> found;
            for (size_t i = 0; i < was.size(); ++i) {
                if (std::string value = typed.trimmed(name + std::to_string(i)); !value.empty()) {
                    found.push_back({was[i].kind, std::move(value)});
                }
            }
            return found;
        };
        out.phones = contacts(phones, "tel");
        out.emails = contacts(emails, "mail");
        const std::string new_street = typed.trimmed("street");
        out.address = {new_street == street ? p.address.street : new_street, typed.trimmed("city"),
                       typed.trimmed("region"), typed.trimmed("code"), typed.trimmed("country")};
        out.url = typed.trimmed("url");
        const auto birthday = parse_birthday(typed["birthday"]);
        out.birthday = birthday ? std::optional(birthday->date) : std::nullopt;
        out.no_year = birthday && birthday->no_year;
        out.group = typed.trimmed("group");
        out.notes = str::trim(typed["notes"]);
        return out;
    };
    form.verify([&](const Form& typed) -> std::string {
        const Person now = read(typed);
        if (!now.birthday && !typed.trimmed("birthday").empty()) {
            return str::say("This is not a date: %s", typed["birthday"]);
        }
        const bool is_empty = card(now).empty() && now.last.empty() && now.first.empty() &&
                              now.middle.empty() && now.org.empty();
        return is_empty ? _s("The card is empty") : "";
    });
    return form.run() ? std::optional(read(form)) : std::nullopt;
}

void Contacts::add_person(const Person& like) {
    if (const auto p = form(_s("New contact"), like)) {
        const Book::Edit edit(book());
        chosen_ = book().add(*p);
        query_.clear();
    }
}

void Contacts::edit() {
    const auto now = current();
    if (!now) {
        execute("new");
        return;
    }
    if (auto p = form(now->person->shown(), *now->person)) {
        const Book::Edit edit(book());
        book().set(now->number, std::move(*p));
        chosen_ = now->number;
    }
}

void Contacts::erase() {
    const auto now = current();
    if (!now) {
        return;
    }
    move(1);
    if (chosen_ == now->number) {  // it was the last one
        move(-1);
    }
    const Book::Edit edit(book());
    book().erase(now->number);
    message(str::say("Deleted: %s   Ctrl+Z - undo", now->person->shown()));
}

void Contacts::copy_first(const std::vector<Person::Contact>& values) {
    if (values.empty()) {
        message(_s("There is none in this card"));
        return;
    }
    set_clip(values[0].value);
    message(str::say("Copied: %s", values[0].value));
}

void Contacts::show_birthdays() {
    struct Row {
        Date date;
        std::string name, age;
        int number;
    };
    const Date today = dates::today();
    std::vector<Row> found;
    for (const auto& [number, p] : book().people) {
        if (p->birthday) {
            const Date d = next_birthday(*p->birthday, today);
            found.push_back({d, p->full().empty() ? p->shown() : p->full(),
                             p->no_year ? "" : str::say("turns %d", d.year - p->birthday->year), number});
        }
    }
    if (found.empty()) {
        message(_s("No birthdays are written down yet"));
        return;
    }
    std::sort(found.begin(), found.end(),
              [](const Row& a, const Row& b) { return std::tie(a.date, a.name) < std::tie(b.date, b.name); });
    std::vector<std::string> items;
    for (const Row& row : found) {
        items.push_back(dates::show(row.date) + "  " + row.name + "  " + row.age);
    }
    if (const auto i = choose_one(ui(), _s("Birthdays ahead"), items)) {
        query_.clear();
        group_.reset();
        chosen_ = found[*i].number;
    }
}

// ================================================================ import and export
void Contacts::import() {
    const auto file = ui().choose_file({say("Import into my contacts"), folder()});
    if (!file) {
        return;
    }
    std::vector<Person> found;
    const std::string ext = ext_of(*file);
    if (ext == ".vcf" || ext == ".vcard") {
        Book other;
        if (!read(other, *file)) {
            return;
        }
        for (const auto& [number, person] : other.people) {
            found.push_back(*person);
        }
    } else {
        try {
            const Bytes data = files::read(*file).data;
            found = ext == ".csv" || ext == ".tsv" || ext == ".txt" ? people_of_table(sheetio::read_csv(data))
                                                                    : read_people(data);
        } catch (const std::exception& error) {
            ui().message(say("Error"),
                         say("Cannot open file:\n%s\n%s", paths::to_text(*file), error_text(error)), true);
            return;
        }
    }
    if (found.empty()) {
        ui().message(say("Import"),
                     say("No contacts were found in this file.\nThe first line of a table should have "
                         "headings: Name, Phone, Email..."),
                     true);
        return;
    }
    begin();
    std::set<std::string> have;
    for (const auto& [number, person] : book().people) {
        have.insert(key_of(*person));
    }
    int added = 0;
    const Book::Edit edit(book());
    for (const Person& p : found) {
        if (!have.contains(key_of(p))) {
            book().add(p);
            ++added;
        }
    }
    message(str::say("Added: %d, were here already: %d", added, std::ssize(found) - added));
}

// People with the same name, phone or email become one record.
void Contacts::join_doubles() {
    using Group = std::vector<Book::Entry>;
    std::vector<Group> all;
    std::map<std::string, size_t> known;
    for (const Book::Entry& entry : book().sorted()) {
        std::vector<std::string> keys{"n" + str::lower(entry.person->shown())};
        for (const Person::Contact& c : entry.person->phones) {
            keys.push_back("t" + last_digits(c.value));
        }
        for (const Person::Contact& c : entry.person->emails) {
            keys.push_back("e" + str::lower(c.value));
        }
        std::erase_if(keys, [](const std::string& key) { return key.size() < 2; });
        size_t group = all.size();
        for (const std::string& key : keys) {
            if (const auto same = known.find(key); same != known.end()) {
                group = same->second;
                break;
            }
        }
        if (group == all.size()) {
            all.emplace_back();
        }
        all[group].push_back(entry);
        for (const std::string& key : keys) {
            known.try_emplace(key, group);
        }
    }
    std::erase_if(all, [](const Group& group) { return group.size() < 2; });
    if (all.empty()) {
        message(_s("No duplicates were found"));
        return;
    }
    int done = 0;
    for (const Group& group : all) {
        std::string text;
        for (const Book::Entry& entry : group) {
            std::vector<std::string> values;
            for (const auto* contacts : {&entry.person->phones, &entry.person->emails}) {
                for (const Person::Contact& c : *contacts) {
                    values.push_back(c.value);
                }
            }
            text += entry.person->shown() + "  " + str::join(values, ", ") + "\n";
        }
        const int answer = ui().ask({say("Join duplicates"),
                                     wide(text + _s("Is this one person?")),
                                     {say("&Yes"), say("&No"), say("&Stop")}});
        if (answer != 0 && answer != 1) {
            break;
        }
        if (answer == 0) {
            const Book::Edit edit(book());
            Person one = *group[0].person;
            for (size_t i = 1; i < group.size(); ++i) {
                one = join_people(one, *group[i].person);
                book().erase(group[i].number);
            }
            book().set(group[0].number, std::move(one));
            ++done;
        }
    }
    message(str::say("Joined: %d", done));
}

std::vector<std::vector<std::string>> Contacts::table() const {
    std::vector<std::vector<std::string>> out;
    for (const Book::Entry& entry : rows()) {
        const auto fields = entry.person->fields();
        if (out.empty()) {
            std::vector<std::string>& heads = out.emplace_back();
            for (const auto& [name, value] : fields) {
                heads.push_back(name);
            }
        }
        std::vector<std::string>& row = out.emplace_back();
        for (const auto& [name, value] : fields) {
            row.push_back(value);
        }
    }
    return out;
}

std::string Contacts::as_text() {
    std::vector<std::vector<std::string>> out;
    for (const std::vector<std::string>& row : table()) {
        out.push_back({row[0], row[4], row[6], row[8], row[11]});  // name, organization, phone, mail, city
    }
    return framed(out);
}

void Contacts::export_table() {
    export_as(_s("Export"), {{".csv", "CSV"}, {".html", "HTML"}}, [&](const std::string& ext) {
        std::vector<std::vector<std::string>> all = table();
        if (ext == ".csv") {
            return csv_of(all);
        }
        for (size_t i = all.empty() ? 0 : all[0].size(); i-- > 0;) {  // without columns that say nothing
            if (std::all_of(all.begin() + 1, all.end(), [&](const auto& row) { return row[i].empty(); })) {
                for (std::vector<std::string>& row : all) {
                    row.erase(row.begin() + static_cast<Index>(i));
                }
            }
        }
        return html_of(_s("Contacts"), all);
    });
}

void Contacts::make_labels() {
    std::vector<PersonPtr> people;
    for (const Book::Entry& entry : rows()) {
        if (!entry.person->address.empty()) {
            people.push_back(entry.person);
        }
    }
    if (people.empty()) {
        message(_s("None of these contacts has an address"));
        return;
    }
    Form form(ui(), _s("Labels for envelopes"));
    form.choice("columns", _s("&Labels in a row:"), {{"1", "1"}, {"2", "2"}, {"3", "3"}, {"4", "4"}}, "3")
        .edit("width", _s("&Width of a label, letters:"), "26")
        .edit("height", _s("&Height of a label, lines:"), "8");
    const auto number = [](const Form& typed, const char* name) {
        return static_cast<int>(str::to_int(typed.trimmed(name)));
    };
    form.verify([&](const Form& typed) {
        const int width = number(typed, "width"), height = number(typed, "height");
        return width >= 5 && width <= 100 && height >= 3 && height <= 40 ? "" : _s("Not a suitable number");
    });
    if (form.run()) {
        office_.new_text(*this, say("Labels"),
                         wide(envelope_labels(people, number(form, "columns"), number(form, "width"),
                                              number(form, "height"))));
    }
}

void Contacts::write_letter() {
    const auto now = current();
    if (!now) {
        return;
    }
    const Person& p = *now->person;
    const std::string margin(40, ' ');
    std::vector<std::string> lines{p.full()};
    if (!p.org.empty() && p.org != p.full()) {
        lines.push_back(p.org);
    }
    const std::vector<std::string> address = p.address.lines();
    lines.insert(lines.end(), address.begin(), address.end());
    std::string text;
    for (const std::string& line : lines) {
        text += margin + line + "\n";
    }
    const std::string first = str::trim(p.first + " " + p.middle);
    text += "\n" + margin + dates::show(dates::today()) + "\n\n" +
            str::say("Dear %s,", first.empty() ? p.full() : first) + "\n\n";
    office_.new_text(*this, wide(p.shown()), wide(text));
}

}  // namespace dornix
