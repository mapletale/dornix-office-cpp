// A slide as lines of the screen, and drawing it.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "colors.h"
#include "deck.h"
#include "picture.h"
#include "ui.h"

namespace dornix {

class SlideView {
  public:
    explicit SlideView(Ui& ui) : ui_(ui) {}

    // Draws the slide in the box, beginning with this row of its text. Returns how many rows of the
    // text did not fit below.
    int draw(const Deck& deck, const Slide& slide, const Ui::Box& box, bool small, int top = 0);
    void forget_pictures() { pictures_.clear(); }

  private:
    struct Piece {
        std::string text;
        markup::Marks marks = {};
        enum Kind { usual, accent, frame } kind = usual;
        bool link = false;
    };
    using Line = std::vector<Piece>;
    struct Row {
        Line line;
        std::vector<std::pair<pictures::Dot, pictures::Dot>> dots = {};  // of a picture: upper and lower
    };
    static std::vector<Line> wrap(const markup::Spans& spans, int width);
    static int width_of(const Line& line);
    std::vector<Row> lay_out(const Deck& deck, const std::string& body, int width, bool loose, bool center);
    static void add_text(const Chunk& chunk, int width, bool loose, bool center, std::vector<Row>& out);
    static void add_table(const markup::Block& table, int width, std::vector<Row>& out);
    void add_picture(const Deck& deck, const Chunk& chunk, int width, std::vector<Row>& out);
    void draw_row(const Row& row, int y, int x, int width);
    Style look(const Piece& piece) const;
    Style ink(uint32_t letters) const { return rgb_style(ui_.palette(), letters, theme_->background); }

    struct Stored {
        size_t size = 0;                        // of the file
        std::optional<pictures::Image> image;  // not bigger than the screen can show
        int width = 0, height = 0;             // of the real one
    };
    const Stored& stored(const Deck& deck, const std::string& name);

    Ui& ui_;
    const DeckTheme* theme_ = nullptr;
    int highest_ = 0;        // allowed for a picture, in rows
    int shown_highest_ = 0;  // of the pictures in this layout
    std::map<std::pair<const Deck*, std::string>, Stored> pictures_;
};

uint32_t blend(uint32_t a, uint32_t b, int percent);  // so much of a

}  // namespace dornix
