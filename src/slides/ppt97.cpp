// Reads presentations of PowerPoint 97-2003: .ppt, .pps, .pot
#include <algorithm>
#include <array>
#include <functional>
#include <map>
#include <set>

#include "binary.h"
#include "deck.h"
#include "ole.h"
#include "picture.h"
#include "str.h"

namespace dornix {
namespace {

using namespace binary;
using markup::Align;
using markup::Block;
using markup::Blocks;
using markup::Marks;
using markup::Spans;

// Kinds of records
enum : uint16_t {
    kDocument = 0x03E8,
    kDocumentAtom = 0x03E9,
    kSlide = 0x03EE,
    kSlideAtom = 0x03EF,
    kNotes = 0x03F0,
    kSlidePlace = 0x03F3,
    kShowInfo = 0x03F9,
    kLinks = 0x0409,
    kPictureGroup = 0x040B,
    kDrawing = 0x040C,
    kHolder = 0x0BC3,
    kTextRef = 0x0F9E,
    kTextHeader = 0x0F9F,
    kTextWide = 0x0FA0,
    kTextStyle = 0x0FA1,
    kTextNarrow = 0x0FA8,
    kName = 0x0FBA,
    kLinkAtom = 0x0FD3,
    kLink = 0x0FD7,
    kLinkRange = 0x0FDF,
    kSlideList = 0x0FF0,
    kAction = 0x0FF2,
    kActionAtom = 0x0FF3,
    kUserEdit = 0x0FF5,
    kPictureStore = 0xF001,
    kDrawingBox = 0xF002,
    kShapeGroup = 0xF003,
    kShape = 0xF004,
    kPictureEntry = 0xF007,
    kShapeAtom = 0xF00A,
    kOptions = 0xF00B,
    kTextBox = 0xF00D,
    kInGroup = 0xF00F,
    kAnchor = 0xF010,
    kShapeData = 0xF011,
    kMoreOptions = 0xF122,
};
constexpr int kTitleText = 0, kCoverText = 6, kNotesText = 2;
constexpr size_t kMostCells = 20000;
constexpr int kMostNested = 40;

bool is_title(int kind) {
    return kind == kTitleText || kind == kCoverText;
}
bool is_body(int kind) {
    return kind == 1 || kind == 5 || kind == 7 || kind == 8;
}

struct Range {
    size_t begin = 0, end = 0;
    size_t size() const { return end - begin; }
};
struct Record {
    uint16_t kind;
    int instance;
    Range in;
};

class Reader {
  public:
    explicit Reader(ByteView file) {
        const Ole ole{Bytes(file)};
        data_ = ole.read("powerpoint document").value_or("");
        pictures_ = ole.read("pictures").value_or("");
        const Bytes user = ole.read("current user").value_or("");
        const auto top = read_places(user.size() >= 20 ? u32(user, 16) : 0);
        auto found = top ? object(*top, kDocument) : std::nullopt;
        if (!found) {
            each({0, data_.size()}, [&](const Record& r) {
                if (!found && r.kind == kDocument) {
                    found = r.in;
                }
            });
        }
        if (!found) {
            throw FormatError(_s("The file is damaged or is not a presentation"));
        }
        document_ = *found;
        if (const auto size = find(kDocumentAtom, document_); size && size->in.size() >= 8) {
            width_ = std::max<double>(1, u32(data_, size->in.begin));
        }
        read_links();
        read_pictures();
        read_slides();
    }

    Presentation out;

  private:
    // ---------------------------------------------------------------- records
    void each(Range range, const std::function<void(const Record&)>& action) const {
        range.end = std::min(range.end, data_.size());
        for (size_t i = range.begin; i + 8 <= range.end;) {
            const uint16_t head = u16(data_, i);
            const size_t end = std::min(i + 8 + u32(data_, i + 4), range.end);
            action({u16(data_, i + 2), head >> 4, {i + 8, end}});
            i = end;
        }
    }
    // The first record of a kind. inside: also in the containers of this kind
    std::optional<Record> find(uint16_t kind, Range range, uint16_t inside = 0) const {
        range.end = std::min(range.end, data_.size());
        for (size_t i = range.begin; i + 8 <= range.end;) {
            const Record r{u16(data_, i + 2),
                           u16(data_, i) >> 4,
                           {i + 8, std::min(i + 8 + u32(data_, i + 4), range.end)}};
            if (r.kind == kind) {
                return r;
            }
            if (inside != 0 && r.kind == inside) {
                if (const auto deeper = find(kind, r.in)) {
                    return deeper;
                }
            }
            i = r.in.end;
        }
        return std::nullopt;
    }

    std::optional<Range> object(uint32_t number, uint16_t kind) const {
        const auto at = places_.find(number);
        if (at == places_.end() || size_t{at->second} + 8 > data_.size() ||
            u16(data_, at->second + 2) != kind) {
            return std::nullopt;
        }
        const size_t begin = size_t{at->second} + 8;
        return Range{begin, std::min(begin + u32(data_, at->second + 4), data_.size())};
    }

    // Every time the file is saved, a new table says where the objects are now. Returns the number of
    // the document.
    std::optional<uint32_t> read_places(size_t at) {
        const auto is_edit = [&](size_t i) {
            return i > 0 && i + 36 <= data_.size() && u16(data_, i + 2) == kUserEdit;
        };
        if (!is_edit(at)) {  // look for the last one
            at = 0;
            for (const char* sign : {"\xF5\x0F\x1C\0\0\0", "\xF5\x0F\x20\0\0\0"}) {
                const size_t found = data_.rfind(ByteView(sign, 6));
                at = found == data_.npos || found < 2 ? at : std::max(at, found - 2);
            }
        }
        std::optional<uint32_t> document;
        std::set<size_t> seen;
        while (is_edit(at) && seen.insert(at).second) {
            const size_t before = u32(data_, at + 16), table = u32(data_, at + 20);
            document = document.value_or(u32(data_, at + 24));
            const uint16_t kind = u16(data_, table + 2);
            if (table + 8 <= data_.size() && (kind == 0x1772 || kind == 0x1771)) {
                size_t i = table + 8;
                const size_t end = std::min(data_.size(), table + 8 + u32(data_, table + 4));
                while (i + 4 <= end) {
                    const uint32_t v = u32(data_, i);
                    i += 4;
                    for (uint32_t k = 0; k < v >> 20 && i + 4 <= end; ++k, i += 4) {
                        places_.emplace((v & 0xFFFFF) + k, u32(data_, i));
                    }
                }
            }
            at = before;
        }
        return document;
    }

    std::string wide_text(Range r) const {
        std::u16string units;
        for (size_t i = r.begin; i + 1 < r.end; i += 2) {
            units += static_cast<char16_t>(u16(data_, i));
        }
        return narrow(from_units(units));
    }
    static Text from_units(const std::u16string& units) {
        Text text;
        for (size_t i = 0; i < units.size(); ++i) {
            const char32_t c = units[i];
            if (c >= 0xD800 && c < 0xDC00 && i + 1 < units.size() && units[i + 1] >= 0xDC00 &&
                units[i + 1] < 0xE000) {
                text += static_cast<char32_t>(0x10000 + ((c - 0xD800) << 10) + (units[++i] - 0xDC00U));
            } else {
                text += c >= 0xD800 && c < 0xE000 ? U'\uFFFD' : c;
            }
        }
        return text;
    }

    void read_links() {
        const auto box = find(kLinks, document_);
        if (!box) {
            return;
        }
        each(box->in, [&](const Record& r) {
            if (r.kind != kLink) {
                return;
            }
            std::optional<uint32_t> number;
            std::string address;
            each(r.in, [&](const Record& part) {
                if (part.kind == kLinkAtom && part.in.size() >= 4) {
                    number = u32(data_, part.in.begin);
                } else if (part.kind == kName && part.instance == 1) {
                    address = wide_text(part.in);
                }
            });
            for (const char* scheme : {"http:", "https:", "mailto:", "ftp:"}) {
                if (number && address.starts_with(scheme)) {
                    links_[*number] = address;
                }
            }
        });
    }

    // ---------------------------------------------------------------- pictures
    void read_pictures() {
        const auto group = find(kPictureGroup, document_);
        const auto store = group ? find(kPictureStore, group->in, 0xF000) : std::nullopt;
        if (store) {
            each(store->in, [&](const Record& r) {
                stored_.push_back(r.kind == kPictureEntry && r.in.size() >= 36
                                      ? std::optional(u32(data_, r.in.begin + 28))
                                      : std::nullopt);
            });
        }
    }

    // The name of a picture in the presentation, or nothing if its kind cannot be used
    std::string picture(uint32_t number) {
        if (number < 1 || number > stored_.size() || !stored_[number - 1]) {
            return "";
        }
        const size_t at = *stored_[number - 1];
        const uint16_t kind = u16(pictures_, at + 2);
        const bool jpeg = kind == 0xF01D || kind == 0xF02A;
        if (!jpeg && kind != 0xF01E) {
            return "";
        }
        const size_t skip = (u16(pictures_, at) >> 4 & 1) != 0 ? 33 : 17;
        const Bytes body(part(part(pictures_, at + 8, u32(pictures_, at + 4)), skip));
        if (!pictures::size_of(body)) {
            return "";
        }
        const std::string name = "picture" + std::to_string(number) + (jpeg ? ".jpg" : ".png");
        out.media[name] = body;
        return name;
    }

    // ---------------------------------------------------------------- texts
    struct TextPart {
        int kind = 4;
        Text letters;  // as many as there are units in the file, so the numbers of places fit
        std::optional<Range> style;
        struct Address {
            size_t begin, end;
            std::string link;
        };
        std::vector<Address> links;
    };

    void read_texts(Range range, std::vector<TextPart>& texts) const {
        std::string link;
        const size_t first = texts.size();
        each(range, [&](const Record& r) {
            if (r.kind == kTextHeader) {
                texts.push_back(
                    {r.in.size() >= 4 ? static_cast<int>(u32(data_, r.in.begin)) : 4, {}, std::nullopt, {}});
                return;
            }
            if (texts.size() == first) {
                return;
            }
            TextPart& text = texts.back();
            if (r.kind == kTextWide) {
                text.letters.clear();
                for (size_t i = r.in.begin; i + 1 < r.in.end; i += 2) {
                    text.letters += u16(data_, i);
                }
            } else if (r.kind == kTextNarrow) {
                text.letters.clear();
                for (size_t i = r.in.begin; i < r.in.end; ++i) {
                    text.letters += u8(data_, i);
                }
            } else if (r.kind == kTextStyle) {
                text.style = r.in;
            } else if (r.kind == kAction) {
                const auto atom = find(kActionAtom, r.in);
                const auto known =
                    atom && atom->in.size() >= 8 ? links_.find(u32(data_, atom->in.begin + 4)) : links_.end();
                link = known == links_.end() ? "" : known->second;
            } else if (r.kind == kLinkRange && r.in.size() >= 8) {
                if (!link.empty()) {
                    text.links.push_back({u32(data_, r.in.begin), u32(data_, r.in.begin + 4), link});
                }
                link.clear();
            }
        });
    }

    struct ParagraphLook {
        size_t count;
        int level = 0;
        std::optional<bool> point;
        Align align = Align::left;
    };
    struct LetterLook {
        size_t count;
        Marks marks;
    };
    void read_looks(const TextPart& text, std::vector<ParagraphLook>& paragraphs,
                    std::vector<LetterLook>& letters) const {
        if (!text.style) {
            return;
        }
        size_t i = text.style->begin;
        const size_t end = text.style->end, total = text.letters.size() + 1;
        for (size_t n = 0; n < total && i + 10 <= end;) {
            ParagraphLook look{u32(data_, i), std::min<int>(u16(data_, i + 4), 4), std::nullopt};
            const uint32_t mask = u32(data_, i + 6);
            const auto has = [&](int bit) { return (mask >> bit & 1) != 0; };
            i += 10;
            if ((mask & 0xF) != 0) {
                if (has(0) && i + 2 <= end) {
                    look.point = (u16(data_, i) & 1) != 0;
                }
                i += 2;
            }
            static constexpr std::pair<int, int> kSizes[] = {
                {7, 2}, {4, 2}, {6, 2}, {5, 4}, {11, 2}, {12, 2}, {13, 2}, {14, 2}, {8, 2}, {10, 2}, {15, 2}};
            for (const auto& [bit, size] : kSizes) {
                if (!has(bit)) {
                    continue;
                }
                if (bit == 11 && i + 2 <= end) {
                    const int align = u16(data_, i);
                    look.align = align == 1 ? Align::center : align == 2 ? Align::right : Align::left;
                }
                i += static_cast<size_t>(size);
            }
            if (has(20) && i + 2 <= end) {
                i += 2 + size_t{4} * u16(data_, i);
            }
            i += 2 * (static_cast<size_t>(has(16)) + static_cast<size_t>((mask & 0xE0000) != 0) +
                      static_cast<size_t>(has(21)));
            paragraphs.push_back(look);
            n += std::max<size_t>(1, look.count);
        }
        for (size_t n = 0; n < total && i + 8 <= end;) {
            LetterLook look{u32(data_, i), {}};
            const uint32_t mask = u32(data_, i + 4);
            i += 8;
            if ((mask & 0xFFFF) != 0) {
                const uint32_t flags = i + 2 <= end ? u16(data_, i) & mask : 0;
                look.marks.bold = (flags & 1) != 0;
                look.marks.italic = (flags & 2) != 0;
                look.marks.underline = (flags & 4) != 0;
                i += 2;
            }
            static constexpr std::pair<int, int> kSizes[] = {{16, 2}, {21, 2}, {22, 2}, {23, 2},
                                                             {17, 2}, {18, 4}, {19, 2}};
            for (const auto& [bit, size] : kSizes) {
                i += (mask >> bit & 1) != 0 ? static_cast<size_t>(size) : 0;
            }
            letters.push_back(look);
            n += std::max<size_t>(1, look.count);
        }
    }

    Blocks blocks_of(const TextPart& text, bool no_points = false) const {
        std::vector<ParagraphLook> paragraphs;
        std::vector<LetterLook> letters;
        read_looks(text, paragraphs, letters);
        const size_t size = text.letters.size();
        std::vector<Marks> marks;
        std::vector<const ParagraphLook*> own;
        for (const LetterLook& look : letters) {
            marks.resize(std::min(size + 1, marks.size() + std::min(look.count, size + 1)), look.marks);
        }
        for (const ParagraphLook& look : paragraphs) {
            own.resize(std::min(size + 1, own.size() + std::min(look.count, size + 1)), &look);
        }
        std::vector<const std::string*> address(size, nullptr);
        for (const auto& [begin, end, link] : text.links) {
            for (size_t i = begin; i < std::min(end, size); ++i) {
                address[i] = &link;
            }
        }
        Blocks blocks;
        for (size_t from = 0; from <= size;) {
            const size_t end = std::min(text.letters.find(U'\r', from), size);
            Spans spans;
            for (size_t i = from; i < end; ++i) {
                char32_t c = text.letters[i];
                if (c >= 0xD800 && c < 0xDC00 && i + 1 < end && text.letters[i + 1] >= 0xDC00 &&
                    text.letters[i + 1] < 0xE000) {
                    c = 0x10000 + ((c - 0xD800) << 10) + (text.letters[++i] - 0xDC00);
                }
                c = c == 0x0B ? U'\n' : c >= 0xD800 && c < 0xE000 ? U'\uFFFD' : c;
                if (c < 0x20 && c != U'\t' && c != U'\n') {
                    continue;
                }
                Marks look = i < marks.size() ? marks[i] : Marks();
                const std::string link = address[i] == nullptr ? "" : *address[i];
                look.underline = look.underline && link.empty();
                if (spans.empty() || spans.back().marks != look || spans.back().link != link) {
                    spans.push_back({"", look, link});
                }
                spans.back().text += narrow(Text(1, c));
            }
            if (!markup::is_blank(spans)) {
                const ParagraphLook look = from < own.size() ? *own[from] : ParagraphLook{0, 0, std::nullopt};
                const bool point = look.point.value_or(is_body(text.kind) && !no_points);
                blocks.push_back(point ? Block::of_item(look.level, std::nullopt, spans)
                                       : Block::of_text(spans, look.align));
            }
            from = end + 1;
        }
        markup::tidy_depths(blocks);
        return blocks;
    }

    std::string title_of(const TextPart& text) const {
        std::string all;
        for (const Block& b : blocks_of(text)) {
            all += (all.empty() ? "" : " ") + markup::plain(b.spans);
        }
        return title_text({{all, {}, ""}});
    }

    // ---------------------------------------------------------------- shapes
    struct Found {
        std::vector<Placed> parts;
        std::set<size_t> used;  // texts of the outline
        std::optional<std::string> title;
        bool cover = false;
    };
    struct Point {
        double x, y;
    };

    std::optional<Point> place(Range shape) const {
        const auto at = find(kAnchor, shape);
        if (at && at->in.size() >= 16) {
            return Point{static_cast<double>(s32(data_, at->in.begin + 4)),
                         static_cast<double>(s32(data_, at->in.begin))};
        }
        if (at && at->in.size() >= 8) {
            return Point{static_cast<double>(s16(data_, at->in.begin + 2)),
                         static_cast<double>(s16(data_, at->in.begin))};
        }
        return std::nullopt;
    }

    void shapes(Range range, const std::vector<TextPart>& outline, Found& found,
                std::optional<Point> group = std::nullopt, int depth = 0) {
        if (depth > kMostNested) {
            return;
        }
        each(range, [&](const Record& r) {
            if (r.kind == kShapeGroup) {
                const auto first = find(kShape, r.in);
                const auto here = first ? place(first->in) : std::nullopt;
                const auto options = first ? find(kMoreOptions, first->in) : std::nullopt;
                if (options && option(*options, 0x39F)) {
                    table(r.in, found, here ? here : group);
                } else {
                    shapes(r.in, outline, found, here ? here : group, depth + 1);
                }
            } else if (r.kind == kShape) {
                shape(r.in, outline, found, group);
            } else if (r.kind == kDrawingBox || r.kind == kDrawing) {
                shapes(r.in, outline, found, group, depth + 1);
            }
        });
    }

    std::optional<uint32_t> option(const Record& options, int number) const {
        const size_t end =
            std::min(options.in.end, options.in.begin + 6 * static_cast<size_t>(options.instance));
        for (size_t i = options.in.begin; i + 6 <= end; i += 6) {
            if ((u16(data_, i) & 0x3FFF) == number) {
                return u32(data_, i + 2);
            }
        }
        return std::nullopt;
    }

    void shape(Range range, const std::vector<TextPart>& outline, Found& found, std::optional<Point> group) {
        const auto about = find(kShapeAtom, range);
        constexpr uint32_t kNotShown = 0x40D;  // a group, deleted, a background
        if (about && about->in.size() >= 8 && (u32(data_, about->in.begin + 4) & kNotShown) != 0) {
            return;
        }
        const auto own = place(range);
        const Point at = own ? *own : group.value_or(Point{0, 0});
        const auto data = find(kShapeData, range);
        const auto atom = data ? find(kHolder, data->in) : std::nullopt;
        const int holder = atom && atom->in.size() >= 5 ? u8(data_, atom->in.begin + 4) : 0;
        if (holder >= 7 && holder <= 10) {  // the date, the number, the footer
            return;
        }
        std::vector<TextPart> texts;
        if (const auto box = find(kTextBox, range)) {
            const auto ref = find(kTextRef, box->in);
            if (ref && ref->in.size() >= 4) {
                const size_t n = u32(data_, ref->in.begin);
                if (n < outline.size()) {
                    texts.push_back(outline[n]);
                    found.used.insert(n);
                }
            } else {
                read_texts(box->in, texts);
            }
        }
        for (const TextPart& text : texts) {
            if (is_title(text.kind) && !found.title) {
                found.title = title_of(text);
                found.cover = text.kind == kCoverText;
            } else if (const Blocks blocks = blocks_of(text, holder == 4 || holder == 16); !blocks.empty()) {
                found.parts.push_back({at.x, at.y, slide_text(blocks)});
            }
        }
        const auto options = texts.empty() ? find(kOptions, range) : std::nullopt;
        if (const auto number = options ? option(*options, 260) : std::nullopt) {
            if (const std::string name = picture(*number); !name.empty()) {
                found.parts.push_back({at.x, at.y, "![](" + name + ")"});
            }
        }
    }

    void table(Range range, Found& found, std::optional<Point> at) const {
        struct Cell {
            int32_t x, y;
            Spans spans;
            Align align;
        };
        std::vector<Cell> cells;
        std::vector<int32_t> rows, columns;
        each(range, [&](const Record& r) {
            const auto anchor = r.kind == kShape ? find(kInGroup, r.in) : std::nullopt;
            const auto box = r.kind == kShape ? find(kTextBox, r.in) : std::nullopt;
            if (!anchor || !box || anchor->in.size() < 16) {
                return;
            }
            Cell cell{s32(data_, anchor->in.begin), s32(data_, anchor->in.begin + 4), {}, Align::left};
            std::vector<TextPart> texts;
            read_texts(box->in, texts);
            for (const TextPart& text : texts) {
                for (const Block& b : blocks_of(text)) {
                    if (!cell.spans.empty()) {
                        cell.spans.push_back({"\n", {}, ""});
                    }
                    cell.spans.insert(cell.spans.end(), b.spans.begin(), b.spans.end());
                    cell.align = b.align;
                }
            }
            rows.push_back(cell.y);
            columns.push_back(cell.x);
            cells.push_back(std::move(cell));
        });
        for (auto* all : {&rows, &columns}) {
            std::sort(all->begin(), all->end());
            all->erase(std::unique(all->begin(), all->end()), all->end());
        }
        if (rows.empty() || rows.size() * columns.size() > kMostCells) {
            return;
        }
        std::vector<std::vector<Spans>> grid(rows.size(), std::vector<Spans>(columns.size()));
        std::vector<Align> aligns(columns.size(), Align::left);
        bool any = false;
        for (Cell& cell : cells) {
            const auto r =
                static_cast<size_t>(std::lower_bound(rows.begin(), rows.end(), cell.y) - rows.begin());
            const auto c = static_cast<size_t>(std::lower_bound(columns.begin(), columns.end(), cell.x) -
                                               columns.begin());
            for (markup::Span& s : cell.spans) {
                s.marks.bold = s.marks.bold && r > 0;
            }
            any = any || !cell.spans.empty();
            grid[r][c] = std::move(cell.spans);
            aligns[c] = cell.align == Align::left ? aligns[c] : cell.align;
        }
        if (any) {
            const Point where = at.value_or(Point{0, 0});
            found.parts.push_back(
                {where.x, where.y, markup::show({Block::of_table(std::move(grid), std::move(aligns))})});
        }
    }

    // ---------------------------------------------------------------- slides
    struct Listed {
        uint32_t object, number;
        std::vector<TextPart> outline;
    };
    std::vector<Listed> listed(int which) const {
        std::vector<Listed> all;
        std::optional<Record> list;
        each(document_, [&](const Record& r) {
            if (r.kind == kSlideList && r.instance == which) {
                list = r;
            }
        });
        if (!list) {
            return all;
        }
        size_t start = 0;
        const auto finish = [&](size_t end) {
            if (!all.empty()) {
                read_texts({start, end}, all.back().outline);
            }
        };
        each(list->in, [&](const Record& r) {
            if (r.kind == kSlidePlace && r.in.size() >= 16) {
                finish(r.in.begin - 8);
                all.push_back({u32(data_, r.in.begin), u32(data_, r.in.begin + 12), {}});
                start = r.in.end;
            }
        });
        finish(list->in.end);
        return all;
    }

    void read_slides() {
        for (const Listed& note : listed(2)) {
            notes_[note.number] = note.object;
        }
        const std::vector<Listed> all = listed(0);
        for (const Listed& one : all) {
            if (const auto where = object(one.object, kSlide)) {
                slide(*where, one.outline);
            }
        }
        if (all.empty() && places_.empty()) {
            each({0, data_.size()}, [&](const Record& r) {
                if (r.kind == kSlide) {
                    slide(r.in, {});
                }
            });
        }
    }

    void slide(Range where, const std::vector<TextPart>& outline) {
        Found found;
        int64_t geometry = -1;
        uint32_t note = 0;
        if (const auto about = find(kSlideAtom, where); about && about->in.size() >= 20) {
            geometry = u32(data_, about->in.begin);
            note = u32(data_, about->in.begin + 16);
        }
        shapes(where, outline, found);
        for (size_t n = 0; n < outline.size(); ++n) {  // texts that no shape shows
            const TextPart& text = outline[n];
            if (found.used.contains(n) || str::is_blank(narrow(text.letters))) {
                continue;
            }
            if (is_title(text.kind) && !found.title) {
                found.title = title_of(text);
                found.cover = text.kind == kCoverText;
            } else if (const Blocks blocks = blocks_of(text); !blocks.empty()) {
                found.parts.push_back({0, 0, slide_text(blocks)});
            }
        }
        Slide s;
        s.cover = found.title && (found.cover || geometry == 0);
        s.title = found.title ? *found.title : title_from(found.parts);
        s.body = arrange(found.parts, {.width = width_,
                                       .near = width_ / 13,
                                       .cover = s.cover,
                                       .two_columns = geometry == 8 || geometry == 9 || geometry == 13});
        const auto info = find(kShowInfo, where);
        s.hidden = info && info->in.size() >= 12 && (u16(data_, info->in.begin + 10) & 4) != 0;
        if (const auto known = notes_.find(note); known != notes_.end()) {
            if (const auto page = object(known->second, kNotes)) {
                std::vector<std::string> texts;
                read_notes(*page, texts, 0);
                s.notes = str::trim(str::join(texts, "\n"), "\n");
            }
        }
        out.slides.push_back(std::move(s));
    }

    void read_notes(Range range, std::vector<std::string>& all, int depth) const {
        each(range, [&](const Record& r) {
            if (r.kind == kTextBox) {
                std::vector<TextPart> texts;
                read_texts(r.in, texts);
                for (const TextPart& text : texts) {
                    if (text.kind != kNotesText) {
                        continue;
                    }
                    std::vector<std::string> lines;
                    for (const Block& b : blocks_of(text, true)) {
                        lines.push_back(markup::plain(b.spans));
                    }
                    if (!lines.empty()) {
                        all.push_back(str::join(lines, "\n"));
                    }
                }
            } else if (depth < kMostNested &&
                       (r.kind == kDrawing || (r.kind >= kDrawingBox && r.kind <= kShape))) {
                read_notes(r.in, all, depth + 1);
            }
        });
    }

    Bytes data_, pictures_;
    std::map<uint32_t, uint32_t> places_;  // number of an object: where it is
    std::map<uint32_t, uint32_t> notes_;   // number of the notes: number of the object
    std::map<uint32_t, std::string> links_;
    std::vector<std::optional<uint32_t>> stored_;  // where the pictures are in their stream
    Range document_;
    double width_ = 5760;
};

}  // namespace

Presentation read_ppt(ByteView data) {
    return std::move(Reader(data).out);
}

}  // namespace dornix
