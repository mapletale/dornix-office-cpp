// Documents: Markdown, blocks and files of other programs.
#include <doctest/doctest.h>
#include <algorithm>

#include <random>

#include "documents.h"
#include "file_doc.h"
#include "helpers.h"
#include "str.h"
#include "webpage.h"

using namespace dornix;
using namespace dornix::markup;

namespace {

// Documents of all kinds of blocks, with signs that mean something in Markdown.
class Random {
  public:
    explicit Random(unsigned seed) : engine_(seed) {}

    Blocks blocks() {
        Blocks out;
        int depth = -1;
        for (int i = number(1, 12); i > 0; --i) {
            const int kind = number(0, 9);
            if (kind == 0) {
                out.push_back(Block::of_heading(number(1, 6), spans(false, false)));
            } else if (kind < 4) {
                const int side = number(0, 5);
                out.push_back(Block::of_text(spans(true, true),
                                             side < 2 ? static_cast<Align>(side + 1) : Align::left,
                                             side == 2 ? number(16, 60) : 0));
            } else if (kind < 7) {
                depth = std::min(depth + 1, number(0, 3));
                out.push_back(Block::of_item(depth,
                                             number(0, 1) == 0 ? std::nullopt : std::optional(number(1, 30)),
                                             spans(true, true)));
                continue;
            } else if (kind == 7) {
                out.push_back(Block::of_quote(spans(true, true)));
            } else if (kind == 8) {
                std::vector<std::string> lines;
                for (int k = number(1, 3); k > 0; --k) {
                    lines.push_back(str::repeat(" ", number(0, 3)) + "x" + word());
                }
                if (out.empty() || out.back().kind != Block::code) {
                    out.push_back(Block::of_code(lines));
                }
            } else {
                std::vector<std::vector<Spans>> rows(static_cast<size_t>(number(1, 3)));
                const int width = number(2, 4);
                std::vector<Align> columns;
                for (int c = 0; c < width; ++c) {
                    columns.push_back(static_cast<Align>(number(0, 2)));
                    for (auto& row : rows) {
                        row.push_back(spans(true, &row != &rows[0]));
                    }
                }
                out.push_back(Block::of_table(rows, columns));
                out.push_back(Block::of_text({{"after", {}, ""}}));
            }
            depth = -1;
        }
        return out;
    }

  private:
    int number(int from, int to) { return std::uniform_int_distribution(from, to)(engine_); }

    std::string word() {
        static const std::vector<std::string> kWords = {
            "one", "два",   "a*b", "**",  "snake_case", "_x_",  "`",  "~~",
            "[x]", "(y)",   "](",  "<u>", "<br>",       "|",    "\\", "#",
            "-",   "1.",    ">",   "->",  "<-",         "日本", "é",  "3*4",
            "___", "&amp;", "<",   ">",   "\"",         "=",    "!",  "http://a.b/c_d",
            "{",   "}",     ".",   "—"};
        return kWords[static_cast<size_t>(number(0, static_cast<int>(kWords.size()) - 1))];
    }

    Spans spans(bool lines, bool bold) {
        Spans out;
        for (int i = number(1, 4); i > 0; --i) {
            Span s{word(), {}, ""};
            for (int k = number(0, 3); k > 0; --k) {
                s.text += (lines && number(0, 9) == 0 ? "\n" : number(0, 3) == 0 ? "" : " ") + word();
            }
            if (i > 1 && number(0, 2) > 0) {
                s.text += " ";
            }
            const int look = number(0, 7);
            s.marks.bold = bold && (look == 1 || look == 5);
            s.marks.italic = look == 2 || look == 5;
            s.marks.strike = look == 3;
            s.marks.underline = look == 4;
            if (number(0, 6) == 0) {
                s.link = number(0, 1) == 0 ? "https://a.org/x_(y)?b=1&c=2" : "mailto:a@b.org";
                s.marks.underline = false;
            }
            out.push_back(std::move(s));
        }
        return join(out);
    }

    std::mt19937 engine_;
};

bool same(const Block& a, const Block& b) {
    Block x = a, y = b;
    bool out = look_same(a.spans, b.spans) && a.rows.size() == b.rows.size();
    for (size_t r = 0; out && r < a.rows.size(); ++r) {
        for (size_t c = 0; c < a.columns.size(); ++c) {
            out = out && c < b.rows[r].size() && look_same(a.rows[r][c], b.rows[r][c]);
        }
    }
    x.spans = y.spans = {};
    x.rows = y.rows = {};
    return out && x == y;
}

// The first difference, for the message
void compare(const Blocks& want, const Blocks& got, const std::string& about) {
    for (size_t i = 0; i < std::max(want.size(), got.size()); ++i) {
        const std::string a = i < want.size() ? show({want[i]}) : "nothing",
                          b = i < got.size() ? show({got[i]}) : "nothing";
        if (i >= want.size() || i >= got.size() || !same(want[i], got[i])) {
            std::string more;
            if (i < want.size() && i < got.size() && want[i].kind == Block::table &&
                got[i].kind == Block::table) {
                for (size_t r = 0; r < want[i].rows.size(); ++r) {
                    for (size_t c = 0;
                         c < want[i].columns.size() && r < got[i].rows.size() && c < got[i].rows[r].size();
                         ++c) {
                        const Block x = Block::of_text(want[i].rows[r][c]),
                                    y = Block::of_text(got[i].rows[r][c]);
                        more += same(x, y) ? "" : "cell\n" + show({x}) + "\n" + show({y}) + "\n";
                    }
                }
            }
            CHECK_MESSAGE(false, about, " block ", i, "\n", more.empty() ? a + "\n" + b : more);
            return;
        }
    }
}

}  // namespace

TEST_CASE("documents: Markdown") {
    const std::string text =
        "# Title\n\nSome **bold**, *slanted*, <u>under</u> and `code`.  \nNext line\n\n-> centre <-\n\n-> "
        "right\n\n"
        "                    far to the right\n\n- one\n   - two\n- three\n\n1. first\n2. second\n\n> "
        "quotation\n\n"
        "```\nint x;\n```\n\n---\n\n\\newpage\n\n| a   |   b |\n|-----|----:|\n| 1   |   2 |";
    CHECK(show(parse(text)) == text);
    const Blocks blocks = parse(text);
    CHECK(blocks[1].spans.size() == 9);
    CHECK(blocks[5].indent == 0);
    CHECK(blocks[4].indent == 20);
    CHECK(plain(parse("a_b_c 2*3*4 ______")[0].spans) == "a_b_c 2*3*4 ______");
    CHECK(parse("Title\n===")[0].kind == Block::heading);
    CHECK(parse("[x](http://a.b \"c\") <mailto:q@w.e>")[0].spans.back().text == "q@w.e");
}

TEST_CASE("documents: what is written is read back") {
    for (unsigned seed = 1; seed <= 300; ++seed) {
        const Blocks blocks = Random(seed).blocks();
        const std::string about = "seed " + std::to_string(seed);
        compare(blocks, parse(show(blocks)), about + " markdown");
        const Package docx(documents::to_docx(blocks, "Имя <1>")), odt(documents::to_odt(blocks, "Имя <1>"));
        const auto from_docx = documents::read_docx(docx);
        CHECK(from_docx.title == "Имя <1>");
        CHECK(from_docx.lost.empty());
        compare(blocks, from_docx.blocks, about + " docx");
        const auto from_odt = documents::read_odt(odt);
        CHECK(from_odt.title == "Имя <1>");
        CHECK(from_odt.lost.empty());
        compare(blocks, from_odt.blocks, about + " odt");
        const auto from_rtf = documents::read_rtf(documents::to_rtf(blocks, "Имя <1>"));
        CHECK(from_rtf.title == "Имя <1>");
        CHECK(from_rtf.lost.empty());
        compare(blocks, from_rtf.blocks, about + " rtf");
        const auto from_html = documents::read_html(to_html(blocks, "Имя <1>"));
        CHECK(from_html.title == "Имя <1>");
        compare(blocks, from_html.blocks, about + " html");
    }
}
