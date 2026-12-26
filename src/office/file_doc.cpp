#include "file_doc.h"

#include "paths.h"
#include "str.h"

namespace dornix {

std::string ext_of(const std::filesystem::path& path) {
    const auto ext = [](const std::filesystem::path& p) {
        return str::lower(narrow(paths::to_text(p.extension())));
    };
    const std::string last = ext(path);
    return last == ".age" ? ext(path.stem()) : last;
}

std::string FileDoc::name() const {
    return !file.empty() ? narrow(paths::to_text(file.filename())) : !title.empty() ? title : _s("Untitled");
}

void FileDoc::open(const path& name, const Unlock& unlock) {
    files::Content content = files::read(name);
    std::shared_ptr<crypt::Lock> found;
    if (unlock) {
        Unlocked plain = unlock(content.data);
        content.data = std::move(plain.data);
        found = std::move(plain.lock);
    }
    file = name;  // readers may name things after the file
    try {
        load(content.data, ext_of(name));
    } catch (const FormatError&) {
        throw;
    } catch (const std::bad_alloc&) {
        throw;
    } catch (const std::exception& e) {  // a damaged file can break any reader in any way
        throw FormatError(e.what());
    }
    forget_history();
    stamp = content.stamp;
    lock = on_disk = found;
    read_only = !paths::is_writable(name);
}

}  // namespace dornix
