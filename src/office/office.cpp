#include "office.h"

#include <algorithm>
#include <cstdlib>

#include "app.h"
#include "calc.h"
#include "calc_window.h"
#include "clipboard.h"
#include "console.h"
#include "editor.h"
#include "forms.h"
#include "home.h"
#include "i18n.h"
#include "numfmt.h"
#include "open_up.h"
#include "paths.h"
#include "reminders.h"
#include "str.h"
#include "unicode.h"

namespace dornix {
namespace {

using std::filesystem::path;
using Clock = std::chrono::steady_clock;

const char* name_of(formats::Program program) {
    switch (program) {
        case formats::Program::writer:
            return "writer";
        case formats::Program::sheets:
            return "sheets";
        case formats::Program::base:
            return "base";
        case formats::Program::slides:
            return "slides";
        case formats::Program::calendar:
            return "calendar";
        case formats::Program::contacts:
            return "contacts";
        case formats::Program::none:
            break;
    }
    return "";
}

std::optional<Index> line_number(TextView text) {
    if (text.empty() || text.size() > 12 ||
        !std::all_of(text.begin(), text.end(), [](char32_t ch) { return ch >= U'0' && ch <= U'9'; })) {
        return std::nullopt;
    }
    return static_cast<Index>(std::atoll(narrow(text).c_str()));
}

CursorShape shape_named(const std::string& name) {
    return name == "blink_block" ? CursorShape::blink_block
           : name == "underline" ? CursorShape::underline
           : name == "bar"       ? CursorShape::bar
           : name == "terminal"  ? CursorShape::terminal
                                 : CursorShape::block;
}

}  // namespace

int run_office(const OfficeArguments& arguments) {
    std::string words;
    int status = 0;
    {
        const std::unique_ptr<Terminal> terminal = Terminal::open();
        Office office(arguments, *terminal);
        try {
            office.run();
        } catch (const Stopped&) {
            const int signal = terminal->stop_signal();
            status = signal != 0 ? 128 + signal : 1;
        } catch (const std::exception& error) {
            office.on_stop();
            const auto* system = dynamic_cast<const std::system_error*>(&error);
            words = std::string("dornix: ") + (system != nullptr ? system->code().message() : error.what()) +
                    "\n";
            status = 1;
        }
        office.finish();
        words += office.last_words();
    }
    if (!words.empty()) {
        console::print_error(words.substr(0, words.find_last_not_of('\n') + 1));
    }
    return status;
}

Office::Office(OfficeArguments what, Terminal& the_terminal)
    : terminal(the_terminal),
      keyboard(the_terminal),
      ui(*this, the_terminal, keyboard),
      options(Options::load()),
      state(State::load()),
      arguments(std::move(what)) {
    config::take_from_ded();
    const std::string first = first_language();
    config = Config::load();
    if (!first.empty()) {
        config.language = first;
    }
    set_languages();
    ui.palette().apply(config.theme, terminal.kind().colors, config.bold);
    keyboard.on_event = [this](const Event& event) {
        if (!typing_secret) {
            current_->on_event(event);
        }
    };
    home_ = std::make_unique<Home>(*this);
    current_ = home_.get();
}

Office::~Office() = default;

void Office::set_languages() {
    set_language(config.language);
    numfmt::configure(options.decimal, options.currency);
    first_weekday() = options.first_weekday;
}

void Office::run() {
    apply_mouse();
    current_->draw();
    ui.show();
    open_arguments();
    while (!ended_) {
        Program* now = next_ != nullptr ? next_ : home_.get();
        next_ = nullptr;
        current_ = now;
        now->run();
        if (now->is_closed()) {
            current_ = home_.get();
            std::erase_if(programs_, [&](const auto& item) { return item.second.get() == now; });
        }
    }
}

void Office::finish() {
    copies.close();
    state.save();
    terminal.write(cursor_sequence(terminal.kind(), CursorShape::terminal));
    terminal.write(mouse_sequence(false));
}

void Office::on_stop() {
    Program::Kept kept;
    for (Program* program : running_programs()) {
        program->keep_all(kept);
    }
    Text words;
    if (kept.count > 0) {
        words +=
            say("Dornix Office has stopped. Unsaved documents are kept, start it again to restore them.") +
            U"\n";
    }
    if (!kept.elsewhere.empty()) {
        words +=
            say("Dornix Office has stopped. Unsaved documents were written to:%s", kept.elsewhere) + U"\n";
    }
    if (!kept.lost.empty()) {
        words += say("Dornix Office could not write what was not saved anywhere: %s", kept.lost) + U"\n";
    }
    last_words_ = narrow(words);
    try {
        state.save();
    } catch (const std::exception&) {  // NOLINT: the documents are safe, that is what matters
    }
}

path rescue(const path& file, const std::string& usual_name, ByteView data) {
    std::vector<path> folders{paths::home(), paths::temporary_folder()};
    if (!file.empty()) {
        folders.insert(folders.begin(), paths::absolute(file).parent_path());
    }
    const path name = file.empty() ? path(usual_name) : file.filename();
    for (const path& folder : folders) {
        for (int n = 1; n < 1000; ++n) {
            path to = folder / name;
            to += (n > 1 ? "-" + std::to_string(n) : "") + ".ded-recover";
            std::error_code error;
            if (std::filesystem::exists(std::filesystem::symlink_status(to, error))) {
                continue;  // from an earlier crash
            }
            try {
                files::write_private(to, data);
                return to;
            } catch (const std::exception&) {
                break;
            }
        }
    }
    return {};
}

// ------------------------------------------------------------ programs
void Program::leave(Program* to) {
    on_leave();
    office_.show(to);
    stop();
}

Program* Office::running_program(const std::string& name) {
    const auto found = programs_.find(name);
    return found == programs_.end() ? nullptr : found->second.get();
}

std::vector<Program*> Office::running_programs() const {
    std::vector<Program*> out;
    for (const ProgramInfo& info : all_programs()) {
        if (const auto found = programs_.find(info.name); found != programs_.end()) {
            out.push_back(found->second.get());
        }
    }
    return out;
}

Program& Office::program(const std::string& name) {
    std::unique_ptr<Program>& place = programs_[name];
    if (!place) {
        place = program_info(name)->make(*this);
    }
    return *place;
}

void Office::start(const std::string& name, Program& asker) {
    Program& wanted = program(name);
    wanted.begin();
    if (&wanted != &asker) {
        asker.leave(&wanted);
    }
}

void Office::switch_from(Program& asker) {
    std::vector<Program*> ring = running_programs();
    ring.insert(ring.begin(), home_.get());
    const auto here = std::find(ring.begin(), ring.end(), &asker);
    if (here != ring.end() && ring.size() > 1) {
        asker.leave(here + 1 == ring.end() ? ring.front() : here[1]);
    }
}

Program* Office::open(const path& name, Program& asker) {
    path file = paths::absolute(paths::expand_user(name));
    const auto entry = paths::find(file);
    if (entry && entry->folder) {
        const auto chosen = ui.choose_file({say("Open file"), file});
        if (!chosen) {
            return nullptr;
        }
        file = *chosen;
    }
    const std::string ext = ext_of(file);
    if ((ext == ".fb2" || ext == ".epub") && entry) {
        read_book(file);
        return nullptr;
    }
    const std::string wanted = name_of(formats::program_of_file(file));
    Program& chosen = program(!wanted.empty() && program_info(wanted) != nullptr ? wanted : "writer");
    if (!chosen.open_file(file)) {
        if (chosen.documents().empty() && &chosen != &asker) {  // do not leave an empty program
            std::erase_if(programs_, [&](const auto& item) { return item.second.get() == &chosen; });
        }
        return nullptr;
    }
    if (&chosen != &asker) {
        asker.leave(&chosen);
    }
    return &chosen;
}

void Office::read_book(const path& file) {
    const bool was_running = running_program("writer") != nullptr;
    static_cast<Editor&>(program("writer")).read_book_file(file);
    if (!was_running) {
        programs_.erase("writer");
    }
}

void Office::new_text(Program& asker, const Text& title, const Text& text) {
    auto& editor = static_cast<Editor&>(program("writer"));
    editor.new_text(text);
    editor.message(title);
    if (&editor != &asker) {
        asker.leave(&editor);
    }
}

void Office::ask_exit(Program& asker) {
    for (Program* program : running_programs()) {
        if (!program->may_quit()) {
            if (program != &asker) {
                asker.leave(program);
            }
            return;
        }
    }
    for (Program* program : running_programs()) {
        program->shut();
    }
    ended_ = true;
    asker.stop();
}

// ------------------------------------------------------------ the start
void Office::open_arguments() {
    if (arguments.compare || arguments.read) {
        auto& editor = static_cast<Editor&>(program("writer"));
        if (editor.open_as_asked()) {
            next_ = &editor;
        }
        return;
    }
    std::optional<Index> line;
    Program* last = nullptr;
    for (path file : arguments.files) {
        const Text text = paths::to_text(file);
        if (const auto number =
                text.starts_with(U'+') ? line_number(TextView(text).substr(1)) : std::nullopt) {
            line = number;
            continue;
        }
        if (!paths::find(file) && text.find(U':') != Text::npos) {
            const size_t colon = text.rfind(U':');
            const path base = paths::from_text(TextView(text).substr(0, colon));
            if (const auto number = line_number(TextView(text).substr(colon + 1));
                number && paths::find(base)) {
                file = base;
                line = number;
            }
        }
        if (!arguments.program.empty()) {
            Program& chosen = program(arguments.program);
            last = chosen.open_file(file) ? &chosen : last;
        } else {
            Program* opened = open(file, *home_);
            last = opened != nullptr ? opened : last;
        }
    }
    if (auto* editor = dynamic_cast<Editor*>(last); editor != nullptr && line) {
        editor->go_to_line(*line);
    }
    next_ = last != nullptr ? last : next_;
    if (!arguments.program.empty() && next_ == nullptr) {
        start(arguments.program, *home_);
    }
    for (const char* name : {"config.json", "keys.json", "office.json"}) {
        if (config::problem(name)) {
            (next_ != nullptr ? next_ : home_.get())
                ->message(say("There is a mistake in %s, it is not used", name), true);
        }
    }
    recover();
}

// Offer documents that were left by a crash.
void Office::recover() {
    std::vector<recovery::Copy> found = copies.all();
    std::erase_if(found, [&](const recovery::Copy& copy) {
        return copies.is_alive(copy) || program_info(narrow(copy.about().program)) == nullptr;
    });
    Program& asker = next_ != nullptr ? *next_ : *home_;
    if (!found.empty()) {
        Text names;
        for (size_t i = 0; i < found.size(); ++i) {
            const recovery::About about = found[i].about();
            names += i < 6    ? U"\n" + (!about.file.empty()    ? paths::base_name(about.file)
                                         : !about.title.empty() ? about.title
                                                                : say("Untitled"))
                     : i == 6 ? U"\n..."
                              : U"";
        }
        const int answer = ui.ask({say("Recovery"),
                                   say("Unsaved documents were found:%s\nRestore them?", names),
                                   {say("&Yes"), say("&No, delete"), say("&Later")},
                                   0,
                                   true});
        if (answer < 0 || answer == 2) {
            asker.message(say("Kept, you will be asked again next time"));
        } else {
            for (const recovery::Copy& copy : found) {
                if (answer == 1) {
                    copies.drop(copy);
                    continue;
                }
                auto& app = static_cast<App&>(program(narrow(copy.about().program)));
                try {
                    if (app.restore(copy)) {
                        next_ = &app;
                    }
                } catch (const std::exception& error) {  // keep the copy: another version may read it
                    asker.message(say("Error: %s", error.what()), true);
                }
            }
        }
    }
    if (!Editor::has_lost_texts()) {
        return;
    }
    if (Program* editor = running_program("writer")) {
        static_cast<Editor*>(editor)->recover_texts();
    } else {
        program("writer").begin();  // it asks about them
        next_ = next_ != nullptr ? next_ : running_program("writer");
    }
}

// ------------------------------------------------------------ settings
void Office::apply_settings() {
    set_languages();
    ui.palette().apply(config.theme, terminal.kind().colors, config.bold);
    ui.screen().invalidate();
    apply_mouse();
    home_->settings_changed();
    for (Program* program : running_programs()) {
        program->settings_changed();
    }
}

void Office::save_options() {
    options.save();
    apply_settings();
}

void Office::apply_mouse() {
    terminal.write(mouse_sequence(config.mouse));
}

void Office::toggle(bool Config::* setting) {
    config.*setting = !(config.*setting);
    config.save();
}

void Office::choose_theme() {
    Ui::List list{say("Color theme"), {}};
    const auto themes = theme_names();
    for (size_t i = 0; i < themes.size(); ++i) {
        list.items.push_back(say(themes[i].title));
        if (ui.palette().name() == themes[i].id) {
            list.selected = static_cast<Index>(i);
        }
    }
    if (const auto i = ui.choose(list)) {
        config.theme = themes[static_cast<size_t>(*i)].id;
        config.save();
        apply_settings();
    }
}

bool Office::choose_language() {
    Ui::List list{U"Language / Язык / Langue", {}};
    for (const UiLanguage& known : languages()) {
        if (std::string_view(known.code) == language()) {
            list.selected = std::ssize(list.items);
        }
        list.items.push_back(wide(known.name));
    }
    const auto i = ui.choose(list);
    if (i) {
        config.language = languages()[static_cast<size_t>(*i)].code;
        config.save();
        apply_settings();
    }
    return i.has_value();
}

// ------------------------------------------------------------ services
void Office::set_clip(Copied clip) {
    clip_ = std::move(clip);
    if (!clipboard::copy(clip_.text)) {
        terminal.write(clipboard::terminal_sequence(clip_.text, std::getenv("TMUX") != nullptr));
    }
}

Copied Office::get_clip() {
    if (const auto outside = clipboard::paste(); outside && !outside->empty() && *outside != clip_.text) {
        return {*outside, nullptr, nullptr};
    }
    return clip_;
}

std::optional<Text> Office::calculate(Program& asker, const Text& expression) {
    if (config.calc_buttons && CalcWindow::fits(ui)) {
        CalcWindow window(ui, expression, state.history("calc"));
        const auto result = window.run();
        for (const Text& used : window.used()) {
            state.add_history("calc", used, false);
        }
        if (result && result->copy) {
            set_clip({result->answer, nullptr, nullptr});
            asker.message(say("Copied: %s", result->answer));
            return std::nullopt;
        }
        return result ? std::optional(result->answer) : std::nullopt;
    }
    const auto typed = ui.prompt(say("Calculator"), say("&Expression (+ - * / ^ %, sqrt, sin, pi...):"),
                                 expression, state.history("calc"));
    if (!typed || typed->empty()) {
        return std::nullopt;
    }
    state.add_history("calc", *typed, false);
    try {
        return calc::evaluate(*typed);
    } catch (const calc::Error&) {
        asker.message(say("Cannot calculate: %s", *typed), true);
        return std::nullopt;
    }
}

std::optional<path> Office::choose_recent(Program& asker) {
    const std::vector<path> recent = state.recent();
    if (recent.empty()) {
        asker.message(say("No recent files"));
        return std::nullopt;
    }
    Ui::List list{say("Recent files"), {}};
    for (const path& name : recent) {
        list.items.push_back(paths::shorten_home(paths::to_text(name)));
    }
    list.filter = true;
    const auto i = ui.choose(list);
    return i ? std::optional(recent[static_cast<size_t>(*i)]) : std::nullopt;
}

void Office::show_cursor_shape(const std::string& name) {
    if (const CursorShape shape = shape_named(name); shape != shape_) {
        shape_ = shape;
        terminal.write(cursor_sequence(terminal.kind(), shape));
    }
}

void Office::tick(Program&) {
    if (!options.reminders || Clock::now() - ticked_ < std::chrono::seconds(10)) {
        return;
    }
    ticked_ = Clock::now();
    for (const Reminder& reminder : due_reminders(*this)) {
        if (reminded_.insert(reminder.key).second) {
            terminal.write("\a");
            ui.ask({say("Reminder"), wide(reminder.text), {say("&OK")}, 0, true});
        }
    }
}

}  // namespace dornix
