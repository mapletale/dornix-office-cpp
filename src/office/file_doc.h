// A document in a file: what all programs of the office need to open, save and restore it.
#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>

#include "bytes.h"
#include "crypt.h"
#include "file_store.h"
#include "history.h"
#include "recovery.h"

namespace dornix {

// The file is not what its name says, or is damaged. The text is for the person.
class FormatError : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

// The extension in small letters; "budget.xlsx.age" is a workbook.
std::string ext_of(const std::filesystem::path& path);

class FileDoc : public History {
  public:
    using path = std::filesystem::path;
    ~FileDoc() override = default;

    path file;                             // empty: a new document
    std::string title;                     // the name of a new document
    std::shared_ptr<crypt::Lock> lock;     // the password
    std::shared_ptr<crypt::Lock> on_disk;  // the password of the file as it is now
    std::optional<files::Stamp> stamp;
    bool read_only = false;
    bool was_protected = false;  // by a password of another office, that cannot be kept
    std::string lossy;           // what saving would throw away: a text for the question

    std::optional<recovery::Copy> copy;  // of what is not saved
    struct Version {
        path file;
        long edits;
        bool open;
        bool operator==(const Version&) const = default;
    };
    std::optional<Version> copied;  // what the copy holds
    std::set<std::string> allowed;  // losses the person has agreed to

    std::string name() const;

    virtual std::string usual_ext() const = 0;
    // Take the content of a file. Throws FormatError.
    virtual void load(ByteView data, const std::string& ext) = 0;
    // The content for a file with this extension
    virtual Bytes dump(const std::string& ext) = 0;
    // What this format cannot keep, or an empty text
    virtual std::string losses(const std::string& /*ext*/) const { return ""; }
    virtual bool is_empty() const { return false; }

    struct Unlocked {
        Bytes data;
        std::shared_ptr<crypt::Lock> lock;
    };
    // Gets protected data and asks for the password; throws crypt::Error.
    using Unlock = std::function<Unlocked(const Bytes&)>;
    void open(const path& name, const Unlock& unlock = nullptr);
};

}  // namespace dornix
