#include "slide_view.h"

#include <algorithm>
#include <cmath>

#include "forms.h"
#include "str.h"
#include "textutil.h"

namespace dornix {
namespace {

using markup::Align;
using markup::Block;
using markup::Marks;
using markup::Spans;

constexpr int kWidestPicture = 72, kHighestPicture = 22, kLowestPicture = 5;
constexpr int kStored = 240;   // dots of a side, enough for every screen
constexpr int kNarrowest = 3;  // column of a table

// "one two" -> "one", " ", "two"
std::vector<Text> words_of(const Text& text) {
    std::vector<Text> out;
    bool in_word = false;
    for (const char32_t ch : text) {
        if (ch == U' ' || ch == U'\t') {
            out.emplace_back(ch == U'\t' ? U"    " : U" ");
            in_word = false;
            continue;
        }
        if (!in_word) {
            out.emplace_back();
        }
        out.back() += ch;
        in_word = true;
    }
    return out;
}

int columns(TextView text) {
    return static_cast<int>(textutil::display_width(text));
}

// The longest beginning that is not wider, at least one character
size_t fitting(const Text& text, int width) {
    size_t n = 1;
    while (n < text.size() && columns(TextView(text).substr(0, n + 1)) <= width) {
        ++n;
    }
    return n;
}

}  // namespace

uint32_t blend(uint32_t a, uint32_t b, int percent) {
    uint32_t out = 0;
    for (const unsigned shift : {16U, 8U, 0U}) {
        const auto part = [&](uint32_t c) { return static_cast<int>(c >> shift & 255U); };
        out |= static_cast<uint32_t>((part(a) * percent + part(b) * (100 - percent)) / 100) << shift;
    }
    return out;
}

// ==================================================================== lines
int SlideView::width_of(const Line& line) {
    int out = 0;
    for (const Piece& p : line) {
        out += str::width(p.text);
    }
    return out;
}

std::vector<SlideView::Line> SlideView::wrap(const Spans& spans, int width) {
    width = std::max(1, width);
    std::vector<Line> out(1);
    int used = 0;
    const auto next = [&] {
        while (!out.back().empty() && str::is_blank(out.back().back().text)) {
            out.back().pop_back();
        }
        out.emplace_back();
        used = 0;
    };
    for (const markup::Span& span : spans) {
        bool first = true;
        for (const Text& part : textutil::split_lines(wide(span.text))) {
            if (!first) {
                next();
            }
            first = false;
            for (Text word : words_of(part)) {
                const bool space = word[0] == U' ';
                int w = columns(word);
                if (used + w > width && used > 0 && !space) {
                    next();
                }
                while (w > width) {  // a word longer than the line
                    const size_t n = fitting(word, width);
                    out.back().push_back(
                        {narrow(TextView(word).substr(0, n)), span.marks, Piece::usual, !span.link.empty()});
                    word.erase(0, n);
                    w = columns(word);
                    if (!word.empty()) {
                        next();
                    }
                }
                if (!word.empty() && (used > 0 || !space)) {
                    out.back().push_back({narrow(word), span.marks, Piece::usual, !span.link.empty()});
                    used += w;
                }
            }
        }
    }
    next();
    out.pop_back();
    return out;
}

void SlideView::add_text(const Chunk& chunk, int width, bool loose, bool center, std::vector<Row>& out) {
    std::optional<Block::Kind> before;
    for (const Block& b : chunk.blocks) {
        if ((loose || before != b.kind || b.kind == Block::heading) && !out.empty()) {
            out.emplace_back();
        }
        before = b.kind;
        if (b.kind == Block::item) {
            static constexpr const char* kPoints[] = {"•", "–", "▪"};
            const std::string mark = str::repeat("   ", b.level) +
                                     (b.number ? std::to_string(*b.number) + "." : kPoints[b.level % 3]) +
                                     " ";
            const int indent = str::width(mark);
            bool first = true;
            for (Line& line : wrap(b.spans, width - indent)) {
                line.insert(
                    line.begin(),
                    {first ? mark : std::string(static_cast<size_t>(indent), ' '), {}, Piece::accent});
                out.push_back({std::move(line)});
                first = false;
            }
        } else if (b.kind == Block::heading) {
            for (Line& line : wrap(b.spans, width)) {
                for (Piece& p : line) {
                    p.kind = Piece::accent;
                    p.marks.bold = true;
                }
                out.push_back({std::move(line)});
            }
        } else if (b.kind == Block::quote) {
            for (Line& line : wrap(b.spans, width - 2)) {
                for (Piece& p : line) {
                    p.marks.italic = true;
                }
                line.insert(line.begin(), {"▌ ", {}, Piece::accent});
                out.push_back({std::move(line)});
            }
        } else {
            for (Line& line : wrap(b.spans, width)) {
                const int room = width - width_of(line);
                const int left = b.align == Align::right              ? room
                                 : center || b.align == Align::center ? room / 2
                                                                      : 0;
                if (left > 0) {
                    line.insert(line.begin(), {std::string(static_cast<size_t>(left), ' ')});
                }
                out.push_back({std::move(line)});
            }
        }
    }
}

void SlideView::add_table(const Block& table, int width, std::vector<Row>& out) {
    const size_t count = table.columns.size();
    std::vector<int> widths(count, kNarrowest);
    int total = 3 * static_cast<int>(count) + 1;
    for (size_t c = 0; c < count; ++c) {
        for (const auto& row : table.rows) {
            for (const std::string& line : str::split(markup::plain(row[c]), '\n')) {
                widths[c] = std::max(widths[c], str::width(line));
            }
        }
        total += widths[c];
    }
    for (; total > width; --total) {
        const auto widest = std::max_element(widths.begin(), widths.end());
        if (*widest <= kNarrowest) {
            break;
        }
        --*widest;
    }
    const auto rule = [&](const char* left, const char* middle, const char* right) {
        std::string line = left;
        for (size_t c = 0; c < count; ++c) {
            line += str::repeat("─", widths[c] + 2) + (c + 1 < count ? middle : right);
        }
        out.push_back({{{line, {}, Piece::frame}}});
    };
    rule("┌", "┬", "┐");
    for (size_t r = 0; r < table.rows.size(); ++r) {
        std::vector<std::vector<Line>> cells;
        size_t height = 1;
        for (size_t c = 0; c < count; ++c) {
            cells.push_back(wrap(table.rows[r][c], widths[c]));
            height = std::max(height, cells.back().size());
        }
        for (size_t k = 0; k < height; ++k) {
            Line line;
            for (size_t c = 0; c < count; ++c) {
                Line text = k < cells[c].size() ? cells[c][k] : Line();
                const int room = widths[c] - width_of(text);
                const int left = table.columns[c] == Align::right    ? room
                                 : table.columns[c] == Align::center ? room / 2
                                                                     : 0;
                line.push_back({"│", {}, Piece::frame});
                line.push_back({std::string(static_cast<size_t>(std::max(0, left) + 1), ' ')});
                for (Piece& p : text) {
                    p.kind = r == 0 ? Piece::accent : p.kind;
                    p.marks.bold = p.marks.bold || r == 0;
                    line.push_back(std::move(p));
                }
                line.push_back({std::string(static_cast<size_t>(std::max(0, room - left) + 1), ' ')});
            }
            line.push_back({"│", {}, Piece::frame});
            out.push_back({std::move(line)});
        }
        if (r == 0 && table.rows.size() > 1) {
            rule("├", "┼", "┤");
        }
    }
    rule("└", "┴", "┘");
}

const SlideView::Stored& SlideView::stored(const Deck& deck, const std::string& name) {
    const auto inside = deck.media.find(name);
    const std::pair key(&deck, name);
    if (const auto known = pictures_.find(key);
        known != pictures_.end() &&
        (inside == deck.media.end() || inside->second.size() == known->second.size)) {
        return known->second;
    }
    Stored& out = pictures_[key];
    const Bytes data = deck.picture(name);
    const auto size = pictures::size_of(data);
    out = {data.size(), std::nullopt, size ? size->width : 0, size ? size->height : 0};
    if (auto image = size ? pictures::read(data) : std::nullopt) {
        const int most = std::max(image->width, image->height);
        if (most > kStored) {
            image = pictures::scaled(*image, std::max(1, image->width * kStored / most),
                                     std::max(1, image->height * kStored / most));
        }
        out.image = std::move(image);
    }
    return out;
}

void SlideView::add_picture(const Deck& deck, const Chunk& chunk, int width, std::vector<Row>& out) {
    const Stored& picture = stored(deck, chunk.name);
    if (picture.image && ui_.palette().depth() != ColorDepth::mono) {
        int w = std::clamp(picture.width, 1, std::min(std::max(1, width), kWidestPicture));
        int h = std::max(
            1, static_cast<int>(std::lround(static_cast<double>(w) * picture.height / picture.width / 2)));
        if (h > highest_) {
            w = std::max(1, w * highest_ / h);
            h = highest_;
        }
        shown_highest_ = std::max(shown_highest_, h);
        const pictures::Image dots = pictures::scaled(*picture.image, w, h * 2);
        for (int y = 0; y < h; ++y) {
            Row row;
            for (int x = 0; x < w; ++x) {
                row.dots.emplace_back(dots.at(x, 2 * y), dots.at(x, 2 * y + 1));
            }
            out.push_back(std::move(row));
        }
        return;
    }
    const std::string name = chunk.alt.empty() ? chunk.name.substr(chunk.name.rfind('/') + 1) : chunk.alt;
    const std::string text =
        str::clip(" " + (picture.size > 0 ? name : str::say("%s - no such picture", name)) + " ",
                  std::max(4, width - 2));
    const std::string line = str::repeat("─", str::width(text));
    out.push_back({{{"┌" + line + "┐", {}, Piece::frame}}});
    out.push_back({{{"│", {}, Piece::frame}, {text, {.italic = true}}, {"│", {}, Piece::frame}}});
    out.push_back({{{"└" + line + "┘", {}, Piece::frame}}});
}

std::vector<SlideView::Row> SlideView::lay_out(const Deck& deck, const std::string& body, int width,
                                               bool loose, bool center) {
    std::vector<Row> out;
    for (const Chunk& chunk : chunks(body)) {
        if (chunk.kind == Chunk::text) {
            add_text(chunk, width, loose, center, out);
            continue;
        }
        if (!out.empty()) {
            out.emplace_back();
        }
        if (chunk.kind == Chunk::table) {
            add_table(chunk.blocks[0], width, out);
        } else if (chunk.kind == Chunk::picture) {
            add_picture(deck, chunk, width, out);
        } else {
            int widest = 0;
            std::vector<std::string> lines;
            for (const std::string& line : chunk.blocks[0].lines) {
                lines.push_back(" " + str::replace(line, "\t", "    ") + " ");
                widest = std::max(widest, str::width(lines.back()));
            }
            for (const std::string& line : lines) {
                const int w = std::min(width, widest);
                out.push_back({{{str::pad(str::clip(line, w), w), {.code = true}}}});
            }
        }
    }
    return out;
}

// ==================================================================== drawing
Style SlideView::look(const Piece& piece) const {
    const DeckTheme& t = *theme_;
    const Marks& m = piece.marks;
    uint32_t color = piece.kind == Piece::accent || piece.link ? t.accent
                     : piece.kind == Piece::frame              ? blend(t.text, t.background, 45)
                                                               : t.text;
    color = m.italic && color == t.text ? blend(t.text, t.title, 45)
                                        : color;  // terminals seldom have sloping letters
    color = m.strike ? blend(color, t.background, 50) : color;
    Style style = m.code ? rgb_style(ui_.palette(), color, blend(t.text, t.background, 14)) : ink(color);
    style.bold = m.bold;
    style.underline = m.underline || piece.link;
    return style;
}

void SlideView::draw_row(const Row& row, int y, int x, int width) {
    for (const auto& [upper, lower] : row.dots) {
        if (width-- <= 0) {
            return;
        }
        const auto color = [&](const pictures::Dot& dot) {
            return dot.opaque ? dot.rgb() : theme_->background;
        };
        ui_.screen().put(y, x++, U"▀", dots_style(ui_.palette(), color(upper), color(lower)));
    }
    for (const Piece& piece : row.line) {
        if (width <= 0) {
            return;
        }
        const int used = put(ui_, y, x, piece.text, look(piece), width);
        x += used;
        width -= used;
    }
}

int SlideView::draw(const Deck& deck, const Slide& slide, const Ui::Box& box, bool small, int top) {
    theme_ = &deck_theme(deck.theme);
    for (int i = 0; i < box.height; ++i) {
        ui_.screen().fill(box.row + i, box.col, box.width, ink(theme_->text));
    }
    const int side =
        small ? std::clamp(box.width / 12, 1, 12) : std::max({2, (box.width - 110) / 2, box.width / 12});
    const int width = std::max(1, box.width - 2 * side), left = box.col + side, end = box.row + box.height;
    const std::vector<Line> head =
        slide.title.empty() ? std::vector<Line>() : wrap(markup::parse_inline(slide.title), width);
    const std::vector<std::string> columns = slide.columns();
    const int gap = columns.size() > 1 ? 4 : 0;
    const int column = std::max(1, (width - gap) / static_cast<int>(columns.size()));
    const bool airy = box.height > 12;

    std::vector<std::vector<Row>> texts;
    int tall = 0;
    const int free = box.height - static_cast<int>(head.size()) - (airy ? 4 : 2);
    highest_ = kHighestPicture;
    for (const bool loose :
         {true, false, false}) {  // closer to each other if there is no room, then smaller pictures
        texts.clear();
        tall = shown_highest_ = 0;
        for (const std::string& body : columns) {
            texts.push_back(lay_out(deck, body, column, loose, slide.cover));
            tall = std::max(tall, static_cast<int>(texts.back().size()));
        }
        if (tall <= free) {
            break;
        }
        highest_ = loose ? highest_ : std::max(kLowestPicture, shown_highest_ - (tall - free));
    }
    int y = box.row +
            (slide.cover
                 ? (top == 0 ? std::max(0, (box.height - static_cast<int>(head.size()) - tall - 2) / 2) : 0)
             : airy ? 1
                    : 0);
    Style title = ink(theme_->title);
    title.bold = true;
    int widest = 8;
    for (const Line& line : head) {
        const int w = width_of(line);
        widest = std::max(widest, w);
        int x = left + (slide.cover ? std::max(0, (width - w) / 2) : 0);
        for (const Piece& piece : line) {
            x += y < end ? put(ui_, y, x, piece.text, title, left + width - x) : 0;
        }
        ++y;
    }
    if (!head.empty() && y < end) {
        const int w = std::min(width, widest);
        put(ui_, y, left + (slide.cover ? (width - w) / 2 : 0), str::repeat("━", w), ink(theme_->accent));
        y += airy ? 2 : 1;
    }
    const int room = std::max(0, end - y);
    for (size_t c = 0; c < texts.size(); ++c) {
        for (int i = 0; i < room && top + i < std::ssize(texts[c]); ++i) {
            draw_row(texts[c][static_cast<size_t>(top + i)], y + i,
                     left + static_cast<int>(c) * (column + gap), column);
        }
    }
    return std::max(0, tall - top - room);
}

}  // namespace dornix
