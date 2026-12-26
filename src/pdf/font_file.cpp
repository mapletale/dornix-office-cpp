#include "font_file.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <system_error>
#include <vector>

#include "embedded.h"
#include "file_store.h"
#include "gzip.h"

namespace dornix::pdf {
namespace {

constexpr size_t kMostLetters = 70000;

void put(Bytes& out, size_t value, int bytes) {
    for (int shift = 8 * (bytes - 1); shift >= 0; shift -= 8) {
        out += static_cast<char>(value >> static_cast<unsigned>(shift) & 0xFFU);
    }
}

void align(Bytes& out) {
    out.resize((out.size() + 3) / 4 * 4);
}

}  // namespace

unsigned FontFile::u16(size_t at) const {
    if (at + 2 > data_.size()) {
        return 0;
    }
    return static_cast<unsigned>(static_cast<unsigned char>(data_[at])) << 8U |
           static_cast<unsigned char>(data_[at + 1]);
}

std::shared_ptr<const FontFile> FontFile::parse(Bytes data) {
    const std::shared_ptr<FontFile> font(new FontFile());
    font->data_ = std::move(data);
    return font->read() ? font : nullptr;
}

bool FontFile::read() {
    const size_t start = data_.starts_with("ttcf") ? u32(12) : 0;  // of a collection the first one
    if (u32(start) != 0x00010000 && u32(start) != 0x74727565) {
        return false;
    }
    const std::map<std::string, Table*> wanted{{"cmap", &cmap_}, {"glyf", &glyf_}, {"head", &head_},
                                               {"hhea", &hhea_}, {"hmtx", &hmtx_}, {"loca", &loca_},
                                               {"maxp", &maxp_}};
    size_t found = 0;
    for (size_t i = 0; i < u16(start + 4); ++i) {
        const size_t at = start + 12 + 16 * i;
        if (at + 16 > data_.size()) {
            return false;
        }
        const Table table{u32(at + 8), u32(at + 12)};
        if (const auto place = wanted.find(data_.substr(at, 4)); place != wanted.end()) {
            if (table.from > data_.size() || table.size > data_.size() - table.from) {
                return false;
            }
            *place->second = table;
            ++found;
        }
    }
    if (found != wanted.size()) {
        return false;
    }
    units_ = static_cast<int>(u16(head_.from + 18));
    long_places_ = u16(head_.from + 50) != 0;
    ascent_ = i16(hhea_.from + 4);
    descent_ = i16(hhea_.from + 6);
    metrics_ = u16(hhea_.from + 34);
    count_ = u16(maxp_.from + 4);
    if (units_ < 16 || metrics_ == 0 || count_ == 0 || metrics_ * 4 > hmtx_.size ||
        (count_ + 1) * (long_places_ ? 4 : 2) > loca_.size) {
        return false;
    }
    size_t best = 0, rank = 0;
    for (size_t i = 0; i < u16(cmap_.from + 2); ++i) {
        const size_t at = cmap_.from + 4 + 8 * i;
        const unsigned platform = u16(at), encoding = u16(at + 2);
        const size_t from = cmap_.from + u32(at + 4);
        const unsigned format = u16(from);
        const bool unicode = platform == 0 || (platform == 3 && (encoding == 1 || encoding == 10));
        const size_t worth = !unicode ? 0 : format == 12 ? 2 : format == 4 ? 1 : 0;
        if (worth > rank) {
            rank = worth;
            best = from;
        }
    }
    if (rank == 0) {
        return false;
    }
    read_characters(best);
    return true;
}

void FontFile::read_characters(size_t from) {
    const auto add = [&](size_t ch, size_t glyph) {
        if (glyph > 0 && glyph < count_ && characters_.size() < kMostLetters) {
            characters_.emplace(static_cast<char32_t>(ch), static_cast<uint16_t>(glyph));
        }
    };
    if (u16(from) == 12) {
        const size_t groups = std::min<size_t>(u32(from + 12), kMostLetters);
        for (size_t i = 0; i < groups; ++i) {
            const size_t at = from + 16 + 12 * i;
            const size_t first = u32(at), last = std::min(u32(at + 4), first + kMostLetters),
                         glyph = u32(at + 8);
            for (size_t ch = first; ch <= last && ch <= 0x10FFFF; ++ch) {
                add(ch, glyph + ch - first);
            }
        }
        return;
    }
    const size_t parts = u16(from + 6) / 2;
    const size_t ends = from + 14, starts = ends + 2 * parts + 2, shifts = starts + 2 * parts,
                 places = shifts + 2 * parts;
    for (size_t i = 0; i < parts; ++i) {
        const size_t first = u16(starts + 2 * i), last = u16(ends + 2 * i);
        const unsigned shift = u16(shifts + 2 * i), place = u16(places + 2 * i);
        for (size_t ch = first; ch <= last && ch < 0xFFFF; ++ch) {
            unsigned glyph = static_cast<unsigned>(ch);
            if (place != 0) {
                glyph = u16(places + 2 * i + place + 2 * (ch - first));
                if (glyph == 0) {
                    continue;
                }
            }
            add(ch, (glyph + shift) & 0xFFFFU);
        }
    }
}

uint16_t FontFile::glyph(char32_t ch) const {
    const auto found = characters_.find(ch);
    return found == characters_.end() ? 0 : found->second;
}

int FontFile::advance(uint16_t glyph) const {
    return scaled(static_cast<int>(u16(hmtx_.from + 4 * std::min<size_t>(glyph, metrics_ - 1))));
}

FontFile::Bounds FontFile::bounds() const {
    const size_t at = head_.from + 36;
    return {scaled(i16(at)), scaled(i16(at + 2)), scaled(i16(at + 4)), scaled(i16(at + 6))};
}

ByteView FontFile::outline(uint16_t glyph) const {
    if (glyph >= count_) {
        return {};
    }
    const auto place = [&](size_t i) {
        return long_places_ ? u32(loca_.from + 4 * i) : size_t{u16(loca_.from + 2 * i)} * 2;
    };
    const size_t from = place(glyph), to = place(size_t{glyph} + 1);
    return from >= to || to > glyf_.size ? ByteView() : ByteView(data_).substr(glyf_.from + from, to - from);
}

Bytes FontFile::subset(std::set<uint16_t> glyphs) const {
    glyphs.insert(0);
    // Letters made of others: é is e and an accent
    std::vector<uint16_t> queue(glyphs.begin(), glyphs.end());
    while (!queue.empty()) {
        const ByteView shape = outline(queue.back());
        queue.pop_back();
        const auto word = [&](size_t at) {
            return at + 2 > shape.size()
                       ? 0U
                       : static_cast<unsigned>(static_cast<unsigned char>(shape[at])) << 8U |
                             static_cast<unsigned char>(shape[at + 1]);
        };
        if (shape.size() < 10 || (word(0) & 0x8000U) == 0) {
            continue;
        }
        for (size_t at = 10; at + 4 <= shape.size();) {
            const unsigned flags = word(at);
            const auto part = static_cast<uint16_t>(word(at + 2));
            if (part < count_ && glyphs.insert(part).second) {
                queue.push_back(part);
            }
            at += 4 + ((flags & 1U) != 0 ? 4 : 2) +
                  ((flags & 8U) != 0      ? 2
                   : (flags & 0x40U) != 0 ? 4
                   : (flags & 0x80U) != 0 ? 8
                                          : 0);
            if ((flags & 0x20U) == 0) {
                break;
            }
        }
    }
    const size_t count = size_t{*glyphs.rbegin()} + 1;
    Bytes shapes, places, widths;
    for (size_t i = 0; i < count; ++i) {
        const auto glyph = static_cast<uint16_t>(i);
        put(places, shapes.size(), 4);
        const bool used = glyphs.contains(glyph);
        if (used) {
            shapes += outline(glyph);
            align(shapes);
        }
        put(widths, used ? u16(hmtx_.from + 4 * std::min(i, metrics_ - 1)) : 0, 2);
        const size_t side =
            i < metrics_ ? hmtx_.from + 4 * i + 2 : hmtx_.from + 4 * metrics_ + 2 * (i - metrics_);
        put(widths, used && side + 2 <= hmtx_.from + hmtx_.size ? u16(side) : 0, 2);
    }
    put(places, shapes.size(), 4);
    const auto copy = [&](const Table& t) { return data_.substr(t.from, t.size); };
    const auto set = [](Bytes& table, size_t at, size_t value) {
        if (at + 2 <= table.size()) {
            table[at] = static_cast<char>(value >> 8U);
            table[at + 1] = static_cast<char>(value & 0xFFU);
        }
    };
    Bytes head = copy(head_), hhea = copy(hhea_), maxp = copy(maxp_);
    set(head, 50, 1);  // places have 4 bytes
    set(hhea, 34, count);
    set(maxp, 4, count);
    const std::pair<const char*, const Bytes*> tables[] = {{"glyf", &shapes}, {"head", &head},
                                                           {"hhea", &hhea},   {"hmtx", &widths},
                                                           {"loca", &places}, {"maxp", &maxp}};
    constexpr size_t kTables = std::size(tables);
    Bytes out, content;
    put(out, 0x00010000, 4);
    put(out, kTables, 2);
    put(out, 64, 2);  // for a quick search: 4 of 16 bytes
    put(out, 2, 2);
    put(out, kTables * 16 - 64, 2);
    for (const auto& [name, table] : tables) {
        size_t sum = 0;
        for (size_t i = 0; i < table->size(); ++i) {
            sum += size_t{static_cast<unsigned char>((*table)[i])} << (8 * (3 - i % 4));
        }
        out += name;
        put(out, sum & 0xFFFFFFFFU, 4);
        put(out, 12 + 16 * kTables + content.size(), 4);
        put(out, table->size(), 4);
        content += *table;
        align(content);
    }
    return out + content;
}

// ==================================================================== where fonts are
FontPtr own_font(const std::string& name) {
    static std::mutex mutex;
    static std::map<std::string, FontPtr> known;
    const std::lock_guard lock(mutex);
    FontPtr& font = known[name];
    if (font == nullptr) {
        for (const embedded::File& file : embedded::files()) {
            if (file.name == name + ".ttf.gz") {
                font = FontFile::parse(gzip::unpack(file.data).value_or(Bytes()));
            }
        }
    }
    return font;
}

FontPtr system_font(char32_t ch) {
    static constexpr const char* kFiles[] = {
#if defined(_WIN32)
        "C:/Windows/Fonts/msyh.ttc",     "C:/Windows/Fonts/simsun.ttc",   "C:/Windows/Fonts/msgothic.ttc",
        "C:/Windows/Fonts/YuGothM.ttc",  "C:/Windows/Fonts/malgun.ttf",   "C:/Windows/Fonts/msjh.ttc",
        "C:/Windows/Fonts/seguiemj.ttf", "C:/Windows/Fonts/seguisym.ttf",
#elif defined(__APPLE__)
        "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
        "/Library/Fonts/Arial Unicode.ttf",
        "/System/Library/Fonts/STHeiti Light.ttc",
        "/System/Library/Fonts/Supplemental/AppleGothic.ttf",
        "/System/Library/Fonts/Apple Symbols.ttf",
#else
        "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
        "/usr/share/fonts/google-droid-sans-fonts/DroidSansFallbackFull.ttf",
        "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
        "/usr/share/fonts/wqy-microhei/wqy-microhei.ttc",
        "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",
        "/usr/share/fonts/wqy-zenhei/wqy-zenhei.ttc",
        "/usr/share/fonts/truetype/arphic/uming.ttc",
        "/usr/share/fonts/truetype/nanum/NanumGothic.ttf",
        "/usr/share/fonts/truetype/fonts-japanese-gothic.ttf",
        "/usr/share/fonts/truetype/unifont/unifont.ttf",
        "/usr/share/fonts/truetype/ancient-scripts/Symbola_hint.ttf",
#endif
    };
    static std::mutex mutex;
    static std::array<std::optional<FontPtr>, std::size(kFiles)> known;
    const std::lock_guard lock(mutex);
    for (size_t i = 0; i < known.size(); ++i) {
        if (!known[i]) {
            known[i] = nullptr;
            try {
                if (std::error_code none; std::filesystem::exists(kFiles[i], none)) {
                    known[i] = FontFile::parse(files::read(kFiles[i]).data);
                }
            } catch (const std::system_error&) {  // it cannot be read: the next one
            }
        }
        if (*known[i] != nullptr && (*known[i])->glyph(ch) != 0) {
            return *known[i];
        }
    }
    return nullptr;
}

}  // namespace dornix::pdf
