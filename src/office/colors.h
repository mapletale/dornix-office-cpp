// Colors for cells, charts, calendars and icons on top of the color theme.
#pragma once

#include <string>
#include <string_view>

#include "themes.h"

namespace dornix {

class Ui;

enum class Hue : uint8_t { none, red, green, blue, yellow, cyan, magenta, gray, white };
Hue hue_named(std::string_view name);  // "red"

// Letters of this color on this filling; none: as in the role "base".
Style mix(const Palette& palette, Hue letters, Hue filling = Hue::none, Role base = Role::text);

// An icon: colors as RRGGBB for 256 colors, and for the 16 basic ones. Classic themes are made of
// basic colors, and so are their icons.
struct IconColors {
    uint32_t letters, background;
    int8_t basic_letters, basic_background;
};
Style icon_style(const Palette& palette, const IconColors& colors);

Style rgb_style(const Palette& palette, uint32_t letters, uint32_t background);
Style dots_style(const Palette& palette, uint32_t upper, uint32_t lower);  // for "▀"
int nearest_color(uint32_t rgb);                                           // of the 256 colors of a terminal

// Icons of the programs, drawn with characters that every terminal font has.
constexpr int kIconWidth = 7;  // of a big one, it is three lines high
void draw_icon(Ui& ui, int row, int col, std::string_view program);
void draw_small_icon(Ui& ui, int row, int col, std::string_view program);  // four columns

}  // namespace dornix
