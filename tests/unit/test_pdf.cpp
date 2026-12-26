// PDF files that the office writes.
#include <doctest/doctest.h>
#include <algorithm>
#include <cmath>
#include <string>

#include "converter.h"
#include "deck.h"
#include "documents.h"
#include "file_doc.h"
#include "flow.h"
#include "font_file.h"
#include "pdf_file.h"
#include "sheetio.h"
#include "str.h"
#include "to_pdf.h"
#include "workbook.h"

using namespace dornix;

namespace {

// What our own reader finds in it, as Markdown on one line
std::string text_of(const Bytes& pdf) {
    REQUIRE(pdf.starts_with("%PDF-1.7"));
    REQUIRE(pdf.ends_with("%%EOF\n"));
    return str::join(str::words(markup::show(documents::read_pdf(pdf).blocks)), " ");
}

size_t count(const std::string& all, const std::string& part) {
    size_t out = 0;
    for (size_t at = all.find(part); at != std::string::npos; at = all.find(part, at + 1)) {
        ++out;
    }
    return out;
}

}  // namespace

TEST_CASE("fonts: letters, widths, only the used ones") {
    for (const char* name :
         {"sans", "sans-bold", "sans-italic", "sans-bold-italic", "mono", "mono-bold", "symbols"}) {
        CAPTURE(name);
        REQUIRE(pdf::own_font(name) != nullptr);
    }
    const pdf::FontPtr sans = pdf::own_font("sans"), mono = pdf::own_font("mono");
    for (const char32_t ch : TextView(U"AzЯяёЁіїґ№€äñłα«»—…")) {
        CHECK(sans->glyph(ch) != 0);
        CHECK(mono->advance(mono->glyph(ch)) == 600);
    }
    CHECK(sans->glyph(0x4F60) == 0);
    CHECK(sans->advance(sans->glyph(U'W')) > 2 * sans->advance(sans->glyph(U'i')));

    const uint16_t composite = sans->glyph(U'é');
    const Bytes small = sans->subset({composite});
    CHECK(small.size() < 20000);
    CHECK(small.starts_with(Bytes("\0\1\0\0", 4)));
    CHECK(pdf::FontFile::parse(small) == nullptr);  // without the table of characters
    CHECK(pdf::FontFile::parse("not a font") == nullptr);
    CHECK(pdf::FontFile::parse("") == nullptr);
}

TEST_CASE("PDF: damaged fonts do no harm") {
    // The file of a font from the inside of the program, with wrong bytes
    const Bytes good = pdf::own_font("mono")->subset({1, 2, 3});
    unsigned seed = 7;
    for (int i = 0; i < 300; ++i) {
        Bytes bad = good;
        for (int k = 0; k < 5; ++k) {
            seed = seed * 1103515245U + 12345U;
            bad[(seed >> 8U) % 200U] = static_cast<char>(seed >> 24U);
        }
        if (const pdf::FontPtr font = pdf::FontFile::parse(bad)) {
            font->subset({font->glyph(U'a')});
        }
    }
}

TEST_CASE("PDF: lines break between words") {
    const pdf::Font font{10};
    const auto lines =
        pdf::wrap({{.text = U"один два три четыре", .font = font}}, pdf::width_of(U"один два", font) + 0.1);
    REQUIRE(lines.size() == 3);
    CHECK(lines[0].pieces[0].text == U"один два");
    CHECK(lines[1].pieces[0].text == U"три");
    CHECK(lines[2].pieces[0].text == U"четыре");
    CHECK(pdf::wrap({{.text = U"a\n\nb", .font = font}}, 100).size() == 3);
    CHECK(pdf::wrap({}, 100).size() == 1);
    // a long word is cut, nothing is lost
    std::string all;
    const auto parts = pdf::wrap({{.text = Text(200, U'ж'), .font = font}}, 50);
    size_t letters = 0;
    for (const pdf::Line& line : parts) {
        CHECK(line.width <= 50);
        letters += line.pieces[0].text.size();
    }
    CHECK(letters == 200);
    CHECK(pdf::wrap({{.text = U"слово", .font = font}}, 0.1).size() == 5);
}

TEST_CASE("PDF: a document") {
    const Bytes pdf = convert(
        "# Отчёт\n\nПростой **жирный** текст, [ссылка](https://example.org/a).\n\n- пункт\n  - глубже\n\n"
        "| Имя | Сумма |\n|---|--:|\n| Мира | 12 |\n\n> цитата\n\n```\nкод();\n```\n",
        ".md", ".pdf");
    const std::string text = text_of(pdf);
    for (const char* part :
         {"Отчёт", "Простой", "жирный", "ссылка", "пункт", "глубже", "Мира", "12", "цитата", "код();"}) {
        CAPTURE(part);
        CHECK(str::contains(text, part));
    }
    CHECK(count(pdf, "/Type/Page/") == 1);
    CHECK(str::contains(pdf, "/URI(https://example.org/a)"));
    CHECK(str::contains(pdf, "/Outlines"));
    CHECK(
        pdf ==
        convert(  // the same text gives the same file
            "# Отчёт\n\nПростой **жирный** текст, [ссылка](https://example.org/a).\n\n- пункт\n  - глубже\n\n"
            "| Имя | Сумма |\n|---|--:|\n| Мира | 12 |\n\n> цитата\n\n```\nкод();\n```\n",
            ".md", ".pdf"));
    CHECK(count(convert("", ".md", ".pdf"), "/Type/Page/") == 1);
}

TEST_CASE("PDF: long documents have several pages with numbers") {
    std::string source = "| Город | Люди |\n|---|---|\n";
    for (int i = 0; i < 120; ++i) {
        source += "| город " + std::to_string(i) + " | " + std::to_string(i * 7) + " |\n";
    }
    const Bytes pdf = convert(source, ".md", ".pdf");
    const size_t pages = count(pdf, "/Type/Page/");
    CHECK(pages >= 3);
    const std::string text = text_of(pdf);
    CHECK(count(text, "Город") == pages);  // the head of the table is on each
    CHECK(str::contains(text, "город 119"));
    CHECK(count(convert("one\n\n\\newpage\n\ntwo\n", ".md", ".pdf"), "/Type/Page/") == 2);
}

TEST_CASE("PDF: plain text stays as it is") {
    Text missing;
    const Bytes pdf = pdf::of_text(U"Привет,\tмир\n  # не заголовок\n\fвторая страница", "Имя", &missing);
    CHECK(count(pdf, "/Type/Page/") == 2);
    CHECK(missing.empty());
    const std::string text = text_of(pdf);
    CHECK(str::contains(text, "Привет, мир"));
    CHECK(str::contains(text, "не заголовок"));
    CHECK(str::contains(text, "вторая страница"));

    pdf::of_text(U"да مرحبا", "", &missing);
    CHECK(missing == U"مرحبا");
    CHECK(str::contains(pdf::note(missing), "مرحبا"));
    CHECK(pdf::note({}).empty());
    pdf::of_text(U"𝐀𝘈𝙰 ┌─┐ ✓ → שלום\x01\xDC80", "", &missing);
    CHECK(missing == U"\xDC80");
}

TEST_CASE("PDF: sheets") {
    Workbook book;
    Sheet& s = *book.sheets[0];
    s.name = "Продажи";
    book.load("Месяц;Доход\nЯнварь;10\nФевраль;20\n", ".csv");
    Sheet& sheet = *book.sheets[0];
    sheet.charts.push_back(book.make_chart(sheet, {0, 0, 2, 1}, "column", "Доходы"));
    sheet.charts.push_back(book.make_chart(sheet, {0, 0, 2, 1}, "pie", "Доли"));
    sheet.charts.push_back(book.make_chart(sheet, {0, 0, 2, 1}, "area", "Ход"));
    const std::string text = text_of(sheetio::dump_pdf(book, book.sheets));
    for (const char* part : {"Месяц", "Январь", "20", "Доходы", "Доли", "Ход"}) {
        CAPTURE(part);
        CHECK(str::contains(text, part));
    }
    CHECK(count(sheetio::dump_pdf(Workbook(), {}), "/Type/Page/") == 1);

    // far from each other: no pages without anything between
    const Bytes far = convert("a" + std::string(3000, '\n') + "b\n", ".csv", ".pdf");
    CHECK(count(far, "/Type/Page/") <= 2);
    CHECK(str::contains(text_of(far), "b"));
    // wide: the columns go on other pages, none is lost
    std::string wide_row;
    for (int i = 0; i < 100; ++i) {
        wide_row += "c" + std::to_string(i) + ";";
    }
    const Bytes wide_table = convert(wide_row + "\n", ".csv", ".pdf");
    CHECK(count(wide_table, "/Type/Page/") > 1);
    for (const char* part : {"c0", "c50", "c99"}) {
        CHECK(str::contains(text_of(wide_table), part));
    }
}

TEST_CASE("PDF: slides") {
    Deck deck;
    deck.slides = {
        {.title = "Начало", .body = "мы", .notes = {}, .cover = true},
        {.title = "Тайна", .body = "x", .notes = {}, .hidden = true},
        {.title = "Дела", .body = "- раз\n\n|||\n\n```\nкод\n```\n\n![вид](нет.png)", .notes = "молчать"}};
    for (const DeckTheme& theme : deck_themes()) {
        deck.theme = theme.name;
        const Bytes pdf = deck_to_pdf(deck);
        CHECK(count(pdf, "/Type/Page/") == 2);
        const std::string text = text_of(pdf);
        for (const char* part : {"Начало", "мы", "Дела", "раз", "код", "вид"}) {
            CAPTURE(part);
            CHECK(str::contains(text, part));
        }
        CHECK_FALSE(str::contains(text, "Тайна"));
        CHECK_FALSE(str::contains(text, "молчать"));
    }
}
