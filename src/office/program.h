// A program of the office: the editor, sheets and so on. One of them is on the screen, the others wait.
#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "bytes.h"
#include "input.h"

namespace dornix {

class Office;

struct Copied {
    Text text;
    std::shared_ptr<const void> details;  // the same thing with everything in it, for our programs
    const void* kind = nullptr;           // what the details are, see kind_of()
    template <typename T>
    static const void* kind_of() {
        static const char mark = 0;
        return &mark;
    }
    template <typename T>
    std::shared_ptr<const T> as() const {
        return kind == kind_of<T>() ? std::static_pointer_cast<const T>(details) : nullptr;
    }
};

class Program {
  public:
    explicit Program(Office& office) : office_(office) {}
    virtual ~Program() = default;
    Program(const Program&) = delete;
    Program& operator=(const Program&) = delete;

    virtual const char* name() const = 0;  // "sheets", as on the command line

    // The program is started from the home screen: give it something to work on.
    virtual void begin() = 0;
    // Work until another program is wanted.
    void run() {
        running_ = true;
        loop();
    }
    void stop() { running_ = false; }
    bool is_closed() const { return closed_; }  // nothing is open in it any more
    // Show another program (null: the home screen); this one stays open.
    void leave(Program* to);

    virtual void draw() = 0;  // the window, behind a dialog
    virtual void message(const Text& text, bool error = false) = 0;
    virtual void busy(const Text& text) = 0;  // before work that takes a noticeable time
    virtual void quiet() = 0;                 // take the message away
    virtual void autosave(bool typing) = 0;
    void autosave() { autosave(false); }
    virtual void on_event(const Event&) {}  // every key and paste, also in dialogs

    // Returns false if nothing was opened.
    virtual bool open_file(const std::filesystem::path& file) = 0;
    // Ask about what is not saved. False: the person has changed their mind.
    virtual bool may_quit() = 0;
    virtual void shut() = 0;  // closed for good, recovery copies are not needed

    struct Kept {  // when everything ends suddenly
        int count = 0;
        Text elsewhere;  // names of files
        Text lost;
    };
    virtual void keep_all(Kept& kept) = 0;

    struct Opened {
        Text name;  // with the path if there is one
        bool modified;
    };
    virtual std::vector<Opened> documents() const = 0;
    virtual void show_document(size_t index) = 0;

    virtual void settings_changed() = 0;  // language, theme and what is shared by all programs

    Office& office() const { return office_; }

  protected:
    virtual void loop() = 0;
    virtual void on_leave() {}  // another program will be shown

    Office& office_;
    bool running_ = false;
    bool closed_ = false;
};

// Write unsaved work next to its file, to the home folder or to the temporary one. Empty: nowhere.
std::filesystem::path rescue(const std::filesystem::path& file, const std::string& usual_name, ByteView data);

}  // namespace dornix
