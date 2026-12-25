// Documents with headings, lists and tables. On the screen they are Markdown, on the disk DOCX, ODT,
// HTML and so on; between the two a document is a list of blocks.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "bytes.h"

namespace dornix::markup {

// How a run of letters looks. They are always in this order.
struct Marks {
    bool bold = false, code = false, italic = false, strike = false, underline = false;
    bool operator==(const Marks&) const = default;
    Marks operator|(const Marks& other) const;
    bool any() const { return *this != Marks(); }
};

struct Span {
    std::string text;
    Marks marks;
    std::string link;  // empty: none
    bool operator==(const Span&) const = default;
};
using Spans = std::vector<Span>;

enum class Align { left, center, right };

struct Block {
    enum Kind { heading, paragraph, item, quote, code, table, rule, page };
    Kind kind = paragraph;
    int level = 0;              // of a heading: from 1; of an item of a list: from 0
    std::optional<int> number;  // of an item; nothing: a bullet
    Align align = Align::left;
    int indent = 0;  // a paragraph moved to the right by so many spaces, as in a letter
    Spans spans;
    std::vector<std::string> lines;        // of code
    std::vector<std::vector<Spans>> rows;  // of a table; the first one has the headings
    std::vector<Align> columns;
    bool operator==(const Block&) const = default;

    static Block of_heading(int level, Spans spans);
    static Block of_text(Spans spans, Align align = Align::left, int indent = 0);
    static Block of_item(int depth, std::optional<int> number, Spans spans);
    static Block of_quote(Spans spans);
    static Block of_code(std::vector<std::string> lines);
    // Makes the rows equally long.
    static Block of_table(std::vector<std::vector<Spans>> rows, std::vector<Align> columns = {});
    static Block of_kind(Kind kind);  // a rule or a page
};
using Blocks = std::vector<Block>;

// What a file had in it
struct Document {
    Blocks blocks;
    std::string title;
    std::vector<std::string> lost;  // names of what is not kept: "pictures"
};

inline constexpr const char* kPage = "\\newpage";

Blocks parse(std::string_view markdown);
Spans parse_inline(std::string_view markdown);
std::string show(const Blocks& blocks);  // Markdown that is pleasant to read and to edit
std::string plain(const Spans& spans);
// How long the mark of an item of a list is, with the spaces before it: "  - text" -> 4. 0: none
size_t item_mark(std::string_view line);
// Without empty pieces, neighbours that look the same are one.
Spans join(const Spans& spans);
bool is_blank(const Spans& spans);
// The same letters with the same looks; how a space looks does not matter.
bool look_same(const Spans& a, const Spans& b);
// Without empty lines around the text and spaces at its end
void trim(Spans& spans);
// Lists that begin deep: Markdown knows only one step at a time.
void tidy_depths(Blocks& blocks);
// Footnotes: at the end, "[1] text"; notes without a text are left out.
void add_notes(Blocks& blocks, const std::vector<Spans>& notes);
// Widths of the columns, in letters
std::vector<int> column_widths(const Block& table);

std::string to_html(const Blocks& blocks, const std::string& title = "Document");
std::string spans_html(const Spans& spans);

}  // namespace dornix::markup
