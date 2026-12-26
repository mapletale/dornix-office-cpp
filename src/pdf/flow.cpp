#include "flow.h"

#include <algorithm>
#include <cmath>
#include <numeric>

#include "str.h"
#include "unicode.h"

namespace dornix::pdf {
namespace {

using markup::Align;
using markup::Block;
using markup::Spans;

constexpr double kAscent = 0.905, kDescent = 0.212;  // of the font of the text
constexpr size_t kKeptRow = 12;                      // lines of a row that stay on one page

Text clean(std::string_view text) {
    return wide(str::replace(unicode::nfc(text), "\t", "    "));
}

bool is_ideograph(char32_t ch) {
    return ch >= 0x2E80 && unicode::width(ch) == 2;
}

// May a line end after a, with b on the next one?
bool may_break(char32_t before, char32_t a, char32_t b) {
    if (b == U' ') {
        return false;
    }
    return a == U' ' || a == 0x200B || a == U'—' ||
           (a == U'-' && unicode::is_letter(before) && unicode::is_letter(b)) || is_ideograph(a) ||
           (is_ideograph(b) && !str::contains("、。，．）」』】！？", narrow(Text(1, b))));
}

Pieces pieces_of(const Spans& spans, const Font& font, uint32_t color, const Style& style) {
    Pieces out;
    for (const markup::Span& span : spans) {
        Piece piece{clean(span.text),  font,           color, span.link, span.marks.underline,
                    span.marks.strike, span.marks.code};
        piece.font.bold = font.bold || span.marks.bold;
        piece.font.italic = font.italic || span.marks.italic;
        if (span.marks.code) {
            piece.font.mono = true;
            piece.font.size *= 0.92;
        }
        if (!span.link.empty()) {
            piece.color = style.link;
            piece.underline = true;
        }
        out.push_back(std::move(piece));
    }
    return out;
}

double shift(Align align, double room) {
    return align == Align::center  ? std::max(0.0, room / 2)
           : align == Align::right ? std::max(0.0, room)
                                   : 0.0;
}

// ==================================================================== blocks
class Layout {
  public:
    Layout(double width, const Style& style) : width_(width), style_(style) {}

    void add(const Block& b) {
        const bool list = b.kind == Block::item && last_ == Block::item;
        if (!strips.empty() && b.kind != Block::page) {
            space(style_.size * (list ? 0.2 : b.kind == Block::heading ? 1.0 : 0.6));
        }
        last_ = b.kind;
        switch (b.kind) {
            case Block::heading:
                heading(b);
                break;
            case Block::item:
                item(b);
                break;
            case Block::quote:
                quote(b);
                break;
            case Block::code:
                code(b);
                break;
            case Block::table:
                table(b);
                break;
            case Block::rule:
                strips.push_back({style_.size, [w = width_, s = style_](Writer& pdf, double x, double y) {
                                      pdf.line({x, y + s.size / 2}, {x + w, y + s.size / 2}, s.border);
                                  }});
                break;
            case Block::page:
                strips.push_back({.new_page = true});
                break;
            case Block::paragraph: {
                const double left = std::min(width_ / 2, b.indent * style_.size * 0.5);
                text(pieces_of(b.spans, {style_.size}, style_.text, style_), left, b.align);
                break;
            }
        }
    }

    Strips strips;

  private:
    using Extra = std::function<void(Writer&, double, double)>;

    void space(double height) {
        const bool kept = strips.back().keep_next;
        strips.push_back({.height = height, .keep_next = kept});
    }

    // before: is drawn with the first line, always: with every line
    void text(const Pieces& pieces, double left, Align align, const Extra& before = nullptr,
              const Extra& always = nullptr, bool keep = false) {
        double size = 0;
        for (const Piece& piece : pieces) {
            size = std::max(size, piece.font.size);
        }
        size = size > 0 ? size : style_.size;
        const double height = size * style_.line, room = width_ - left;
        const std::vector<Line> lines = wrap(pieces, room);
        for (size_t i = 0; i < lines.size(); ++i) {
            const double dx = left + shift(align, room - lines[i].width);
            // no single line of a paragraph on a page
            strips.push_back(
                {height,
                 [=, line = lines[i], first = i == 0, shade = style_.shade](Writer& pdf, double x, double y) {
                     if (always) {
                         always(pdf, x, y);
                     }
                     if (before && first) {
                         before(pdf, x, y);
                     }
                     draw(pdf, line, x + dx, baseline(y, height, size), shade);
                 },
                 keep || (lines.size() > 1 && (i == 0 || i + 2 == lines.size()))});
        }
    }

    void heading(const Block& b) {
        static constexpr double kSizes[] = {1.8, 1.45, 1.2, 1.08, 1, 1};
        const double size =
            style_.size * (style_.big_headings ? kSizes[std::clamp(b.level, 1, 6) - 1] : 1.08);
        Extra mark;
        if (style_.bookmarks) {
            mark = [title = markup::plain(b.spans), level = b.level](Writer& pdf, double, double y) {
                pdf.bookmark(y, title, level);
            };
        }
        text(pieces_of(b.spans, {size, true}, style_.heading, style_), 0, b.align, mark, nullptr, true);
    }

    void item(const Block& b) {
        static constexpr char32_t kPoints[] = {U'•', U'–', U'▪'};
        const Font font{style_.size};
        const Text point = b.number ? wide(std::to_string(*b.number) + ".") : Text(1, kPoints[b.level % 3]);
        const double step = style_.size * 1.6;
        const double left =
            std::min(width_ * 0.6, step * (b.level + 1)) + std::max(0.0, width_of(point, font) + 4 - step);
        const double at = left - style_.size * 0.45 - width_of(point, font);
        const double height = style_.size * style_.line;
        text(pieces_of(b.spans, font, style_.text, style_), left, b.align,
             [=, color = style_.text](Writer& pdf, double x, double y) {
                 pdf.text(x + at, baseline(y, height, font.size), point, font, color);
             });
    }

    void quote(const Block& b) {
        const double height = style_.size * style_.line;
        text(pieces_of(b.spans, {style_.size, false, true}, style_.muted, style_), style_.size * 1.4, b.align,
             nullptr, [height, color = style_.border](Writer& pdf, double x, double y) {
                 pdf.fill({x, y, 2.5, height + 0.2}, color);
             });
    }

    void code(const Block& b) {
        const double edge = style_.size * 0.6;
        double size = style_.size * 0.86;
        double widest = 1;
        for (const std::string& line : b.lines) {
            widest = std::max(widest, width_of(clean(line), {.size = size, .mono = true}));
        }
        size *= std::clamp((width_ - 2 * edge) / widest, 0.75, 1.0);
        const double height = size * 1.25;
        const auto back = [w = width_, color = style_.shade](Writer& pdf, double x, double y, double h) {
            pdf.fill({x, y, w, h + 0.2}, color);
        };
        const auto border = [&](bool keep) {
            strips.push_back(
                {edge * 0.7, [=](Writer& pdf, double x, double y) { back(pdf, x, y, edge * 0.7); }, keep});
        };
        border(true);
        for (const std::string& one : b.lines) {
            const Pieces pieces{{clean(one), {.size = size, .mono = true}, style_.text}};
            for (const Line& line : wrap(pieces, width_ - 2 * edge)) {
                strips.push_back({height, [=](Writer& pdf, double x, double y) {
                                      back(pdf, x, y, height);
                                      draw(pdf, line, x + edge, baseline(y, height, size));
                                  }});
            }
        }
        strips.back().keep_next = true;
        border(false);
    }

    // -------------------------------------------------------------- tables
    std::vector<double> column_widths(const std::vector<std::vector<Pieces>>& cells, double edge) const {
        const size_t count = cells[0].size();
        std::vector<double> wanted(count, style_.size), least(count, style_.size);
        for (const auto& row : cells) {
            for (size_t c = 0; c < count; ++c) {
                for (const Line& line : wrap(row[c], 1e9)) {
                    wanted[c] = std::max(wanted[c], line.width + 0.1);
                }
                for (const Piece& piece : row[c]) {
                    for (const std::string& word : str::words(narrow(piece.text))) {
                        least[c] = std::max(least[c], width_of(wide(word), piece.font) + 0.1);
                    }
                }
            }
        }
        double room = std::max(style_.size, width_ - 2 * edge * static_cast<double>(count));
        const double all = std::accumulate(wanted.begin(), wanted.end(), 0.0);
        if (all <= room) {
            for (double& w : wanted) {
                w *= style_.wide_tables ? room / all : 1;
            }
            return wanted;
        }
        // Narrow columns get what they want, the others share the rest
        std::vector<bool> ready(count);
        size_t left = count;
        for (bool found = true; found;) {
            found = false;
            for (size_t c = 0; c < count; ++c) {
                if (!ready[c] && wanted[c] <= room / static_cast<double>(left)) {
                    ready[c] = found = true;
                    room -= wanted[c];
                    --left;
                }
            }
        }
        const double most =
            room / static_cast<double>(left) * 1.5;  // a long word is no reason to press the others
        double needed = 0, wishes = 0;
        for (size_t c = 0; c < count; ++c) {
            if (!ready[c]) {
                least[c] = std::min({least[c], most, wanted[c]});
                needed += least[c];
                wishes += wanted[c];
            }
        }
        for (size_t c = 0; c < count; ++c) {
            if (!ready[c]) {
                wanted[c] = needed >= room
                                ? least[c] * room / needed
                                : least[c] + (room - needed) * (wanted[c] - least[c]) / (wishes - needed);
            }
        }
        return wanted;
    }

    Strips table_row(const std::vector<std::vector<Line>>& cells, const std::vector<double>& widths,
                     const Block& b, double edge, double size, bool head) const {
        const double height = size * 1.25, padding = size * 0.3;
        size_t count = 1;
        for (const auto& lines : cells) {
            count = std::max(count, lines.size());
        }
        const double total = std::accumulate(widths.begin(), widths.end(), 0.0) +
                             2 * edge * static_cast<double>(widths.size());
        Strips out;
        for (size_t i = 0; i < count; ++i) {
            const bool first = i == 0, last = i + 1 == count;
            const double full = height + (first ? padding : 0) + (last ? padding : 0);
            std::vector<Line> parts;
            for (const auto& lines : cells) {
                parts.push_back(i < lines.size() ? lines[i] : Line());
            }
            out.push_back({full,
                           [=, s = style_, columns = b.columns](Writer& pdf, double x, double y) {
                               if (head) {
                                   pdf.fill({x, y, total, full + (last ? 0 : 0.2)}, s.table_head);
                               }
                               double at = x;
                               for (size_t c = 0; c < parts.size(); ++c) {
                                   draw(pdf, parts[c],
                                        at + edge + shift(columns[c], widths[c] - parts[c].width),
                                        baseline(y + (first ? padding : 0), height, size), s.shade);
                                   pdf.line({at, y}, {at, y + full}, s.border, 0.5);
                                   at += widths[c] + 2 * edge;
                               }
                               pdf.line({at, y}, {at, y + full}, s.border, 0.5);
                               if (first) {
                                   pdf.line({x, y}, {at, y}, s.border, 0.5);
                               }
                               if (last) {
                                   pdf.line({x, y + full}, {at, y + full}, s.border, 0.5);
                               }
                           },
                           head || (!last && count <= kKeptRow)});
        }
        return out;
    }

    void table(const Block& b) {
        if (b.rows.empty() || b.columns.empty()) {
            return;
        }
        const double size = style_.size * (b.columns.size() > 8   ? 0.7
                                           : b.columns.size() > 5 ? 0.82
                                                                  : 0.92),
                     edge = size * 0.45;
        std::vector<std::vector<Pieces>> cells;
        for (size_t r = 0; r < b.rows.size(); ++r) {
            std::vector<Pieces> row;
            for (const Spans& spans : b.rows[r]) {
                row.push_back(
                    pieces_of(spans, {size, r == 0}, r == 0 ? style_.table_head_text : style_.text, style_));
            }
            row.resize(b.columns.size());
            cells.push_back(std::move(row));
        }
        const std::vector<double> widths = column_widths(cells, edge);
        std::shared_ptr<const Strips> head;
        for (size_t r = 0; r < cells.size(); ++r) {
            std::vector<std::vector<Line>> lines;
            for (size_t c = 0; c < widths.size(); ++c) {
                lines.push_back(wrap(cells[r][c], widths[c]));
            }
            Strips row = table_row(lines, widths, b, edge, size, r == 0);
            if (r == 0 && cells.size() > 1 && row.size() <= kKeptRow) {
                head = std::make_shared<const Strips>(row);
            }
            for (Strip& strip : row) {
                strip.head = r == 0 ? nullptr : head;
                strip.keep_next = strip.keep_next && !(r == 0 && cells.size() == 1);
                strips.push_back(std::move(strip));
            }
        }
    }

    double width_;
    const Style& style_;
    Block::Kind last_ = Block::page;
};

}  // namespace

std::vector<Line> wrap(const Pieces& pieces, double width) {
    struct Letter {
        char32_t ch;
        size_t piece;
        double width;
    };
    std::vector<Letter> all;
    for (size_t i = 0; i < pieces.size(); ++i) {
        for (const char32_t ch : pieces[i].text) {
            all.push_back({ch, i, ch == U'\n' ? 0 : width_of(TextView(&ch, 1), pieces[i].font)});
        }
    }
    std::vector<Line> out;
    const auto take = [&](size_t from, size_t to) {
        while (to > from && all[to - 1].ch == U' ') {
            --to;
        }
        Line line;
        for (size_t i = from; i < to; ++i) {
            if (i == from || all[i].piece != all[i - 1].piece) {
                line.pieces.push_back(pieces[all[i].piece]);
                line.pieces.back().text.clear();
            }
            line.pieces.back().text += all[i].ch;
            line.width += all[i].width;
        }
        out.push_back(std::move(line));
    };
    size_t start = 0, best = 0;  // the last place where the line may end
    double now = 0;
    for (size_t i = 0; i < all.size(); ++i) {
        if (all[i].ch == U'\n') {
            take(start, i);
            start = best = i + 1;
            now = 0;
            continue;
        }
        if (i > start && may_break(i > start + 1 ? all[i - 2].ch : U' ', all[i - 1].ch, all[i].ch)) {
            best = i;
        }
        now += all[i].width;
        if (now > width && i > start && all[i].ch != U' ') {
            const size_t end = best > start ? best : i;
            take(start, end);
            start = best = end;
            now = 0;
            for (size_t k = start; k <= i; ++k) {
                now += all[k].width;
            }
        }
    }
    take(start, all.size());
    return out;
}

double baseline(double top, double height, double size) {
    return top + (height - size * (kAscent + kDescent)) / 2 + size * kAscent;
}

void draw(Writer& pdf, const Line& line, double x, double y, uint32_t shade) {
    for (const Piece& piece : line.pieces) {
        const double size = piece.font.size, width = width_of(piece.text, piece.font);
        if (piece.shaded) {
            pdf.fill({x - 1, y - size * 0.85, width + 2, size * 1.15}, shade);
        }
        pdf.text(x, y, piece.text, piece.font, piece.color);
        if (piece.underline) {
            pdf.line({x, y + size * 0.12}, {x + width, y + size * 0.12}, piece.color, size * 0.05);
        }
        if (piece.strike) {
            pdf.line({x, y - size * 0.27}, {x + width, y - size * 0.27}, piece.color, size * 0.05);
        }
        if (!piece.link.empty()) {
            pdf.link({x, y - size * 0.9, width, size * 1.15}, piece.link);
        }
        x += width;
    }
}

void draw_in(Writer& pdf, const Box& box, const Pieces& pieces, int align) {
    double width = 0, size = 0;
    for (const Piece& piece : pieces) {
        width += width_of(piece.text, piece.font);
        size = std::max(size, piece.font.size);
    }
    const double room = std::max(0.0, box.width - width);
    pdf.begin_clip(box);
    draw(pdf, {pieces, width},
         box.x + (align < 0    ? 0
                  : align == 0 ? room / 2
                               : room),
         baseline(box.y, box.height, size));
    pdf.end_clip();
}

Strips lay_out(const markup::Blocks& blocks, double width, const Style& style) {
    Layout out(width, style);
    for (const Block& block : blocks) {
        out.add(block);
    }
    return std::move(out.strips);
}

double height_of(const Strips& strips) {
    return std::accumulate(strips.begin(), strips.end(), 0.0,
                           [](double sum, const Strip& s) { return sum + s.height; });
}

uint32_t mixed(uint32_t a, uint32_t b, double part_of_b) {
    uint32_t out = 0;
    for (const unsigned at : {16U, 8U, 0U}) {
        const double value = (a >> at & 255U) * (1 - part_of_b) + (b >> at & 255U) * part_of_b;
        out |= static_cast<uint32_t>(std::lround(value)) << at;
    }
    return out;
}

}  // namespace dornix::pdf
