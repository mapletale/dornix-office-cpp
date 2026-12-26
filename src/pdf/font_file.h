// A TrueType font: the shapes of letters and their widths.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <unordered_map>

#include "bytes.h"

namespace dornix::pdf {

class FontFile {
  public:
    // Nothing if this is no font with TrueType outlines, or it is damaged.
    static std::shared_ptr<const FontFile> parse(Bytes data);

    uint16_t glyph(char32_t ch) const;  // 0: the font does not have it
    int advance(uint16_t glyph) const;  // in 1/1000 of the size
    int ascent() const { return scaled(ascent_); }
    int descent() const { return scaled(descent_); }  // negative
    struct Bounds {
        int left, bottom, right, top;
    };
    Bounds bounds() const;
    // The font with only these letters; they keep their numbers.
    Bytes subset(std::set<uint16_t> glyphs) const;

  private:
    struct Table {
        size_t from = 0, size = 0;
    };
    FontFile() = default;
    bool read();
    unsigned u16(size_t at) const;
    int i16(size_t at) const { return static_cast<int16_t>(u16(at)); }
    size_t u32(size_t at) const { return static_cast<size_t>(u16(at)) << 16U | u16(at + 2); }
    int scaled(int units) const { return units * 1000 / units_; }
    void read_characters(size_t from);
    ByteView outline(uint16_t glyph) const;

    Bytes data_;
    Table cmap_, glyf_, head_, hhea_, hmtx_, loca_, maxp_;
    std::unordered_map<char32_t, uint16_t> characters_;
    int units_ = 1000, ascent_ = 0, descent_ = 0;
    size_t count_ = 0, metrics_ = 0;  // glyphs; widths in the table
    bool long_places_ = false;
};
using FontPtr = std::shared_ptr<const FontFile>;

// Parts of the program: "sans", "sans-bold", "mono" ...
FontPtr own_font(const std::string& name);
// A font of the system that has this letter: Chinese, Japanese, Korean. Null if there is none.
FontPtr system_font(char32_t ch);

}  // namespace dornix::pdf
