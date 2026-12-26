#include "app.h"

#include <algorithm>

#include "i18n.h"
#include "office_help.h"
#include "paths.h"
#include "printing.h"
#include "sysinfo.h"
#include "to_pdf.h"
#include "unicode.h"

namespace dornix {
namespace {

using std::chrono::milliseconds;
using Clock = std::chrono::steady_clock;

int columns(TextView text) {
    return static_cast<int>(textutil::display_width(text));
}

struct Binding {
    const char* key;
    const char* command;
};
constexpr Binding kBindings[] = {
    {"F1", "help"},     {"F2", "save"},         {"C-s", "save"},       {"S-F2", "save_as"},
    {"F3", "open"},     {"C-o", "open"},        {"F6", "next_doc"},    {"S-F6", "prev_doc"},
    {"F10", "menu"},    {"M-x", "quit"},        {"C-q", "quit"},       {"S-F10", "quit"},
    {"C-n", "new"},     {"C-w", "close"},       {"C-z", "undo"},       {"C-y", "redo"},
    {"C-p", "print"},   {"C-c", "copy"},        {"C-Ins", "copy"},     {"C-x", "cut"},
    {"S-Del", "cut"},   {"C-v", "paste"},       {"S-Ins", "paste"},    {"M-q", "home"},
    {"F11", "home"},    {"C-F6", "next_app"},   {"M-=", "calc"},       {"C-F9", "calc"},
    {"F7", "find"},     {"C-f", "find"},        {"S-F7", "find_next"}, {"C-l", "find_next"},
    {"C-r", "replace"}, {"M-0", "window_list"},
};

bool knows(const FileKinds& kinds, const std::string& ext) {
    return std::any_of(kinds.begin(), kinds.end(), [&](const auto& kind) { return kind.first == ext; });
}

std::filesystem::path with_ext(std::filesystem::path name, const std::string& ext) {
    name += ext;
    return name;
}

}  // namespace

std::string error_text(const std::exception& error) {
    const auto* system = dynamic_cast<const std::system_error*>(&error);
    return system != nullptr                                        ? system->code().message()
           : dynamic_cast<const std::bad_alloc*>(&error) != nullptr ? _s("Not enough memory")
                                                                    : error.what();
}

App::App(Office& office) : Program(office) {
    for (const Binding& b : kBindings) {
        bindings_[b.key] = b.command;
    }
    command("home", [this] { leave(nullptr); });
    command("next_app", [this] { office_.switch_from(*this); });
    command("exit_office", [this] { office_.ask_exit(*this); });
    command("menu", [this] { run_menu(1); });
    command("quit", [this] {
        if (may_quit()) {
            shut();
            leave(nullptr);
        }
    });
    command("calc", [this] {
        if (const auto answer = office_.calculate(*this)) {
            on_calculated(*answer);
        }
    });
    command("undo", [this] {
        if (!doc().undo()) {
            message(_s("Nothing to undo"));
        }
    });
    command("redo", [this] {
        if (!doc().redo()) {
            message(_s("Nothing to redo"));
        }
    });
    command("help", [this] { help(); });
    command("about", [this] { show_about(office_); });
    command("language", [this] { office_.choose_language(); });
    command("theme", [this] { office_.choose_theme(); });
    command("toggle_bold", [this] {
        office_.toggle(&Config::bold);
        office_.apply_settings();
    });
    command("toggle_fkeys", [this] { office_.toggle(&Config::fkey_bar); });
    command("toggle_mouse", [this] {
        office_.toggle(&Config::mouse);
        office_.apply_mouse();
        message(say("Mouse %s",
                    tr(office_.config.mouse ? N_("enabled")
                                            : N_("disabled (you can select text with the terminal)"))));
    });
    command("window_list", [this] { window_list(); });
    command("next_doc", [this] {
        active_ = (active_ + 1) % docs_.size();
        doc_changed();
    });
    command("prev_doc", [this] {
        active_ = (active_ + docs_.size() - 1) % docs_.size();
        doc_changed();
    });
    command("new", [this] {
        docs_.push_back(make_doc());
        active_ = docs_.size() - 1;
        doc_changed();
    });
    command("open", [this] {
        if (const auto file = ui().choose_file({say("Open file"), folder()})) {
            office_.open(*file, *this);
        }
    });
    command("recent", [this] {
        if (const auto file = office_.choose_recent(*this)) {
            office_.open(*file, *this);
        }
    });
    command("save", [this] { save(docs_[active_]); });
    command("save_as", [this] { save_as(docs_[active_]); });
    command("close", [this] { close(); });
    command("password", [this] {
        const DocPtr d = docs_[active_];
        passwords_.manage(
            d->lock, [&](bool unprotect) { return save(d, {}, unprotect); }, [&] { return d->file; });
    });
    command("print", [this] { print_text(as_text()); });
}

void App::ready() {
    keys_ = function_keys();
    settings_changed();
}

void App::settings_changed() {
    std::vector<MenuRows> all = menus();
    all.insert(all.begin(), office_menu());
    menu_bar_.build(all, menu_letters(), [this](const std::string& name) {
        return is_available(name) && (name != "password" || office_.config.encryption);
    });
}

// ================================================================ menus
MenuRows App::file_menu(std::vector<MenuRow> extra) {
    MenuRows menu{N_("&File"),
                  {{N_("&New"), "C-n", "new"},
                   {N_("&Open..."), "F3", "open"},
                   {N_("&Recent files..."), "", "recent"},
                   {},
                   {N_("&Save"), "F2", "save"},
                   {N_("Save &as..."), "S-F2", "save_as"},
                   {N_("Encr&ypt with password..."), "", "password"},
                   {}}};
    menu.rows.insert(menu.rows.end(), extra.begin(), extra.end());
    menu.rows.insert(menu.rows.end(), {{N_("&Print..."), "C-p", "print"},
                                       {},
                                       {N_("&Close window"), "C-w", "close"},
                                       {N_("E&xit"), "M-x", "quit"}});
    return menu;
}

std::vector<MenuRow> App::view_rows() {
    return {{N_("&Function key bar"), "", "toggle_fkeys"},
            {N_("Color &theme..."), "", "theme"},
            {N_("&Mouse"), "", "toggle_mouse"},
            {N_("B&old fonts"), "", "toggle_bold"},
            {N_("&Language..."), "", "language"}};
}

MenuRows App::window_menu(std::vector<MenuRow> extra) {
    MenuRows menu{N_("&Window"),
                  {{N_("&Next"), "F6", "next_doc"},
                   {N_("&Previous"), "S-F6", "prev_doc"},
                   {N_("&List of windows..."), "M-0", "window_list"}}};
    menu.rows.insert(menu.rows.end(), extra.begin(), extra.end());
    return menu;
}

MenuRows App::help_menu() {
    return {N_("&Help"), {{N_("&Keys"), "F1", "help"}, {N_("&About"), "", "about"}}};
}

void App::run_menu(int which) {
    const std::string chosen = menu_bar_.run(ui(), which,
                                             {bindings_, [this] { draw(); },
                                              [this](const std::string& name) {
                                                  const Config& config = office_.config;
                                                  return name == "toggle_fkeys"   ? config.fkey_bar
                                                         : name == "toggle_mouse" ? config.mouse
                                                         : name == "toggle_bold"  ? config.bold
                                                         : name == "password"
                                                             ? has_doc() && doc().lock != nullptr
                                                             : is_checked(name);
                                              }});
    if (!chosen.empty()) {
        execute(chosen);
    }
}

bool App::execute(const std::string& name) {
    const auto found = commands_.find(name);
    if (found == commands_.end() || !is_available(name)) {
        return false;
    }
    found->second();
    return true;
}

// ================================================================ drawing
void App::draw() {
    Screen& screen = ui().screen();
    const auto [rows, cols] = screen.size();
    cursor_.reset();
    drawn_ = true;
    if (rows < 8 || cols < 30) {
        screen.clear();
        screen.put(0, 0, say("Window too small"), {});
        return;
    }
    menu_bar_.draw(ui(), wide(title()), wide(title()));
    int row = 1;
    tabs_row_.reset();
    if (docs_.size() > 1) {
        tabs_row_ = row++;
        draw_tabs(*tabs_row_);
    }
    int bottom = rows - 1;
    keys_row_.reset();
    if (office_.config.fkey_bar && !keys_.empty()) {
        keys_row_ = bottom--;
        key_bar_.draw(ui(), *keys_row_, keys_);
    }
    body_ = {row, 0, bottom - row, cols};
    if (docs_.empty() && make_doc() != nullptr) {  // while the first file is being opened
        for (int i = 0; i < body_.height; ++i) {
            screen.fill(body_.row + i, 0, cols, style(Role::text));
        }
        screen.fill(bottom, 0, cols, style(Role::status));
        return;
    }
    cursor_ = draw_body(body_);
    draw_status(bottom);
}

void App::draw_tabs(int row) {
    Screen& screen = ui().screen();
    const int cols = screen.size().cols;
    screen.fill(row, 0, cols, style(Role::tabs));
    std::vector<Text> labels;
    for (size_t i = 0; i < docs_.size(); ++i) {
        labels.push_back((i < 9 ? say(" %d:", i + 1) : Text(U" ")) + wide(docs_[i]->name()) +
                         (docs_[i]->is_modified() ? U"* " : U" "));
    }
    size_t start = 0;
    int width = 0;
    for (size_t i = 0; i <= active_; ++i) {
        width += columns(labels[i]) + 1;
    }
    while (width > cols && start < active_) {
        width -= columns(labels[start++]) + 1;
    }
    tab_zones_.clear();
    int col = 0;
    for (size_t i = start; i < labels.size() && col < cols; ++i) {
        const int used = screen.put(row, col, labels[i], style(i == active_ ? Role::tab_active : Role::tabs));
        tab_zones_.push_back({col, col + used, i});
        col += used;
        screen.put(row, col++, U"│", style(Role::tabs));
    }
}

void App::draw_box(const Ui::Box& box, const std::string& title, bool focused) {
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

Text App::status_left(int width) const {
    if (!has_doc()) {
        return {};
    }
    return clip_start(
        doc().file.empty() ? wide(doc().name()) : paths::shorten_home(paths::to_text(doc().file)), width);
}

void App::draw_status(int row) {
    Screen& screen = ui().screen();
    const int cols = screen.size().cols;
    screen.fill(row, 0, cols, style(Role::status));
    std::vector<Part> parts = status_parts();
    if (has_doc() && doc().lock) {
        parts.push_back({say(" CRYPT "), Role::status_acc});
    }
    const auto width_of_all = [&] {
        int width = 0;
        for (const Part& part : parts) {
            width += columns(part.text);
        }
        return width;
    };
    while (!parts.empty() && width_of_all() > cols * 2 / 3) {
        parts.erase(parts.begin());
    }
    const int right = width_of_all();
    const int room = cols - right - 2;
    int col = 1;
    if (message_) {
        screen.put(row, 1, message_->text, style(message_->error ? Role::status_mod : Role::status_hi), room);
    } else {
        if (has_doc() && doc().is_modified()) {
            col += screen.put(row, col, say(" MOD "), style(Role::status_mod)) + 1;
        }
        if (has_doc() && doc().read_only) {
            col += screen.put(row, col, say(" READ-ONLY "), style(Role::status_mod)) + 1;
        }
        screen.put(row, col, status_left(std::max(1, room - col)), style(Role::status), room - col);
    }
    col = cols - right;
    for (const Part& part : parts) {
        col += screen.put(row, col, part.text, style(part.role));
    }
}

void App::message(const Text& text, bool error) {
    Text line = text;
    std::replace(line.begin(), line.end(), U'\n', U' ');
    message_ = Message{line, error, Clock::now()};
}

void App::busy(const Text& text) {
    if (!office_.is_current(*this)) {
        office_.current().busy(text);
        office_.current().quiet();
        return;
    }
    message(text);
    draw();
    ui().show();
}

// ================================================================ the main loop
void App::loop() {
    while (running_) {
        draw();
        office_.show_cursor_shape(office_.config.cursor);
        ui().show(cursor_);
        auto event = ui().read(milliseconds(1000));
        if (!event) {
            safely([this] { on_idle(); });
            continue;
        }
        dispatch(*event);
        for (int i = 0; i < 200 && running_; ++i) {  // keys typed ahead: without drawing in between
            event = ui().read(milliseconds(0));
            if (!event) {
                break;
            }
            dispatch(*event);
        }
        autosave(true);
    }
}

// An error in a command must not take the unsaved work with it.
void App::safely(const std::function<void()>& action) {
    try {
        action();
    } catch (const std::exception& error) {
        message(say("Error: %s", error_text(error)), true);
    }
}

void App::dispatch(const Event& event) {
    const bool by_itself = event.kind == Event::Kind::resize ||
                           (event.kind == Event::Kind::mouse && event.mouse.action == Mouse::Action::release);
    if (message_ && !by_itself && Clock::now() - message_->time > milliseconds(300)) {
        message_.reset();
    }
    safely([&] {
        if (event.kind == Event::Kind::mouse && !drawn_) {
            draw();  // the click was made on what the screen should show by now
        }
        drawn_ = false;
        handle(event);
    });
}

void App::handle(const Event& event) {
    if (event.kind == Event::Kind::resize) {
        return;
    }
    if (event.kind == Event::Kind::mouse) {
        handle_mouse(event.mouse);
        return;
    }
    if (on_key(event) || event.kind != Event::Kind::key) {
        return;
    }
    if (const auto bound = bindings_.find(event.key); bound != bindings_.end() && execute(bound->second)) {
        return;
    }
    if (const Text name = wide(event.key); name.size() == 3 && name.starts_with(U"M-")) {
        const char32_t letter = name[2];
        if (letter >= U'1' && letter <= U'9' && has_doc()) {
            if (const size_t index = letter - U'1'; index < docs_.size()) {
                active_ = index;
                doc_changed();
            }
            return;
        }
        if (const int menu = menu_bar_.for_letter(letter); menu >= 0) {
            run_menu(menu);
        }
    }
}

void App::handle_mouse(const Mouse& mouse) {
    const bool pressed = mouse.action == Mouse::Action::press && mouse.button == 1;
    if (pressed && (mouse.row == 0 || tabs_row_ == mouse.row || keys_row_ == mouse.row) && !may_switch()) {
        return;
    }
    if (pressed && mouse.row == 0) {
        if (const int menu = menu_bar_.at(mouse.col); menu >= 0) {
            run_menu(menu);
        }
        return;
    }
    if (pressed && tabs_row_ == mouse.row) {
        for (const Zone& zone : tab_zones_) {
            if (zone.begin <= mouse.col && mouse.col < zone.end) {
                active_ = zone.index;
                doc_changed();
                return;
            }
        }
        return;
    }
    if (pressed && keys_row_ == mouse.row) {
        if (const char* name = key_bar_.at(mouse.col)) {
            execute(name);
        }
        return;
    }
    on_mouse(mouse);
}

void App::on_idle() {
    check_other_programs();
    autosave();
    office_.tick(*this);
}

// ================================================================ commands
void App::on_calculated(const Text& answer) {
    office_.set_clip({answer, nullptr, nullptr});
    message(say("Copied: %s", answer));
}

void App::set_clip(const std::string& text) {
    office_.set_clip({wide(text), nullptr, nullptr});
}

void App::help() {
    ui().view_text(say("Help - keys (Esc - close)"),
                   wide(office_help(name(), ui().screen().size().cols - 8)));
}

void show_about(Office& office) {
    const auto rows = sysinfo::rows(office.terminal, office.ui.screen().size());
    int width = 0;
    for (const auto& [name, value] : rows) {
        width = std::max(width, columns(name) + 2);
    }
    Text text = U"Dornix Office " + wide(DNX_VERSION) + U"\n\n" + say("System information:") + U"\n";
    for (const auto& [name, value] : rows) {
        text += U"  " + name + Text(static_cast<size_t>(width - columns(name)), U' ') + value + U"\n";
    }
    office.ui.view_text(say("About Dornix Office"),
                        text + U"\n" + say("Settings: %s", paths::to_text(config::folder())));
}

void App::window_list() {
    std::vector<std::string> items;
    for (const Opened& d : documents()) {
        items.push_back(str::format("%2zu  %s", items.size() + 1, d.modified ? "* " : "  ") + narrow(d.name));
    }
    if (const auto i = choose_one(ui(), _s("Windows"), items, active_)) {
        active_ = *i;
        doc_changed();
    }
}

std::optional<int> App::ask_int(const std::string& title, const std::string& label, int value, int lowest,
                                int highest) {
    Form form(ui(), title, 50);
    form.edit("n", label, std::to_string(value));
    form.verify([&](const Form& f) {
        const auto n = str::integer(f.trimmed("n"));
        return !n                            ? _s("A number is required")
               : *n < lowest || *n > highest ? str::say("Allowed range: %d to %d", lowest, highest)
                                             : "";
    });
    return form.run() ? std::optional(static_cast<int>(*str::integer(form.trimmed("n")))) : std::nullopt;
}

void App::print_text(const std::string& text) {
    const std::vector<Text> printers = printing::printers();
    Text printer;
    if (printers.size() > 1) {
        const auto i = ui().choose({say("Printer"), printers});
        if (!i) {
            return;
        }
        printer = printers[static_cast<size_t>(*i)];
    }
    const auto copies =
        ask_int(_s("Print"), str::say("Print %s. Copies:", "\"" + doc().name() + "\""), 1, 1, 999);
    if (!copies) {
        return;
    }
    try {
        printing::print(wide(text), printer, *copies);
    } catch (const printing::NoSystem&) {
        ui().message(say("Print"), say("No print system found (lp/lpr). Export to PDF or DOCX instead."),
                     true);
        return;
    } catch (const std::exception& error) {
        ui().message(say("Print"), wide(error_text(error)), true);
        return;
    }
    message(_s("Sent to printer"));
}

// ================================================================ documents
void App::begin() {
    if (docs_.empty() && make_doc() != nullptr) {
        new_doc();
    }
}

App::DocPtr App::new_doc() {
    const DocPtr d = make_doc();
    add(d);
    return d;
}

void App::add(const DocPtr& d) {
    if (has_doc() && doc().file.empty() && !doc().is_modified() && doc().is_empty()) {
        docs_[active_] = d;  // an untouched new document gives its place
    } else {
        docs_.push_back(d);
        active_ = docs_.size() - 1;
    }
    doc_changed();
}

void App::show(const DocPtr& d) {
    active_ = static_cast<size_t>(std::find(docs_.begin(), docs_.end(), d) - docs_.begin());
    doc_changed();
}

App::path App::folder() const {
    return has_doc() && !doc().file.empty() ? paths::absolute(doc().file).parent_path()
                                            : paths::current_folder();
}

std::vector<Program::Opened> App::documents() const {
    std::vector<Opened> out;
    for (const DocPtr& d : docs_) {
        out.push_back({d->file.empty() ? wide(d->name()) : paths::shorten_home(paths::to_text(d->file)),
                       d->is_modified()});
    }
    return out;
}

bool App::open_file(const path& name) {
    const path file = paths::absolute(paths::expand_user(name));
    for (const DocPtr& d : docs_) {
        if (!d->file.empty() && paths::absolute(d->file) == file) {
            show(d);
            return true;
        }
    }
    const DocPtr d = make_doc();
    if (!paths::find(file)) {
        d->file = file;
        add(d);
        message(say("New file: %s", d->name()));
        return true;
    }
    busy(say("Opening %s...", paths::base_name(file)));
    if (!read(*d, file)) {
        return false;
    }
    add(d);
    office_.state.touch(file);
    message(say("Opened: %s", d->name()));
    opened(*d);
    return true;
}

bool App::read(FileDoc& d, const path& file, const Locks& locks) {
    message_.reset();
    try {
        d.open(file, [&](const Bytes& data) -> FileDoc::Unlocked {
            if (!Passwords::is_locked(data)) {
                return {data, nullptr};
            }
            const bool foreign = !crypt::is_encrypted(data);
            crypt::Unlocked opened = passwords_.unlock(data, paths::base_name(file), locks);
            d.was_protected = foreign;
            return {std::move(opened.plain), std::move(opened.lock)};
        });
    } catch (const crypt::Error& error) {
        if (Passwords::was_refused(error) && !office_.is_current(*this)) {
            office_.current().message(wide(error.what()), true);
        } else {
            passwords_.tell(paths::base_name(file), error);
        }
        return false;
    } catch (const std::exception& error) {
        ui().message(say("Error"), say("Cannot open file:\n%s\n%s", paths::to_text(file), error_text(error)),
                     true);
        return false;
    }
    return true;
}

// ================================================================ saving
bool App::not_saved(const FileDoc& d) {
    message(say("Not saved: %s", d.name()), true);
    return false;
}

bool App::save_as(const DocPtr& d) {
    const FileKinds all = kinds();
    std::string ext = d->file.empty() ? "" : ext_of(d->file);
    if (!knows(all, ext)) {
        ext = all[0].first;
    }
    std::vector<std::string> list;
    for (const auto& [known, about] : all) {
        list.push_back(known);
    }
    const Text name = d->file.empty() ? wide(d->title) : paths::to_text(with_ext(d->file.stem(), ext));
    const auto file = ask_path(_s("Save as") + " (" + str::join(list, ", ") + ")", name, all, d->file);
    return file ? save(d, *file) : not_saved(*d);
}

std::optional<App::path> App::ask_path(const std::string& title, const Text& usual, const FileKinds& all,
                                       const path& own) {
    path where = folder();
    Text name = usual;
    Text note;
    while (true) {
        auto file = ui().choose_file({wide(title), where, name, false, note});
        if (!file) {
            return std::nullopt;
        }
        where = file->parent_path();
        name = paths::base_name(*file);
        if (!knows(all, ext_of(*file))) {
            const std::string last = str::lower(narrow(paths::to_text(file->extension())));
            // "Letter to Mr. Smith" has no extension
            if (last.size() > 1 && last.size() < 6 && !str::contains(last, " ")) {
                std::string list;
                for (const auto& [ext, about] : all) {
                    list += "\n" + ext + "  " + _s(about.c_str());
                }
                ui().message(wide(title), say("The name should end with one of these:%s", list), true);
                continue;
            }
            *file += all[0].first;
        }
        if (*file == own || !paths::find(*file) ||
            ui().ask({wide(title),
                      say("File \"%s\" already exists.\nReplace it?", paths::base_name(*file)),
                      {say("&Yes"), say("&No, another name")},
                      1}) == 0) {
            return file;
        }
        note = say("Type another name, or Esc to cancel");
    }
}

bool App::save(const DocPtr& d, const path& to, bool unprotect) {
    if (to.empty() && d->file.empty()) {
        return save_as(d);
    }
    const path target = to.empty() ? d->file : to;
    const std::string ext = ext_of(target);
    if (!knows(kinds(), ext)) {
        ui().message(say("Save"),
                     say("Files of this type can only be opened, not saved.\nChoose another name."));
        return save_as(d);
    }
    const auto is_sure = [&](const char* title, const Text& question) {
        return ui().ask({say(title), question, {}, 1}) == 0;
    };
    const bool own = target == d->file;
    if (own) {
        const auto now = files::stamp(target);
        if (now && now != d->stamp &&
            !is_sure(N_("File changed"), say("\"%s\" was changed by another program.\n"
                                             "Save anyway and replace those changes?",
                                             d->name()))) {
            return not_saved(*d);
        }
        if (d->read_only && now && !paths::is_writable(target) &&
            !is_sure(N_("Write-protected file"),
                     say("\"%s\" is write-protected.\nSave anyway?", d->name()))) {
            return not_saved(*d);
        }
        std::string lost = d->lossy;
        if (d->was_protected) {
            lost += (lost.empty() ? "" : ", ") + _s("the password of the file");
        }
        if (!lost.empty() && !d->allowed.contains(lost)) {
            if (!is_sure(N_("Save"), say("\"%s\" has parts that Dornix Office does not know:\n%s\n"
                                         "They will be lost. Save anyway?",
                                         d->name(), lost))) {
                return not_saved(*d);
            }
            d->allowed.insert(lost);
        }
    }
    const std::string lost = d->losses(ext);
    if (!lost.empty() && !d->allowed.contains(ext + lost)) {
        if (ui().ask({say("Save"), wide(lost) + U"\n" + say("Continue?"), {}}) != 0) {
            return not_saved(*d);
        }
        d->allowed.insert(ext + lost);
    }
    if (!d->lock && !unprotect && crypt::is_encrypted_file(target) &&
        !is_sure(N_("Encrypted file"), say("\"%s\" is encrypted on the disk.\n"
                                           "Replace it with text that anyone can read?",
                                           paths::base_name(target)))) {
        return not_saved(*d);
    }
    busy(say(d->lock ? N_("Encrypting...") : N_("Saving...")));
    std::string problem;
    try {
        Bytes data = d->dump(ext);
        if (d->lock) {
            data = d->lock->seal(data);
        }
        if (office_.config.backup && d->on_disk == d->lock && paths::find(target)) {
            try {
                files::make_backup(target);
            } catch (const std::system_error& error) {
                problem = error_text(error);
            }
        }
        store(*d, target, data);
    } catch (const std::system_error& error) {
        if (dynamic_cast<const files::DamagedFile*>(&error) != nullptr) {
            d->mark_changed();  // the document is only here now
        }
        if (ui().ask({say("Write error"),
                      say("Cannot save file:\n%s\n%s\n\nSave under another name?", paths::to_text(target),
                          error_text(error)),
                      {}}) == 0) {
            return save_as(d);
        }
        return not_saved(*d);
    } catch (const std::exception& error) {
        message_.reset();
        ui().message(say("Write error"), say("The file was not saved.") + U"\n" + wide(error_text(error)),
                     true);
        return not_saved(*d);
    }
    drop_copy(*d);
    office_.state.touch(target);
    saved(*d);
    if (!problem.empty()) {
        message(say("Saved, but without a backup copy: %s", problem), true);
    } else {
        message(say(d->lock ? N_("Saved with a password: %s") : N_("Saved: %s"), d->name()));
    }
    return true;
}

void App::store(FileDoc& d, const path& file, ByteView data) {
    files::store(file, data, [&] {
        try {
            write_copy(d);
        } catch (const std::exception&) {  // NOLINT: the file is still put back if writing fails
        }
    });
    d.file = file;
    d.on_disk = d.lock;
    d.read_only = false;
    d.lossy.clear();
    d.was_protected = false;
    d.mark_saved();
    d.stamp = files::stamp(file);
}

bool App::may_close(const DocPtr& d, const std::string& title) {
    if (!is_unsaved(*d)) {
        return true;
    }
    show(d);
    if (!office_.is_current(*this)) {
        draw();
    }
    const int answer = ui().ask(
        {wide(title), say("Save changes to \"%s\"?", d->name()), {say("&Yes"), say("&No"), say("&Cancel")}});
    return answer == 1 || (answer == 0 && save(d));
}

bool App::may_quit() {
    for (const DocPtr& d : std::vector<DocPtr>(docs_)) {
        if (!may_close(d, _s("Exit"))) {
            return false;
        }
    }
    return true;
}

void App::shut() {
    for (const DocPtr& d : docs_) {
        drop_copy(*d);
    }
    docs_.clear();
    active_ = 0;
    closed_ = true;
}

void App::close() {
    const DocPtr d = docs_[active_];
    if (!may_close(d, _s("Close"))) {
        return;
    }
    drop_copy(*d);
    std::erase(docs_, d);
    active_ = docs_.empty() ? 0 : std::min(active_, docs_.size() - 1);
    if (docs_.empty()) {
        closed_ = true;
        leave(nullptr);
    } else {
        doc_changed();
    }
}

bool App::may_leave(const std::string& title) {
    if (!has_doc() || !doc().lock ||
        ui().ask({wide(title), say("The new file will not have a password. Continue?"), {}, 1}) == 0) {
        return true;
    }
    fail(_s("Nothing was written"));
    return false;
}

void App::write_over(const path& file, ByteView data) {
    if (paths::find(file) && !paths::is_writable(file)) {
        throw std::system_error(std::make_error_code(std::errc::permission_denied));
    }
    files::store(file, data);
}

void App::tell_missing(const Text& letters) {
    if (!letters.empty()) {
        ui().message(say("Export"), wide(pdf::note(letters)));
    }
}

void App::export_as(const std::string& title, const FileKinds& all,
                    const std::function<Bytes(const std::string&)>& make, const std::string& usual) {
    if (!may_leave(title)) {
        return;
    }
    std::vector<Text> formats;
    for (const auto& [ext, about] : all) {
        formats.push_back(wide(_s(about.c_str())));
    }
    const auto format = ui().choose({wide(title), formats});
    if (!format) {
        fail(_s("Nothing was written"));
        return;
    }
    // The name may still end with another of them
    FileKinds kinds = all;
    std::rotate(kinds.begin(), kinds.begin() + static_cast<std::ptrdiff_t>(*format),
                kinds.begin() + static_cast<std::ptrdiff_t>(*format) + 1);
    path name = !usual.empty() ? paths::from_text(wide(usual))
                : !doc().file.empty()
                    ? doc().file.stem()
                    : paths::from_text(wide(doc().title.empty() ? _s("Untitled") : doc().title));
    if (with_ext(name, kinds[0].first) == doc().file.filename()) {
        name += "-export";
    }
    const auto file = ask_path(title, paths::to_text(with_ext(name, kinds[0].first)), kinds);
    if (!file) {
        fail(_s("Nothing was written"));
        return;
    }
    try {
        busy(say("Saving..."));
        write_over(*file, make(ext_of(*file)));
    } catch (const std::exception& error) {
        message_.reset();
        ui().message(wide(title), wide(error_text(error)), true);
        return;
    }
    message(say("Exported: %s", paths::to_text(*file)));
}

// ================================================================ recovery and changes made outside
void App::autosave(bool typing) {
    const auto start = Clock::now();
    const Clock::duration pause =
        std::max<Clock::duration>(std::chrono::seconds(typing ? 15 : 5), copy_time_ * 30);
    if (!office_.config.autosave || start - last_autosave_ < pause) {
        return;
    }
    for (const DocPtr& d : docs_) {
        try {
            if (d->is_modified()) {
                write_copy(*d);
            }
        } catch (const std::exception& error) {  // said every time: nothing protects the document now
            message(say("No recovery copy: %s", error_text(error)), true);
        }
    }
    last_autosave_ = Clock::now();
    copy_time_ = last_autosave_ - start;
}

void App::write_copy(FileDoc& d) {
    const FileDoc::Version version{d.file, d.edits(), d.lock == nullptr};
    if (d.copy && d.copied == version) {
        return;
    }
    Bytes data = d.dump(d.usual_ext());
    if (d.lock) {
        data = d.lock->seal_copy(data);
    }
    recovery::About about;
    about.file = d.file.empty() ? path() : paths::absolute(d.file);
    about.program = wide(name());
    about.title = wide(d.title);
    d.copy = office_.copies.write(d.copy, d.file, data, d.lock != nullptr, about);
    d.copied = version;
}

void App::drop_copy(FileDoc& d) {
    if (d.copy) {
        office_.copies.drop(*d.copy);
    }
    d.copy.reset();
    d.copied.reset();
}

void App::keep_all(Kept& kept) {
    for (const DocPtr& d : docs_) {
        if (!d->is_modified()) {
            continue;
        }
        try {
            write_copy(*d);
            ++kept.count;
            continue;
        } catch (const std::exception&) {  // NOLINT: another place is tried below
        }
        path file;
        try {
            Bytes data = d->dump(d->usual_ext());
            file = rescue(d->file, "dornix" + d->usual_ext(), d->lock ? d->lock->seal_copy(data) : data);
        } catch (const std::exception&) {  // NOLINT: it is told below
        }
        if (!file.empty()) {
            kept.elsewhere += U"\n  " + paths::to_text(file);
        } else {
            kept.lost += (kept.lost.empty() ? U"" : U", ") + wide(d->name());
        }
    }
}

bool App::restore(const recovery::Copy& copy) {
    const recovery::About about = copy.about();
    const DocPtr d = make_doc();
    Bytes data = files::read(copy.file()).data;
    if (crypt::is_encrypted(data)) {
        const Text name = about.file.empty() ? say("Untitled") : paths::base_name(about.file);
        try {
            crypt::Unlocked opened = passwords_.unlock(data, name);
            data = std::move(opened.plain);
            d->lock = std::move(opened.lock);
        } catch (const crypt::Error& error) {
            passwords_.tell(name, error);
            return false;
        }
    }
    d->load(data, d->usual_ext());
    d->forget_history();
    d->file = about.file;
    d->stamp = about.file.empty() ? std::nullopt : files::stamp(about.file);
    d->title = narrow(about.title);
    d->mark_changed();
    d->copy = copy;
    add(d);
    message(_s("Restored unsaved changes"));
    return true;
}

void App::check_other_programs() {
    if (!has_doc() || doc().file.empty() || !doc().stamp) {
        return;
    }
    const DocPtr d = docs_[active_];
    const auto now = files::stamp(d->file);
    if (!now || now == d->stamp) {
        return;
    }
    const auto before = std::exchange(d->stamp, now);
    if (d->is_modified() &&
        ui().ask({say("File changed"),
                  say("\"%s\" was changed by another program.\nReload it and lose your changes?", d->name()),
                  {say("&Reload"), say("&Keep mine")},
                  1,
                  true}) != 0) {
        message(_s("Your changes are kept, F2 writes them"));
        return;
    }
    const DocPtr fresh = make_doc();
    if (!read(*fresh, d->file, {d->lock})) {
        d->stamp = before;
        return;
    }
    drop_copy(*d);
    docs_[active_] = fresh;
    reloaded(*d, *fresh);
    doc_changed();
    message(say("Reloaded \"%s\": changed on disk", fresh->name()));
}

}  // namespace dornix
