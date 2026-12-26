// Old Excel workbooks (.xls, .xlt): Excel 2.0 - 2003, see [MS-XLS].
#include <algorithm>
#include <cmath>
#include <set>

#include "biff.h"
#include "binary.h"
#include "codepages.h"
#include "numfmt.h"
#include "ole.h"
#include "sheetio.h"
#include "str.h"

namespace dornix::sheetio {
namespace {

using namespace binary;
using looks::Lost;

struct Record {
    size_t place;
    int op;
    ByteView data;
};

std::vector<Record> records_of(ByteView d) {
    std::vector<Record> out;
    for (size_t i = 0; i + 4 <= d.size();) {
        const size_t n = u16(d, i + 2);
        out.push_back({i, u16(d, i), part(d, i + 4, n)});
        i += 4 + n;
    }
    return out;
}

bool is_begin(int op) {
    return op == 0x809 || op == 0x409 || op == 0x209 || op == 0x09;
}

// A text that goes on in the next records: every piece begins with its own byte of flags.
class Pieces {
  public:
    explicit Pieces(std::vector<ByteView> pieces) : pieces_(std::move(pieces)) {}
    bool done() {
        while (n_ < pieces_.size() && at_ >= pieces_[n_].size()) {
            ++n_;
            at_ = 0;
        }
        return n_ >= pieces_.size();
    }
    unsigned number(size_t bytes) {
        unsigned out = 0;
        for (size_t i = 0; i < bytes; ++i) {
            out |= done() ? 0U : static_cast<unsigned>(u8(pieces_[n_], at_++)) << (8 * i);
        }
        return out;
    }
    void skip(size_t count) {
        while (count > 0 && !done()) {
            const size_t step = std::min(count, pieces_[n_].size() - at_);
            at_ += step;
            count -= step;
        }
    }
    std::string characters(size_t count, bool wide_ones) {
        std::string out;
        Bytes raw;
        while (count > 0) {
            if (n_ < pieces_.size() && at_ >= pieces_[n_].size()) {
                if (done()) {
                    break;
                }
                out += flush(raw, wide_ones);
                wide_ones = (number(1) & 1) != 0;
            }
            if (done()) {
                break;
            }
            const size_t size = wide_ones ? 2 : 1;
            const size_t step = std::min(count, (pieces_[n_].size() - at_) / size);
            if (step == 0) {
                at_ = pieces_[n_].size();
                continue;
            }
            raw += part(pieces_[n_], at_, step * size);
            at_ += step * size;
            count -= step;
        }
        return out + flush(raw, wide_ones);
    }

  private:
    static std::string flush(Bytes& raw, bool wide_ones) {
        std::string out = wide_ones ? codepages::from_utf16(raw) : codepages::from_latin1(raw);
        raw.clear();
        return out;
    }
    std::vector<ByteView> pieces_;
    size_t n_ = 0, at_ = 0;
};

class Reader {
  public:
    Reader(Workbook& book, ByteView stream) : book_(book), all_(records_of(stream)) {
        for (const Record& r : all_) {
            if (is_begin(r.op)) {
                const int word = u16(r.data, 0);
                version_ = r.op == 0x09 ? 2 : r.op == 0x209 ? 3 : r.op == 0x409 ? 4 : word == 0x0600 ? 8 : 5;
                break;
            }
        }
        if (version_ == 0) {
            not_a_workbook();
        }
        single_ = version_ < 5 && (u16(all_[0].data, 2) & 0xFF00) == 0;
        dec_ = biff::Decoder(version_ >= 8 ? 8 : 5);
    }

    LostSet read() {
        globals();
        decode_names();
        sheets();
        if (book_.sheets.empty()) {
            no_sheets();
        }
        return lost_;
    }

  private:
    struct Tab {
        std::string name;
        size_t place;
        int hidden, kind;
    };
    struct Font {
        double size = 10;
        bool bold = false, italic = false, strike = false;
        int underline = 0, script = 0, color = 0x7FFF;
        std::string name;
    };
    struct RawName {
        std::string name;
        int flags;
        ByteView tokens, extra;
        int tab;
    };
    struct Shared {
        Area2 area;
        ByteView tokens, extra;
        bool array;
    };

    std::vector<ByteView> pieces(size_t n, size_t skip = 0) const {
        std::vector<ByteView> out{part(all_[n].data, skip)};
        for (size_t i = n + 1; i < all_.size() && all_[i].op == 0x3C; ++i) {
            out.push_back(all_[i].data);
        }
        return out;
    }
    std::string bytes_text(ByteView d) const { return codepages::decode(d, dec_.codec); }
    // A text with its length before it
    std::string text(ByteView d, size_t at, size_t size_bytes) const {
        const size_t n = size_bytes == 1 ? u8(d, at) : u16(d, at);
        at += size_bytes;
        return version_ >= 8 ? biff::unicode_string(d, at, n) : bytes_text(part(d, at, n));
    }

    // ------------------------------------------------------------ the first part: the workbook itself
    void globals() {
        std::vector<std::string> books;  // "own", "functions", "other"
        std::vector<std::array<int, 3>> spans;
        std::map<size_t, std::vector<std::string>> externs;
        int depth = 0;
        for (size_t n = 0; n < all_.size(); ++n) {
            const ByteView x = all_[n].data;
            if (is_begin(all_[n].op)) {
                ++depth;
                continue;
            }
            switch (all_[n].op) {
                case 0x0A:
                    --depth;
                    break;
                case 0x42: {
                    const int page = u16(x, 0);
                    const std::string codec = page == 0x8000   ? codepages::of_number(10000)
                                              : page == 0x8001 ? "cp1252"
                                                               : codepages::of_number(page);
                    if (codepages::known(codec) && page != 1200) {
                        dec_.codec = codec;
                    }
                    break;
                }
                case 0x22:
                    old_days_ = u16(x, 0) == 1;
                    break;
                case 0x3D:
                    active_ = u16(x, 10);
                    break;
                case 0x31:
                case 0x231:
                    fonts_.push_back(font(x));
                    break;
                case 0x1E:
                case 0x41E:
                    if (version_ >= 5) {
                        formats_[u16(x, 0)] = version_ >= 8 ? text(x, 2, 2) : text(x, 2, 1);
                    } else {
                        const int number = static_cast<int>(formats_.size());
                        formats_[number] = text(x, version_ == 4 ? 2 : 0, 1);
                    }
                    break;
                case 0x43:
                case 0x243:
                case 0x443:
                case 0xE0:
                    xfs_.push_back(x);
                    break;
                case 0x92:
                    for (int i = 0; i < std::min<int>(u16(x, 0), 56); ++i) {
                        const size_t at = 2 + 4 * static_cast<size_t>(i);
                        palette_[static_cast<size_t>(i) + 8] =
                            str::format("%02X%02X%02X", u8(x, at), u8(x, at + 1), u8(x, at + 2));
                    }
                    break;
                case 0xFC:
                    strings(n);
                    break;
                case 0x85:
                    if (x.size() > 6) {
                        tabs_.push_back({text(x, 6, 1), u32(x, 0), u8(x, 4) & 3, u8(x, 5)});
                        if (version_ < 5) {  // the name is all there is
                            tabs_.pop_back();
                        }
                    }
                    break;
                case 0x1AE:
                    books.emplace_back(
                        x.substr(std::min<size_t>(2, x.size()), 2) == ByteView("\x01\x04", 2)   ? "own"
                        : x.substr(std::min<size_t>(2, x.size()), 2) == ByteView("\x01\x3A", 2) ? "functions"
                                                                                                : "other");
                    break;
                case 0x23:
                    if (!books.empty()) {
                        externs[books.size() - 1].push_back(x.size() > 7 ? text(x, 6, 1) : "");
                    }
                    break;
                case 0x17:
                    if (version_ >= 8) {
                        for (size_t i = 0; i < u16(x, 0) && 2 + 6 * i + 6 <= x.size(); ++i) {
                            spans.push_back({u16(x, 2 + 6 * i), s16(x, 4 + 6 * i), s16(x, 6 + 6 * i)});
                        }
                    }
                    break;
                case 0x18:
                    if (version_ >= 5) {
                        name(x);
                    }
                    break;
                default:
                    break;
            }
            if (depth <= 0 && !single_) {
                break;
            }
        }
        for (const Tab& t : tabs_) {
            dec_.sheets.push_back(t.name);
        }
        for (const RawName& n : names_) {
            dec_.names.push_back(n.name);
        }
        for (size_t i = 0; i < spans.size(); ++i) {
            const auto [n, first, last] = spans[i];
            const auto known = [&](int k) { return k >= 0 && static_cast<size_t>(k) < tabs_.size(); };
            const std::string kind =
                static_cast<size_t>(n) < books.size() ? books[static_cast<size_t>(n)] : "other";
            using Span = biff::Decoder::Span;
            if (kind == "own") {
                dec_.places.push_back(known(first) && known(last)
                                          ? Span{Span::own, tabs_[static_cast<size_t>(first)].name,
                                                 tabs_[static_cast<size_t>(last)].name}
                                          : Span{Span::gone, "", ""});
            } else {
                dec_.places.push_back({Span::other_file, "", ""});
            }
            int k = 1;
            for (const std::string& one : externs[static_cast<size_t>(n)]) {
                if (!one.empty()) {
                    dec_.externals[{static_cast<int>(i), k}] = one;
                }
                ++k;
            }
        }
    }

    void name(ByteView x) {
        const int flags = u16(x, 0), tab = u16(x, 8);
        const size_t size = u8(x, 3), cce = u16(x, 4);
        size_t at = 14;
        std::string name;
        if (version_ >= 8) {
            name = biff::unicode_string(x, at, size);
        } else {
            name = bytes_text(part(x, 14, size));
            at += size;
        }
        if ((flags & 0x20) != 0 && !name.empty()) {
            name = "_xlnm." + biff::built_in_name(static_cast<unsigned char>(name[0]));
        }
        names_.push_back({name, flags, part(x, at, cce), part(x, at + cce), tab});
    }

    Font font(ByteView x) const {
        Font f;
        const int flags = u16(x, 2);
        f.size = u16(x, 0) / 20.0;
        f.italic = (flags & 2) != 0;
        f.strike = (flags & 8) != 0;
        if (version_ >= 5) {
            f.color = u16(x, 4);
            f.bold = u16(x, 6) >= 600;
            f.script = u16(x, 8);
            f.underline = u8(x, 10);
            f.name = text(x, 14, 1);
        } else {
            f.bold = (flags & 1) != 0;
            f.underline = (flags & 4) != 0 ? 1 : 0;
            f.color = version_ > 2 ? u16(x, 4) : 0x7FFF;
            f.name = text(x, version_ > 2 ? 6 : 4, 1);
        }
        return f;
    }

    void strings(size_t n) {
        Pieces in(pieces(n));
        in.number(4);
        const size_t count = in.number(4);
        for (size_t i = 0; i < count && !in.done(); ++i) {
            const size_t size = in.number(2);
            const unsigned flags = in.number(1);
            const size_t runs = (flags & 8) != 0 ? in.number(2) : 0,
                         more = (flags & 4) != 0 ? in.number(4) : 0;
            strings_.push_back(in.characters(size, (flags & 1) != 0));
            in.skip(4 * runs + more);
        }
    }

    // ------------------------------------------------------------ looks
    std::string rgb(int n) const { return n >= 0 && n < 64 ? palette_[static_cast<size_t>(n)] : ""; }

    StylePtr style(size_t n) {
        if (n >= xfs_.size()) {
            return plain();
        }
        const auto known = styles_.find(n);
        return known != styles_.end() ? known->second : styles_[n] = make_style(xfs_[n]);
    }

    StylePtr make_style(ByteView x) const {
        looks::Raw raw;
        size_t font = 0;
        int fmt = 0, pattern = 0, front = 64, back = 65;
        if (version_ >= 5) {
            font = u16(x, 0);
            fmt = u16(x, 2);
            raw.locked = (u16(x, 4) & 1) != 0;
            raw.hidden = (u16(x, 4) & 2) != 0;
            const int align = u8(x, 6);
            raw.horizontal = align & 7;
            raw.wrap = (align & 8) != 0;
            raw.vertical = align >> 4 & 7;
        }
        if (version_ >= 8) {
            raw.turn = u8(x, 7);
            raw.indent = u8(x, 8) & 15;
            raw.shrink = (u8(x, 8) & 16) != 0;
            const unsigned a = u32(x, 10), b = u32(x, 14), c = u16(x, 18);
            raw.lines = {{{static_cast<int>(a & 15), rgb(a >> 16 & 127)},
                          {static_cast<int>(a >> 4 & 15), rgb(a >> 23 & 127)},
                          {static_cast<int>(a >> 8 & 15), rgb(b & 127)},
                          {static_cast<int>(a >> 12 & 15), rgb(b >> 7 & 127)}}};
            pattern = static_cast<int>(b >> 26 & 63);
            front = c & 127;
            back = c >> 7 & 127;
        } else if (version_ == 5) {
            const int turn = u8(x, 7) & 3;
            raw.turn = turn == 1 ? 255 : turn == 2 ? 90 : turn == 3 ? 180 : 0;
            const unsigned a = u32(x, 8), b = u32(x, 12);
            front = static_cast<int>(a & 127);
            back = static_cast<int>(a >> 7 & 127);
            pattern = static_cast<int>(a >> 16 & 63);
            raw.lines = {{{static_cast<int>(b >> 3 & 7), rgb(b >> 16 & 127)},
                          {static_cast<int>(b >> 6 & 7), rgb(b >> 23 & 127)},
                          {static_cast<int>(b & 7), rgb(b >> 9 & 127)},
                          {static_cast<int>(a >> 22 & 7), rgb(a >> 25 & 127)}}};
        } else if (version_ >= 3) {
            font = u8(x, 0);
            fmt = u8(x, 1);
            const int lock = version_ == 4 ? u16(x, 2) : u8(x, 2),
                      align = version_ == 4 ? u8(x, 4) : u16(x, 4);
            raw.locked = (lock & 1) != 0;
            raw.hidden = (lock & 2) != 0;
            raw.horizontal = align & 7;
            raw.wrap = (align & 8) != 0;
            raw.vertical = version_ == 4 ? align >> 4 & 3 : 2;
            const int a = u16(x, 6);
            const unsigned b = u32(x, 8);
            pattern = a & 63;
            front = a >> 6 & 31;
            back = a >> 11 & 31;
            raw.lines = {{{static_cast<int>(b >> 8 & 7), rgb(b >> 11 & 31)},
                          {static_cast<int>(b >> 24 & 7), rgb(b >> 27 & 31)},
                          {static_cast<int>(b & 7), rgb(b >> 3 & 31)},
                          {static_cast<int>(b >> 16 & 7), rgb(b >> 19 & 31)}}};
        } else {
            font = u8(x, 0);
            fmt = u8(x, 2) & 63;
            raw.locked = (u8(x, 2) & 64) != 0;
            raw.hidden = (u8(x, 2) & 128) != 0;
            const int look = u8(x, 3);
            raw.horizontal = look & 7;
            for (size_t side = 0; side < 4; ++side) {
                raw.lines[side].first = (look >> (3 + side) & 1) != 0 ? 1 : 0;
            }
        }
        set_font(raw, font);
        raw.fmt = format(fmt);
        if (pattern != 0) {
            raw.fill = rgb(front);
            if (pattern > 1 && raw.fill.empty()) {
                raw.fill = rgb(back);
            }
        }
        return looks::style(raw);
    }

    void set_font(looks::Raw& raw, size_t n) const {
        n -= n > 4 ? 1 : 0;  // there is no font 4
        const Font f = n < fonts_.size() ? fonts_[n] : Font();
        raw.font_name = f.name.empty() ? "Arial" : f.name;
        raw.size = f.size;
        raw.bold = f.bold;
        raw.italic = f.italic;
        raw.strike = f.strike;
        raw.underline = f.underline;
        raw.script = f.script;
        raw.color = rgb(f.color);
    }

    std::string format(int n) const {
        const auto own = formats_.find(n);
        if (own != formats_.end() && n != 14 && n != 22) {
            return own->second;
        }
        return version_ >= 5 ? looks::number_format(n).value_or("") : "";
    }

    // Excel 2.x writes the looks into every cell.
    StylePtr old_style(ByteView x, size_t at) {
        const int a = u8(x, at), b = u8(x, at + 1), c = u8(x, at + 2);
        if (!xfs_.empty() && (a & 63) != 63 && static_cast<size_t>(a & 63) < xfs_.size()) {
            return style(static_cast<size_t>(a & 63));
        }
        if (!xfs_.empty() && (a & 63) == 63) {
            return style(next_xf_);
        }
        looks::Raw raw;
        set_font(raw, static_cast<size_t>(b >> 6));
        raw.fmt = format(b & 63);
        raw.horizontal = c & 7;
        for (size_t side = 0; side < 4; ++side) {
            raw.lines[side].first = (c >> (3 + side) & 1) != 0 ? 1 : 0;
        }
        return looks::style(raw);
    }

    // ------------------------------------------------------------ sheets
    void sheets() {
        std::map<size_t, size_t> starts;
        for (size_t i = 0; i < tabs_.size(); ++i) {
            if (tabs_[i].kind == 0) {
                starts.emplace(tabs_[i].place, i);
            } else if (tabs_[i].kind == 2) {
                lost_.insert(Lost::charts);
            }
        }
        std::string old_name;
        int shown = -1;
        for (size_t n = 0; n < all_.size(); ++n) {
            if (all_[n].op == 0x8F) {  // Excel 4: the name of the next sheet
                old_name = text(all_[n].data, 4, 1);
            }
            if (!is_begin(all_[n].op)) {
                continue;
            }
            const auto start = starts.find(all_[n].place);
            const bool is_old = version_ < 5 && (u16(all_[n].data, 2) & 0xFF) == 0x10;
            if (start == starts.end() && !is_old) {
                continue;
            }
            const int number = static_cast<int>(book_.sheets.size());
            auto s = std::make_shared<Sheet>(start != starts.end() ? tabs_[start->second].name
                                             : !old_name.empty()   ? old_name
                                                                   : str::say("Sheet%d", number + 1));
            const int hidden = start != starts.end() ? tabs_[start->second].hidden : 0;
            s->keep["state"] = hidden == 0 ? "visible" : hidden == 1 ? "hidden" : "veryHidden";
            if (start != starts.end() && static_cast<int>(start->second) == active_ && hidden == 0) {
                book_.active = number;
                shown = number;
            }
            if (shown < 0 && hidden == 0) {
                shown = number;
                book_.active = number;
            }
            book_.sheets.push_back(s);
            n = sheet(*s, n);
        }
        for (const RawName& r : names_) {
            const std::string& name = r.name;
            if (r.tab < 1 || static_cast<size_t>(r.tab) > tabs_.size() ||
                (name != "_xlnm.Print_Area" && name != "_xlnm.Print_Titles")) {
                continue;
            }
            const SheetPtr s = book_.find(tabs_[static_cast<size_t>(r.tab) - 1].name);
            if (s != nullptr) {
                try {
                    s->keep[name] = dec_.text(r.tokens, r.extra);
                } catch (const biff::Unreadable&) {
                }
            }
        }
    }

    void decode_names() {
        for (const RawName& r : names_) {
            if (!r.tokens.empty() && (r.flags & 0x0E) == 0 && !r.name.starts_with("_xlnm") &&
                good_name(r.name) && !book_.names.contains(str::lower(r.name))) {
                try {
                    add_name(book_, r.name, dec_.text(r.tokens, r.extra));
                } catch (const biff::Unreadable&) {
                }
            }
        }
    }

    void put(Sheet& s, Place p, Value v, StylePtr look) const {
        if (v.is_number()) {
            const double n = v.number();
            v = std::isfinite(n) ? Value(old_days_ && numfmt::is_date_code(look->fmt) ? n + 1462 : n)
                                 : Value(0);
        }
        if (!v.empty() || look != plain()) {
            const bool sign = v.is_text() && v.text().starts_with('=');
            s.cells[p] = Cell{std::move(v), look, sign};
        }
    }

    static double rk(uint32_t v) {
        double x = 0;
        if ((v & 2) != 0) {
            x = static_cast<int32_t>(v) >> 2;
        } else {
            const uint64_t bits = static_cast<uint64_t>(v & 0xFFFFFFFCU) << 32;
            std::memcpy(&x, &bits, sizeof x);
        }
        return (v & 1) != 0 ? x / 100 : x;
    }

    size_t sheet(Sheet& s, size_t n) {
        std::map<Place, Shared> shared;
        std::vector<std::pair<Place, Place>> waiting;
        std::map<int, std::string> note_texts;
        std::vector<std::pair<Place, int>> notes;
        std::optional<Place> last;
        int depth = 1, object = -1;
        bool frozen = false;
        std::pair<int, int> pane{0, 0};
        const bool old = version_ == 2;
        for (++n; n < all_.size() && depth > 0; ++n) {
            const int op = all_[n].op;
            const ByteView x = all_[n].data;
            if (is_begin(op)) {
                ++depth;
                continue;
            }
            if (op == 0x0A) {
                --depth;
                if (depth == 0) {
                    break;
                }
                continue;
            }
            if (depth > 1) {
                if (op == 0x1001) {
                    lost_.insert(Lost::charts);  // units of a chart: it is a chart, not a drawing
                }
                continue;
            }
            const Place p{u16(x, 0), u16(x, 2)};
            const auto look = [&] { return old ? old_style(x, 4) : style(u16(x, 4)); };
            const size_t body = old ? 7 : 6;
            switch (op) {
                case 0x44:
                    next_xf_ = u16(x, 0);
                    break;
                case 0x01:
                case 0x201:
                    put(s, p, Value(), look());
                    break;
                case 0xBE:
                    for (size_t i = 0; 4 + 2 * i + 4 <= x.size(); ++i) {
                        put(s, {p.r, p.c + static_cast<int>(i)}, Value(), style(u16(x, 4 + 2 * i)));
                    }
                    break;
                case 0x02:
                    put(s, p, static_cast<int>(u16(x, 7)), look());
                    break;
                case 0x03:
                case 0x203:
                    put(s, p, f64(x, body), look());
                    break;
                case 0x7E:
                case 0x27E:
                    put(s, p, rk(u32(x, 6)), look());
                    break;
                case 0xBD:
                    for (size_t i = 0; 4 + 6 * i + 8 <= x.size(); ++i) {
                        put(s, {p.r, p.c + static_cast<int>(i)}, rk(u32(x, 6 + 6 * i)),
                            style(u16(x, 4 + 6 * i)));
                    }
                    break;
                case 0x04:
                case 0x204:
                case 0xD6:
                    put(s, p, label(n, body, old ? 1 : 2), look());
                    break;
                case 0xFD: {
                    const size_t i = u32(x, 6);
                    put(s, p, i < strings_.size() && !strings_[i].empty() ? Value(strings_[i]) : Value(),
                        look());
                    break;
                }
                case 0x05:
                case 0x205:
                    put(s, p,
                        u8(x, body + 1) != 0 ? Value(biff::error(u8(x, body))) : Value(u8(x, body) != 0),
                        look());
                    break;
                case 0x06:
                case 0x206:
                case 0x406:
                    last = p;
                    formula(s, n, look(), shared, waiting);
                    break;
                case 0xBC:
                case 0x4BC:
                    if (last) {
                        const size_t cce = u16(x, 8);
                        shared[*last] = {{u16(x, 0), u8(x, 4), u16(x, 2), u8(x, 5)},
                                         part(x, 10, cce),
                                         part(x, 10 + cce),
                                         false};
                    }
                    break;
                case 0x21:
                case 0x221:
                    if (last && version_ >= 5) {
                        const size_t cce = u16(x, 12);
                        shared[*last] = {{u16(x, 0), u8(x, 4), u16(x, 2), u8(x, 5)},
                                         part(x, 14, cce),
                                         part(x, 14 + cce),
                                         true};
                    }
                    break;
                case 0x24:
                    for (int c = u8(x, 0); c <= u8(x, 1); ++c) {
                        s.widths[c] = file_width(u16(x, 2) / 256.0);
                    }
                    break;
                case 0x7D:
                    for (int c = u16(x, 0); c <= std::min<int>(u16(x, 2), 255); ++c) {
                        if ((u16(x, 8) & 1) != 0) {
                            s.hidden_cols.insert(c);
                        } else if (const int w = file_width(u16(x, 4) / 256.0); w != kDefaultWidth) {
                            s.widths[c] = w;
                        }
                        if (const StylePtr column = style(u16(x, 6)); column != plain()) {
                            s.col_styles[c] = column;
                        }
                    }
                    break;
                case 0x08:
                case 0x208:
                    if (!old) {
                        if ((u16(x, 12) & 0x20) != 0) {
                            s.hidden_rows.insert(p.r);
                        }
                        if ((u16(x, 12) & 0x40) != 0 && (u16(x, 6) & 0x8000) == 0 && u16(x, 6) > 0) {
                            s.keep["heights"] +=
                                std::to_string(p.r) + ":" + str::shortest(u16(x, 6) / 20.0) + " ";
                        }
                    } else if (u8(x, 10) != 0 && u16(x, 6) == 0) {
                        s.hidden_rows.insert(p.r);
                    }
                    break;
                case 0xE5:
                    for (size_t i = 0; i < u16(x, 0) && 2 + 8 * i + 8 <= x.size(); ++i) {
                        const Area2 a{u16(x, 2 + 8 * i), u16(x, 6 + 8 * i), u16(x, 4 + 8 * i),
                                      u16(x, 8 + 8 * i)};
                        if (a.r2 >= a.r1 && a.c2 >= a.c1 && !a.single()) {
                            s.merges.push_back(a);
                        }
                    }
                    break;
                case 0x41:
                    pane = {u16(x, 2), u16(x, 0)};
                    break;
                case 0x3E:
                case 0x23E:
                    frozen = old ? u8(x, 3) != 0 : (u16(x, 0) & 8) != 0;
                    break;
                case 0x5D:
                    if (version_ >= 8) {
                        if (u16(x, 0) == 0x15) {
                            object = u16(x, 6);
                        }
                        if (u16(x, 4) == 8 && x.size() > 6) {
                            lost_.insert(Lost::pictures);
                        }
                    } else if (u16(x, 4) == 8) {
                        lost_.insert(Lost::pictures);
                    }
                    break;
                case 0x1B6:
                    if (object >= 0) {
                        auto more = pieces(n);
                        more.erase(more.begin());
                        Pieces in(more);
                        const bool wide_ones = (in.number(1) & 1) != 0;
                        note_texts[object] = in.characters(u16(x, 10), wide_ones);
                    }
                    break;
                case 0x1C:
                    if (version_ >= 8) {
                        notes.emplace_back(p, u16(x, 6));
                    } else if (u16(x, 0) != 0xFFFF) {
                        s.notes[p] = bytes_text(part(x, 6, u16(x, 4)));
                        last_note_ = p;
                    } else if (last_note_) {
                        s.notes[*last_note_] += bytes_text(part(x, 6, u16(x, 4)));
                    }
                    break;
                case 0x1B0:
                    lost_.insert(Lost::conditional);
                    break;
                case 0x1BE:
                    lost_.insert(Lost::validation);
                    break;
                default:
                    break;
            }
        }
        for (const auto& [cell, anchor] : waiting) {
            shared_formula(s, cell, anchor, shared);
        }
        for (const auto& [p, id] : notes) {
            const auto found = note_texts.find(id);
            s.notes[p] = found == note_texts.end() ? "" : str::replace(found->second, "\r", "\n");
        }
        s.freeze = frozen ? pane : std::pair(0, 0);
        return n;
    }

    Value label(size_t n, size_t at, size_t size_bytes) const {
        const ByteView x = all_[n].data;
        std::string out;
        if (version_ >= 8) {
            Pieces in(pieces(n, at));
            const size_t count = in.number(2);
            const bool wide_ones = (in.number(1) & 1) != 0;
            out = in.characters(count, wide_ones);
        } else {
            out = text(x, at, size_bytes);
        }
        return out.empty() ? Value() : Value(out);
    }

    Value result(size_t n, size_t at) const {
        const ByteView x = all_[n].data;
        if (u16(x, at + 6) != 0xFFFF) {
            return f64(x, at);
        }
        switch (u8(x, at)) {
            case 1:
                return u8(x, at + 2) != 0;
            case 2:
                return biff::error(u8(x, at + 2));
            case 0:
                for (size_t i = n + 1; i < std::min(n + 4, all_.size()); ++i) {
                    if (all_[i].op == 0x207 || all_[i].op == 0x07) {
                        const Value v = label(i, 0, version_ == 2 ? 1 : 2);
                        return v.empty() ? Value("") : v;
                    }
                }
                return "";
            default:
                return "";
        }
    }

    void formula(Sheet& s, size_t n, StylePtr look, const std::map<Place, Shared>&,
                 std::vector<std::pair<Place, Place>>& waiting) {
        const ByteView x = all_[n].data;
        const Place p{u16(x, 0), u16(x, 2)};
        const Value v = result(n, version_ == 2 ? 7 : 6);
        put(s, p, v, look);
        if (version_ < 5) {
            return;
        }
        const size_t cce = u16(x, 20);
        const ByteView tokens = part(x, 22, cce);
        if (tokens.starts_with('\x01') && tokens.size() >= 4) {
            waiting.push_back({p, {u16(tokens, 1), version_ >= 8 ? u16(tokens, 3) : u8(tokens, 3)}});
            return;
        }
        try {
            set_formula(s, p, dec_.text(tokens, part(x, 22 + cce), p), v, look);
        } catch (const biff::Unreadable&) {
            lost_.insert(Lost::formulas);
        }
    }

    static void set_formula(Sheet& s, Place p, const std::string& f, const Value& v, StylePtr look) {
        s.known[p] = {f, v};
        s.cells[p] = Cell{Value(f), look, false};
    }

    void shared_formula(Sheet& s, Place cell, Place anchor, const std::map<Place, Shared>& shared) {
        auto got = shared.find(anchor);
        if (got == shared.end()) {
            got = std::find_if(shared.begin(), shared.end(),
                               [&](const auto& one) { return one.second.area.contains(cell.r, cell.c); });
        }
        if (got == shared.end()) {
            return;
        }
        const Shared& f = got->second;
        if (f.array && !f.area.single()) {
            lost_.insert(Lost::arrays);
            return;
        }
        const Cell* old = s.cell(cell.r, cell.c);
        try {
            const std::string formula = dec_.text(f.tokens, f.extra, cell, !f.array);
            const Value v = old != nullptr ? old->v : Value("");
            set_formula(s, cell, formula, v, old != nullptr ? old->style : plain());
        } catch (const biff::Unreadable&) {
            lost_.insert(Lost::formulas);
        }
    }

    Workbook& book_;
    std::vector<Record> all_;
    int version_ = 0;
    bool single_ = false;    // one sheet and nothing else, as in Excel 2 - 4
    bool old_days_ = false;  // the calendar of old Macs
    int active_ = 0;
    biff::Decoder dec_{8};
    std::vector<Tab> tabs_;
    std::vector<Font> fonts_;
    std::map<int, std::string> formats_;
    std::vector<ByteView> xfs_;
    std::map<size_t, StylePtr> styles_;
    looks::Palette palette_ = looks::usual_palette();
    std::vector<std::string> strings_;
    std::vector<RawName> names_;
    std::optional<Place> last_note_;
    size_t next_xf_ = 0;
    LostSet lost_;
};

}  // namespace

LostSet load_xls(Workbook& book, ByteView data) {
    Bytes stream;
    LostSet more;
    if (Ole::is_ole(data)) {
        const Ole ole{Bytes(data)};
        stream = ole.contains("workbook") ? ole.read("workbook").value_or("") : ole.read("book").value_or("");
        for (const std::string& name : ole.names()) {
            if (name.starts_with("_vba_project")) {
                more.insert(Lost::macros);
            } else if (name.starts_with("_sx_db_cur")) {
                more.insert(Lost::pivot);
            }
        }
        data = stream;
    }
    if (data.empty()) {
        not_a_workbook();
    }
    book.sheets.clear();
    book.names.clear();
    book.labels.clear();
    book.active = 0;
    LostSet lost = Reader(book, data).read();
    lost.insert(more.begin(), more.end());
    return lost;
}

}  // namespace dornix::sheetio
