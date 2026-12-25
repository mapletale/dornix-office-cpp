// Charts drawn with characters, and as SVG for export.
//
// On the screen every series has its own color and its own filling or marker, so a chart can be read
// without colors, printed and pasted into a text.
#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "bytes.h"
#include "workbook.h"

namespace dornix::charts {

using Data = Workbook::ChartData;

inline constexpr int kText = -1, kMuted = -2;  // besides the numbers of series
extern const std::vector<std::string> kSlots;  // colors of the series on the screen

std::vector<std::pair<std::string, std::string>> kind_names();  // (kind, how it is called)

// Round numbers that cover low..high, at most n steps
std::vector<double> ticks(double low, double high, int n);
std::string label(double v);  // a short number for an axis or a bar

class Canvas {
  public:
    Canvas(int width, int height);
    int width() const { return width_; }
    int height() const { return height_; }
    void put(int row, int col, const Text& text, int slot = kText);
    void put(int row, int col, const std::string& text, int slot = kText);
    bool is_free(int row, int col) const;

    struct Segment {
        Text text;
        int slot;
    };
    std::vector<Segment> segments(int row) const;  // for drawing
    std::string text() const;

  private:
    struct Cell {
        Text text = U" ";  // empty: the right half of a wide character
        int slot = kText;
    };
    Cell& at(int row, int col) { return cells_[static_cast<size_t>(row * width_ + col)]; }
    const Cell& at(int row, int col) const { return cells_[static_cast<size_t>(row * width_ + col)]; }
    int width_, height_;
    std::vector<Cell> cells_;
};

Canvas draw(const std::string& kind, const std::string& title, const Data& data, int width, int height);

// The chart as a picture for HTML. Every mark has a tooltip.
std::string to_svg(const Chart& chart, const Data& data, int width = 720, int height = 360);

}  // namespace dornix::charts
