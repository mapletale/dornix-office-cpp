#include "picture.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <map>
#include <stdexcept>

#include "zip.h"

namespace dornix::pictures {
namespace {

constexpr int64_t kMostDots = int64_t{40} << 20;  // more is not worth the wait

struct Damaged : std::runtime_error {
    Damaged() : std::runtime_error("damaged picture") {}
};

// Bytes one after another. Throws Damaged at the end.
class Input {
  public:
    explicit Input(ByteView data, size_t at = 0) : data_(data), at_(at) {}
    int byte() {
        if (at_ >= data_.size()) {
            throw Damaged();
        }
        return static_cast<unsigned char>(data_[at_++]);
    }
    int big16() {
        const int high = byte();
        return high << 8 | byte();
    }
    int little16() {
        const int low = byte();
        return low | byte() << 8;
    }
    uint32_t big32() {
        const auto high = static_cast<uint32_t>(big16());
        return high << 16 | static_cast<uint32_t>(big16());
    }
    ByteView take(size_t count) {
        if (count > data_.size() - at_) {
            throw Damaged();
        }
        const ByteView out = data_.substr(at_, count);
        at_ += count;
        return out;
    }
    bool is_end() const { return at_ >= data_.size(); }
    size_t at() const { return at_; }
    void go(size_t at) { at_ = std::min(at, data_.size()); }
    size_t left() const { return data_.size() - at_; }

  private:
    ByteView data_;
    size_t at_;
};

Image blank(int width, int height) {
    if (width < 1 || height < 1 || int64_t{width} * height > kMostDots) {
        throw Damaged();
    }
    Image out{width, height, {}};
    out.dots.resize(static_cast<size_t>(width) * static_cast<size_t>(height));
    return out;
}

uint8_t to_byte(int v) {
    return static_cast<uint8_t>(std::clamp(v, 0, 255));
}

// ==================================================================== PNG
class Png {
  public:
    explicit Png(ByteView data) {
        Input in(data, 8);
        Bytes packed;
        while (in.left() >= 8) {
            const uint32_t size = in.big32();
            const Bytes kind(in.take(4));
            const ByteView body = in.take(std::min<size_t>(size, in.left()));
            if (kind == "IHDR") {
                Input head(body);
                width_ = static_cast<int>(std::min<uint32_t>(head.big32(), 1U << 30));
                height_ = static_cast<int>(std::min<uint32_t>(head.big32(), 1U << 30));
                depth_ = head.byte();
                color_ = head.byte();
                head.take(2);
                laced_ = head.byte() != 0;
            } else if (kind == "PLTE") {
                colors_ = Bytes(body);
            } else if (kind == "tRNS") {
                clear_ = Bytes(body);
            } else if (kind == "IDAT") {
                packed += body;
            } else if (kind == "IEND") {
                break;
            }
            in.go(in.at() + 4);
        }
        static const std::map<int, int> kChannels{{0, 1}, {2, 3}, {3, 1}, {4, 2}, {6, 4}};
        if (!kChannels.contains(color_) ||
            (depth_ != 1 && depth_ != 2 && depth_ != 4 && depth_ != 8 && depth_ != 16)) {
            throw Damaged();
        }
        channels_ = kChannels.at(color_);
        image = blank(width_, height_);
        const auto most =
            (line_size(width_) + 1) * static_cast<size_t>(height_) + static_cast<size_t>(height_) * 8 + 64;
        raw_ = zip::inflate_some(ByteView(packed).substr(std::min<size_t>(2, packed.size())), most);
        read();
    }
    Image image;

  private:
    size_t line_size(int width) const {
        return (static_cast<size_t>(width) * static_cast<size_t>(channels_ * depth_) + 7) / 8;
    }

    void read() {
        struct Pass {
            int x, y, step_x, step_y;
        };
        static constexpr Pass kLaced[] = {{0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4},
                                          {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2}};
        if (!laced_) {
            pass(0, 0, 1, 1);
            return;
        }
        for (const Pass& p : kLaced) {
            pass(p.x, p.y, p.step_x, p.step_y);
        }
    }

    void pass(int x0, int y0, int step_x, int step_y) {
        const int width = (width_ - x0 + step_x - 1) / step_x;
        if (width_ <= x0 || height_ <= y0) {
            return;
        }
        const size_t size = line_size(width), step = static_cast<size_t>(std::max(1, channels_ * depth_ / 8));
        std::vector<uint8_t> before(size), line(size);
        for (int y = y0; y < height_; y += step_y) {
            if (at_ + 1 + size > raw_.size()) {
                return;  // cut off: the rest stays black
            }
            const int filter = raw_[at_++];
            for (size_t i = 0; i < size; ++i) {
                const int left = i >= step ? line[i - step] : 0, up = before[i],
                          corner = i >= step ? before[i - step] : 0;
                int add = 0;
                if (filter == 4) {
                    const int p = left + up - corner;
                    const int a = std::abs(p - left), b = std::abs(p - up), c = std::abs(p - corner);
                    add = a <= b && a <= c ? left : b <= c ? up : corner;
                } else {
                    add = filter == 1 ? left : filter == 2 ? up : filter == 3 ? (left + up) / 2 : 0;
                }
                line[i] = static_cast<uint8_t>(static_cast<uint8_t>(raw_[at_ + i]) + add);
            }
            at_ += size;
            for (int x = 0; x < width; ++x) {
                image.dots[static_cast<size_t>(y) * static_cast<size_t>(width_) +
                           static_cast<size_t>(x0 + x * step_x)] = dot(line, static_cast<size_t>(x));
            }
            before = line;
        }
    }

    Dot dot(const std::vector<uint8_t>& line, size_t x) const {
        const auto depth = static_cast<size_t>(depth_);
        const auto from_palette = [&](size_t v) {
            const auto part = [&](size_t i) {
                return i < colors_.size() ? static_cast<uint8_t>(colors_[i]) : uint8_t{0};
            };
            return Dot{part(v * 3), part(v * 3 + 1), part(v * 3 + 2),
                       v >= clear_.size() || static_cast<uint8_t>(clear_[v]) > 127};
        };
        if (depth < 8) {
            const int most = (1 << depth_) - 1;
            const int v = line[x * depth / 8] >> (8 - depth - x * depth % 8) & most;
            if (color_ == 3) {
                return from_palette(static_cast<size_t>(v));
            }
            const uint8_t gray = to_byte(v * 255 / most);
            return {gray, gray, gray, true};
        }
        const size_t k = depth / 8, i = x * static_cast<size_t>(channels_) * k;
        switch (color_) {
            case 3:
                return from_palette(line[i]);
            case 0:
                return {line[i], line[i], line[i], true};
            case 4:
                return {line[i], line[i], line[i], line[i + k] > 127};
            case 2:
                return {line[i], line[i + k], line[i + 2 * k], true};
            default:
                return {line[i], line[i + k], line[i + 2 * k], line[i + 3 * k] > 127};
        }
    }

    int width_ = 0, height_ = 0, depth_ = 0, color_ = -1, channels_ = 1;
    bool laced_ = false;
    Bytes colors_, clear_, raw_;
    size_t at_ = 0;
};

// ==================================================================== GIF: the first picture
Image read_gif(ByteView data) {
    Input in(data, 6);
    const int width = in.little16(), height = in.little16();
    const int flags = in.byte();
    in.take(2);
    Image out = blank(width, height);
    std::fill(out.dots.begin(), out.dots.end(), Dot{0, 0, 0, false});
    ByteView colors = (flags & 0x80) != 0 ? in.take(static_cast<size_t>(3) << ((flags & 7) + 1)) : ByteView();
    int clear = -1;
    while (true) {
        const int kind = in.byte();
        if (kind == 0x21) {
            const int what = in.byte();
            for (int size = in.byte(); size > 0; size = in.byte()) {
                Input part(in.take(static_cast<size_t>(size)));
                if (what == 0xF9 && size >= 4) {
                    const int bits = part.byte();
                    part.take(2);
                    clear = (bits & 1) != 0 ? part.byte() : -1;
                }
            }
        } else if (kind == 0x2C) {
            break;
        } else {
            throw Damaged();
        }
    }
    const int left = in.little16(), top = in.little16(), w = in.little16(), h = in.little16(),
              look = in.byte();
    if (w < 1 || h < 1) {
        throw Damaged();
    }
    if ((look & 0x80) != 0) {
        colors = in.take(static_cast<size_t>(3) << ((look & 7) + 1));
    }
    const int least = in.byte();
    if (least < 1 || least > 11) {
        throw Damaged();
    }
    Bytes packed;
    while (!in.is_end()) {
        const int size = in.byte();
        if (size == 0) {
            break;
        }
        packed += in.take(std::min(static_cast<size_t>(size), in.left()));
    }
    // LZW: every code is an older code and one more dot
    struct Code {
        int before;
        uint8_t last, first;
        int length;
    };
    const int reset = 1 << least, end = reset + 1;
    std::vector<Code> codes;
    const auto start = [&] {
        codes.resize(static_cast<size_t>(end) + 1);
        for (int i = 0; i < reset; ++i) {
            codes[static_cast<size_t>(i)] = {-1, static_cast<uint8_t>(i), static_cast<uint8_t>(i), 1};
        }
    };
    start();
    std::vector<uint8_t> dots;
    const auto total = static_cast<size_t>(w) * static_cast<size_t>(h);
    int bits = least + 1, before = -1;
    uint32_t pool = 0;
    int held = 0;
    for (size_t at = 0; dots.size() < total;) {
        while (held < bits && at < packed.size()) {
            pool |= static_cast<uint32_t>(static_cast<uint8_t>(packed[at++])) << held;
            held += 8;
        }
        if (held < bits) {
            break;
        }
        const int code = static_cast<int>(pool & ((1U << bits) - 1));
        pool >>= bits;
        held -= bits;
        if (code == end) {
            break;
        }
        if (code == reset) {
            start();
            bits = least + 1;
            before = -1;
            continue;
        }
        const int known = static_cast<int>(codes.size());
        if (code > known || (code == known && before < 0)) {
            break;
        }
        if (before >= 0 && known < 4096) {
            const Code& old = codes[static_cast<size_t>(before)];
            const uint8_t next = code == known ? old.first : codes[static_cast<size_t>(code)].first;
            codes.push_back({before, next, old.first, old.length + 1});
        } else if (code >= known) {
            break;
        }
        const auto length = static_cast<size_t>(codes[static_cast<size_t>(code)].length);
        dots.resize(dots.size() + length);
        size_t place = dots.size();
        for (int c = code; c >= 0; c = codes[static_cast<size_t>(c)].before) {
            dots[--place] = codes[static_cast<size_t>(c)].last;
        }
        before = code;
        if (codes.size() >= size_t{1} << bits && bits < 12) {
            ++bits;
        }
    }
    std::vector<int> rows;
    if ((look & 0x40) != 0) {
        for (const auto& [from, step] :
             {std::pair(0, 8), std::pair(4, 8), std::pair(2, 4), std::pair(1, 2)}) {
            for (int y = from; y < h; y += step) {
                rows.push_back(y);
            }
        }
    }
    for (size_t i = 0; i < std::min(dots.size(), total); ++i) {
        const int row = static_cast<int>(i / static_cast<size_t>(w));
        const int x = left + static_cast<int>(i % static_cast<size_t>(w)),
                  y = top + (rows.empty() ? row : rows[static_cast<size_t>(row)]);
        const size_t color = static_cast<size_t>(dots[i]) * 3;
        if (x < width && y < height && dots[i] != clear && color + 2 < colors.size()) {
            out.dots[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)] = {
                static_cast<uint8_t>(colors[color]), static_cast<uint8_t>(colors[color + 1]),
                static_cast<uint8_t>(colors[color + 2]), true};
        }
    }
    return out;
}

// ==================================================================== JPEG: ordinary and progressive
class Jpeg {
  public:
    explicit Jpeg(ByteView data) : in_(data, 2) {
        try {
            read();
        } catch (const Damaged&) {
            if (parts_.empty() || !has_scan_) {
                throw;
            }
        }  // cut off: show what there is
        paint();
    }
    Image image;

  private:
    struct Codes {  // Huffman
        std::array<int, 18> first_code{}, first_index{}, last_code{};
        std::vector<uint8_t> values;
        bool is_known = false;
    };
    struct Part {  // one of the colors
        int id = 0, across = 1, down = 1, table = 0;
        int width = 0, height = 0;  // in blocks, with whole units
        int used_width = 0, used_height = 0;
        std::vector<int16_t> values;  // 64 for every block
        int dc = 0, ac = 0, last = 0;
        std::vector<uint8_t> dots;
    };
    static constexpr std::array<uint8_t, 64> kZigzag{
        0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
        41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
        30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

    void read() {
        while (!in_.is_end()) {
            int mark = in_.byte();
            if (mark != 0xFF) {
                continue;
            }
            while (mark == 0xFF) {
                mark = in_.byte();
            }
            if (mark == 0xD9) {
                return;
            }
            if (mark == 0 || mark == 1 || (mark >= 0xD0 && mark <= 0xD8)) {
                continue;
            }
            const int size = in_.big16();
            if (size < 2) {
                throw Damaged();
            }
            Input part(in_.take(static_cast<size_t>(size) - 2));
            if (mark == 0xC0 || mark == 0xC1 || mark == 0xC2) {
                progressive_ = mark == 0xC2;
                frame(part);
            } else if (mark == 0xC4) {
                codes(part);
            } else if (mark >= 0xC3 && mark <= 0xCF && mark != 0xC8 && mark != 0xCC) {
                throw Damaged();  // rare kinds that nobody uses
            } else if (mark == 0xDB) {
                quantizers(part);
            } else if (mark == 0xDD) {
                restart_ = part.big16();
            } else if (mark == 0xEE && part.left() >= 12) {
                const ByteView name = part.take(5);
                part.take(6);
                adobe_ = name == "Adobe" ? part.byte() : adobe_;
            } else if (mark == 0xDA) {
                scan(part);
            }
        }
    }

    void frame(Input& in) {
        if (!parts_.empty() || in.byte() != 8) {
            throw Damaged();
        }
        height_ = in.big16();
        width_ = in.big16();
        image = blank(width_, height_);
        const int count = in.byte();
        if (count != 1 && count != 3 && count != 4) {
            throw Damaged();
        }
        std::vector<Part> parts(static_cast<size_t>(count));
        for (Part& p : parts) {
            p.id = in.byte();
            const int size = in.byte();
            p.across = size >> 4;
            p.down = size & 15;
            p.table = in.byte() & 3;
            if (p.across < 1 || p.across > 4 || p.down < 1 || p.down > 4) {
                throw Damaged();
            }
            across_ = std::max(across_, p.across);
            down_ = std::max(down_, p.down);
        }
        units_wide_ = (width_ + 8 * across_ - 1) / (8 * across_);
        units_high_ = (height_ + 8 * down_ - 1) / (8 * down_);
        for (Part& p : parts) {
            p.width = units_wide_ * p.across;
            p.height = units_high_ * p.down;
            p.used_width = ((width_ * p.across + across_ - 1) / across_ + 7) / 8;
            p.used_height = ((height_ * p.down + down_ - 1) / down_ + 7) / 8;
            p.values.resize(static_cast<size_t>(p.width) * static_cast<size_t>(p.height) * 64);
        }
        parts_ = std::move(parts);
    }

    void quantizers(Input& in) {
        while (!in.is_end()) {
            const int about = in.byte();
            auto& table = tables_[static_cast<size_t>(about & 3)];
            for (size_t i = 0; i < 64; ++i) {
                table[kZigzag[i]] = about >> 4 != 0 ? in.big16() : in.byte();
            }
        }
    }

    void codes(Input& in) {
        while (!in.is_end()) {
            const int about = in.byte();
            Codes& c = codes_[static_cast<size_t>(about >> 4 & 1)][static_cast<size_t>(about & 3)];
            std::array<int, 17> count{};
            int total = 0;
            for (size_t i = 1; i <= 16; ++i) {
                total += count[i] = in.byte();
            }
            int code = 0, index = 0;
            for (size_t i = 1; i <= 16; ++i) {
                c.first_code[i] = code;
                c.first_index[i] = index;
                code += count[i];
                index += count[i];
                c.last_code[i] = code;  // one more than the last
                code <<= 1;
            }
            c.values.clear();
            for (int i = 0; i < total; ++i) {
                c.values.push_back(static_cast<uint8_t>(in.byte()));
            }
            c.is_known = true;
        }
    }

    // ---------------------------------------------------------------- bits
    int bit() {
        if (held_ == 0) {
            pool_ = in_.is_end() ? 0xFF : in_.byte();
            if (pool_ == 0xFF) {
                const int next = in_.is_end() ? 0xD9 : in_.byte();
                if (next != 0) {  // a mark: the data is over, zeros follow
                    in_.go(in_.at() - (in_.is_end() ? 0 : 2));
                    ended_ = true;
                    pool_ = 0;
                }
            }
            if (ended_) {
                pool_ = 0;
                if (++zeros_ > 1 << 16) {
                    throw Damaged();
                }
            }
            held_ = 8;
        }
        return pool_ >> --held_ & 1;
    }
    int bits(int count) {
        int out = 0;
        while (count-- > 0) {
            out = out << 1 | bit();
        }
        return out;
    }
    // A number of so many bits; the first half of them are negative
    int number(int count) {
        const int v = bits(count);
        return count > 0 && v < 1 << (count - 1) ? v - (1 << count) + 1 : v;
    }
    int symbol(const Codes& c) {
        int code = 0;
        for (size_t i = 1; i <= 16; ++i) {
            code = code << 1 | bit();
            if (code < c.last_code[i] && code >= c.first_code[i]) {
                return c.values[static_cast<size_t>(c.first_index[i] + code - c.first_code[i])];
            }
        }
        throw Damaged();
    }

    // ---------------------------------------------------------------- a scan
    void scan(Input& head) {
        const int count = head.byte();
        std::vector<Part*> parts;
        for (int i = 0; i < count; ++i) {
            const int id = head.byte(), use = head.byte();
            const auto part =
                std::find_if(parts_.begin(), parts_.end(), [&](const Part& p) { return p.id == id; });
            if (part == parts_.end()) {
                throw Damaged();
            }
            part->dc = use >> 4 & 3;
            part->ac = use & 3;
            parts.push_back(&*part);
        }
        from_ = head.byte();
        to_ = head.byte();
        const int shift = head.byte();
        high_ = shift >> 4;
        low_ = shift & 15;
        if (!progressive_) {
            from_ = high_ = low_ = 0;
            to_ = 63;
        }
        if (parts.empty() || from_ > to_ || to_ > 63 || low_ > 13 ||
            (progressive_ && from_ > 0 && parts.size() > 1)) {
            throw Damaged();
        }
        has_scan_ = true;
        reset();
        const bool alone = parts.size() == 1;
        const int across = alone ? parts[0]->used_width : units_wide_,
                  down = alone ? parts[0]->used_height : units_high_;
        int left = restart_;
        for (int y = 0; y < down; ++y) {
            for (int x = 0; x < across; ++x) {
                if (restart_ > 0 && left == 0) {
                    next_restart();
                    left = restart_;
                }
                --left;
                for (Part* p : parts) {
                    for (int v = 0; v < (alone ? 1 : p->down); ++v) {
                        for (int h = 0; h < (alone ? 1 : p->across); ++h) {
                            const int bx = alone ? x : x * p->across + h, by = alone ? y : y * p->down + v;
                            block(*p, &p->values[(static_cast<size_t>(by) * static_cast<size_t>(p->width) +
                                                  static_cast<size_t>(bx)) *
                                                 64]);
                        }
                    }
                }
            }
        }
    }

    void reset() {
        held_ = 0;
        run_ = 0;
        ended_ = false;
        for (Part& p : parts_) {
            p.last = 0;
        }
    }

    void next_restart() {
        while (true) {  // go to the mark
            if (in_.byte() != 0xFF) {
                continue;
            }
            int mark = in_.byte();
            while (mark == 0xFF) {
                mark = in_.byte();
            }
            if (mark >= 0xD0 && mark <= 0xD7) {
                break;
            }
            if (mark != 0) {
                in_.go(in_.at() - 2);
                throw Damaged();
            }
        }
        reset();
    }

    void block(Part& p, int16_t* values) {
        const Codes& dc = codes_[0][static_cast<size_t>(p.dc)];
        const Codes& ac = codes_[1][static_cast<size_t>(p.ac)];
        if (from_ == 0) {
            if (high_ == 0) {
                p.last += number(symbol(dc) & 15);
                values[0] = static_cast<int16_t>(p.last * (1 << low_));
            } else if (bit() != 0) {
                values[0] = static_cast<int16_t>(values[0] | 1 << low_);
            }
            if (progressive_) {
                return;
            }
        }
        if (high_ == 0) {
            first_look(ac, values);
        } else {
            next_look(ac, values);
        }
    }

    void first_look(const Codes& ac, int16_t* values) {
        if (run_ > 0) {
            --run_;
            return;
        }
        for (int k = std::max(1, from_); k <= to_; ++k) {
            const int code = symbol(ac), zeros = code >> 4, size = code & 15;
            if (size == 0) {
                if (zeros < 15) {
                    run_ = progressive_ ? (1 << zeros) - 1 + bits(zeros) : 0;
                    return;
                }
                k += 15;
                continue;
            }
            k += zeros;
            if (k > 63) {
                throw Damaged();
            }
            values[kZigzag[static_cast<size_t>(k)]] = static_cast<int16_t>(number(size) * (1 << low_));
        }
    }

    // One more bit for the numbers that are known, and new small ones between them
    void next_look(const Codes& ac, int16_t* values) {
        const int one = 1 << low_;
        const auto refine = [&](int16_t& v) {
            if (bit() != 0 && (v & one) == 0) {
                v = static_cast<int16_t>(v + (v > 0 ? one : -one));
            }
        };
        int k = from_;
        if (run_ == 0) {
            for (; k <= to_; ++k) {
                const int code = symbol(ac);
                int zeros = code >> 4, fresh = 0;
                if ((code & 15) == 0) {
                    if (zeros < 15) {
                        run_ = (1 << zeros) + bits(zeros);
                        break;
                    }
                } else {
                    fresh = bit() != 0 ? one : -one;
                }
                for (; k <= to_; ++k) {
                    int16_t& v = values[kZigzag[static_cast<size_t>(k)]];
                    if (v != 0) {
                        refine(v);
                    } else if (zeros-- == 0) {
                        v = static_cast<int16_t>(fresh);
                        break;
                    }
                }
            }
        }
        if (run_ > 0) {
            for (; k <= to_; ++k) {
                if (int16_t& v = values[kZigzag[static_cast<size_t>(k)]]; v != 0) {
                    refine(v);
                }
            }
            --run_;
        }
    }

    // ---------------------------------------------------------------- numbers to dots
    static const std::array<std::array<float, 8>, 8>& waves() {
        static const auto all = [] {
            std::array<std::array<float, 8>, 8> out{};
            for (size_t x = 0; x < 8; ++x) {
                for (size_t u = 0; u < 8; ++u) {
                    const double scale = u == 0 ? std::sqrt(0.125) : 0.5;
                    out[x][u] =
                        static_cast<float>(scale * std::cos((2.0 * static_cast<double>(x) + 1) *
                                                            static_cast<double>(u) * 3.14159265358979 / 16));
                }
            }
            return out;
        }();
        return all;
    }

    void to_dots(Part& p) const {
        const auto& wave = waves();
        const auto& table = tables_[static_cast<size_t>(p.table)];
        const size_t width = static_cast<size_t>(p.width) * 8;
        p.dots.resize(width * static_cast<size_t>(p.height) * 8);
        std::array<float, 64> half{};
        for (size_t n = 0; n < p.values.size() / 64; ++n) {
            const int16_t* v = &p.values[n * 64];
            const size_t left = n % static_cast<size_t>(p.width) * 8,
                         top = n / static_cast<size_t>(p.width) * 8;
            for (size_t row = 0; row < 8; ++row) {
                std::array<float, 8> line{};
                bool any = false;
                for (size_t u = 0; u < 8; ++u) {
                    line[u] = static_cast<float>(v[row * 8 + u]) * static_cast<float>(table[row * 8 + u]);
                    any = any || v[row * 8 + u] != 0;
                }
                for (size_t x = 0; x < 8; ++x) {
                    float sum = 0;
                    for (size_t u = 0; any && u < 8; ++u) {
                        sum += line[u] * wave[x][u];
                    }
                    half[row * 8 + x] = sum;
                }
            }
            for (size_t x = 0; x < 8; ++x) {
                for (size_t y = 0; y < 8; ++y) {
                    float sum = 0;
                    for (size_t u = 0; u < 8; ++u) {
                        sum += half[u * 8 + x] * wave[y][u];
                    }
                    p.dots[(top + y) * width + left + x] =
                        static_cast<uint8_t>(std::clamp(sum + 128.5F, 0.0F, 255.0F));
                }
            }
        }
        p.values.clear();
    }

    void paint() {
        for (Part& p : parts_) {
            to_dots(p);
        }
        const auto value = [&](const Part& p, int x, int y) {
            const auto col = static_cast<size_t>(x * p.across / across_),
                       row = static_cast<size_t>(y * p.down / down_);
            return static_cast<int>(p.dots[row * static_cast<size_t>(p.width) * 8 + col]);
        };
        const bool is_rgb =
            parts_.size() == 3 && (adobe_ == 0 || (adobe_ < 0 && parts_[0].id == 'R' && parts_[1].id == 'G'));
        for (int y = 0; y < height_; ++y) {
            for (int x = 0; x < width_; ++x) {
                Dot& dot =
                    image.dots[static_cast<size_t>(y) * static_cast<size_t>(width_) + static_cast<size_t>(x)];
                const int a = value(parts_[0], x, y);
                if (parts_.size() == 1) {
                    dot = {to_byte(a), to_byte(a), to_byte(a), true};
                    continue;
                }
                const int b = value(parts_[1], x, y), c = value(parts_[2], x, y);
                int red = a, green = b, blue = c;
                if (!is_rgb && (parts_.size() == 3 || adobe_ == 2)) {
                    const int cb = b - 128, cr = c - 128;
                    red = to_byte(a + (91881 * cr + 32768) / 65536);
                    green = to_byte(a - (22554 * cb + 46802 * cr + 32768) / 65536);
                    blue = to_byte(a + (116130 * cb + 32768) / 65536);
                }
                if (parts_.size() == 4) {  // for printing; Photoshop writes the numbers upside down
                    const int black = value(parts_[3], x, y);
                    const auto mix = [&](int ink) {
                        return adobe_ >= 0 ? ink * black / 255 : (255 - ink) * (255 - black) / 255;
                    };
                    red = mix(red);
                    green = mix(green);
                    blue = mix(blue);
                }
                dot = {to_byte(red), to_byte(green), to_byte(blue), true};
            }
        }
    }

    Input in_;
    bool progressive_ = false, has_scan_ = false, ended_ = false;
    int width_ = 0, height_ = 0, across_ = 1, down_ = 1, units_wide_ = 0, units_high_ = 0;
    int restart_ = 0, adobe_ = -1;
    int from_ = 0, to_ = 63, high_ = 0, low_ = 0, run_ = 0;
    int pool_ = 0, held_ = 0, zeros_ = 0;
    std::vector<Part> parts_;
    std::array<std::array<int, 64>, 4> tables_{};
    std::array<std::array<Codes, 4>, 2> codes_{};
};

bool is_png(ByteView data) {
    return data.starts_with("\x89PNG\r\n\x1a\n");
}
bool is_gif(ByteView data) {
    return data.starts_with("GIF87a") || data.starts_with("GIF89a");
}
bool is_jpeg(ByteView data) {
    return data.starts_with("\xFF\xD8");
}

}  // namespace

std::optional<Size> size_of(ByteView data) {
    try {
        std::optional<Size> out;
        if (is_png(data)) {
            Input in(data, 16);
            const uint32_t width = in.big32(), height = in.big32();
            out = {static_cast<int>(width & 0x7FFFFFFF), static_cast<int>(height & 0x7FFFFFFF), "png"};
        } else if (is_gif(data)) {
            Input in(data, 6);
            const int width = in.little16();
            out = {width, in.little16(), "gif"};
        } else if (is_jpeg(data)) {
            Input in(data, 2);
            while (!out) {
                int mark = in.byte();
                if (mark != 0xFF) {
                    continue;
                }
                while (mark == 0xFF) {
                    mark = in.byte();
                }
                if (mark >= 0xC0 && mark <= 0xCF && mark != 0xC4 && mark != 0xC8 && mark != 0xCC) {
                    in.take(3);
                    const int height = in.big16();
                    out = {in.big16(), height, "jpeg"};
                } else if (mark > 1 && (mark < 0xD0 || mark > 0xD9)) {
                    const int size = in.big16();
                    in.take(static_cast<size_t>(std::max(0, size - 2)));
                }
            }
        }
        return out && out->width > 0 && out->height > 0 ? out : std::nullopt;
    } catch (const Damaged&) {
        return std::nullopt;
    }
}

std::optional<Image> read(ByteView data) {
    try {
        if (is_png(data)) {
            return std::move(Png(data).image);
        }
        if (is_gif(data)) {
            return read_gif(data);
        }
        if (is_jpeg(data)) {
            return std::move(Jpeg(data).image);
        }
    } catch (const std::exception&) {  // NOLINT: a frame with the name is shown instead
    }
    return std::nullopt;
}

Image scaled(const Image& image, int width, int height) {
    Image out{width, height, {}};
    out.dots.reserve(static_cast<size_t>(width) * static_cast<size_t>(height));
    const auto part = [](int i, int count, int size) { return static_cast<int>(int64_t{i} * size / count); };
    for (int y = 0; y < height; ++y) {
        const int y1 = part(y, height, image.height),
                  y2 = std::max(y1 + 1, part(y + 1, height, image.height));
        for (int x = 0; x < width; ++x) {
            const int x1 = part(x, width, image.width),
                      x2 = std::max(x1 + 1, part(x + 1, width, image.width));
            int64_t red = 0, green = 0, blue = 0, count = 0;
            for (int row = y1; row < y2; ++row) {
                for (int col = x1; col < x2; ++col) {
                    if (const Dot& dot = image.at(col, row); dot.opaque) {
                        red += dot.red;
                        green += dot.green;
                        blue += dot.blue;
                        ++count;
                    }
                }
            }
            const bool opaque = count * 2 > int64_t{x2 - x1} * (y2 - y1);
            count = std::max<int64_t>(count, 1);
            out.dots.push_back({static_cast<uint8_t>(red / count), static_cast<uint8_t>(green / count),
                                static_cast<uint8_t>(blue / count), opaque});
        }
    }
    return out;
}

}  // namespace dornix::pictures
