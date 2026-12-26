// OLE files: a small file system inside of a file. Word, Excel and PowerPoint 97-2003 write them.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "bytes.h"

namespace dornix {

class Ole {
  public:
    static bool is_ole(ByteView data) { return data.starts_with("\xD0\xCF\x11\xE0"); }
    explicit Ole(Bytes data);  // throws FormatError

    // Names are "folder/stream" in small letters.
    std::vector<std::string> names() const;
    bool contains(const std::string& name) const { return find(name) != nullptr; }
    std::optional<Bytes> read(const std::string& name) const;   // damaged ones are shorter
    void overwrite(const std::string& name, ByteView content);  // of the same size
    const Bytes& data() const { return data_; }
    std::string title() const;  // of the document

  private:
    struct Entry {
        std::string name;
        int kind = 0;  // 1 folder, 2 stream, 5 root
        uint32_t left = 0, right = 0, child = 0, start = 0;
        uint64_t size = 0;
        std::string path;
    };
    const Entry* find(const std::string& name) const;
    void walk(uint32_t n, const std::string& folder, std::vector<bool>& seen, int depth);
    size_t place(uint32_t sector) const { return (static_cast<size_t>(sector) + 1) * sector_; }
    std::vector<uint32_t> chain(uint32_t start, const std::vector<uint32_t>& table, size_t most) const;
    // Where the pieces of a stream are in the file: (offset, size)
    std::vector<std::pair<size_t, size_t>> pieces(const Entry& e) const;

    Bytes data_;
    size_t sector_ = 512, small_ = 64;
    uint32_t cutoff_ = 4096;
    std::vector<uint32_t> table_, small_table_;
    std::vector<size_t> small_places_;  // of the sectors that hold small sectors
    std::vector<Entry> entries_;
};

}  // namespace dornix
