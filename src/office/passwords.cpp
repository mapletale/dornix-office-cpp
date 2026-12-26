#include "passwords.h"

#include <algorithm>

#include "file_store.h"
#include "i18n.h"
#include "office.h"
#include "paths.h"
#include "protection.h"
#include "unicode.h"

namespace dornix {

using std::filesystem::path;

bool Passwords::fill_in(const Ui::Form& form, std::vector<Field>& fields) {
    // A macro must not type into this dialog, and what is typed here must not get into a macro
    program_.office().keyboard.stop_macro();
    program_.office().typing_secret = true;
    try {
        const bool done = program_.office().ui.fill_in(form, fields);
        program_.office().typing_secret = false;
        return done;
    } catch (...) {
        program_.office().typing_secret = false;
        throw;
    }
}

namespace {

Text password_note(const Text& password) {
    if (password.empty()) {
        return {};
    }
    // Typed in the wrong keyboard layout?
    const bool latin = std::all_of(password.begin(), password.end(), [](char32_t ch) { return ch <= 126; });
    return say(latin ? N_("Characters: %d") : N_("Characters: %d, not only Latin"), password.size());
}

Field password_field(const char* name, const Text& label) {
    Field f{Field::Kind::edit, name, label, {}};
    f.shown_by = "show";
    return f;
}

}  // namespace

std::optional<Text> Passwords::ask(const Text& title, const Text& text) {
    std::vector<Field> fields{password_field("password", say("Password:")),
                              {Field::Kind::check, "show", say("&Show the password"), {}}};
    Ui::Form form{title};
    form.text = text;
    form.note = [](const std::vector<Field>& typed) { return password_note(typed[0].value); };
    return fill_in(form, fields) ? std::optional(fields[0].value) : std::nullopt;
}

std::optional<Passwords::NewPassword> Passwords::ask_new(const Text& text) {
    std::vector<Field> fields{password_field("password", say("Password:")),
                              password_field("again", say("The same again:")),
                              {Field::Kind::check, "show", say("&Show the password"), {}}};
    Ui::Form form{say("New password")};
    form.text = text;
    form.note = [](const std::vector<Field>& typed) {
        const bool differ =
            !typed[0].value.empty() && !typed[1].value.empty() && typed[0].value != typed[1].value;
        return differ ? say("The passwords are different") : password_note(typed[0].value);
    };
    return fill_in(form, fields) ? std::optional(NewPassword{fields[0].value, fields[1].value})
                                 : std::nullopt;
}

namespace {

// The person did not type a password.
class Refused : public crypt::Error {
  public:
    explicit Refused(const Text& name)
        : Error(crypt::Problem::password, unicode::to_utf8(say("Not opened: %s", name))) {}
};

}  // namespace

// Decrypt with one of the known locks or with a password typed now.
crypt::Unlocked Passwords::unlock(ByteView data, const Text& name, Locks locks) {
    if (protection::is_locked(data)) {
        return unlock_foreign(data, name);
    }
    crypt::describe(data);  // a file that cannot be opened is reported before asking
    std::erase(locks, nullptr);
    if (known_) {
        locks.insert(locks.end(), known_->begin(), known_->end());
    }
    const auto attempt = [&](const auto& key) -> std::optional<crypt::Unlocked> {
        program_.busy(say("Checking the password..."));
        program_.quiet();
        try {
            crypt::Unlocked opened = crypt::unlock(data, key);
            opened.lock->prepare();
            if (known_) {
                known_->insert(known_->begin(), opened.lock);
                known_->resize(std::min<size_t>(known_->size(), 3));  // each takes time to try
            }
            return opened;
        } catch (const crypt::Error& error) {
            if (error.problem == crypt::Problem::password) {
                return std::nullopt;
            }
            throw;
        }
    };
    for (const auto& lock : locks) {
        if (auto opened = attempt(*lock)) {
            return std::move(*opened);
        }
    }
    const Text question = say("\"%s\" is protected by a password.", name);
    Text text = question;
    while (true) {
        const auto password = ask(say("Password"), text);
        if (!password) {
            throw Refused(name);
        }
        if (password->empty()) {
            text = say("Type the password, or press Esc.") + U"\n" + question;
            continue;
        }
        if (auto opened = attempt(ByteView(unicode::to_utf8(*password)))) {
            return std::move(*opened);
        }
        text = say("Wrong password. Check the keyboard layout and Caps Lock.") + U"\n" + question;
    }
}

void Passwords::tell(const Text& name, const crypt::Error& error) {
    const Text words = unicode::from_utf8(error.what());
    if (was_refused(error)) {
        program_.message(words, true);
    } else {
        program_.office().ui.message(say("Encrypted file"), name + U"\n" + words, true);
    }
}

void Passwords::tell_kept(const crypt::Lock* lock) {
    // After a cancelled or failed change: what state is the file in?
    program_.message(say(lock == nullptr ? N_("The file is NOT encrypted") : N_("The old password stays")),
                     true);
}

void Passwords::set(std::shared_ptr<crypt::Lock>& lock, const std::function<bool()>& save,
                    const std::function<path()>& file) {
    const std::shared_ptr<crypt::Lock> old = lock;
    const Text about =
        say("The file is saved encrypted right away, and the password is needed to open it.\n"
            "If you forget the password, nobody can restore the text.");
    Text words = about;
    std::optional<NewPassword> typed;
    while (true) {
        typed = ask_new(words);
        if (!typed) {
            tell_kept(old.get());
            return;
        }
        if (typed->password.empty()) {
            words = say("Type a password, or press Esc.") + U"\n" + about;
        } else if (typed->password != typed->again) {
            words = say("The passwords are different, type them again.") + U"\n" + about;
        } else if (typed->password.size() < 8 &&
                   program_.office().ui.ask({say("Short password"),
                                             say("A password this short can be guessed quickly."),
                                             {say("&Use it anyway"), say("&Type another")}}) != 0) {
            words = say("Nothing has changed yet. Type a longer password.") + U"\n" + about;
        } else {
            break;
        }
    }
    crypt::Lock::Options options;
    if (old) {
        options = {old->work(), old->armored()};
    }
    lock = std::make_shared<crypt::Lock>(ByteView(unicode::to_utf8(typed->password)), options);
    bool done = false;
    try {
        done = save();
    } catch (...) {
        lock = old;
        throw;
    }
    if (!done) {
        lock = old;
        tell_kept(old.get());
        return;
    }
    drop_old_copies(file(), old != nullptr);
}

void Passwords::remove(std::shared_ptr<crypt::Lock>& lock, const std::function<bool()>& save) {
    const std::shared_ptr<crypt::Lock> old = lock;
    if (program_.office().ui.ask({say("Remove the password"),
                                  say("The file will be saved as text that anyone can read. Continue?"),
                                  {},
                                  1}) != 0) {
        tell_kept(old.get());
        return;
    }
    lock.reset();
    bool done = false;
    try {
        done = save();
    } catch (...) {
        lock = old;
        throw;
    }
    if (done) {
        program_.message(say("Password removed, the file is open text"));
    } else {
        lock = old;
        tell_kept(old.get());
    }
}

// Copies next to the file that can be read without the new password.
void Passwords::drop_old_copies(const path& file, bool changed) {
    path backup = files::resolve(file);
    backup += "~";
    path rescued = file;
    rescued += ".ded-recover";
    std::vector<path> old;
    Text names;
    for (const path& name : {backup, rescued}) {
        const auto entry = paths::find(name);
        if (entry && !entry->folder && (changed || !crypt::is_encrypted_file(name))) {
            old.push_back(name);
            names += (names.empty() ? U"" : U"\n") + paths::base_name(name);
        }
    }
    if (old.empty()) {
        return;
    }
    if (program_.office().ui.ask({say("Old copies"),
                                  say("These copies do not need the new password:\n%s\nDelete them?", names),
                                  {}}) != 0) {
        program_.message(
            say(changed ? N_("Opens with the old password: %s") : N_("NOT encrypted: old copy %s"),
                paths::base_name(old[0])),
            true);
        return;
    }
    for (const path& name : old) {
        std::error_code error;
        if (!std::filesystem::remove(name, error) && error) {
            program_.office().ui.message(
                say("Error"), paths::to_text(name) + U"\n" + unicode::from_utf8(error.message()), true);
        }
    }
}

void Passwords::manage(std::shared_ptr<crypt::Lock>& lock, const std::function<bool(bool)>& save,
                       const std::function<path()>& file) {
    if (lock) {
        Ui::List list{say("Encrypted file"), {say("Change the password..."), say("Remove the password...")}};
        list.width = 44;
        list.hint = unicode::from_utf8(lock->about());
        const auto choice = program_.office().ui.choose(list);
        if (!choice) {
            return;
        }
        if (*choice == 1) {
            remove(lock, [&] { return save(true); });
            return;
        }
    }
    set(lock, [&] { return save(false); }, file);
}

void Passwords::remember(bool on) {
    known_.reset();
    if (on) {
        known_.emplace();
    }
}

bool Passwords::is_locked(ByteView data) {
    return crypt::is_encrypted(data) || protection::is_locked(data);
}

bool Passwords::was_refused(const crypt::Error& error) {
    return dynamic_cast<const Refused*>(&error) != nullptr;
}

crypt::Unlocked Passwords::unlock_foreign(ByteView data, const Text& name) {
    const Text question = say("\"%s\" is protected by a password.", name);
    Text text = question;
    while (true) {
        const auto password = ask(say("Password"), text);
        if (!password) {
            throw Refused(name);
        }
        program_.busy(say("Checking the password..."));
        program_.quiet();
        if (!password->empty()) {
            if (auto plain = protection::unlock(data, unicode::to_utf8(*password))) {
                return {std::move(*plain), nullptr};
            }
        }
        text = say("Wrong password. Check the keyboard layout and Caps Lock.") + U"\n" + question;
    }
}

}  // namespace dornix
