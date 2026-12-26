// Slides: Markdown, PPTX, pictures; and the ready workbooks of the templates.
#include <doctest/doctest.h>

#include <algorithm>

#include "converter.h"
#include "deck.h"
#include "helpers.h"
#include "i18n.h"
#include "picture.h"
#include "str.h"
#include "templates.h"
#include "workbook.h"

using namespace dornix;

namespace {

const std::string kPng = str::from_base64(
    "iVBORw0KGgoAAAANSUhEUgAAAAMAAAACCAIAAAASFvFNAAAAEklEQVR4nGP8zwAFTBCKkeE/ABQrAgPBBc+aAAAAAElFTkSuQmCC");
const std::string kGif = str::from_base64("R0lGODdhAwACAIEAAP8AAAAA/wAAAAAAACwAAAAAAwACAAAIBwABCBQYICAAOw==");

Slide slide(const char* title, const char* body, const char* notes = "") {
    Slide out;
    out.title = title;
    out.body = body;
    out.notes = notes;
    return out;
}

Slides sample() {
    Slides out{slide("Plan **B**", "Dornix\n2026", "say hello"),
               slide("List", "- one\n   - deeper\n- two *slowly*"),
               slide("Two", "left\n\n|||\n\n```\nint a;\n  b\n```"),
               slide("Table", "| City | Sum |\n|------|----:|\n| Rome |  10 |\n\n![red](red.png)")};
    out[0].cover = true;
    return out;
}

}  // namespace

TEST_CASE("slides survive Markdown and PPTX") {
    Slides slides = sample();
    CHECK(from_markdown(to_markdown(slides)) == slides);

    slides[2].hidden = true;  // Markdown does not know this
    Deck deck;
    deck.slides = slides;
    deck.theme = "Dark";
    deck.media["red.png"] = kPng;
    Deck again;
    again.load(deck.dump(".pptx"), ".pptx");
    CHECK(again.slides == slides);
    CHECK(again.theme == "Dark");
    CHECK(again.media.at("red.png") == kPng);
}

TEST_CASE("changes of slides can be undone") {
    Deck deck;
    {
        const Deck::Edit edit(deck);
        deck.insert(1, sample());
    }
    const Slides before = deck.slides;
    {
        const Deck::Edit edit(deck);
        deck.at = 1;
        deck.move(1);
        deck.erase(3);
    }
    CHECK(deck.slides.size() == 4);
    deck.undo();
    CHECK(deck.slides == before);
    deck.undo();
    CHECK(deck.is_empty());
    {
        const Deck::Edit edit(deck);
        deck.erase(0);
    }
    CHECK(deck.slides.size() == 1);  // there is always one
}

TEST_CASE("pictures are decoded") {
    for (const std::string& file : {kPng, kGif}) {
        const auto image = pictures::read(file);
        REQUIRE(image);
        CHECK(image->width == 3);
        CHECK(image->height == 2);
        CHECK(image->at(0, 0).rgb() == 0xff0000);
        CHECK(image->at(2, 1).rgb() == 0x0000ff);
        const auto small = pictures::scaled(*image, 1, 1);
        CHECK(small.dots.size() == 1);
        for (size_t cut = 0; cut < file.size(); ++cut) {
            (void)pictures::read(file.substr(0, cut));  // damaged ones do no harm
        }
    }
    CHECK_FALSE(pictures::size_of("GIF87"));
}

TEST_CASE("templates of tables calculate without errors") {
    int count = 0;
    for (const char* code : {"en", "ru", "fr"}) {
        set_language(code);
        for (size_t i = 0; i < 20; ++i) {
            const auto book = template_book(i);
            if (!book) {
                continue;
            }
            ++count;
            CHECK_FALSE(book->is_modified());
            const Sheet& s = book->sheet();
            for (const auto& [place, cell] : s.cells) {
                const Value v = book->value(s, place.r, place.c);
                INFO(code << " " << i << " " << place.r << " " << place.c);
                CHECK_FALSE(v.is_error());
            }
        }
    }
    set_language("en");
    CHECK(count == 21);
}

TEST_CASE("conversion goes through every kind of document") {
    CHECK(convert("a;b\n1;2\n", ".csv", ".html").find("<td") != Bytes::npos);
    CHECK(convert("# Head\n\ntext", ".md", ".rtf").starts_with("{\\rtf"));
    CHECK(convert(convert("# Head\n\n- a", ".md", ".pptx"), ".pptx", ".txt").find("- a") != Bytes::npos);
    CHECK_THROWS_AS(convert("x", ".md", ".png"), FormatError);
    CHECK_THROWS_AS(convert("not a zip", ".xlsx", ".csv"), FormatError);
}
