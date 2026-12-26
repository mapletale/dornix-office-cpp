#include "ole.h"

#include <algorithm>
#include <functional>

#include "binary.h"
#include "codepages.h"
#include "file_doc.h"
#include "str.h"

namespace dornix {

using namespace binary;

Ole::Ole(Bytes data) : data_(std::move(data)) {
    const auto damaged = [] { return FormatError(_s("The file is damaged or is not a document")); };
    if (!is_ole(data_) || data_.size() < 512) {
        throw damaged();
    }
    const unsigned shift = u16(data_, 30), small_shift = u16(data_, 32);
    if (shift < 7 || shift > 16 || small_shift < 4 || small_shift > shift) {
        throw damaged();
    }
    sector_ = size_t{1} << shift;
    small_ = size_t{1} << small_shift;
    cutoff_ = u32(data_, 56);
    const size_t most = data_.size() / sector_ + 2;
    // the list of the sectors that hold the table
    std::vector<uint32_t> list;
    for (size_t i = 0; i < 109; ++i) {
        list.push_back(u32(data_, 76 + 4 * i));
    }
    uint32_t more = u32(data_, 68);
    for (size_t n = 0; more < 0xFFFFFFFA && n < most && place(more) < data_.size(); ++n) {
        for (size_t i = 0; i + 1 < sector_ / 4; ++i) {
            list.push_back(u32(data_, place(more) + 4 * i));
        }
        more = u32(data_, place(more) + sector_ - 4);
    }
    for (const uint32_t s : list) {
        if (s >= 0xFFFFFFFA || place(s) >= data_.size()) {
            continue;
        }
        for (size_t i = 0; i < sector_ / 4; ++i) {
            table_.push_back(place(s) + 4 * i + 4 <= data_.size() ? u32(data_, place(s) + 4 * i)
                                                                  : 0xFFFFFFFF);
        }
    }
    for (const uint32_t s : chain(u32(data_, 60), table_, most)) {
        for (size_t i = 0; i < sector_ / 4; ++i) {
            small_table_.push_back(u32(data_, place(s) + 4 * i));
        }
    }
    for (const uint32_t s : chain(u32(data_, 48), table_, most)) {
        for (size_t at = place(s); at + 128 <= std::min(place(s) + sector_, data_.size()); at += 128) {
            Entry e;
            const size_t length = std::min<size_t>(u16(data_, at + 64), 64);
            e.name = codepages::from_utf16(part(data_, at, length < 2 ? 0 : length - 2));
            e.kind = u8(data_, at + 66);
            e.left = u32(data_, at + 68);
            e.right = u32(data_, at + 72);
            e.child = u32(data_, at + 76);
            e.start = u32(data_, at + 116);
            e.size = sector_ == 512 ? u32(data_, at + 120) : u64(data_, at + 120);
            entries_.push_back(std::move(e));
        }
    }
    if (entries_.empty()) {
        throw damaged();
    }
    for (const uint32_t s : chain(entries_[0].start, table_, most)) {
        small_places_.push_back(place(s));
    }
    std::vector<bool> seen(entries_.size());
    walk(entries_[0].child, "", seen, 0);
    if (std::none_of(entries_.begin(), entries_.end(), [](const Entry& e) { return !e.path.empty(); })) {
        for (Entry& e : entries_) {  // the tree is broken, the streams may still be good
            e.path = e.kind == 2 ? str::lower(e.name) : "";
        }
    }
}

void Ole::walk(uint32_t n, const std::string& folder, std::vector<bool>& seen, int depth) {
    if (n >= entries_.size() || seen[n] || depth > 5000) {
        return;
    }
    seen[n] = true;
    const uint32_t left = entries_[n].left, right = entries_[n].right, child = entries_[n].child;
    walk(left, folder, seen, depth + 1);
    entries_[n].path = folder + str::lower(entries_[n].name);
    if (entries_[n].kind == 1) {
        walk(child, entries_[n].path + "/", seen, depth + 1);
    }
    walk(right, folder, seen, depth + 1);
}

std::vector<uint32_t> Ole::chain(uint32_t start, const std::vector<uint32_t>& table, size_t most) const {
    std::vector<uint32_t> out;
    for (uint32_t s = start; s < table.size() && out.size() <= most; s = table[s]) {
        if (&table == &table_ && place(s) >= data_.size()) {
            break;
        }
        out.push_back(s);
    }
    return out;
}

std::vector<std::pair<size_t, size_t>> Ole::pieces(const Entry& e) const {
    std::vector<std::pair<size_t, size_t>> out;
    uint64_t left = e.size;
    const auto add = [&](size_t at, size_t size) {
        size =
            static_cast<size_t>(std::min<uint64_t>({size, left, at < data_.size() ? data_.size() - at : 0}));
        out.emplace_back(at, size);
        left -= size;
    };
    if (e.size < cutoff_) {
        const size_t each = sector_ / small_;
        for (const uint32_t s : chain(e.start, small_table_, small_table_.size())) {
            if (left == 0 || s / each >= small_places_.size()) {
                break;
            }
            add(small_places_[s / each] + s % each * small_, small_);
        }
    } else {
        for (const uint32_t s : chain(e.start, table_, table_.size())) {
            if (left == 0) {
                break;
            }
            add(place(s), sector_);
        }
    }
    return out;
}

const Ole::Entry* Ole::find(const std::string& name) const {
    for (const Entry& e : entries_) {
        if (e.kind == 2 && e.path == name) {
            return &e;
        }
    }
    return nullptr;
}

std::vector<std::string> Ole::names() const {
    std::vector<std::string> out;
    for (const Entry& e : entries_) {
        if (!e.path.empty()) {
            out.push_back(e.path);
        }
    }
    return out;
}

std::optional<Bytes> Ole::read(const std::string& name) const {
    const Entry* e = find(name);
    if (e == nullptr) {
        return std::nullopt;
    }
    Bytes out;
    for (const auto& [at, size] : pieces(*e)) {
        out += part(data_, at, size);
    }
    return out;
}

void Ole::overwrite(const std::string& name, ByteView content) {
    const Entry* e = find(name);
    if (e == nullptr) {
        return;
    }
    size_t from = 0;
    for (const auto& [at, size] : pieces(*e)) {
        const ByteView piece = part(content, from, size);
        std::copy(piece.begin(), piece.end(), data_.begin() + static_cast<long>(at));
        from += size;
    }
}

std::string Ole::title() const {
    const Bytes info = read("\x05summaryinformation").value_or("");
    const size_t section = u32(info, 44);
    const uint32_t count = u32(info, section + 4);
    std::string page = "cp1252";
    ByteView raw;
    bool is_wide = false;
    for (uint32_t i = 0; i < std::min<uint32_t>(count, 100); ++i) {
        const uint32_t id = u32(info, section + 8 + 8 * i);
        const size_t at = section + u32(info, section + 12 + 8 * i);
        if (id == 1) {
            page = codepages::of_number(u16(info, at + 4));
        } else if (id == 2) {
            const uint32_t size = u32(info, at + 4);
            is_wide = u32(info, at) == 0x1F;
            raw = part(info, at + 8, is_wide ? size_t{2} * size : size);
        }
    }
    std::string out = codepages::decode(raw, is_wide ? "utf-16" : page);
    out = out.substr(0, out.find('\0'));
    std::replace_if(out.begin(), out.end(), [](char c) { return static_cast<unsigned char>(c) < 32; }, ' ');
    return str::trim(out);
}

}  // namespace dornix
