#include "to_pdf.h"

#include <algorithm>

#include "flow.h"
#include "str.h"
#include "unicode.h"

namespace dornix::pdf {
namespace {

constexpr double kLeft = 62, kRight = 48, kTop = 54, kBottom = 60;

void put_on_pages(Writer& pdf, const Strips& strips) {
    const double end = kPageHeight - kBottom, room = end - kTop;
    double y = kTop;
    pdf.add_page(kPageWidth, kPageHeight);
    for (size_t i = 0; i < strips.size(); ++i) {
        const Strip& strip = strips[i];
        double needed = strip.height;
        for (size_t k = i; strips[k].keep_next && k + 1 < strips.size() && needed <= room; ++k) {
            needed += strips[k + 1].height;
        }
        const bool too_low = y + needed > end && y > kTop && (needed <= room || y + strip.height > end);
        if (strip.new_page || too_low) {
            pdf.add_page(kPageWidth, kPageHeight);
            y = kTop;
            if (strip.head != nullptr) {
                for (const Strip& head : *strip.head) {
                    head.draw(pdf, kLeft, y);
                    y += head.height;
                }
            }
        }
        if (!strip.draw && y == kTop) {
            continue;  // no empty space at the top
        }
        if (strip.draw) {
            strip.draw(pdf, kLeft, y);
        }
        y += strip.height;
    }
}

Bytes with_numbers(Writer& pdf, Text* missing) {
    const Font font{9};
    for (size_t i = 0; i < pdf.pages() && pdf.pages() > 1; ++i) {
        const Text number = wide(std::to_string(i + 1) + " / " + std::to_string(pdf.pages()));
        pdf.select(i);
        pdf.text((kPageWidth - width_of(number, font)) / 2, kPageHeight - 30, number, font, 0x5F6368);
    }
    if (missing != nullptr) {
        *missing = pdf.missing();
    }
    return pdf.finish();
}

}  // namespace

Bytes of_document(const markup::Blocks& blocks, const std::string& title, Text* missing) {
    Writer pdf(title);
    const Style style;
    put_on_pages(pdf, lay_out(blocks, kPageWidth - kLeft - kRight, style));
    return with_numbers(pdf, missing);
}

Bytes of_text(TextView text, const std::string& title, Text* missing) {
    const std::string plain = str::replace(unicode::nfc(narrow(text)), "\r", "");
    const double width = kPageWidth - kLeft - kRight;
    const Font one{.size = 1, .mono = true};
    std::vector<std::string> pages = str::split(plain, '\f');
    // Lines a little longer than usual get smaller letters, very long ones are broken
    double size = 10;
    const auto columns = [&](double s) { return static_cast<int>(width / (width_of(U"0", one) * s)); };
    int widest = 0;
    for (std::string& page : pages) {
        std::vector<std::string> lines = str::split(page, '\n');
        for (std::string& line : lines) {
            std::string out;
            for (const std::string& part : str::split(line, '\t')) {  // to the next multiple of 8
                out += part;
                out += str::repeat(" ", 8 - str::width(out) % 8);
            }
            line = str::trim_end(out, " ");
            widest = std::max(widest, str::width(line));
        }
        page = str::join(lines, "\n");
    }
    while (size > 8 && widest > columns(size) && widest <= columns(8)) {
        size -= 0.1;
    }
    Strips strips;
    const double height = size * 1.2;
    for (size_t i = 0; i < pages.size(); ++i) {
        if (i > 0) {
            strips.push_back({.new_page = true});
        }
        for (const Line& line :
             wrap({{wide(str::trim_end(pages[i], "\n")), {.size = size, .mono = true}, 0}}, width)) {
            strips.push_back({height, [=](Writer& pdf, double x, double y) {
                                  draw(pdf, line, x, baseline(y, height, size));
                              }});
        }
    }
    Writer pdf(title);
    put_on_pages(pdf, strips);
    return with_numbers(pdf, missing);
}

std::string note(const Text& missing) {
    if (missing.empty()) {
        return "";
    }
    constexpr size_t kShown = 20;
    return str::say("No font has these letters, there is □ instead of them: %s",
                    missing.substr(0, kShown) + (missing.size() > kShown ? U"…" : U""));
}

}  // namespace dornix::pdf
