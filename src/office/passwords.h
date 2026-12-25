// Questions about passwords of files. The same for texts and for documents of all programs.
#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include "crypt.h"
#include "program.h"
#include "ui.h"

namespace dornix {

using Locks = std::vector<std::shared_ptr<crypt::Lock>>;

class Passwords {
  public:
    explicit Passwords(Program& program) : program_(program) {}

    // Decrypt with one of the known locks or with a password typed now. Files that were protected by
    // Microsoft Office or LibreOffice are opened too, they get no lock. Throws crypt::Error.
    crypt::Unlocked unlock(ByteView data, const Text& name, Locks locks = {});
    // Is there anything to unlock?
    static bool is_locked(ByteView data);
    // Say why the file was not opened.
    void tell(const Text& name, const crypt::Error& error);
    // Did the person refuse to type a password? That needs no window with an error.
    static bool was_refused(const crypt::Error& error);

    // Ask for a new password. save() writes the file with the lock that was put in the place.
    void set(std::shared_ptr<crypt::Lock>& lock, const std::function<bool()>& save,
             const std::function<std::filesystem::path()>& file);
    void remove(std::shared_ptr<crypt::Lock>& lock, const std::function<bool()>& save);
    // The command of the menu: set, change or remove.
    void manage(std::shared_ptr<crypt::Lock>& lock, const std::function<bool(bool unprotect)>& save,
                const std::function<std::filesystem::path()>& file);

    // Several files are opened at once: a password is asked only once for all of them.
    void remember(bool on);

  private:
    bool fill_in(const Ui::Form& form, std::vector<Field>& fields);
    std::optional<Text> ask(const Text& title, const Text& text);
    struct NewPassword {
        Text password, again;
    };
    std::optional<NewPassword> ask_new(const Text& text);
    void tell_kept(const crypt::Lock* lock);
    void drop_old_copies(const std::filesystem::path& file, bool changed);
    crypt::Unlocked unlock_foreign(ByteView data, const Text& name);

    Program& program_;
    std::optional<Locks> known_;
};

}  // namespace dornix
