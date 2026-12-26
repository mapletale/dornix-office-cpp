#include "colors.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <ctime>

#include "paths.h"
#include "str.h"
#include "ui.h"

namespace dornix {
namespace {

constexpr std::string_view kNames[] = {"",     "red",     "green", "blue", "yellow",
                                       "cyan", "magenta", "gray",  "white"};

struct ThemeHues {
    std::string_view theme;
    std::array<int, 9> letters;
    std::array<int, 9> fillings;
};
constexpr ThemeHues kHues[] = {
    {"modern", {-1, 203, 114, 75, 221, 80, 176, 245, 255}, {-1, 88, 22, 24, 94, 23, 53, 240, 252}},
    {"lexicon", {-1, 9, 10, 14, 11, 14, 13, 7, 15}, {-1, 1, 2, 6, 3, 6, 5, 7, 7}},
    {"light", {-1, 160, 28, 25, 130, 30, 90, 244, 250}, {-1, 224, 194, 153, 229, 195, 225, 252, 255}},
    {"terminal", {-1, 1, 2, 4, 3, 6, 5, 8, 7}, {-1, 1, 2, 4, 3, 6, 5, 7, 7}},
};

const ThemeHues& hues_of(const std::string& theme) {
    const auto found = std::find_if(std::begin(kHues), std::end(kHues),
                                    [&](const ThemeHues& h) { return h.theme == theme; });
    return found != std::end(kHues) ? *found : kHues[0];
}

Style colored(int letters, int background, ColorDepth depth, bool must_differ = true) {
    Style out;
    if (depth == ColorDepth::basic) {
        if (letters >= 0) {
            const BasicColor basic = to_basic(letters, false);
            letters = basic.color;
            out.bold = basic.bold;
        }
        background = background >= 0 ? to_basic(background, true).color : background;
    }
    if (must_differ && letters == background && letters >= 0) {
        letters = to_basic(background, true).color == 0 ? 7 : 0;
    }
    out.foreground = static_cast<int16_t>(letters);
    out.background = static_cast<int16_t>(background);
    return out;
}

struct Icon {
    std::string_view program;
    std::array<const char*, 3> rows;
    const char* small;
    IconColors colors;
};
constexpr Icon kIcons[] = {
    {"writer", {" ━━━━━ ", " ━━━   ", " ━━━━  "}, "≡", {0xffffff, 0x0087d7, 4, 7}},
    {"sheets", {"┌──┬──┐", "├──┼──┤", "└──┴──┘"}, "#", {0xffffff, 0x008700, 15, 2}},
    {"base", {"╒═════╕", "╞══■══╡", "╘═════╛"}, "■", {0xffffff, 0xaf5f00, 0, 3}},
    {"slides", {"┌─────┐", "│  ►  │", "└──┬──┘"}, "►", {0xffffff, 0xd75f00, 15, 1}},
    {"calendar", {"┌┴───┴┐", "│  %d │", "└─────┘"}, "%d", {0xffffff, 0xaf0000, 1, 7}},
    {"contacts", {"  ▄▄▄  ", "  ▀▀▀  ", " ▄███▄ "}, "☺", {0xffffff, 0x008787, 0, 6}},
    {"templates", {"┌────┐┐", "│ ── ││", "└────┘┘"}, "+", {0xffffff, 0x5f5f87, 0, 7}},
    {"calc", {" 7 8 + ", " 4 5 - ", " 1 0 = "}, "=", {0xffffff, 0x585858, 15, 0}},
    {"read_book", {"╔══╦══╗", "║≡≡║≡≡║", "╚══╩══╝"}, "║", {0xffffff, 0x870087, 15, 5}},
};

const Icon& icon_of(std::string_view program) {
    const auto found = std::find_if(std::begin(kIcons), std::end(kIcons),
                                    [&](const Icon& i) { return i.program == program; });
    return found != std::end(kIcons) ? *found : kIcons[0];
}

// "%d" is the day of the month.
Text with_day(const char* row) {
    return wide(str::replace(row, "%d", str::format("%2d", paths::local_time(std::time(nullptr)).tm_mday)));
}

}  // namespace

Hue hue_named(std::string_view name) {
    const auto found = std::find(std::begin(kNames), std::end(kNames), name);
    return found == std::end(kNames) ? Hue::none : static_cast<Hue>(found - std::begin(kNames));
}

Style mix(const Palette& palette, Hue letters, Hue filling, Role base) {
    Style style = palette[base];
    if (letters == Hue::none && filling == Hue::none) {
        return style;
    }
    if (palette.depth() == ColorDepth::mono) {
        style.reverse = style.reverse != (filling != Hue::none);
        return style;
    }
    const std::string& theme = palette.name();
    const ThemeHues& hues = hues_of(theme);
    int foreground = style.foreground;
    int background = style.background;
    if (filling != Hue::none) {
        background = hues.fillings[static_cast<size_t>(filling)];
        const bool bright = background == 2 || background == 3 || background == 6 || background == 7;
        if (theme == "light" || filling == Hue::white ||
            ((theme == "lexicon" || theme == "terminal") && bright)) {
            foreground = theme == "light" || theme == "modern" ? 232 : 0;
        } else {
            foreground = theme == "modern" ? 255 : 15;
        }
    }
    if (letters != Hue::none) {
        const bool on_white = filling == Hue::white && theme == "modern";
        foreground = (on_white ? hues_of("light") : hues).letters[static_cast<size_t>(letters)];
    }
    return colored(foreground, background, palette.depth());
}

Style icon_style(const Palette& palette, const IconColors& colors) {
    if (palette.depth() == ColorDepth::mono) {
        Style style;
        style.reverse = true;
        return style;
    }
    if (palette.depth() == ColorDepth::full && (palette.name() == "modern" || palette.name() == "light")) {
        return rgb_style(palette, colors.letters, colors.background);
    }
    return colored(colors.basic_letters, colors.basic_background, ColorDepth::basic);
}

Style rgb_style(const Palette& palette, uint32_t letters, uint32_t background) {
    if (palette.depth() == ColorDepth::mono) {
        return palette[Role::text];
    }
    return colored(nearest_color(letters), nearest_color(background), palette.depth());
}

Style dots_style(const Palette& palette, uint32_t upper, uint32_t lower) {
    return colored(nearest_color(upper), nearest_color(lower), palette.depth(), false);
}

int nearest_color(uint32_t rgb) {
    constexpr std::array<int, 6> kSteps{0, 95, 135, 175, 215, 255};
    const std::array<int, 3> want{static_cast<int>(rgb >> 16U & 255U), static_cast<int>(rgb >> 8U & 255U),
                                  static_cast<int>(rgb & 255U)};
    std::array<int, 3> cube{};
    int far_cube = 0;
    int far_gray = 0;
    const int gray =
        std::clamp(static_cast<int>(std::lround(((want[0] + want[1] + want[2]) / 3.0 - 8) / 10)), 0, 23);
    for (size_t k = 0; k < 3; ++k) {
        const auto best = std::min_element(kSteps.begin(), kSteps.end(), [&](int a, int b) {
            return std::abs(a - want[k]) < std::abs(b - want[k]);
        });
        cube[k] = static_cast<int>(best - kSteps.begin());
        far_cube += (*best - want[k]) * (*best - want[k]);
        far_gray += (8 + 10 * gray - want[k]) * (8 + 10 * gray - want[k]);
    }
    return far_gray < far_cube ? 232 + gray : 16 + 36 * cube[0] + 6 * cube[1] + cube[2];
}

void draw_icon(Ui& ui, int row, int col, std::string_view program) {
    const Icon& icon = icon_of(program);
    const Style style = icon_style(ui.palette(), icon.colors);
    for (int i = 0; i < 3; ++i) {
        ui.screen().put(row + i, col, with_day(icon.rows[static_cast<size_t>(i)]), style);
    }
}

void draw_small_icon(Ui& ui, int row, int col, std::string_view program) {
    const Icon& icon = icon_of(program);
    Text text = with_day(icon.small);
    text = (text.size() == 1 ? U"  " : U" ") + text + U" ";
    ui.screen().put(row, col, text, icon_style(ui.palette(), icon.colors));
}

}  // namespace dornix
