// The slides as PDF, one page for each.
#include <algorithm>

#include "deck.h"
#include "flow.h"
#include "picture.h"
#include "str.h"

namespace dornix {
namespace {

using markup::Align;
using markup::Block;
using pdf::Box;

constexpr double kWidth = 960, kHeight = 540;
constexpr Box kTitle{55, 30, kWidth - 110, 75};
constexpr Box kBody{55, 118, kWidth - 110, 390};
constexpr Box kCoverTitle{79, 110, kWidth - 158, 158};
constexpr Box kCoverBody{79, 283, kWidth - 158, 205};
constexpr double kColumnGap = 32, kGap = 12;
constexpr double kPicture = 150, kPart = 0.4;  // the least height of a picture, and of all pictures

pdf::Style style_of(const DeckTheme& theme, double size) {
    pdf::Style s;
    s.size = size;
    s.line = 1.25;
    s.text = theme.text;
    s.heading = s.link = s.table_head = theme.accent;
    s.table_head_text = theme.background;
    s.muted = pdf::mixed(theme.text, theme.background, 0.25);
    s.shade = pdf::mixed(theme.background, theme.text, 0.08);
    s.border = pdf::mixed(theme.background, theme.text, 0.35);
    s.wide_tables = true;
    s.big_headings = s.bookmarks = false;
    return s;
}

class DeckPrinter {
  public:
    explicit DeckPrinter(const Deck& deck)
        : deck_(deck), theme_(deck_theme(deck.theme)), pdf_(title_of(deck)) {}

    Bytes print(Text* missing) {
        for (const Slide& slide : deck_.slides) {
            if (!slide.hidden) {
                add(slide);
            }
        }
        if (missing != nullptr) {
            *missing = pdf_.missing();
        }
        return pdf_.finish();
    }

  private:
    static std::string title_of(const Deck& deck) {
        return markup::plain(markup::parse_inline(deck.heading()));
    }

    void add(const Slide& slide) {
        pdf_.add_page(kWidth, kHeight);
        pdf_.fill({0, 0, kWidth, kHeight}, theme_.background);
        pdf_.bookmark(0, markup::plain(markup::parse_inline(slide.title)), 1);
        title(slide);
        const std::vector<std::string> columns = slide.columns();
        Box box = slide.cover ? kCoverBody : kBody;
        const auto count = static_cast<double>(std::max<size_t>(1, columns.size()));
        box.width = (box.width - kColumnGap * (count - 1)) / count;
        for (const std::string& column : columns) {
            body(chunks(column), box, slide.cover);
            box.x += box.width + kColumnGap;
        }
    }

    void draw(const pdf::Strips& strips, double x, double y) {
        for (const pdf::Strip& strip : strips) {
            if (strip.draw) {
                strip.draw(pdf_, x, y);
            }
            y += strip.height;
        }
    }

    void title(const Slide& slide) {
        const Box& box = slide.cover ? kCoverTitle : kTitle;
        pdf::Strips strips;
        for (const double size : slide.cover ? std::vector<double>{48, 40, 34, 28, 22, 16}
                                             : std::vector<double>{36, 30, 26, 22, 18, 14}) {
            pdf::Style style = style_of(theme_, size);
            style.text = theme_.title;
            style.line = 1.15;
            Block block =
                Block::of_text(markup::parse_inline(slide.title), slide.cover ? Align::center : Align::left);
            for (markup::Span& span : block.spans) {
                span.marks.bold = true;
            }
            strips = pdf::lay_out({block}, box.width, style);
            if (pdf::height_of(strips) <= box.height) {
                break;
            }
        }
        const double room = box.height - pdf::height_of(strips);
        draw(strips, box.x, box.y + (slide.cover ? room : room / 2));
    }

    // Everything of one column with the biggest letters that fit
    void body(std::vector<Chunk> parts, const Box& box, bool cover) {
        double pictures = 0;
        for (Chunk& part : parts) {
            pictures += part.kind == Chunk::picture ? 1 : 0;
            for (Block& b : part.blocks) {
                b.align =
                    cover && b.kind == Block::paragraph && b.align == Align::left ? Align::center : b.align;
            }
        }
        const double room = box.height - kGap * std::max(0.0, static_cast<double>(parts.size()) - 1);
        std::vector<pdf::Strips> made;
        double text = 0;
        for (const double size : {28.0, 24.0, 20.0, 18.0, 16.0, 14.0, 12.0, 10.0, 8.5, 7.0, 5.5}) {
            if (cover && size > 24) {
                continue;
            }
            const pdf::Style style = style_of(theme_, size);
            made.clear();
            text = 0;
            for (const Chunk& part : parts) {
                made.push_back(part.kind == Chunk::picture ? pdf::Strips()
                                                           : pdf::lay_out(part.blocks, box.width, style));
                text += pdf::height_of(made.back());
            }
            if (text + std::min(pictures * kPicture, room * kPart) <= room) {
                break;
            }
        }
        pdf_.begin_clip({0, 0, kWidth, kHeight});
        double y = box.y;
        for (size_t i = 0; i < parts.size(); ++i) {
            if (parts[i].kind == Chunk::picture) {
                const double height = std::max(20.0, (room - text) / pictures);
                picture(parts[i], {box.x, y, box.width, height});
                y += height + kGap;
            } else {
                draw(made[i], box.x, y);
                y += pdf::height_of(made[i]) + kGap;
            }
        }
        pdf_.end_clip();
    }

    void picture(const Chunk& part, const Box& box) {
        const Bytes data = deck_.picture(part.name);
        if (const auto size = pictures::size_of(data)) {
            const double scale = std::min(box.width / size->width, box.height / size->height);
            const double width = size->width * scale, height = size->height * scale;
            if (pdf_.picture(
                    {box.x + (box.width - width) / 2, box.y + (box.height - height) / 2, width, height},
                    data)) {
                return;
            }
        }
        const std::string name = "[" + (part.alt.empty() ? part.name : part.alt) + "]";
        pdf::draw_in(pdf_, box, {{wide(name), {18}, theme_.text}}, 0);
    }

    const Deck& deck_;
    const DeckTheme& theme_;
    pdf::Writer pdf_;
};

}  // namespace

Bytes deck_to_pdf(const Deck& deck, Text* missing) {
    return DeckPrinter(deck).print(missing);
}

}  // namespace dornix
