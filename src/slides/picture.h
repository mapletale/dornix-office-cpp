// Pictures: their sizes and their dots for the terminal. PNG, JPEG and GIF.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "bytes.h"

namespace dornix::pictures {

struct Size {
    int width, height;
    std::string type;  // "png", "jpeg", "gif"
};
// Nothing if it is no picture we know.
std::optional<Size> size_of(ByteView data);

struct Dot {
    uint8_t red = 0, green = 0, blue = 0;
    bool opaque = true;
    uint32_t rgb() const {
        return static_cast<uint32_t>(red) << 16 | static_cast<uint32_t>(green) << 8 | blue;
    }
};
struct Image {
    int width = 0, height = 0;
    std::vector<Dot> dots;
    const Dot& at(int x, int y) const {
        return dots[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)];
    }
};
// Nothing if it is damaged, too big or of an unusual kind.
std::optional<Image> read(ByteView data);
// Smaller or bigger; every dot is the mean of what it covers.
Image scaled(const Image& image, int width, int height);

}  // namespace dornix::pictures
