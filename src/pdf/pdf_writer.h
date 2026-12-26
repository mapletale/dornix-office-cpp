// Writes PDF files: pages with text, lines, areas, pictures and links. Fonts go into the file, only
// with the letters that are used. Places are in points from the upper left corner of a page.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "bytes.h"
#include "font_file.h"

namespace dornix::pdf {

struct Font {
    double size = 11;
    bool bold = false, italic = false, mono = false;
    bool operator==(const Font&) const = default;
};
struct Box {
    double x = 0, y = 0, width = 0, height = 0;
};
struct Point {
    double x = 0, y = 0;
};

double width_of(TextView text, const Font& font);

class Writer {
  public:
    explicit Writer(std::string title = {}) : title_(std::move(title)) {}

    void add_page(double width, double height);
    size_t pages() const { return pages_.size(); }
    void select(size_t page) { page_ = page; }  // to add something to an older one
    const Box& page_box() const { return pages_[page_].box; }

    // y: of the line the letters stand on
    void text(double x, double y, TextView text, const Font& font, uint32_t color = 0);
    void fill(const Box& box, uint32_t color);
    void line(Point from, Point to, uint32_t color, double width = 0.75);
    void polygon(const std::vector<Point>& points, uint32_t color);
    void polyline(const std::vector<Point>& points, uint32_t color, double width);
    void circle(Point center, double radius, uint32_t color);
    // False if this is no picture that we know.
    bool picture(const Box& box, const Bytes& data);
    void link(const Box& box, const std::string& address);
    void bookmark(double y, const std::string& title, int level);  // for the list of contents
    // Everything between these two is seen only inside of the box.
    void begin_clip(const Box& box);
    void end_clip();

    // Letters that no font has; an empty frame stands for each of them. So it is with Arabic, Hindi and
    // the like: their letters change next to each other, which this program does not know.
    const Text& missing() const { return missing_; }

    Bytes finish();

  private:
    struct Used {  // a font and its letters in the order of their appearance
        FontPtr font;
        std::map<char32_t, uint16_t> codes;
        std::vector<std::pair<char32_t, uint16_t>> letters;  // and glyphs
        uint16_t code(char32_t ch, uint16_t glyph);
    };
    struct Page {
        Box box;
        std::string content;
        std::vector<std::pair<Box, std::string>> links;
    };
    struct Bookmark {
        size_t page;
        double y;
        std::string title;
        int level;
    };
    struct Picture {
        int width, height;
        std::string filter, data, mask;
        const char* colors;
    };

    std::string& content() { return pages_[page_].content; }
    double up(double y) const { return pages_[page_].box.height - y; }
    int add(const std::string& object);  // its number
    int add_stream(const std::string& about, const std::string& data);
    int reserve();
    void set(int number, const std::string& object) { objects_[static_cast<size_t>(number - 1)] = object; }
    int write_font(const Used& used);
    int write_picture(const Picture& picture);
    int write_bookmarks(const std::vector<int>& pages);

    std::string title_;
    std::vector<Page> pages_;
    size_t page_ = 0;
    std::vector<Used> fonts_;
    std::vector<Picture> pictures_;
    std::map<Bytes, size_t> known_pictures_;
    std::vector<Bookmark> bookmarks_;
    std::vector<std::string> objects_;
    Text missing_;
};

}  // namespace dornix::pdf
