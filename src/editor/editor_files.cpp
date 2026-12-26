// Opening, saving and closing files.
#include <algorithm>
#include <array>
#include <cstdlib>
#include <ctime>
#include <utility>

#include "books.h"
#include "editor.h"
#include "hex_view.h"
#include "i18n.h"
#include "journal.h"
#include "open_up.h"
#include "paths.h"
#include "str.h"
#include "unicode.h"
#include "word_document.h"

namespace dornix {
namespace {

using std::filesystem::path;

Text short_name(Encoding encoding) {
    return unicode::from_utf8(encodings::short_name(encoding));
}

Text error_text(const std::system_error& error) {
    return unicode::from_utf8(error.code().message());
}

const WordDocument* word(const Buffer& buffer) {
    return static_cast<const WordDocument*>(buffer.converter.get());
}

const char* name_of(LineEnd end) {
    return end == LineEnd::crlf ? "CRLF" : end == LineEnd::cr ? "CR" : "LF";
}

}  // namespace

// ------------------------------------------------------------ opening
void Editor::begin() {
    if (!texts_.empty()) {
        return;
    }
    passwords_.remember(true);
    try {
        if (config_.restore_session) {
            restore_session();
        }
        if (texts_.empty()) {
            cmd_new();
        }
        recover_untitled();
        recover_files(false);
    } catch (...) {
        passwords_.remember(false);
        throw;
    }
    passwords_.remember(false);
}

bool Editor::open_as_asked() {
    for (const path& file : office_.arguments.files) {
        if (office_.arguments.read) {
            read_book_file(file, office_.arguments.encoding);
        } else {
            open_path(file, {office_.arguments.encoding});
        }
    }
    if (office_.arguments.compare && texts_.size() > 1) {
        show_text(texts_[0]);
        compare(texts_[0], texts_[1]);
    }
    return !texts_.empty();
}

bool Editor::open_file(const path& file) {
    return open_path(file, {office_.arguments.encoding}) != nullptr;
}

void Editor::go_to_line(Index number) {
    doc().go_to_line(number);
}

void Editor::new_text(const Text& content, std::optional<Language> language) {
    const TextPtr text = make_text();
    add_text(text);
    set_language_of(*text, language);
    text->doc.insert_text(content, EditKind::paste);
    text->doc.buffer.close_group();
    text->doc.set_cursor({0, 0});
}

TextPtr Editor::open_path(const path& name, const OpenHow& how) {
    const path file = paths::absolute(paths::expand_user(name));
    for (const TextPtr& open : texts_) {
        if (!open->doc.buffer.path.empty() && paths::absolute(open->doc.buffer.path) == file) {
            show_text(open);
            return open;
        }
    }
    const auto found = paths::find(file);
    bool document = !found && WordDocument::can_write(ext_of(file));
    if (found && !found->folder && !how.encoding) {
        const auto wanted = formats::program_of_file(file);
        document = wanted == formats::Program::writer;
        if (how.by_person && !document && wanted != formats::Program::none) {
            office_.open(file, *this);
            return nullptr;
        }
    }
    const TextPtr text = make_text();
    Buffer& buffer = text->doc.buffer;
    buffer.path = file;
    Text words;
    if (document) {
        return open_document(text, how);
    }
    if (const auto entry = paths::find(file)) {
        if (entry->folder) {
            const auto chosen = ui_.choose_file({say("Open file"), file});
            return chosen ? open_path(*chosen) : nullptr;
        }
        const bool encrypted = crypt::is_encrypted_file(file);
        if (how.by_person && books::is_book(encrypted ? syntax::without_age(file) : file)) {
            read_book_file(file);
            return nullptr;
        }
        if (how.by_person && !how.encoding && !encrypted && hex::is_binary(file)) {
            const int button = ui_.ask({say("Open"),
                                        say("\"%s\" looks like a binary file.", paths::base_name(file)),
                                        {say("&Hex view"), say("As &text"), say("&Cancel")}});
            if (button == 0) {
                view_hex(file);
            } else if (button != 1) {
                message(say("Not opened: %s", paths::base_name(file)), true);
            }
            if (button != 1) {
                return nullptr;
            }
        }
        try {
            Buffer::LoadOptions options;
            options.encoding = how.encoding;
            options.unlock = [&](ByteView data) { return passwords_.unlock(data, text->name(), how.locks); };
            try {
                buffer.load(file, options);
            } catch (const crypt::Error& error) {
                TextPtr instead;
                if (cannot_decrypt(file, how.encoding, error, instead) != Instead::as_text) {
                    return instead;
                }
                options.unlock = nullptr;
                buffer.load(file, options);
            }
        } catch (const std::system_error& error) {
            ui_.message(say("Error"),
                        say("Cannot open file:\n%s\n%s", paths::to_text(file), error_text(error)), true);
            return nullptr;
        }
        words = say("Opened: %s (%s)", text->name(), short_name(buffer.format.encoding));
        if (buffer.mixed_line_ends) {
            words += U"  " + say("Mixed line endings: will be saved as %s", name_of(buffer.format.line_end));
        }
        if (buffer.lossy) {
            words = say("Not all of it is %s, saving will ask", short_name(buffer.format.encoding));
        }
    } else {
        buffer.format.encoding = how.encoding.value_or(buffer.format.encoding);
        words = say("New file: %s", text->name());
    }
    Document& d = text->doc;
    set_language_of(*text, syntax::detect(file, buffer.line(0)));
    for (const Index row : state_.bookmarks(file)) {
        if (row < buffer.size()) {
            buffer.marks.push_back(row);
        }
    }
    if (const auto at = state_.position(file)) {
        d.set_cursor(*at);
        text->top = std::max<Index>(0, d.cursor().row - 5);
    }
    add_text(text);
    state_.touch(file);
    message(words, buffer.lossy);
    offer_copy(text, how.restore);
    if (how.by_person && buffer.stamp) {
        Text first = buffer.line(0);
        while (!first.empty() && unicode::is_space(first.back())) {
            first.pop_back();
        }
        if (first == U".LOG") {
            add_time_stamp(d);
        }
    }
    return text;
}

// A document of another office: its text is shown as Markdown.
TextPtr Editor::open_document(const TextPtr& text, const OpenHow& how) {
    Document& d = text->doc;
    const path file = d.buffer.path;
    d.buffer.converter = std::make_shared<WordDocument>(ext_of(file));
    if (paths::find(file)) {
        busy(say("Opening..."));
        try {
            if (!load(d.buffer, file, std::nullopt, how.locks)) {
                quiet();
                return nullptr;
            }
        } catch (const std::system_error& error) {
            ui_.message(say("Error"),
                        say("Cannot open file:\n%s\n%s", paths::to_text(file), error_text(error)), true);
            return nullptr;
        }
        message(say("Opened: %s. S-F4 - headings, lists, tables", text->name()));
    } else {
        message(say("New file: %s", text->name()));
    }
    set_language_of(*text, Language::markdown);
    for (const Index row : state_.bookmarks(file)) {
        if (row < d.buffer.size()) {
            d.buffer.marks.push_back(row);
        }
    }
    if (const auto at = state_.position(file)) {
        d.set_cursor(*at);
        text->top = std::max<Index>(0, d.cursor().row - 5);
    }
    add_text(text);
    state_.touch(file);
    offer_copy(text, how.restore);
    return text;
}

// As in Notepad: a file starting with .LOG gets the date and time appended.
void Editor::add_time_stamp(Document& d) {
    d.clear_selection();
    d.move_to_end();
    d.insert_text((d.line().empty() ? U"" : U"\n") + now_as_text() + U"\n");
    d.buffer.close_group();
}

void Editor::restore_session() {
    const Json* saved = state_.session().find(U"files");
    if (saved == nullptr || saved->array() == nullptr) {
        return;
    }
    const Json* number = state_.session().find(U"active");
    const int64_t wanted = number != nullptr ? number->integer().value_or(-1) : 0;
    TextPtr active;
    int opened = 0;
    for (size_t i = 0; i < saved->array()->size(); ++i) {
        const Text* name = (*saved->array())[i].string();
        const auto entry = name != nullptr ? paths::find(paths::from_text(*name)) : std::nullopt;
        if (!entry || entry->folder) {
            continue;
        }
        OpenHow how;
        how.by_person = false;
        if (const TextPtr text = open_path(entry->name, how)) {
            ++opened;
            active = static_cast<int64_t>(i) == wanted ? text : active;
        }
    }
    if (active) {
        show_text(active);
    }
    if (opened > 0) {
        message(say("Session restored: %d file(s)", opened));
    }
}

// ------------------------------------------------------------ closing
bool Editor::close_text(const TextPtr& text) {
    if (!may_close(text, say("Close"))) {
        return false;
    }
    remember(*text);
    drop_copy(*text);
    const size_t index = index_of(text);
    texts_.erase(texts_.begin() + static_cast<std::ptrdiff_t>(index));
    if (texts_.empty()) {
        texts_.push_back(make_text());
    }
    const TextPtr other = texts_[std::min(index, texts_.size() - 1)];
    for (Pane& p : panes_) {
        if (p.text == text) {
            p.text = other;
            p.top = other->top;
            p.left = other->left;
            p.top_part = 0;
        }
    }
    follow_ = true;
    return true;
}

bool Editor::may_close(const TextPtr& text, const Text& title) {
    if (!text->is_unsaved()) {
        return true;
    }
    const char* question = text->doc.buffer.modified()
                               ? N_("Save changes to \"%s\"?")
                               : N_("\"%s\" is not on the disk any more.\nSave the text again?");
    const int answer =
        ui_.ask({title, say(question, text->name()), {say("&Yes"), say("&No"), say("&Cancel")}});
    return answer == 1 || (answer == 0 && save_text(text));
}

void Editor::remember(const OpenText& text) {
    const Buffer& buffer = text.doc.buffer;
    if (!buffer.path.empty()) {
        state_.touch(buffer.path, text.doc.cursor());
        state_.set_bookmarks(buffer.path, buffer.marks);
    }
}

// ------------------------------------------------------------ saving
bool Editor::not_saved(const OpenText& text) {
    // The person has asked to save, so say that it did not happen
    message(say("Not saved: %s", text.name()), true);
    return false;
}

bool Editor::save_text(const TextPtr& text, const path& to, bool unprotect) {
    Buffer& buffer = text->doc.buffer;
    if (to.empty() && buffer.path.empty()) {
        return save_as(text);
    }
    const path target = to.empty() ? buffer.path : to;
    const std::string ext = ext_of(target);
    const bool writable = WordDocument::can_write(ext);
    if (!writable && (formats::program_by_name(ext) == formats::Program::writer ||
                      (buffer.converter && target == buffer.path))) {
        ui_.message(say("Save"),
                    say("Files of this type can only be opened, not saved.\nChoose another name."));
        return save_as(text);
    }
    const auto is_sure = [&](const Text& title, const Text& question) {
        return ui_.ask({title, question, {}, 1}) == 0;
    };
    if (target == buffer.path) {
        // Without a stamp the file did not exist when it was opened here; now it does
        const auto now = files::stamp(target);
        if (now && now != buffer.stamp &&
            !is_sure(say("File changed"), say("\"%s\" was changed by another program.\n"
                                              "Save anyway and replace those changes?",
                                              text->name()))) {
            return not_saved(*text);
        }
        if (buffer.readonly && now && !paths::is_writable(target) &&
            !is_sure(say("Write-protected file"),
                     say("\"%s\" is write-protected.\nSave anyway?", text->name()))) {
            return not_saved(*text);
        }
        if (buffer.lossy && !is_sure(say("Encoding"), say("\"%s\" has bytes that cannot be read as %s.\n"
                                                          "Saving will change them for good. Save anyway?",
                                                          text->name(), short_name(buffer.disk_encoding)))) {
            return not_saved(*text);
        }
        if (const auto* document = word(buffer);
            document != nullptr && !document->lost.empty() && !document->agreed) {
            if (!is_sure(say("Save"), say("\"%s\" has parts that Dornix Office does not know:\n%s\n"
                                          "They will be lost. Save anyway?",
                                          text->name(), str::join(document->lost, ", ")))) {
                return not_saved(*text);
            }
            static_cast<WordDocument&>(*buffer.converter).agreed = true;
        }
    }
    // The name says what the file will be. If it is not written, everything stays as it was.
    struct Turn {
        Buffer& buffer;
        std::shared_ptr<Converter> old = buffer.converter;
        TextFormat format = buffer.format;
        bool done = false;
        ~Turn() {
            if (!done) {
                buffer.converter = std::move(old);
                buffer.format = format;
            }
        }
    } turn{buffer};
    if (!writable) {
        buffer.converter.reset();
    } else if (!buffer.converter || word(buffer)->ext() != ext) {
        buffer.converter = std::make_shared<WordDocument>(ext, buffer.converter ? word(buffer)->title() : "");
        buffer.format = {};
    }
    try {
        buffer.encode();
    } catch (const encodings::CannotEncode& error) {
        const Text question = say("Character \"%(ch)s\" cannot be written in %(enc)s.\nSave as UTF-8?",
                                  Text(1, error.character), short_name(buffer.format.encoding));
        if (ui_.ask({say("Encoding"), question, {say("&Yes, UTF-8"), say("&Cancel")}}) != 0) {
            return not_saved(*text);
        }
        const Encoding old = std::exchange(buffer.format.encoding, Encoding::utf8);
        try {
            buffer.encode();
        } catch (const encodings::CannotEncode&) {
            buffer.format.encoding = old;
            ui_.message(say("Encoding"),
                        say("The text has a broken character (half of a pair).\n"
                            "Choose UTF-16 in Save with encoding, or delete it."),
                        true);
            return not_saved(*text);
        }
    }
    if (!buffer.lock && !unprotect && crypt::is_encrypted_file(target) &&
        !crypt::is_encrypted(buffer.encode()) &&
        !is_sure(say("Encrypted file"), say("\"%s\" is encrypted on the disk.\n"
                                            "Replace it with text that anyone can read?",
                                            paths::base_name(target)))) {
        return not_saved(*text);
    }
    if (buffer.lock) {
        busy(say("Encrypting..."));
    }
    try {
        Buffer::SaveOptions options;
        options.backup = config_.backup;
        options.before_overwrite = [&] {
            try {
                write_copy(*text);
            } catch (const std::exception&) {  // NOLINT: the file is still put back if writing fails
            }
        };
        buffer.save(target, options);
    } catch (const crypt::Error& error) {
        message_.reset();
        ui_.message(say("Write error"),
                    say("The file was not saved.") + U"\n" + unicode::from_utf8(error.what()), true);
        return not_saved(*text);
    } catch (const std::system_error& error) {
        const bool damaged = dynamic_cast<const files::DamagedFile*>(&error) != nullptr;
        const char* question =
            damaged ? N_("The disk has failed while writing, and the file is damaged now:\n%s\n%s\n\n"
                         "The text is safe here. Save it under another name?")
                    : N_("Cannot save file:\n%s\n%s\n\nSave under another name?");
        if (damaged) {
            buffer.mark_unsaved();  // the text is only here now
        }
        if (ui_.ask({say("Write error"), say(question, paths::to_text(target), error_text(error)), {}}) ==
            0) {
            return save_as(text);
        }
        return not_saved(*text);
    }
    turn.done = true;
    state_.touch(target, text->doc.cursor());
    if (config_.journal) {
        journal::add(target, config_.journal_exclude, std::time(nullptr));
    }
    drop_copy(*text);
    if (buffer.converter) {
        set_language_of(*text, Language::markdown);
    } else if (!to.empty()) {
        set_language_of(*text, syntax::detect(target, buffer.line(0)));
    }
    message(
        say(buffer.lock ? N_("Saved with a password: %s  (%d lines, %s)") : N_("Saved: %s  (%d lines, %s)"),
            text->name(), buffer.size(), short_name(buffer.format.encoding)));
    if (!buffer.backup_error.empty()) {
        message(say("Saved, but without a backup copy: %s", buffer.backup_error), true);
    }
    after_saving(target);
    return true;
}

void Editor::after_saving(const path& file) {
    const path saved = paths::absolute(file);
    if (saved == paths::absolute(config::file("keys.json"))) {
        reload_keys();
    } else if (saved == paths::absolute(config::file("config.json"))) {
        reload_config();
    } else if (saved == paths::absolute(AutoCorrect::file())) {
        autocorrect_.load();
        message(say("AutoCorrect list applied"));
    }
}

bool Editor::save_as(const TextPtr& text) {
    const path& own = text->doc.buffer.path;
    const path folder = own.empty() ? paths::current_folder() : own.parent_path();
    path usual = own.filename();
    Text title = say("Save as");
    if (text->doc.buffer.converter && !WordDocument::can_write(ext_of(own))) {  // from an old format
        usual = syntax::without_age(own).stem();
        usual += ".docx";
        title += U" (.docx, .odt, .rtf, .md, .txt)";
    }
    const auto name = ask_new_file({title, folder, paths::to_text(usual), own});
    return name ? save_text(text, *name) : not_saved(*text);
}

// Ask for a file to write to. An existing file is replaced only after a clear yes; otherwise the
// name is asked for again.
std::optional<path> Editor::ask_new_file(NewFile question) {
    Text note;
    while (true) {
        auto name = ui_.choose_file({question.title, question.folder, question.name, false, note});
        if (!name) {
            return std::nullopt;
        }
        if (!question.source.empty() && paths::same(*name, question.source)) {
            note = say("This is the text itself, type another name");
        } else if (*name == question.own || !paths::find(*name) ||
                   ui_.ask({question.title,
                            say("File \"%s\" already exists.\nReplace it?", paths::base_name(*name)),
                            {say("&Yes"), say("&No, another name")},
                            1}) == 0) {
            return name;
        } else {
            note = say("Type another name, or Esc to cancel");
        }
        question.folder = name->parent_path();
        question.name = paths::base_name(*name);
    }
}

// Write a block or an exported file. The old file stays if this fails.
void Editor::write_over(const path& name, ByteView data) {
    if (paths::find(name) && !paths::is_writable(name)) {
        throw std::system_error(std::make_error_code(std::errc::permission_denied));
    }
    files::store(name, data);
}

// Add a block to the end of a file in the encoding, with the line endings and the password of that
// file.
bool Editor::append_to_file(const path& name, const Text& text) {
    Buffer buffer;
    if (!load(buffer, name)) {
        return false;
    }
    if (buffer.lossy) {
        ui_.message(say("Error"), say("This is not a text file, or its encoding is unknown."), true);
        return false;
    }
    if (buffer.readonly) {
        throw std::system_error(std::make_error_code(std::errc::permission_denied));
    }
    const Index last = buffer.size() - 1;
    buffer.insert({last, buffer.length(last)}, (buffer.line(last).empty() ? U"" : U"\n") + text);
    buffer.save(name);
    return true;
}

// ------------------------------------------------------------ changes made by other programs
void Editor::check_other_programs() {
    for (const Pane& p : std::vector<Pane>(panes_)) {
        OpenText& text = *p.text;
        Buffer& buffer = text.doc.buffer;
        if (buffer.path.empty() || !buffer.stamp) {
            continue;
        }
        const auto now = files::stamp(buffer.path);
        if (!now) {
            if (!text.gone) {
                text.gone = true;
                message(say("File \"%s\" was deleted or moved on disk", text.name()), true);
            }
            continue;
        }
        text.gone = false;
        if (now == buffer.stamp || now == text.not_loaded) {
            continue;
        }
        const auto before = std::exchange(buffer.stamp, now);
        if (buffer.modified()) {
            const Text question =
                say("\"%s\" was changed by another program.\nReload it and lose your changes?", text.name());
            if (ui_.ask({say("File changed"), question, {say("&Reload"), say("&Keep mine")}, 1, true}) != 0) {
                message(say("Your text is kept, F2 writes it"));
                continue;
            }
        }
        if (reload(text)) {
            message(say("Reloaded \"%s\": changed on disk", text.name()));
            if (buffer.lock && !buffer.disk_lock) {
                message(say("No longer encrypted on the disk: %s", text.name()), true);
            }
        } else {  // do not ask again, but do not let saving replace it silently
            buffer.stamp = before;
            text.not_loaded = now;
        }
    }
}

// Read the file again without losing the undo history.
bool Editor::reload(OpenText& text) {
    Buffer& buffer = text.doc.buffer;
    Buffer fresh;
    try {
        Buffer::LoadOptions options;
        if (buffer.forced_encoding) {
            options.encoding = buffer.disk_encoding;
        } else {
            options.guess = [&](ByteView data) {
                return encodings::detect_again(data, buffer.disk_encoding);
            };
        }
        if (buffer.converter) {
            fresh.converter = std::make_shared<WordDocument>(ext_of(buffer.path));
        }
        read_file(fresh, buffer.path, options, {buffer.lock});
    } catch (const crypt::Error& error) {
        passwords_.tell(text.name(), error);
        return false;
    } catch (const std::system_error&) {
        return false;
    } catch (const FormatError&) {  // it is being written right now
        return false;
    }
    buffer.converter = fresh.converter;
    text.doc.clear_selection();
    text.doc.set_text(fresh.text());
    buffer.disk_lock = fresh.lock;
    if (fresh.lock) {  // otherwise it stays protected: another program has written open text
        buffer.lock = fresh.lock;
    }
    buffer.format = fresh.format;
    buffer.disk_encoding = fresh.disk_encoding;
    buffer.mixed_line_ends = fresh.mixed_line_ends;
    buffer.lossy = fresh.lossy;
    buffer.readonly = fresh.readonly;
    buffer.stamp = fresh.stamp;
    buffer.mark_saved();
    return true;
}

bool Editor::load(Buffer& buffer, const path& name, std::optional<Encoding> encoding, const Locks& locks) {
    Buffer::LoadOptions options;
    options.encoding = encoding;
    try {
        read_file(buffer, name, options, locks);
    } catch (const crypt::Error& error) {
        passwords_.tell(paths::base_name(name), error);
        return false;
    } catch (const FormatError& error) {
        ui_.message(say("Error"), say("Cannot open file:\n%s\n%s", paths::to_text(name), error.what()), true);
        return false;
    }
    return true;
}

// Documents may be protected by Word or LibreOffice too: such a password cannot be kept.
void Editor::read_file(Buffer& buffer, const path& name, Buffer::LoadOptions& options, const Locks& locks) {
    bool foreign = false;
    if (buffer.converter) {
        options.is_locked = Passwords::is_locked;
    }
    options.unlock = [&](ByteView data) {
        foreign = !crypt::is_encrypted(data);
        return passwords_.unlock(data, paths::base_name(name), locks);
    };
    buffer.load(name, options);
    if (buffer.converter && foreign) {
        static_cast<WordDocument&>(*buffer.converter).lost.push_back(_s("the password of the file"));
    }
}

// Opening an encrypted file has failed. opened: a new text with what could be saved of it.
Editor::Instead Editor::cannot_decrypt(const path& file, std::optional<Encoding> encoding,
                                       const crypt::Error& error, TextPtr& opened) {
    const Text name = paths::base_name(file);
    const Text words = unicode::from_utf8(error.what());
    if (Passwords::was_refused(error)) {
        message(words, true);
        return Instead::nothing;
    }
    if (const auto* damaged = dynamic_cast<const crypt::Damaged*>(&error);
        damaged != nullptr && !damaged->plain.empty()) {
        const Text question =
            name + U"\n" + words + U"\n\n" +
            say("Open the undamaged part as a new document? The file itself will not be changed.");
        if (ui_.ask({say("Encrypted file"), question, {}}) != 0) {
            message(say("Not opened: %s", name), true);
            return Instead::nothing;
        }
        opened = make_text();
        Buffer& buffer = opened->doc.buffer;
        buffer.set_data(damaged->plain, encoding);
        buffer.lock = damaged->lock;  // still secret: saved with the same password
        buffer.mark_unsaved();
        set_language_of(*opened, syntax::detect(file, buffer.line(0)));
        add_text(opened);
        message(say("Part of %s, save it as a new file", name), true);
        return Instead::nothing;
    }
    const int button = ui_.ask({say("Encrypted file"),
                                name + U"\n" + words,
                                {say("&Hex view"), say("As &text"), say("&Cancel")},
                                2});
    if (button == 0) {
        view_hex(file);
        return Instead::nothing;
    }
    if (button == 1) {
        return Instead::as_text;
    }
    message(say("Not opened: %s", name), true);
    return Instead::nothing;
}

// The text of an encrypted file is about to be written somewhere else.
bool Editor::may_leave(const Text& title) {
    if (!doc().buffer.lock ||
        ui_.ask({title, say("The new file will not have a password. Continue?"), {}, 1}) == 0) {
        return true;
    }
    message(say("Nothing was written"), true);
    return false;
}

// ------------------------------------------------------------ commands
void Editor::cmd_new() {
    const TextPtr text = make_text();
    texts_.push_back(text);
    show_text(text);
}

void Editor::cmd_open() {
    if (const auto name = ui_.choose_file({say("Open file"), folder_of_text()})) {
        open_path(*name);
    }
}

void Editor::cmd_recent() {
    if (const auto file = office_.choose_recent(*this)) {
        office_.open(*file, *this);
    }
}

void Editor::cmd_save() {
    save_text(text());
}

void Editor::cmd_save_as() {
    save_as(text());
}

void Editor::cmd_save_all() {
    int saved = 0;
    int failed = 0;
    const TextPtr before = text();
    for (const TextPtr& text : std::vector<TextPtr>(texts_)) {
        if (text->is_unsaved()) {
            show_text(text);
            ++(save_text(text) ? saved : failed);
        }
    }
    show_text(before);
    if (failed > 0) {
        message(say("NOT saved: %d, saved: %d", failed, saved), true);
    } else {
        message(say("Files saved: %d", saved));
    }
}

void Editor::cmd_close() {
    close_text(text());
}

bool Editor::may_quit() {
    for (const TextPtr& text : std::vector<TextPtr>(texts_)) {
        if (text->is_unsaved()) {
            show_text(text);
            if (!may_close(text, say("Exit"))) {
                return false;
            }
        }
    }
    return true;
}

void Editor::shut() {
    Json::Array names;
    int active = 0;
    for (const TextPtr& text : texts_) {
        remember(*text);
        drop_copy(*text);
        if (const path& file = text->doc.buffer.path; !file.empty()) {
            if (text == this->text()) {
                active = static_cast<int>(names.size());
            }
            names.emplace_back(paths::to_text(paths::absolute(file)));
        }
    }
    state_.set_session(Json::Object{{U"files", std::move(names)}, {U"active", active}});
    copies_.close();
    panes_.clear();
    texts_.clear();
    closed_ = true;
}

void Editor::cmd_quit() {
    if (may_quit()) {
        shut();
        leave(nullptr);
    }
}

void Editor::cmd_home() {
    leave(nullptr);
}
void Editor::cmd_next_app() {
    office_.switch_from(*this);
}
void Editor::cmd_exit_office() {
    office_.ask_exit(*this);
}

void Editor::cmd_password() {
    const TextPtr text = this->text();
    passwords_.manage(
        text->doc.buffer.lock, [&](bool unprotect) { return save_text(text, {}, unprotect); },
        [&] { return text->doc.buffer.path; });
}

std::optional<Encoding> Editor::choose_encoding(const Text& title, Encoding selected) {
    Ui::List list{title, {}};
    const auto all = encodings::all();
    for (size_t i = 0; i < all.size(); ++i) {
        list.items.push_back(unicode::from_utf8(encodings::display_name(all[i])));
        if (all[i] == selected) {
            list.selected = static_cast<Index>(i);
        }
    }
    const auto i = ui_.choose(list);
    return i ? std::optional(all[static_cast<size_t>(*i)]) : std::nullopt;
}

void Editor::cmd_set_encoding() {
    Buffer& buffer = doc().buffer;
    if (const auto encoding = choose_encoding(say("Save with encoding"), buffer.format.encoding)) {
        if (*encoding != buffer.format.encoding) {
            buffer.format.encoding = *encoding;
            buffer.mark_unsaved();  // not saved in this encoding yet
        }
        message(say("Encoding for saving: %s (press F2)", tr(encodings::display_name(*encoding))));
    }
}

void Editor::cmd_reload_encoding() {
    Buffer& buffer = doc().buffer;
    if (buffer.path.empty() || !paths::find(buffer.path)) {
        message(say("The file is not saved on disk yet"), true);
        return;
    }
    const auto encoding = choose_encoding(say("Reload with encoding"), buffer.format.encoding);
    if (!encoding) {
        return;
    }
    if (buffer.modified() &&
        ui_.ask({say("Reload"), say("Unsaved changes will be lost. Continue?"), {}, 1}) != 0) {
        message(say("Not reloaded, your changes are kept"));
        return;
    }
    const Position at = doc().cursor();
    if (!load(buffer, buffer.path, *encoding, {buffer.lock})) {
        return;
    }
    drop_copy(current());
    doc().clear_selection();
    doc().set_cursor(at);
    if (buffer.lossy) {
        message(say("Not all of it is %s, saving will ask", short_name(*encoding)), true);
    } else {
        message(say("Reloaded as %s", tr(encodings::display_name(*encoding))));
    }
}

void Editor::cmd_set_eol() {
    Buffer& buffer = doc().buffer;
    constexpr std::array kEnds{LineEnd::lf, LineEnd::crlf, LineEnd::cr};
    const auto now = std::find(kEnds.begin(), kEnds.end(), buffer.format.line_end) - kEnds.begin();
    const auto i = ui_.choose({say("Line endings"),
                               {U"LF - Unix, Linux, macOS", U"CRLF - Windows, DOS", say("CR - classic Mac")},
                               now});
    if (i && *i != now) {
        buffer.format.line_end = kEnds[static_cast<size_t>(*i)];
        buffer.mark_unsaved();
        message(say("Line endings: %s", name_of(buffer.format.line_end)));
    }
}

void Editor::cmd_insert_file() {
    const auto name = ui_.choose_file({say("Insert file"), folder_of_text()});
    if (!name) {
        return;
    }
    Buffer buffer;
    if (formats::program_of_file(*name) == formats::Program::writer) {
        buffer.converter = std::make_shared<WordDocument>(ext_of(*name));
    }
    try {
        if (!load(buffer, *name)) {
            return;
        }
    } catch (const std::system_error& error) {
        ui_.message(say("Error"), paths::to_text(*name) + U"\n" + error_text(error), true);
        return;
    }
    doc().insert_text(buffer.text());
    message(say("Inserted file %s", paths::base_name(*name)));
}

void Editor::cmd_write_block() {
    const Text block = doc().selection_text();
    if (block.empty()) {
        message(say("No block selected"), true);
        return;
    }
    if (!may_leave(say("Write block"))) {
        return;
    }
    const auto name = ui_.choose_file({say("Write block to file"), folder_of_text(), {}, false});
    bool append = false;
    bool written = name.has_value();
    if (name && paths::find(*name)) {
        const int answer = ui_.ask(
            {say("Write block"), say("File exists."), {say("&Replace"), say("A&ppend"), say("&Cancel")}, 2});
        append = answer == 1;
        written = answer == 0 || answer == 1;
    }
    try {
        if (written && append) {
            written = append_to_file(*name, block);
        } else if (written && WordDocument::can_write(ext_of(*name))) {
            write_over(*name, WordDocument::encode(block, ext_of(*name)));
        } else if (written) {
            write_over(*name, encode_text(textutil::split_lines(block), doc().buffer.format));
        }
    } catch (const encodings::CannotEncode& error) {
        ui_.message(say("Error"),
                    say("Nothing was written. The encoding of the file (%s) does not have the "
                        "character \"%s\".",
                        short_name(doc().buffer.format.encoding), Text(1, error.character)),
                    true);
        return;
    } catch (const std::system_error& error) {
        ui_.message(say("Error"), paths::to_text(*name) + U"\n" + error_text(error), true);
        return;
    }
    if (written) {
        message(say("Block written to %s", paths::base_name(*name)));
    } else {
        message(say("Nothing was written"), true);
    }
}

void Editor::cmd_stats() {
    const Buffer& buffer = doc().buffer;
    const auto [lines, words, characters] = doc().statistics();
    size_t size = 0;
    try {
        size = buffer.encode().size();
    } catch (const encodings::CannotEncode&) {
        size = unicode::to_utf8(buffer.text()).size();
    }
    Index solid = 0;
    for (const Text& line : buffer.lines()) {
        solid += std::count_if(line.begin(), line.end(), [](char32_t ch) { return !unicode::is_space(ch); });
    }
    Text words_about =
        say("Lines: %d\nWords: %d\nCharacters: %d\nWithout spaces: %d\nSize: %d bytes\nEncoding: %s", lines,
            words, characters, solid, size, tr(encodings::display_name(buffer.format.encoding)));
    if (buffer.lock) {
        words_about += U"\n" + say("Encryption: %s", buffer.lock->about());
    }
    ui_.message(say("Statistics"), words_about);
}

}  // namespace dornix
