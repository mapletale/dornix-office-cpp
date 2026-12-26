// The workbook as PDF: tables with their colors, and charts.
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "charts.h"
#include "dom.h"
#include "flow.h"
#include "sheetio.h"
#include "str.h"
#include "to_pdf.h"

namespace dornix::sheetio {
namespace {

using pdf::Box;
using pdf::Point;

constexpr double kMargin = 36, kHeadLine = 22, kFootLine = 20;  // of a page
constexpr double kLetter = 5.1, kEdges = 6, kSize = 9;  // width of a digit, edges of a cell, size of letters
constexpr double kLine = 11, kRow = 13;                 // heights
constexpr double kLeast = 0.6, kSplit = 0.75;           // scale of a wide table; if it still does not fit
constexpr uint32_t kGrid = 0xD6D9DC, kFrame = 0x707478;

uint32_t rgb(const std::string& hex, uint32_t otherwise = 0) {
    const std::string digits = hex.starts_with('#') ? hex.substr(1) : hex;
    if (digits.size() != 6 || digits.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) {
        return otherwise;
    }
    return static_cast<uint32_t>(std::stoul(digits, nullptr, 16));
}

// ==================================================================== charts
// Draws the SVG that charts::to_svg() makes; it has only a few kinds of elements.
class SvgPrinter {
  public:
    SvgPrinter(pdf::Writer& pdf, double x, double y, double scale) : pdf_(pdf), x_(x), y_(y), scale_(scale) {}

    void draw(const dom::Node& root) {
        for (const dom::Node& node : root.kids) {
            element(node);
        }
    }

  private:
    static double value(const dom::Node& node, const char* name, double otherwise = 0) {
        return str::to_double(node.get(name), otherwise);
    }
    Point at(double x, double y) const { return {x_ + x * scale_, y_ + y * scale_}; }

    static std::vector<double> numbers(const std::string& text) {
        std::string plain = text;
        std::replace_if(
            plain.begin(), plain.end(),
            [](char c) { return str::contains(",MLAZ", std::string_view(&c, 1)); }, ' ');
        std::vector<double> out;
        for (const std::string& word : str::words(plain)) {
            out.push_back(str::to_double(word));
        }
        return out;
    }

    void element(const dom::Node& node) {
        const std::string_view name = node.local();
        uint32_t fill = rgb(node.get("fill"));
        if (const double opacity = value(node, "opacity", 1); opacity < 1) {
            fill = pdf::mixed(0xFFFFFF, fill, opacity);
        }
        const uint32_t stroke = rgb(node.get("stroke"), 0xFFFFFF);
        const double width = value(node, "stroke-width", 1) * scale_;
        if (name == "rect" && node.find("x") != nullptr) {
            const Point p = at(value(node, "x"), value(node, "y"));
            pdf_.fill({p.x, p.y, value(node, "width") * scale_, value(node, "height") * scale_}, fill);
        } else if (name == "line") {
            pdf_.line(at(value(node, "x1"), value(node, "y1")), at(value(node, "x2"), value(node, "y2")),
                      stroke, width);
        } else if (name == "circle") {
            const Point p = at(value(node, "cx"), value(node, "cy"));
            const double radius = value(node, "r") * scale_;
            if (node.find("stroke") != nullptr) {
                pdf_.circle(p, radius + width / 2, stroke);
                pdf_.circle(p, radius - width / 2, fill);
            } else {
                pdf_.circle(p, radius, fill);
            }
        } else if (name == "polygon" || name == "polyline") {
            const std::vector<double> all = numbers(node.get("points"));
            std::vector<Point> points;
            for (size_t i = 0; i + 1 < all.size(); i += 2) {
                points.push_back(at(all[i], all[i + 1]));
            }
            name == "polygon" ? pdf_.polygon(points, fill) : pdf_.polyline(points, stroke, width);
        } else if (name == "path") {
            slice(numbers(node.get("d")), fill, stroke, width);
        } else if (name == "text") {
            text(node);
        }
    }

    // A piece of a pie: center, begin of the arc, radius, radius, 0, more than a half, 1, its end
    void slice(const std::vector<double>& n, uint32_t fill, uint32_t stroke, double width) {
        if (n.size() != 11) {
            return;
        }
        const double from = std::atan2(n[3] - n[1], n[2] - n[0]);
        double angle = std::atan2(n[10] - n[1], n[9] - n[0]) - from;
        constexpr double kTurn = 6.283185307179586;
        angle += angle < 0 || (angle < 0.001 && n[7] > 0) ? kTurn : 0;
        std::vector<Point> points{at(n[0], n[1])};
        const int steps = std::max(2, static_cast<int>(angle * 40));
        for (int i = 0; i <= steps; ++i) {
            const double a = from + angle * i / steps;
            points.push_back(at(n[0] + n[4] * std::cos(a), n[1] + n[4] * std::sin(a)));
        }
        pdf_.polygon(points, fill);
        points.push_back(points[0]);
        points.push_back(points[1]);
        pdf_.polyline(points, stroke, width);
    }

    void text(const dom::Node& node) {
        const pdf::Font font{value(node, "font-size", 12) * scale_};
        const Text text = wide(node.all_text());
        const std::string anchor = node.get("text-anchor");
        Point p = at(value(node, "x"), value(node, "y"));
        p.x -= pdf::width_of(text, font) * (anchor == "middle" ? 0.5 : anchor == "end" ? 1 : 0);
        pdf_.text(p.x, p.y, text, font, rgb(node.get("fill"), 0x191919));
    }

    pdf::Writer& pdf_;
    double x_, y_, scale_;
};

// ==================================================================== a sheet
class SheetPrinter {
  public:
    SheetPrinter(pdf::Writer& pdf, const Workbook& book, const Sheet& s) : pdf_(pdf), book_(book), s_(s) {}

    void print() {
        measure();
        if (!rows_.empty() && !cols_.empty()) {
            print_table();
        }
        for (const Chart& chart : s_.charts) {
            print_chart(chart);
        }
    }

  private:
    struct Strip {  // rows or columns with their places on the page
        std::vector<int> all;
        std::map<int, double> places;
        double size = 0;
        void add(int i, double wide) {
            all.push_back(i);
            places[i] = size;
            size += wide;
        }
    };

    double width(int c) const {
        const auto found = widths_.find(c);
        return found == widths_.end() ? 0 : found->second;
    }
    double height(int r) const {
        const auto found = heights_.find(r);
        return found == heights_.end() ? kRow : found->second;
    }
    pdf::Font font(const CellStyle& style) const {
        return {.size = kSize * scale_, .bold = style.bold, .italic = style.italic};
    }

    bool is_free(int r, int c) const {
        const Cell* cell = s_.cell(r, c);
        return cell == nullptr || cell->v.empty();
    }
    // A cell of a page shows no more than the beginning of an endless text.
    Text text_of(int r, int c, int room = 0) const {
        const std::string text = book_.shown(s_, r, c, room).text;
        constexpr size_t kMost = 4000;
        return wide(text.size() <= kMost ? text
                                         : str::part(std::string_view(text).substr(0, 4 * kMost), 0, kMost));
    }
    std::vector<pdf::Line> lines(const Text& text, const CellStyle& style, uint32_t color,
                                 double room) const {
        return pdf::wrap({{text, font(style), color, "", style.underline}}, room);
    }

    void measure() {
        int last_row = -1, last_col = -1;
        std::set<int> filled;
        for (const auto& [place, cell] : s_.cells) {
            if (!cell.v.empty() || !cell.style->fill.empty() || cell.style->border) {
                filled.insert(place.r);
                last_row = std::max(last_row, place.r);
                last_col = std::max(last_col, place.c);
            }
        }
        for (const Area2& m : s_.merges) {
            if (filled.contains(m.r1) && !is_free(m.r1, m.c1)) {
                last_row = std::max(last_row, m.r2);
                last_col = std::max(last_col, m.c2);
            }
        }
        for (int c = 0; c <= last_col; ++c) {
            if (!s_.hidden_cols.contains(c)) {
                cols_.push_back(c);
                widths_[c] = s_.width(c) * kLetter + kEdges;
            }
        }
        // Long stretches without anything are left out: nobody wants a hundred empty pages
        constexpr int kEmpty = 60;
        int before = -1;
        for (const int r : filled) {
            const int from = r - before > kEmpty ? r : before + 1;
            for (int i = from; i <= r; ++i) {
                add_row(i);
            }
            before = r;
        }
        for (int r = before + 1; r <= last_row && r - before <= kEmpty; ++r) {
            add_row(r);
        }
        for (const auto& [place, cell] : s_.cells) {  // cells of several lines
            if (!cell.v.is_text() || s_.hidden_cols.contains(place.c) ||
                s_.merged(place.r, place.c) != nullptr ||
                (!cell.style->wrap && !str::contains(cell.v.text(), "\n"))) {
                continue;
            }
            const double room = cell.style->wrap ? width(place.c) - kEdges : 1e9;
            const auto count =
                static_cast<double>(lines(text_of(place.r, place.c), *cell.style, 0, room).size());
            heights_[place.r] = std::max(height(place.r), std::min(count, 40.0) * kLine + kRow - kLine);
        }
    }
    void add_row(int r) {
        if (!s_.hidden_rows.contains(r)) {
            rows_.push_back(r);
        }
    }

    double room_x() const { return page_width_ - 2 * kMargin; }
    double room_y() const { return page_height_ - 2 * kMargin - kHeadLine - kFootLine; }

    void turn(bool wide) {
        page_width_ = wide ? pdf::kPageHeight : pdf::kPageWidth;
        page_height_ = wide ? pdf::kPageWidth : pdf::kPageHeight;
    }

    void new_page() {
        pdf_.add_page(page_width_, page_height_);
        pdf::draw_in(pdf_, {kMargin, kMargin - 8, room_x(), 16},
                     {{wide(s_.name), {.size = 11, .bold = true}, 0x1A1A1A}}, -1);
        y_ = kMargin + kHeadLine;
    }

    void print_table() {
        double total = 0;
        for (const int c : cols_) {
            total += widths_[c];
        }
        turn(total > pdf::kPageWidth - 2 * kMargin);
        scale_ = std::min(1.0, room_x() / total);
        if (scale_ < kLeast) {
            scale_ = kSplit;
        }
        const double most_x = room_x() / scale_, most_y = room_y() / scale_;
        for (const std::vector<int>& cols :
             portions(cols_, s_.freeze.second, most_x, [&](int c) { return width(c); })) {
            for (const std::vector<int>& rows :
                 portions(rows_, s_.freeze.first, most_y, [&](int r) { return height(r); })) {
                if (std::none_of(rows.begin(), rows.end(), [&](int r) {
                        return std::any_of(cols.begin(), cols.end(), [&](int c) { return !is_free(r, c); });
                    })) {
                    continue;
                }
                Strip across, down;
                for (const int c : cols) {
                    across.add(c, std::min(width(c), most_x));
                }
                for (const int r : rows) {
                    down.add(r, std::min(height(r), most_y));
                }
                new_page();
                print_part(down, across);
                y_ += down.size * scale_ + 18;
            }
        }
    }

    // What goes on every page; the frozen ones are on each.
    template <typename Size>
    static std::vector<std::vector<int>> portions(const std::vector<int>& all, int frozen, double most,
                                                  const Size& size_of) {
        std::vector<int> head;
        double head_size = 0;
        for (const int i : all) {
            if (i < frozen) {
                head.push_back(i);
                head_size += size_of(i);
            }
        }
        if (head_size > most / 2) {
            head.clear();
            head_size = 0;
        }
        std::vector<std::vector<int>> out(1);
        double size = 0;
        for (const int i : all) {
            const double one = std::min(size_of(i), most - head_size);
            if (size + one > most + 0.01 && !out.back().empty()) {
                out.push_back(head);
                size = head_size;
            }
            out.back().push_back(i);
            size += one;
        }
        return out;
    }

    // Where the cells first..last are; nothing if they are not on this page.
    static std::optional<std::pair<double, double>> range(const Strip& strip, int first, int last) {
        const auto from = strip.places.lower_bound(first);
        if (from == strip.places.end() || from->first > last) {
            return std::nullopt;
        }
        const auto to = strip.places.upper_bound(last);
        return std::pair{from->second, (to == strip.places.end() ? strip.size : to->second) - from->second};
    }
    Box box(const Strip& rows, const Strip& cols, const Area2& a) const {
        const auto x = range(cols, a.c1, a.c2), y = range(rows, a.r1, a.r2);
        return x && y ? Box{kMargin + x->first * scale_, y_ + y->first * scale_, x->second * scale_,
                            y->second * scale_}
                      : Box();
    }

    void frame(const Box& b, uint32_t color) {
        pdf_.polyline({{b.x, b.y},
                       {b.x + b.width, b.y},
                       {b.x + b.width, b.y + b.height},
                       {b.x, b.y + b.height},
                       {b.x, b.y}},
                      color, 0.5);
    }

    void print_part(const Strip& rows, const Strip& cols) {
        struct Writing {
            Box box;
            int r, c;
        };
        std::vector<Writing> texts;
        std::vector<Box> frames;
        for (const int r : rows.all) {
            const double y = y_ + rows.places.at(r) * scale_, high = range(rows, r, r)->second * scale_;
            std::set<int> crossed;  // lines on the right of these cells are under a text
            for (size_t i = 0; i < cols.all.size(); ++i) {
                const int c = cols.all[i];
                const Cell* cell = s_.cell(r, c);
                if (cell == nullptr || s_.merged(r, c) != nullptr) {
                    continue;
                }
                Box b = box(rows, cols, {r, c, r, c});
                const CellStyle& style = *cell->style;
                if (!style.fill.empty()) {
                    pdf_.fill(b, rgb(looks::exact_fill(style), 0xFFFFFF));
                }
                if (style.border) {
                    frames.push_back(b);
                }
                if (cell->v.empty()) {
                    continue;
                }
                // A long text goes over the empty cells after it
                if ((style.align.empty() || style.align == "left") && !style.wrap) {
                    if (book_.shown(s_, r, c).value.is_text()) {
                        const double needed = pdf::width_of(text_of(r, c), font(style)) + kEdges * scale_;
                        for (size_t k = i + 1;
                             b.width < needed && k < cols.all.size() && is_free(r, cols.all[k]) &&
                             s_.merged(r, cols.all[k]) == nullptr;
                             ++k) {
                            crossed.insert(cols.all[k - 1]);
                            b.width += range(cols, cols.all[k], cols.all[k])->second * scale_;
                        }
                        if (cols.all.back() == cols_.back() &&
                            b.x + b.width >= kMargin + cols.size * scale_ - 0.01) {
                            b.width = std::max(b.width, std::min(needed, page_width_ - kMargin - b.x));
                        }
                    }
                }
                texts.push_back({b, r, c});
            }
            const double right = kMargin + cols.size * scale_;
            pdf_.line({kMargin, y}, {right, y}, kGrid, 0.4);
            pdf_.line({kMargin, y}, {kMargin, y + high}, kGrid, 0.4);
            for (const int c : cols.all) {
                if (!crossed.contains(c)) {
                    const double x = kMargin + (cols.places.at(c) + range(cols, c, c)->second) * scale_;
                    pdf_.line({x, y}, {x, y + high}, kGrid, 0.4);
                }
            }
        }
        const double bottom = y_ + rows.size * scale_;
        pdf_.line({kMargin, bottom}, {kMargin + cols.size * scale_, bottom}, kGrid, 0.4);
        for (const Area2& m : s_.merges) {
            const Box b = box(rows, cols, m);
            if (b.width > 0 && b.height > 0) {
                const CellStyle& style = *s_.style(m.r1, m.c1);
                pdf_.fill(b, style.fill.empty() ? 0xFFFFFF : rgb(looks::exact_fill(style), 0xFFFFFF));
                frame(b, style.border ? kFrame : kGrid);
                texts.push_back({b, m.r1, m.c1});
            }
        }
        for (const Box& b : frames) {
            frame(b, kFrame);
        }
        for (const Writing& w : texts) {
            write(w.box, w.r, w.c);
        }
    }

    void write(const Box& b, int r, int c) {
        const CellStyle& style = *s_.style(r, c);
        const bool one = s_.merged(r, c) == nullptr;
        const Workbook::Look shown = book_.shown(s_, r, c, one ? s_.width(c) : 0);
        if (shown.text.empty()) {
            return;
        }
        const uint32_t color =
            rgb(shown.color.empty() ? looks::exact_color(style) : looks::font_rgb(shown.color), 0x1A1A1A);
        const double edge = kEdges / 2 * scale_, line = kLine * scale_;
        const auto parts =
            lines(text_of(r, c, one ? s_.width(c) : 0), style, color, style.wrap ? b.width - 2 * edge : 1e9);
        const std::string align = !style.align.empty()      ? style.align
                                  : shown.value.is_number() ? "right"
                                                            : "left";
        const double all = line * static_cast<double>(parts.size());
        double y =
            one ? std::max(b.y, b.y + b.height - all - scale_) : b.y + std::max(0.0, (b.height - all) / 2);
        const bool cut = all > b.height || std::any_of(parts.begin(), parts.end(),
                                                       [&](const pdf::Line& p) { return p.width > b.width; });
        if (cut) {
            pdf_.begin_clip(b);
        }
        for (const pdf::Line& part : parts) {
            const double room = b.width - 2 * edge - part.width;
            const double shift = align == "right" ? room : align == "center" ? room / 2 : 0;
            pdf::draw(pdf_, part, b.x + edge + (room < 0 && align != "right" ? 0 : shift),
                      pdf::baseline(y, line, kSize * scale_));
            y += line;
        }
        if (cut) {
            pdf_.end_clip();
        }
    }

    void print_chart(const Chart& chart) {
        constexpr double kWide = 720, kHigh = 360;  // of the picture
        const std::string svg = charts::to_svg(chart, book_.chart_data(s_, chart), static_cast<int>(kWide),
                                               static_cast<int>(kHigh));
        const dom::Node root = dom::parse(svg);
        if (page_width_ <= 0) {
            turn(false);
        }
        const double scale = std::min(1.0, room_x() / kWide);
        if (y_ <= 0 || y_ + kHigh * scale > page_height_ - kMargin - kFootLine) {
            new_page();
        }
        SvgPrinter(pdf_, kMargin, y_, scale).draw(root);
        y_ += kHigh * scale + 18;
    }

    pdf::Writer& pdf_;
    const Workbook& book_;
    const Sheet& s_;
    std::vector<int> rows_, cols_;  // that are printed
    std::map<int, double> widths_, heights_;
    double page_width_ = 0, page_height_ = 0, scale_ = 1, y_ = 0;
};

}  // namespace

Bytes dump_pdf(const Workbook& book, const std::vector<SheetPtr>& sheets, Text* missing) {
    pdf::Writer pdf(book.name());
    for (const SheetPtr& s : sheets) {
        SheetPrinter(pdf, book, *s).print();
    }
    const pdf::Font font{8};
    for (size_t i = 0; i < pdf.pages(); ++i) {
        pdf.select(i);
        const Box& page = pdf.page_box();
        const Text number = wide(std::to_string(i + 1) + " / " + std::to_string(pdf.pages()));
        pdf.text(page.width - kMargin - pdf::width_of(number, font), page.height - 24, number, font,
                 0x5F6368);
        pdf.text(kMargin, page.height - 24, wide(str::clip(book.name(), 70)), font, 0x5F6368);
    }
    if (missing != nullptr) {
        *missing = pdf.missing();
    }
    return pdf.finish();
}

}  // namespace dornix::sheetio
