// The office: one terminal for all programs, starting them and moving between them.
#pragma once

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "config.h"
#include "encodings.h"
#include "options.h"
#include "program.h"
#include "recovery.h"
#include "terminal.h"
#include "ui.h"

namespace dornix {

struct OfficeArguments {
    std::vector<std::filesystem::path> files;  // also "+12" and "name:12"
    std::string program;                       // empty: every file goes to its own one
    std::optional<Encoding> encoding;
    bool compare = false;  // two texts
    bool read = false;     // the files as books
};

// Run the office in the terminal until it is closed. Returns the exit code.
int run_office(const OfficeArguments& arguments);

struct ProgramInfo {
    const char* name;
    const char* title;
    const char* about;
    const char* what;  // in a few words, for a tile
    const char* key;
    std::unique_ptr<Program> (*make)(Office&);
};
const std::vector<ProgramInfo>& all_programs();
const ProgramInfo* program_info(std::string_view name);

class Office final : Ui::Owner {
  public:
    Office(OfficeArguments arguments, Terminal& terminal);
    ~Office();
    Office(const Office&) = delete;
    Office& operator=(const Office&) = delete;

    void run();  // throws Stopped
    void finish();
    void on_stop() override;                                       // keep everything that is not saved
    const std::string& last_words() const { return last_words_; }  // what to say after the end

    // ------------------------------------------------------------ programs
    Program& program(const std::string& name);  // started if it is not running
    Program* running_program(const std::string& name);
    std::vector<Program*> running_programs() const;  // without the home screen, in the usual order
    Program& home() { return *home_; }
    Program& current() { return *current_; }
    bool is_current(const Program& program) const { return current_ == &program; }
    void show(Program* program) { next_ = program; }      // when the current one stops
    void start(const std::string& name, Program& asker);  // a new one gets an empty document
    void switch_from(Program& asker);  // the next open program; after the last one the home screen
    // Open a file in the program for it. Returns that program, or null if nothing was opened.
    Program* open(const std::filesystem::path& file, Program& asker);
    void read_book(const std::filesystem::path& file);                   // in the reading mode
    void new_text(Program& asker, const Text& title, const Text& text);  // made by another program
    void ask_exit(Program& asker);

    // ------------------------------------------------------------ settings
    void apply_settings();  // of config and options, in all programs
    void save_options();
    void apply_mouse();
    void toggle(bool Config::* setting);
    void choose_theme();
    bool choose_language();

    // ------------------------------------------------------------ services
    void set_clip(Copied clip);
    Copied get_clip();  // what was copied last, here or in another program of the system
    // The calculator. Nothing if there is no answer to insert.
    std::optional<Text> calculate(Program& asker, const Text& expression = {});
    std::optional<std::filesystem::path> choose_recent(Program& asker);
    void show_cursor_shape(const std::string& name);
    void tick(Program& asker);  // once a second while nobody types: reminders

    Terminal& terminal;
    Keyboard keyboard;
    Ui ui;
    Config config;
    Options options;
    State state;
    recovery::Copies copies{"autosave"};
    bool typing_secret = false;  // a password: it must not get into a macro
    const OfficeArguments arguments;

  private:
    void draw_background() override { current_->draw(); }
    void on_idle_in_dialog() override { current_->autosave(); }
    void open_arguments();
    void recover();
    void set_languages();

    std::map<std::string, std::unique_ptr<Program>> programs_;
    std::unique_ptr<Program> home_;
    Program* current_ = nullptr;
    Program* next_ = nullptr;
    bool ended_ = false;
    Copied clip_;
    CursorShape shape_ = CursorShape::terminal;
    std::string last_words_;
    std::chrono::steady_clock::time_point ticked_{};
    std::set<std::string> reminded_;
};

}  // namespace dornix
