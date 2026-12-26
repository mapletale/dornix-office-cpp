// How cells look in files of Excel: fonts, colors, borders, number formats.
#pragma once

#include <array>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "dom.h"
#include "workbook.h"

namespace dornix {

// Fonts, borders and colors of a loaded cell exactly as they were, as elements of styles.xml: <font>,
// <fill>, <border>, <alignment>, <protection>. Colors are written as RGB, so that they do not depend
// on the theme of the file. Empty: the usual.
struct Extra {
    std::string font, fill, border, alignment, protection;
    StylePtr was = nullptr;  // what they mean for the program
    auto operator<=>(const Extra&) const = default;
};

namespace looks {

std::string font_rgb(const std::string& color);  // the colors of the program as they look in Excel
std::string fill_rgb(const std::string& color);
// The nearest of the program's colors; empty for the usual black on white. rgb: "FF8000", "#FF8000"
std::string hue(const std::string& rgb, bool fill);

using Palette = std::array<std::string, 64>;
const Palette& usual_palette();
std::string tinted(const std::string& rgb, double tint);  // lighter or darker

std::optional<std::string> number_format(int id);  // "0.00" for 2
int number_format(const std::string& code);        // -1: it has no number of its own

// A cell of another format, to be made into a style
struct Raw {
    std::string fmt;
    std::string font_name = "Calibri";
    double size = 11;
    bool bold = false, italic = false, strike = false;
    int underline = 0;                                 // 1 single, 2 double, 33 and 34 for accounting
    int script = 0;                                    // 1 above, 2 below
    std::string color, fill;                           // RGB or empty
    std::array<std::pair<int, std::string>, 4> lines;  // left, right, top, bottom: (kind, color)
    int horizontal = 0, vertical = 2;
    bool wrap = false, shrink = false;
    int indent = 0, turn = 0;
    bool locked = true, hidden = false;
};
StylePtr style(const Raw& raw);

StylePtr with(CellStyle style, Extra extra);
// Colors for a page or a browser: exactly as in the file, if they were not changed. Empty: the usual.
std::string exact_color(const CellStyle& style);
std::string exact_fill(const CellStyle& style);

// A table of styles for a new file: collects them and gives numbers
class Table {
  public:
    explicit Table(const std::string& usual_font);
    int number(StylePtr style);
    Bytes xml() const;

  private:
    struct List {
        std::vector<std::string> all;
        std::map<std::string, int> places;
        int place(const std::string& one);
    };
    std::map<StylePtr, int> known_;
    List fonts_, fills_, borders_, xfs_;
    std::map<std::string, int> formats_;
};

// What the program cannot keep, for the question before saving
enum class Lost {
    macros,
    pivot,
    pictures,
    slicers,
    links,
    forms,
    conditional,
    charts,
    arrays,
    formulas,
    tables,
    validation
};
std::string say(const std::set<Lost>& lost);

}  // namespace looks
}  // namespace dornix
