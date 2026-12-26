// What the programs with documents share: windows, menus, saving, recovery. Sheets, slides and the
// rest are made from it; they behave like the editor.
#pragma once

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "colors.h"
#include "file_doc.h"
#include "forms.h"
#include "menu_bar.h"
#include "office.h"
#include "passwords.h"
#include "program.h"

namespace dornix {

// An extension and what it is: {".xlsx", "Excel"}
using FileKinds = std::vector<std::pair<std::string, std::string>>;

class App : public Program {
  public:
    explicit App(Office& office);

    void begin() override;
    void draw() override;
    void message(const Text& text, bool error = false) override;
    void message(const std::string& text, bool error = false) { message(wide(text), error); }
    void busy(const Text& text) override;
    void quiet() override { message_.reset(); }
    void autosave(bool typing) override;
    using Program::autosave;
    bool open_file(const std::filesystem::path& file) override;
    bool may_quit() override;
    void shut() override;
    void keep_all(Kept& kept) override;
    std::vector<Opened> documents() const override;
    void show_document(size_t index) override { active_ = index; }
    void settings_changed() override;

    bool restore(const recovery::Copy& copy);  // open a recovery copy as a changed document

    void add(const std::shared_ptr<FileDoc>& doc);  // a new document in a window of its own

  protected:
    using path = std::filesystem::path;
    using DocPtr = std::shared_ptr<FileDoc>;
    using Command = std::function<void()>;

    // ------------------------------------------------------------ to be told by every program
    virtual std::string title() const = 0;               // in the menu bar
    virtual DocPtr make_doc() const { return nullptr; }  // null: the program has no files
    virtual FileKinds kinds() const { return {}; }       // that can be written, the usual one first
    virtual std::vector<MenuRows> menus() const { return {}; }
    virtual TextView menu_letters() const { return U" "; }  // English, the first is of the menu ≡
    virtual std::vector<FunctionKey> function_keys() const { return {}; }
    virtual bool is_checked(const std::string& /*command*/) const { return false; }
    virtual bool is_available(const std::string& /*command*/) const { return true; }

    virtual std::optional<Screen::Place> draw_body(const Ui::Box& box) = 0;  // returns the cursor
    struct Part {
        Text text;
        Role role;
    };
    virtual std::vector<Part> status_parts() const { return {}; }  // on the right
    virtual Text status_left(int width) const;                     // cut to the width

    virtual bool on_key(const Event&) { return false; }  // the own keys; true if the key was used
    virtual void on_mouse(const Mouse&) {}               // inside the window of the program
    virtual void on_calculated(const Text& answer);
    virtual std::string as_text() { return ""; }  // for printing and for the editor
    virtual void opened(FileDoc&) {}
    virtual void saved(FileDoc&) {}
    virtual void reloaded(FileDoc& /*old*/, FileDoc& /*fresh*/) {}
    virtual void doc_changed() {}               // another document is shown
    virtual bool may_switch() { return true; }  // finish what is being typed before a click elsewhere

    // ------------------------------------------------------------ helpers
    void draw_box(const Ui::Box& box, const std::string& title, bool focused);  // a frame in the window
    void command(const std::string& name, Command run) { commands_[name] = std::move(run); }
    void bind(const std::string& key, const std::string& command) { bindings_[key] = command; }
    void ready();  // after all commands and keys are known: builds the menus

    // Standard menus. extra: rows of the program
    static MenuRows file_menu(std::vector<MenuRow> extra = {});
    static std::vector<MenuRow> view_rows();
    static MenuRows window_menu(std::vector<MenuRow> extra = {});
    static MenuRows help_menu();

    bool execute(const std::string& command);  // false: there is no such command
    void run_menu(int which);
    void fail(const std::string& text) { message(wide(text), true); }

    FileDoc& doc() const { return *docs_[active_]; }
    bool has_doc() const { return !docs_.empty(); }
    void show(const DocPtr& doc);
    DocPtr new_doc();
    virtual path folder() const;  // where to look for files

    bool read(FileDoc& doc, const path& file, const Locks& locks = {});
    // file: another name. Returns false if the document was not saved.
    bool save(const DocPtr& doc, const path& file = {}, bool unprotect = false);
    bool save_as(const DocPtr& doc);
    void store(FileDoc& doc, const path& file, ByteView data);
    void drop_copy(FileDoc& doc);
    void write_copy(FileDoc& doc);
    bool may_close(const DocPtr& doc, const std::string& title);
    virtual bool is_unsaved(const FileDoc& doc) const { return doc.is_modified(); }
    // Ask for a file to write. The extension says which format; without one, the first.
    std::optional<path> ask_path(const std::string& title, const Text& name, const FileKinds& kinds,
                                 const path& own = {});
    void tell_missing(const Text& letters);  // after an export to PDF
    void export_as(const std::string& title, const FileKinds& kinds,
                   const std::function<Bytes(const std::string&)>& make, const std::string& name = {});
    void write_over(const path& file, ByteView data);
    bool may_leave(const std::string& title);  // the new file will not have a password
    std::optional<int> ask_int(const std::string& title, const std::string& label, int value, int lowest,
                               int highest);
    void print_text(const std::string& text);
    void check_other_programs();

    void set_clip(const std::string& text);
    template <typename T>
    void set_clip(const std::string& text, std::shared_ptr<const T> details) {
        office_.set_clip({wide(text), std::move(details), Copied::kind_of<T>()});
    }

    Ui& ui() const { return office_.ui; }
    const Palette& palette() const { return office_.ui.palette(); }
    const Style& style(Role role) const { return office_.ui.style(role); }

    void loop() override;
    virtual void dispatch(const Event& event);
    virtual void on_idle();

    std::vector<DocPtr> docs_;
    size_t active_ = 0;
    Bindings bindings_;
    Ui::Box body_{};  // the window of the program itself
    Passwords passwords_{*this};

  private:
    void handle(const Event& event);
    void handle_mouse(const Mouse& mouse);
    void draw_tabs(int row);
    void draw_status(int row);
    void safely(const std::function<void()>& action);
    void close();
    bool not_saved(const FileDoc& doc);
    void about();
    void help();
    void window_list();

    std::map<std::string, Command> commands_;
    MenuBar menu_bar_;
    KeyBar key_bar_;
    std::vector<FunctionKey> keys_;
    struct Message {
        Text text;
        bool error;
        std::chrono::steady_clock::time_point time;
    };
    std::optional<Message> message_;
    std::optional<Screen::Place> cursor_;
    bool drawn_ = false;
    struct Zone {
        int begin, end;
        size_t index;
    };
    std::vector<Zone> tab_zones_;
    std::optional<int> tabs_row_, keys_row_;
    std::chrono::steady_clock::time_point last_autosave_ = std::chrono::steady_clock::now();
    std::chrono::steady_clock::duration copy_time_{};
};

std::string error_text(const std::exception& error);  // for people
// Which program the text of "help" is about is told by its name.
void show_about(Office& office);

}  // namespace dornix
