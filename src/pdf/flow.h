// Text, lists, tables and code as a column of strips that are put on pages one below the other.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "markup.h"
#include "pdf_writer.h"

namespace dornix::pdf {

struct Piece {
    Text text;
    Font font;
    uint32_t color = 0;
    std::string link = {};
    bool underline = false, strike = false;
    bool shaded = false;  // code between words
};
using Pieces = std::vector<Piece>;

struct Line {
    Pieces pieces;
    double width = 0;
};
// Breaks between words and at line ends; a word longer than a line is cut.
std::vector<Line> wrap(const Pieces& pieces, double width);
// y: of the line the letters stand on
void draw(Writer& pdf, const Line& line, double x, double y, uint32_t shade = 0xF0F0F0);
// Where the letters stand if the line begins at the top and is so high
double baseline(double top, double height, double size);

struct Style {
    double size = 11;
    double line = 1.35;  // height of a line, in sizes
    uint32_t text = 0x1A1A1A, heading = 0x1A1A1A, link = 0x0B57B7, muted = 0x5F6368;
    uint32_t shade = 0xF3F4F5, border = 0xB8BCC0;
    uint32_t table_head = 0xE8EBEE, table_head_text = 0x1A1A1A;
    bool wide_tables = false;  // always from edge to edge
    bool big_headings = true;  // by their level; else a bit bigger than the text
    bool bookmarks = true;
};

struct Strip {
    double height = 0;
    std::function<void(Writer& pdf, double x, double y)> draw = nullptr;  // null: an empty space
    bool keep_next = false;                                               // on one page with the next one
    bool new_page = false;
    std::shared_ptr<const std::vector<Strip>> head = nullptr;  // is repeated on a new page
};
using Strips = std::vector<Strip>;

Strips lay_out(const markup::Blocks& blocks, double width, const Style& style);
double height_of(const Strips& strips);

// The text in the middle of the box, cut if it is too long. align: -1 left, 0 center, 1 right
void draw_in(Writer& pdf, const Box& box, const Pieces& pieces, int align);

uint32_t mixed(uint32_t a, uint32_t b, double part_of_b);

}  // namespace dornix::pdf
