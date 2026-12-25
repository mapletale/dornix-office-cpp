// ZIP archives in memory: books are read from them, DOCX files are written as them.
#pragma once

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "bytes.h"

namespace dornix::zip {

class Error : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Unpacked, of everything that is read from an archive; protects from "zip bombs".
inline constexpr uint64_t kMostData = uint64_t{1} << 30;

class Reader {
  public:
    // The data must live as long as the reader. Throws Error if it is not an archive.
    explicit Reader(ByteView data);

    const std::vector<std::string>& names() const { return names_; }
    bool contains(const std::string& name) const { return find(name) != nullptr; }
    // Nothing if there is no such file. Throws Error if it is damaged or encrypted, or if too much is
    // read already.
    std::optional<Bytes> read(const std::string& name) const;

  private:
    struct Entry {
        std::string name;
        unsigned flags;
        unsigned method;
        uint32_t checksum;
        uint64_t packed;
        uint64_t size;
        uint64_t offset;
    };
    const Entry* find(const std::string& name) const;

    ByteView data_;
    std::vector<Entry> entries_;
    std::vector<std::string> names_;
    mutable uint64_t left_ = kMostData;
    uint64_t shift_ = 0;  // of all offsets, if something stands before the archive
};

// Unpack what is not in an archive; as much as can be read, up to the size
Bytes inflate_some(ByteView packed, size_t most = kMostData);

struct File {
    std::string name;
    Bytes data;
    bool as_it_is = false;  // do not compress
};
Bytes pack(const std::vector<File>& files);
// Everything that can still be read in an archive that was cut off or damaged
std::vector<File> salvage(ByteView data);

}  // namespace dornix::zip
