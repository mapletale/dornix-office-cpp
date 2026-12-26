#include "personal.h"

#include <algorithm>

#include "file_store.h"
#include "paths.h"

namespace dornix {

PersonalApp::PersonalApp(Office& office, const About& about) : App(office), about_(about) {
    command("place", [this] { choose_place(); });
}

App::path PersonalApp::own_file(const Office& office, const About& about) {
    return Options::personal_file(office.options.*about.setting, about.file);
}

bool PersonalApp::is_own(const FileDoc& d) const {
    return !d.file.empty() && paths::absolute(d.file) == paths::absolute(own_file(office_, about_));
}

App::DocPtr PersonalApp::find_own() const {
    const auto found = std::find_if(docs_.begin(), docs_.end(), [&](const DocPtr& d) { return is_own(*d); });
    return found == docs_.end() ? nullptr : *found;
}

std::shared_ptr<const FileDoc> PersonalApp::own() const {
    return find_own();
}

void PersonalApp::begin() {
    if (const DocPtr d = find_own()) {
        show(d);
        return;
    }
    const path file = own_file(office_, about_);
    const DocPtr d = make_doc();
    if (paths::find(file) && !read(*d, file)) {
        if (docs_.empty()) {
            docs_.push_back(make_doc());  // an empty one; the damaged file stays as it is
            active_ = 0;
            doc_changed();
        }
        return;
    }
    d->file = file;
    d->title = _s(about_.title);
    docs_.insert(docs_.begin(), d);
    active_ = 0;
    doc_changed();
}

void PersonalApp::loop() {
    if (docs_.empty()) {
        begin();
    }
    App::loop();
}

void PersonalApp::dispatch(const Event& event) {
    App::dispatch(event);
    keep();
}

// Write the personal document if it has changed.
void PersonalApp::keep() {
    DocPtr d = find_own();
    if (!d || !d->is_modified()) {
        return;
    }
    if (const auto now = files::stamp(d->file); now && now != d->stamp) {  // a synchronisation: ask as usual
        show(d);
        check_other_programs();
        d = find_own();
        if (!d || !d->is_modified()) {
            return;
        }
    }
    try {
        if (const path folder = d->file.parent_path(); !paths::find(folder)) {
            std::filesystem::create_directories(folder);
            std::filesystem::permissions(folder, std::filesystem::perms::owner_all);
        }
        Bytes data = d->dump(d->usual_ext());
        if (d->lock) {
            data = d->lock->seal(data);
        }
        store(*d, d->file, data);
        drop_copy(*d);
    } catch (const std::exception& error) {
        message(say("Cannot save file:\n%s\n%s", paths::to_text(d->file), error_text(error)), true);
    }
}

Text PersonalApp::status_left(int width) const {
    return has_doc() && is_own(doc()) ? wide(str::clip(_s(about_.title), width)) : App::status_left(width);
}

App::path PersonalApp::folder() const {
    return has_doc() && is_own(doc()) ? paths::current_folder() : App::folder();
}

// Another folder for the file: one that is synchronised between computers.
void PersonalApp::choose_place() {
    const path old = own_file(office_, about_);
    auto file = ui().choose_file({wide(str::say("Where to keep: %s", tr(about_.title))),
                                  paths::find(old.parent_path()) ? old.parent_path() : path(),
                                  wide(about_.file), false});
    if (!file) {
        return;
    }
    const std::string ext = make_doc()->usual_ext();
    if (ext_of(*file) != ext) {
        *file += ext;
    }
    keep();
    if (!paths::find(*file)) {
        const DocPtr d = find_own();
        try {
            Bytes data = d ? d->dump(ext) : Bytes();
            files::store(*file, d && d->lock ? d->lock->seal(data) : data);
        } catch (const std::exception& error) {
            ui().message(say("Error"), wide(error_text(error)), true);
            return;
        }
    }
    std::erase_if(docs_, [&](const DocPtr& d) { return is_own(*d); });
    active_ = 0;
    office_.options.*about_.setting = narrow(paths::to_text(*file));
    office_.save_options();
    begin();
    message(say("Kept in: %s", paths::to_text(*file)));
}

std::shared_ptr<const FileDoc> peek(Office& office, const char* program, const PersonalApp::About& about,
                                    const std::function<std::shared_ptr<FileDoc>()>& make) {
    if (const auto* running = dynamic_cast<const PersonalApp*>(office.running_program(program))) {
        if (auto own = running->own()) {
            return own;
        }
    }
    struct Known {
        std::filesystem::path file;
        files::Stamp stamp;
        std::shared_ptr<const FileDoc> doc;
    };
    static std::map<std::string, Known> cache;
    const auto file = PersonalApp::own_file(office, about);
    const auto now = files::stamp(file);
    if (!now) {
        return nullptr;
    }
    Known& known = cache[program];
    if (known.file != file || known.stamp != *now) {
        known = {file, *now, nullptr};
        try {
            const Bytes data = files::read(file).data;
            if (!Passwords::is_locked(data)) {
                const auto fresh = make();
                fresh->load(data, fresh->usual_ext());
                known.doc = fresh;
            }
        } catch (const std::exception&) {  // NOLINT: a damaged file is told about when the program opens it
        }
    }
    return known.doc;
}

}  // namespace dornix
