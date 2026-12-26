// Old Word files (.doc, .dot): Word 97-2007 and Word 6 / 95; also Write and Word for DOS as plain text.
//
// The text of such a file is a chain of pieces; its looks are lists of small commands ("sprm") kept
// apart from the text, by positions in the file. See [MS-DOC].
#include <algorithm>
#include <map>
#include <set>
#include <tuple>

#include "binary.h"
#include "builder.h"
#include "codepages.h"
#include "documents.h"
#include "file_doc.h"
#include "ole.h"
#include "str.h"
#include "unicode.h"

namespace dornix::documents {
namespace {

using namespace binary;
using markup::Align;
using markup::Block;
using markup::Marks;
using markup::Span;
using markup::Spans;

constexpr int kMostParents = 12;  // of styles; damaged files have circles
constexpr int kNoOutline = 9;
constexpr uint32_t kNoPlace = 0xFFFFFFFF;

// ==================================================================== commands
enum class Look {
    none,
    istd,
    table,
    row,
    depth,
    cell,
    in_row,
    level,
    list,
    side,
    page,
    outline,
    left,
    bold,
    italic,
    strike,
    underline,
    hidden,
    style,
    special,
    font,
    symbol,
    deleted,
    plain,
    code,
    huge
};
using Looks = std::map<Look, uint32_t>;
using Commands = std::vector<std::pair<Look, uint32_t>>;

uint32_t get(const Looks& looks, Look what, uint32_t otherwise = 0) {
    const auto found = looks.find(what);
    return found == looks.end() ? otherwise : found->second;
}

Look name_of(unsigned code) {
    static const std::map<unsigned, Look> kNames = {
        {0x4600, Look::istd},    {0x2416, Look::table},     {0x2417, Look::row},    {0x6649, Look::depth},
        {0x244B, Look::cell},    {0x244C, Look::in_row},    {0x260A, Look::level},  {0x460B, Look::list},
        {0x2403, Look::side},    {0x2461, Look::side},      {0x2407, Look::page},   {0x2640, Look::outline},
        {0x840F, Look::left},    {0x845E, Look::left},      {0x0835, Look::bold},   {0x0836, Look::italic},
        {0x0837, Look::strike},  {0x2A3E, Look::underline}, {0x083C, Look::hidden}, {0x4A30, Look::style},
        {0x0855, Look::special}, {0x4A4F, Look::font},      {0x6A09, Look::symbol}, {0x0800, Look::deleted},
        {0x2A33, Look::plain},   {0x0802, Look::code},      {0x6646, Look::huge}};
    const auto found = kNames.find(code);
    return found == kNames.end() ? Look::none : found->second;
}

Look old_name_of(unsigned code) {
    static const std::map<unsigned, Look> kNames = {
        {2, Look::istd},      {24, Look::table},     {25, Look::row},     {5, Look::side},
        {9, Look::page},      {17, Look::left},      {85, Look::bold},    {86, Look::italic},
        {87, Look::strike},   {94, Look::underline}, {92, Look::hidden},  {80, Look::style},
        {117, Look::special}, {93, Look::font},      {65, Look::deleted}, {83, Look::plain}};
    const auto found = kNames.find(code);
    return found == kNames.end() ? Look::none : found->second;
}

// The size of a command of Word 6; -1: it is in the next byte, -2: not known
int old_size(unsigned code) {
    static const std::map<unsigned, int> kSizes = [] {
        std::map<unsigned, int> all = {
            {2, 2},    {3, -1},   {12, -1},  {15, -1}, {16, 2},   {17, 2},  {18, 2}, {19, 2}, {20, 4},
            {21, 2},   {22, 2},   {23, -1},  {26, 2},  {27, 2},   {28, 2},  {36, 2}, {45, 2}, {46, 2},
            {47, 2},   {48, 2},   {49, 2},   {68, -1}, {69, 2},   {70, 4},  {72, 2}, {73, 3}, {74, -1},
            {80, 2},   {81, -1},  {82, -1},  {83, 0},  {93, 2},   {95, 3},  {96, 2}, {97, 2}, {99, 2},
            {103, -1}, {105, -1}, {106, -1}, {107, 2}, {108, -1}, {109, 2}, {110, 2}};
        for (const unsigned n : {30U, 31U, 32U, 33U, 34U, 35U, 38U, 39U, 40U, 41U, 42U, 43U}) {
            all[n] = 2;
        }
        for (const unsigned n : {4U,  5U,  6U,  7U,  8U,  9U,  10U,  11U,  13U,  14U,  24U,  25U, 29U,
                                 37U, 44U, 50U, 51U, 65U, 66U, 67U,  71U,  75U,  85U,  86U,  87U, 88U,
                                 89U, 90U, 91U, 92U, 94U, 98U, 100U, 101U, 102U, 104U, 117U, 118U}) {
            all[n] = 1;
        }
        return all;
    }();
    const auto found = kSizes.find(code);
    return found == kSizes.end() ? -2 : found->second;
}

uint32_t number_of(ByteView bytes) {
    return bytes.size() >= 4 ? u32(bytes, 0) : u32(Bytes(bytes) + Bytes(4, '\0'), 0);
}

Commands commands_of(ByteView data, bool old) {
    Commands out;
    for (size_t i = 0; i < data.size();) {
        Look name = Look::none;
        size_t size = 0;
        if (old) {
            const unsigned code = u8(data, i++);
            const int known = old_size(code);
            if (known == -2) {
                break;
            }
            name = old_name_of(code);
            size = known == -1 ? u8(data, i++) : static_cast<size_t>(known);
        } else {
            if (i + 2 > data.size()) {
                break;
            }
            const unsigned code = u16(data, i);
            i += 2;
            name = name_of(code);
            static constexpr int kSizes[] = {1, 1, 2, 4, 2, 2, -1, 3};
            const int known = kSizes[code >> 13];
            if (known >= 0) {
                size = static_cast<size_t>(known);
            } else if (code == 0xD608) {  // borders of a table
                size = static_cast<size_t>(std::max(0, u16(data, i) - 1));
                i += 2;
            } else {
                size = u8(data, i++);
                if (code == 0xC615 && size == 255) {
                    const size_t k = u8(data, i);
                    size = 2 + k * 4 + static_cast<size_t>(u8(data, i + 1 + k * 4)) * 3;
                }
            }
        }
        if (name != Look::none) {
            out.emplace_back(name, number_of(part(data, i, size)));
        }
        i += size;
    }
    return out;
}

// Those with the values 0, 1, "as the style" and "not as the style"
bool is_switch(Look what) {
    return what == Look::bold || what == Look::italic || what == Look::strike || what == Look::hidden ||
           what == Look::deleted || what == Look::special || what == Look::code;
}
uint32_t switched(uint32_t value, uint32_t of_style) {
    return value == 0x80   ? of_style
           : value == 0x81 ? static_cast<uint32_t>(of_style == 0)
                           : static_cast<uint32_t>(value != 0);
}

// ==================================================================== the file
class Reader {
  public:
    explicit Reader(ByteView data) : ole_{Bytes(data)} {
        main_ = ole_.read("worddocument").value_or("");
        const unsigned ident = u16(main_, 0), version = u16(main_, 2), flags = u16(main_, 0x0A);
        if (main_.size() < 0x80) {
            throw FormatError(_s("The file is damaged or is not a document"));
        }
        if ((ident != 0xA5EC && ident != 0xA5DC && (ident < 0xA697 || ident > 0xA699)) || version < 101) {
            throw FormatError(_s("This version of Word is too old"));
        }
        if ((flags & 0x0100U) != 0) {
            throw FormatError(_s("The file is protected by a password of another program"));
        }
        old_ = version < 190;
        wide_ = !old_ || (flags & 0x1000U) != 0;
        if (!old_) {
            table_ = ole_.read((flags & 0x0200U) != 0 ? "1table" : "0table").value_or("");
            for (const char* other : {"1table", "0table"}) {
                table_ = table_.empty() ? ole_.read(other).value_or("") : table_;
            }
        }
        page_ = codepages::of_language(u16(main_, 6));
        for (size_t i = 0; i < 8; ++i) {
            sizes_[i] = std::min(u32(main_, (old_ ? 0x34U : 0x4CU) + 4 * i), uint32_t{0x7FFFFFF});
        }
        read_fonts();
        read_styles();
        read_lists();
        letters_ = read_runs(place_of(old_ ? 0xB8 : of(12)), 1);
        paragraphs_ = read_runs(place_of(old_ ? 0xC0 : of(13)), old_ ? 7 : 13);
        read_pieces();
    }

    Document run() {
        uint32_t ends[9] = {};
        for (size_t i = 0; i < 8; ++i) {
            ends[i + 1] = ends[i] + sizes_[i];
        }
        Document out;
        out.blocks = blocks(0, ends[1]);
        std::vector<Spans> notes =
            read_notes(ends[1], ends[2], old_ ? 0x70 : of(3));  // the text of footnotes
        if (!old_) {
            const std::vector<Spans> more = read_notes(ends[5], ends[6], of(47));
            notes.insert(notes.end(), more.begin(), more.end());
        }
        markup::add_notes(out.blocks, notes);
        if (sizes_[6] > 0) {  // texts in frames
            Blocks boxes = blocks(ends[6], ends[7]);
            std::erase_if(boxes, [](const Block& b) { return b.kind == Block::page; });
            if (!boxes.empty()) {
                out.blocks.push_back(Block::of_kind(Block::rule));
                out.blocks.insert(out.blocks.end(), boxes.begin(), boxes.end());
            }
        }
        if (has_headers(ends[2], ends[3])) {
            lost_.insert(_s("headers and footers"));
        }
        if (sizes_[4] > 0) {
            lost_.insert(_s("comments"));
        }
        out.title = ole_.title();
        out.lost.assign(lost_.begin(), lost_.end());
        return out;
    }

  private:
    struct Style {
        int sti = -1;
        size_t base = 0xFFF;
        Commands paragraph, letters;
        std::string name;
    };
    struct Font {
        std::string name;
        int charset = 0;
    };
    struct Run {  // looks by positions in the file
        uint32_t first = 0, last = 0;
        size_t style = 0;
        ByteView commands;
    };
    struct Piece {
        uint32_t first = 0, count = 0;  // letters
        size_t place = 0;               // in the file
        size_t width = 1;               // bytes for a letter
        ByteView commands;
    };
    struct Paragraph {
        Looks looks;
        int sti = -1;
        int heading = 0;  // by its style or one of the ancestors
    };
    struct List {
        std::vector<std::pair<int, int>> levels;  // kind of numbers, the first one
    };
    struct Field {
        std::string instruction;
        bool in_result = false;
        std::string link;
    };

    // Where the fib keeps the place of a table
    static size_t of(size_t i) { return 0x9A + 8 * i; }
    ByteView tables() const { return old_ ? ByteView(main_) : ByteView(table_); }
    ByteView place_of(size_t fib) const {
        const size_t at = u32(main_, fib), size = u32(main_, fib + 4);
        return size == 0 ? ByteView() : part(tables(), at, size);
    }

    // ---------------------------------------------------------------- tables of the file
    void read_fonts() {
        const ByteView data = place_of(old_ ? 0xD0 : of(15));
        for (size_t i = old_ ? 2 : 4; i + 6 < data.size(); i += u8(data, i) + size_t{1}) {
            const ByteView one = part(data, i + 1, u8(data, i));
            std::string name =
                old_ ? codepages::decode(part(one, 5), "cp1252") : codepages::from_utf16(part(one, 39));
            fonts_.push_back({name.substr(0, name.find('\0')), u8(one, 3)});
        }
    }

    void read_styles() {
        const ByteView data = place_of(old_ ? 0x60 : of(1));
        if (data.size() < 6) {
            return;
        }
        const size_t base = u16(data, 4);
        size_t i = size_t{2} + u16(data, 0);
        while (i + 2 <= data.size() && styles_.size() < 5000) {
            const size_t n = u16(data, i);
            const ByteView one = part(data, i + 2, n);
            i += 2 + n + (old_ ? n & 1U : 0);
            Style& s = styles_.emplace_back();
            if (one.size() < 8) {
                continue;
            }
            s.sti = u16(one, 0) & 0xFFF;
            const unsigned kind = u16(one, 2) & 15U;
            s.base = u16(one, 2) >> 4U;
            const size_t length = old_ ? u8(one, base) : u16(one, base);
            s.name = str::lower(old_ ? codepages::decode(part(one, base + 1, length), page_)
                                     : codepages::from_utf16(part(one, base + 2, 2 * length)));
            size_t p = base + (old_ ? 2 + length : 4 + 2 * length);
            for (unsigned k = 0; k < (u16(one, 4) & 15U); ++k) {
                p += p & 1U;
                const size_t size = u16(one, p);
                const ByteView body = part(one, p + 2, size);
                p += 2 + size;
                if (kind == 1 && k == 0) {
                    s.paragraph = commands_of(part(body, 2), old_);
                } else if ((kind == 1 && k == 1) || (kind == 2 && k == 0)) {
                    s.letters = commands_of(body, old_);
                }
            }
        }
    }

    void read_lists() {
        if (old_ || place_of(of(73)).empty()) {
            return;
        }
        const ByteView t = table_;
        const size_t at = u32(main_, of(73)), n = u16(t, at);
        size_t p = at + 2 + 28 * n;
        for (size_t i = 0; i < n && p < t.size(); ++i) {
            const size_t head = at + 2 + 28 * i;
            List& list = lists_[u32(t, head)];
            for (int k = (u8(t, head + 26) & 1U) != 0 ? 1 : 9; k > 0 && p < t.size(); --k) {
                list.levels.emplace_back(u8(t, p + 4), s32(t, p));
                p += size_t{28} + u8(t, p + 24) + u8(t, p + 25);
                p += size_t{2} + 2 * size_t{u16(t, p)};
            }
        }
        const ByteView overrides = place_of(of(74));
        const size_t count = std::min(size_t{u32(overrides, 0)}, overrides.size() / 16);
        for (size_t i = 0; i < count; ++i) {
            overrides_.push_back(u32(overrides, 4 + 16 * i));
        }
    }

    std::vector<Run> read_runs(ByteView plc, size_t width) const {
        std::vector<Run> out;
        const size_t size = old_ ? 2 : 4;
        const size_t n = plc.size() > 4 ? (plc.size() - 4) / (4 + size) : 0;
        for (size_t i = 0; i < n; ++i) {
            const size_t at = 4 * (n + 1) + size * i;
            const size_t number = old_ ? u16(plc, at) : u32(plc, at) & 0x3FFFFFU;
            const ByteView page = part(main_, number * 512, 512);
            const size_t count = u8(page, 511);
            if (page.size() < 512 || count * (4 + width) + 4 > 511) {
                continue;
            }
            for (size_t k = 0; k < count; ++k) {
                Run run{u32(page, 4 * k), u32(page, 4 * k + 4), 0, {}};
                const size_t offset = size_t{u8(page, 4 * (count + 1) + width * k)} * 2;
                const size_t bytes = u8(page, offset);
                if (offset > 0 && width == 1) {
                    run.commands = part(page, offset + 1, bytes);
                } else if (offset > 0) {
                    const ByteView one = old_ ? part(page, offset + 1, 2 * bytes)
                                         : bytes > 0
                                             ? part(page, offset + 1, 2 * bytes - 1)
                                             : part(page, offset + 2, 2 * size_t{u8(page, offset + 1)});
                    run.style = u16(one, 0);
                    run.commands = part(one, 2);
                }
                if (run.first < run.last) {
                    out.push_back(run);
                }
            }
        }
        std::stable_sort(out.begin(), out.end(),
                         [](const Run& a, const Run& b) { return a.first < b.first; });
        return out;
    }

    // The run at this place, or a gap up to the next one
    static Run at(const std::vector<Run>& runs, size_t place) {
        const auto next = std::upper_bound(runs.begin(), runs.end(), place,
                                           [](size_t p, const Run& r) { return p < r.first; });
        if (next != runs.begin() && place < std::prev(next)->last) {
            return *std::prev(next);
        }
        return {static_cast<uint32_t>(place), next == runs.end() ? kNoPlace : next->first, 0, {}};
    }

    void read_pieces() {
        const ByteView clx = place_of(old_ ? 0x160 : of(33));
        std::vector<ByteView> extra;
        size_t i = 0;
        for (; u8(clx, i) == 1; i += size_t{3} + u16(clx, i + 1)) {
            extra.push_back(part(clx, i + 3, u16(clx, i + 1)));
        }
        if (u8(clx, i) == 2) {
            const ByteView plc = part(clx, i + 5, u32(clx, i + 1));
            const size_t n = plc.size() > 4 ? (plc.size() - 4) / 12 : 0;
            for (size_t k = 0; k < n; ++k) {
                const size_t one = 4 * (n + 1) + 8 * k;
                const uint32_t first = u32(plc, 4 * k), last = u32(plc, 4 * k + 4), place = u32(plc, one + 2);
                const unsigned how = u16(plc, one + 6);
                Piece p{first, last - first, place, wide_ ? size_t{2} : size_t{1}, {}};
                if (!old_ && (place & 0x40000000U) != 0) {
                    p.place = (place & 0x3FFFFFFFU) / 2;
                    p.width = 1;
                }
                if ((how & 1U) != 0 && how >> 1U < extra.size()) {
                    p.commands = extra[how >> 1U];
                }
                if (last > first) {
                    pieces_.push_back(p);
                }
            }
        }
        if (pieces_.empty()) {
            const uint32_t first = u32(main_, 0x18), last = std::max(first, u32(main_, 0x1C));
            const uint32_t width = wide_ && (u16(main_, 0x0A) & 0x1000U) != 0 ? 2 : 1;
            uint32_t total = 0;
            for (const uint32_t n : sizes_) {
                total += n;
            }
            pieces_.push_back(
                {0, std::min(total > 0 ? total : last - first, (last - first) / width), first, width, {}});
        }
    }

    // ---------------------------------------------------------------- looks
    std::vector<const Style*> chain(size_t style) const {  // the style and its ancestors
        std::vector<const Style*> out;
        for (int i = 0; i < kMostParents && style < styles_.size(); ++i) {
            out.push_back(&styles_[style]);
            style = styles_[style].base;
        }
        return out;
    }

    Looks letters_of_style(size_t style) const {
        Looks out;
        const auto all = chain(style);
        for (auto s = all.rbegin(); s != all.rend(); ++s) {
            for (const auto& [what, value] : (*s)->letters) {
                if (is_switch(what)) {
                    out[what] = switched(value, get(out, what));
                } else if (what == Look::underline || what == Look::font) {
                    out[what] = value;
                }
            }
        }
        return out;
    }

    // Over the style of the paragraph
    const Looks& letters_of(size_t style, ByteView commands, ByteView more) {
        const auto key = std::tuple(style, commands, more);
        if (const auto known = known_.find(key); known != known_.end()) {
            return known->second;
        }
        Looks base = letters_of_style(style), out = base;
        Commands all = commands_of(commands, old_);
        const Commands rest = commands_of(more, old_);
        all.insert(all.end(), rest.begin(), rest.end());
        for (const auto& [what, value] : all) {
            if (what == Look::style) {
                for (const auto& [k, v] : letters_of_style(value & 0xFFFFU)) {
                    base[k] = out[k] = v;
                }
            } else if (what == Look::plain) {
                out = base;
            } else {
                out[what] = is_switch(what) ? switched(value, get(base, what)) : value;
            }
        }
        return known_[key] = std::move(out);
    }

    Paragraph paragraph_of(size_t style, ByteView commands, ByteView more) {
        Paragraph out;
        const auto all = chain(style);
        out.sti = all.empty() ? -1 : all[0]->sti;
        for (auto s = all.rbegin(); s != all.rend(); ++s) {
            out.heading = (*s)->sti >= 1 && (*s)->sti <= 9 ? (*s)->sti : out.heading;
            for (const auto& [what, value] : (*s)->paragraph) {
                out.looks[what] = value;
            }
        }
        Commands own = commands_of(commands, old_);
        for (size_t i = 0; i < own.size() && own.size() < 10000; ++i) {
            if (own[i].first == Look::huge) {  // the commands did not fit and lie in another stream
                const size_t place = own[i].second;
                if (!data_) {
                    data_ = ole_.read("data").value_or("");
                }
                const Commands rest = commands_of(part(*data_, place + 2, u16(*data_, place)), old_);
                own[i].first = Look::none;
                own.insert(own.end(), rest.begin(), rest.end());
            }
        }
        const Commands rest = commands_of(more, old_);
        own.insert(own.end(), rest.begin(), rest.end());
        for (const auto& [what, value] : own) {
            out.looks[what] = value;
        }
        return out;
    }

    Text decode(ByteView raw, size_t width, const Looks& looks) const {
        if (width == 2) {
            return wide(codepages::from_utf16(raw));
        }
        const uint32_t font = get(looks, Look::font, kNoPlace);
        const std::string own =
            old_ && font < fonts_.size() ? codepages::of_charset(fonts_[font].charset) : "";
        return wide(codepages::decode(raw, !old_ ? "cp1252" : own.empty() ? page_ : own));
    }

    // ---------------------------------------------------------------- text
    using Runs = std::vector<std::pair<Text, const Looks*>>;

    // Every paragraph of a part of the text; end: the sign after it.
    template <typename Action>
    void each_paragraph(uint32_t first, uint32_t last, const Action& action) {
        Runs runs;
        for (const Piece& piece : pieces_) {
            const uint32_t a = std::max(piece.first, first), b = std::min(piece.first + piece.count, last);
            if (a >= b) {
                continue;
            }
            size_t place = piece.place + (a - piece.first) * piece.width;
            const size_t end = std::min(piece.place + (b - piece.first) * piece.width, main_.size());
            const auto up_to = [&](size_t want, size_t most) {  // whole letters, at least one
                const size_t size = std::max(want, place + piece.width) - place;
                return std::min(most, place + (size + piece.width - 1) / piece.width * piece.width);
            };
            while (place < end) {
                const Run look = at(paragraphs_, place);
                const size_t stop = up_to(look.last, end);
                std::optional<Paragraph> paragraph;
                while (place < stop) {
                    const Run letters = at(letters_, place);
                    const size_t next = up_to(letters.last, stop);
                    const Looks& looks = letters_of(look.style, letters.commands, piece.commands);
                    const Text text = decode(part(main_, place, next - place), piece.width, looks);
                    place = next;
                    for (size_t from = 0; from < text.size();) {
                        const size_t sign = std::min(text.find_first_of(U"\r\x07\x0C", from), text.size());
                        if (sign > from) {
                            runs.emplace_back(text.substr(from, sign - from), &looks);
                        }
                        if (sign < text.size()) {
                            if (!paragraph) {
                                paragraph = paragraph_of(look.style, look.commands, piece.commands);
                            }
                            action(runs, *paragraph, text[sign]);
                            runs.clear();
                        }
                        from = sign + 1;
                    }
                }
            }
        }
        if (!runs.empty()) {
            action(runs, Paragraph(), U'\r');
        }
    }

    Blocks blocks(uint32_t first, uint32_t last) {
        Builder builder;
        std::vector<Field> fields;
        each_paragraph(first, last, [&](const Runs& runs, const Paragraph& p, char32_t end) {
            Spans spans;
            for (const auto& [text, looks] : runs) {
                read_text(text, *looks, fields, spans);
            }
            add_paragraph(builder, spans, p, end);
        });
        return builder.done();
    }

    std::string font_name(uint32_t n) const { return n < fonts_.size() ? fonts_[n].name : ""; }

    void read_text(const Text& text, const Looks& looks, std::vector<Field>& fields, Spans& spans) {
        const bool is_deleted = get(looks, Look::deleted) != 0,
                   is_hidden = is_deleted || get(looks, Look::hidden) != 0;
        const bool is_special = get(looks, Look::special) != 0;
        if (is_deleted) {
            lost_.insert(_s("marks of changes"));
        }
        Marks marks;
        marks.bold = get(looks, Look::bold) != 0;
        marks.italic = get(looks, Look::italic) != 0;
        marks.strike = get(looks, Look::strike) != 0;
        marks.code = is_fixed_font(font_name(get(looks, Look::font, kNoPlace)));
        std::string out;
        const auto flush = [&] {
            std::string link;
            for (const Field& f : fields) {
                link = f.link.empty() ? link : f.link;
            }
            marks.underline = get(looks, Look::underline) != 0 && link.empty();
            if (!out.empty()) {
                spans.push_back({std::move(out), marks, link});
            }
            out.clear();
        };
        for (const char32_t ch : text) {
            if (ch == 0x13) {  // a field: 13 instruction 14 result 15
                flush();
                fields.emplace_back();
                continue;
            }
            if (ch == 0x14 || ch == 0x15) {
                flush();
                if (!fields.empty() && ch == 0x15) {
                    fields.pop_back();
                } else if (!fields.empty()) {
                    fields.back().in_result = true;
                    fields.back().link = field_link(fields.back().instruction);
                }
                continue;
            }
            if (is_hidden) {
                continue;
            }
            if (!fields.empty() && !fields.back().in_result) {
                fields.back().instruction += narrow(Text(1, ch));
                continue;
            }
            if (std::any_of(fields.begin(), fields.end(), [](const Field& f) { return !f.in_result; })) {
                continue;  // the result of a field inside of an instruction
            }
            if (ch >= U' ' && ch != 0xAD && ch != 0x7F) {
                const uint32_t sign = get(looks, Look::symbol);
                if (is_special && sign != 0 && ch == U'(') {
                    out += symbol(sign >> 16U, font_name(sign & 0xFFFFU));
                } else if (ch >= 0xF000 && ch <= 0xF0FF) {
                    out += symbol(ch, font_name(get(looks, Look::font, kNoPlace)));
                } else {
                    unicode::append_utf8(out, ch);
                }
            } else if (ch == U'\t' || ch == 0x0B) {
                out += ch == U'\t' ? '\t' : '\n';
            } else if (ch == 0x1E) {
                out += "\u2011";
            } else if (ch == 0x02 && is_special) {
                out += "[" + std::to_string(++notes_) + "]";
            } else if ((ch == 0x01 || ch == 0x08) && is_special) {
                lost_.insert(_s("pictures"));
            }
        }
        flush();
    }

    void add_paragraph(Builder& builder, const Spans& spans, const Paragraph& p, char32_t end) {
        const bool in_table = get(p.looks, Look::table) != 0 || get(p.looks, Look::depth) != 0;
        if (get(p.looks, Look::row) != 0 && (end == 7 || get(p.looks, Look::table) != 0)) {
            builder.end_row();
            return;
        }
        const uint32_t side = get(p.looks, Look::side);
        const Align align = side == 1 ? Align::center : side == 2 ? Align::right : Align::left;
        if (in_table) {
            builder.in_cell(spans, align);
            if (end == 7) {
                builder.end_cell();
            }
            return;
        }
        if (get(p.looks, Look::page) != 0) {
            builder.page();
        }
        const int outline =
            static_cast<int>(std::min(get(p.looks, Look::outline, kNoOutline), uint32_t{kNoOutline}));
        const int level = p.sti == 62            ? 1
                          : p.heading > 0        ? p.heading
                          : outline < kNoOutline ? outline + 1
                                                 : 0;  // 62: "Title"
        if (level > 0) {
            builder.heading(level, spans);
        } else if (add_item(builder, spans, p)) {
            // done
        } else if (p.sti == 48 || (p.sti >= 54 && p.sti <= 57)) {  // "List Bullet" and its kin
            builder.item(0, std::nullopt, spans);
        } else {
            builder.paragraph(spans, align, static_cast<int16_t>(get(p.looks, Look::left)));
        }
        if (end == 12) {
            builder.page();
        }
    }

    bool add_item(Builder& builder, const Spans& spans, const Paragraph& p) {
        const uint32_t n = get(p.looks, Look::list), depth = get(p.looks, Look::level);
        if (n == 0 || n > overrides_.size() || n >= 2047) {
            return false;
        }
        const auto list = lists_.find(overrides_[n - 1]);
        if (list == lists_.end() || list->second.levels.empty()) {
            return false;
        }
        const auto [kind, start] =
            list->second.levels[std::min(size_t{depth}, list->second.levels.size() - 1)];
        const int d = static_cast<int>(std::min(depth, 8U));
        const bool is_bullet = kind == 23 || kind == 255;
        builder.item(
            d, is_bullet ? std::nullopt : std::optional(builder.count(std::to_string(list->first), d, start)),
            spans);
        return true;
    }

    // ---------------------------------------------------------------- the rest of the text
    std::vector<Spans> read_notes(uint32_t first, uint32_t last, size_t fib) {
        std::vector<Spans> out;
        if (first >= last) {
            return out;
        }
        const ByteView plc = place_of(fib);
        std::vector<uint32_t> ends;
        for (size_t i = 0; i + 4 <= plc.size(); i += 4) {
            ends.push_back(u32(plc, i));
        }
        if (ends.size() < 3) {
            ends = {0, last - first};
        } else {
            ends.pop_back();
        }
        for (size_t i = 0; i + 1 < ends.size(); ++i) {
            Spans spans;
            for (const Block& b : blocks(first + ends[i], std::min(last, first + ends[i + 1]))) {
                if (!spans.empty() && !b.spans.empty()) {
                    spans.push_back({"\n", {}, ""});
                }
                spans.insert(spans.end(), b.spans.begin(), b.spans.end());
            }
            out.push_back(std::move(spans));
        }
        return out;
    }

    bool has_headers(uint32_t first, uint32_t last) {
        bool found = false;
        int fields = 0;  // a number of the page is not a text
        each_paragraph(first, last, [&](const Runs& runs, const Paragraph&, char32_t) {
            for (const auto& [text, looks] : runs) {
                for (const char32_t ch : text) {
                    fields = ch == 0x13 ? fields + 1 : ch == 0x15 ? std::max(0, fields - 1) : fields;
                    found = found || (fields == 0 && unicode::is_letter(ch));
                }
            }
        });
        return found;
    }

    Ole ole_;
    Bytes main_, table_;
    std::optional<Bytes> data_;
    bool old_ = false, wide_ = true;
    std::string page_;
    uint32_t sizes_[8] = {};  // text, notes, headers, macros, comments, end notes, boxes
    std::vector<Font> fonts_;
    std::vector<Style> styles_;
    std::map<uint32_t, List> lists_;
    std::vector<uint32_t> overrides_;
    std::vector<Run> letters_, paragraphs_;
    std::vector<Piece> pieces_;
    std::map<std::tuple<size_t, ByteView, ByteView>, Looks> known_;
    int notes_ = 0;
    std::set<std::string> lost_;
};

}  // namespace

Document read_doc(ByteView data) {
    return Reader(data).run();
}

Document read_wri(ByteView data) {
    const bool is_word2 = data.starts_with("\xDB\xA5") || data.starts_with("\x9B\xA5");
    const bool is_write = !is_word2 && u16(data, 96) != 0;  // only Write tells the count of its pages here
    const size_t first = is_word2 ? u32(data, 0x18) : 128, last = u32(data, is_word2 ? 0x1C : 14);
    const ByteView raw = part(data, first, last > first ? last - first : 0);
    if (!is_word2 && !is_write && raw.find("\r\n") == raw.npos) {
        throw FormatError(_s("The file is damaged or is not a document"));
    }
    std::string page = is_word2 ? codepages::of_language(u16(data, 6)) : is_write ? "cp1252" : "cp437";
    const auto high =
        std::count_if(raw.begin(), raw.end(), [](char c) { return static_cast<unsigned char>(c) >= 0xC0; });
    if (page == "cp1252" && static_cast<size_t>(high) > raw.size() / 4) {
        page = "cp1251";
    }
    Builder builder;
    std::string line;
    bool in_instruction = false;  // of a field
    for (const char c : codepages::decode(raw, page) + "\r") {
        if (c == '\r' || c == '\x07' || c == '\x0C') {
            builder.paragraph({{line, {}, ""}});
            line.clear();
            if (c == '\x0C') {
                builder.page();
            }
        } else if (c == '\x13') {
            in_instruction = true;
        } else if (c == '\x14' || c == '\x15') {
            in_instruction = false;
        } else if (!in_instruction && (static_cast<unsigned char>(c) >= 32 || c == '\t' || c == '\x0B')) {
            line += c == '\x0B' ? '\n' : c;
        }
    }
    Document out;
    out.blocks = builder.done();
    out.lost = {_s("fonts and colors")};
    return out;
}

}  // namespace dornix::documents
