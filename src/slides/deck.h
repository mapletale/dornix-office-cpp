// Presentations: slides as Markdown, read from PPTX, PPT and ODP, written as PPTX, Markdown and HTML.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "file_doc.h"
#include "markup.h"
#include "package.h"

namespace dornix {

inline constexpr const char* kColumns = "|||";  // a line between two columns of a slide

struct Slide {
    std::string title;  // one line of Markdown
    std::string body;
    std::string notes;  // for the speaker
    bool cover = false;
    bool hidden = false;
    bool operator==(const Slide&) const = default;

    std::vector<std::string> columns() const;  // the body, or its two halves
};
using Slides = std::vector<Slide>;
using Pictures = std::map<std::string, Bytes>;

struct DeckTheme {
    const char* name;
    const char* shown;
    uint32_t background, text, title, accent;
};
const std::vector<DeckTheme>& deck_themes();
const DeckTheme& deck_theme(const std::string& name);  // the first one if there is no such

// A piece of a slide, from top to bottom
struct Chunk {
    enum Kind { text, code, table, picture };
    Kind kind = text;
    markup::Blocks blocks;  // for the others: one block
    std::string alt = {};   // of a picture
    std::string name = {};
};
std::vector<Chunk> chunks(const std::string& body);

std::string to_markdown(const Slides& slides);
Slides from_markdown(const std::string& text);

class Deck final : public FileDoc {
  public:
    Slides slides{Slide{.title = {}, .body = {}, .notes = {}, .cover = true}};
    size_t at = 0;
    std::string theme = "Light";
    Pictures media;

    std::string usual_ext() const override { return ".pptx"; }
    void load(ByteView data, const std::string& ext) override;
    Bytes dump(const std::string& ext) override;
    std::string losses(const std::string& ext) const override;
    bool is_empty() const override;
    Spot spot() const override { return {static_cast<int>(at)}; }
    void go(const Spot& spot) override;

    const Slide& slide() const { return slides[at]; }
    std::string heading() const;  // of the whole presentation: the first title
    // From the presentation or from the disk; empty if there is none.
    Bytes picture(const std::string& name) const;

    // ------------------------------------------------------------ changes, inside of an Edit
    void change(const Slide& now);
    void insert(size_t before, const Slides& more);
    void erase(size_t which);
    void move(int step);
};

// ---------------------------------------------------------------- files
struct Presentation {
    Slides slides;
    Pictures media;
    std::string theme;
    bool is_own = false;  // written by this program
};
Presentation read_presentation(ByteView data, const std::string& ext);  // throws FormatError
Presentation read_pptx(const Package& package);
Presentation read_odp(const Package& package);
Presentation read_ppt(ByteView data);
Bytes write_pptx(const Deck& deck);
std::string deck_to_html(const Deck& deck);                    // shows itself in a browser
Bytes deck_to_pdf(const Deck& deck, Text* missing = nullptr);  // see pdf::Writer::missing()

// What the readers share. A part of a slide and its place, in any units
struct Placed {
    double x = 0, y = 0;
    std::string text;
};
// Blocks as Markdown; lines of plain text stay together.
std::string slide_text(const markup::Blocks& blocks);
// A title is one line of Markdown.
std::string title_text(markup::Spans spans);
// The title of a slide where it is an ordinary text: one short line above all others. It is taken out.
std::string title_from(std::vector<Placed>& found);
struct Arrangement {
    double width;  // of a slide
    double near;   // things on one height
    bool cover = false;
    bool two_columns = false;  // the layout says so
    bool in_order = false;     // do not sort by height
};
std::string arrange(const std::vector<Placed>& found, const Arrangement& how);
// Paragraphs written only with a font of programs are lines of code.
void find_code(markup::Blocks& blocks);

}  // namespace dornix
