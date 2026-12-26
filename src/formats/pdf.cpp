// The text of a PDF. There are only letters and places in it, so paragraphs, lists and tables are a guess.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>

#include "builder.h"
#include "documents.h"
#include "file_doc.h"
#include "open_up.h"
#include "pdf_file.h"
#include "pdf_fonts.h"
#include "str.h"
#include "unicode.h"

namespace dornix::documents {
namespace {

using markup::Block;
using markup::Marks;
using markup::Span;
using markup::Spans;
using pdf::Object;

constexpr int kDeepestForm = 12;    // forms in forms
constexpr double kWordGap = 0.18;   // of the size of letters: a space
constexpr double kColumnGap = 2.0;  // a column of a table

using Matrix = std::array<double, 6>;
Matrix times(const Matrix& a, const Matrix& b) {
    return {a[0] * b[0] + a[1] * b[2], a[0] * b[1] + a[1] * b[3],        a[2] * b[0] + a[3] * b[2],
            a[2] * b[1] + a[3] * b[3], a[4] * b[0] + a[5] * b[2] + b[4], a[4] * b[1] + a[5] * b[3] + b[5]};
}

struct Line {
    Spans spans;  // a tab stands between columns
    double size = 0, x = 0, y = 0;
    std::string text() const { return markup::plain(spans); }
};

// ==================================================================== lines of a page
class Page {
  public:
    Page(const pdf::File& file, const Object& page,
         std::map<const Object*, std::unique_ptr<pdf::Font>>& fonts)
        : file_(file), fonts_(fonts) {
        read_links(page);
        const Object& contents = file.get(page, "Contents");
        Bytes all = file.content(contents);
        for (const Object& part : contents.items) {
            all += file.content(file.follow(part)) + "\n";
        }
        run(all, file.get(page, "Resources"), {1, 0, 0, 1, 0, 0}, 0);
        end_line();
    }
    std::vector<Line> lines;

  private:
    struct State {
        Matrix matrix;
        const pdf::Font* font = nullptr;
        double size = 0, letter_space = 0, word_space = 0, scale = 1, leading = 0, rise = 0;
    };
    struct Link {
        double left, bottom, right, top;
        std::string address;
    };

    void read_links(const Object& page) {
        for (const Object& item : file_.get(page, "Annots").items) {
            const Object& note = file_.follow(item);
            const std::string address = file_.get(file_.get(note, "A"), "URI").text;
            const std::vector<Object>& r = file_.get(note, "Rect").items;
            if (!address.empty() && r.size() == 4) {
                double v[4];
                for (size_t i = 0; i < 4; ++i) {
                    v[i] = file_.follow(r[i]).value;
                }
                links_.push_back({std::min(v[0], v[2]), std::min(v[1], v[3]), std::max(v[0], v[2]),
                                  std::max(v[1], v[3]), address});
            }
        }
    }

    const pdf::Font* font(const Object& resources, const std::string& name) {
        const Object& o = file_.get(file_.get(resources, "Font"), name);
        if (!o.dict) {
            return nullptr;
        }
        auto& known = fonts_[&o];
        if (!known) {
            known = std::make_unique<pdf::Font>(file_, o);
        }
        return known.get();
    }

    void run(const Bytes& content, const Object& resources, const Matrix& start, int depth) {
        State s;
        s.matrix = start;
        std::vector<State> stack;
        Matrix text{1, 0, 0, 1, 0, 0}, line = text;
        pdf::Lexer lexer(content);
        std::vector<Object> args;
        const auto number = [&](size_t i) { return i < args.size() ? args[i].value : 0; };
        const auto matrix = [&] {
            return Matrix{number(0), number(1), number(2), number(3), number(4), number(5)};
        };
        const auto move = [&](double x, double y) { text = line = times({1, 0, 0, 1, x, y}, line); };
        for (Object o = lexer.next(); !(o.is(Object::word) && o.text.empty()); o = lexer.next()) {
            if (!o.is(Object::word)) {
                args.push_back(std::move(o));
                continue;
            }
            const std::string& op = o.text;
            if (op == "q") {
                stack.push_back(s);
            } else if (op == "Q" && !stack.empty()) {
                s = stack.back();
                stack.pop_back();
            } else if (op == "cm") {
                s.matrix = times(matrix(), s.matrix);
            } else if (op == "BT") {
                text = line = {1, 0, 0, 1, 0, 0};
            } else if (op == "Tf" && args.size() > 1) {
                s.font = font(resources, args[0].text);
                s.size = number(1);
            } else if (op == "Td") {
                move(number(0), number(1));
            } else if (op == "TD") {
                s.leading = -number(1);
                move(number(0), number(1));
            } else if (op == "Tm") {
                text = line = matrix();
            } else if (op == "T*") {
                move(0, -s.leading);
            } else if (op == "Tc") {
                s.letter_space = number(0);
            } else if (op == "Tw") {
                s.word_space = number(0);
            } else if (op == "Tz") {
                s.scale = number(0) / 100;
            } else if (op == "TL") {
                s.leading = number(0);
            } else if (op == "Ts") {
                s.rise = number(0);
            } else if (op == "'" || op == "\"") {
                if (op == "\"" && args.size() > 2) {
                    s.word_space = number(0);
                    s.letter_space = number(1);
                }
                move(0, -s.leading);
                show(s, text, args.empty() ? "" : args.back().text);
            } else if (op == "Tj" && !args.empty()) {
                show(s, text, args[0].text);
            } else if (op == "TJ" && !args.empty()) {
                for (const Object& item : args[0].items) {
                    if (item.is(Object::string)) {
                        show(s, text, item.text);
                    } else {
                        text = times({1, 0, 0, 1, -item.value / 1000 * s.size * s.scale, 0}, text);
                    }
                }
            } else if (op == "Do" && !args.empty() && depth < kDeepestForm) {
                const Object& form = file_.get(file_.get(resources, "XObject"), args[0].text);
                if (file_.get(form, "Subtype").is_name("Form")) {
                    Matrix own{1, 0, 0, 1, 0, 0};
                    const std::vector<Object>& m = file_.get(form, "Matrix").items;
                    for (size_t i = 0; i < 6 && m.size() == 6; ++i) {
                        own[i] = file_.follow(m[i]).value;
                    }
                    const Object& inside = file_.get(form, "Resources");
                    run(file_.content(form), inside.dict ? inside : resources, times(own, s.matrix),
                        depth + 1);
                }
            } else if (op == "BI") {  // a picture in the text
                size_t end = content.find("ID", lexer.at());
                while (end != content.npos) {
                    end = content.find("EI", end + 2);
                    const auto blank = [&](size_t i) {
                        return i >= content.size() || ByteView(" \n\r\t").find(content[i]) != ByteView::npos;
                    };
                    if (end == content.npos || (blank(end - 1) && blank(end + 2))) {
                        break;
                    }
                }
                lexer.go(end == content.npos ? content.size() : end + 2);
            }
            args.clear();
        }
    }

    void show(const State& s, Matrix& text, ByteView string) {
        if (s.font == nullptr) {
            return;
        }
        for (const pdf::Font::Letter& letter : s.font->read(string)) {
            const Matrix all = times(times({s.size * s.scale, 0, 0, s.size, 0, s.rise}, text), s.matrix);
            const double advance = letter.width * s.size * s.scale +
                                   (s.letter_space + (letter.is_space ? s.word_space : 0)) * s.scale;
            text = times({1, 0, 0, 1, advance, 0}, text);
            add(letter, all, *s.font);
        }
    }

    void add(const pdf::Font::Letter& letter, const Matrix& m, const pdf::Font& font) {
        const double along = std::hypot(m[0], m[1]);
        const double size = along == 0 ? 0 : std::abs(m[0] * m[3] - m[1] * m[2]) / along;
        if (size < 0.5 || letter.text.empty()) {
            return;
        }
        // along the line of the text and across it, for turned texts as well
        const double dx = m[0] / along, dy = m[1] / along;
        const double u = m[4] * dx + m[5] * dy, v = m[5] * dx - m[4] * dy;
        const bool same_line = !line_.spans.empty() && std::abs(dx - dx_) + std::abs(dy - dy_) < 0.1 &&
                               std::abs(v - line_.y) < 0.6 * std::max(size, line_.size) &&
                               u > end_ - 4 * std::max(size, line_.size);
        // the same letter once more, a bit to the side: this is how poor programs make bold ones
        if (same_line && u < last_ + 0.4 * letter.width * along && u > last_ - 0.1 * size &&
            letter.text == last_text_ && letter.width > 0.1 && letter.text != " ") {
            return;
        }
        if (!same_line) {
            end_line();
            line_.x = u;
            line_.y = v;
            dx_ = dx;
            dy_ = dy;
        } else if (u - end_ > kColumnGap * size && !ends_with_tab()) {
            line_.spans.push_back({"\t", {}, ""});
        } else if (u - end_ > kWordGap * size && !line_.spans.back().text.ends_with(' ') &&
                   !ends_with_tab()) {
            line_.spans.push_back({" ", line_.spans.back().marks, line_.spans.back().link});
        }
        const double width = letter.width * along;
        std::string link;
        for (const Link& k : links_) {
            const double x = m[4] + dx * width / 2, y = m[5] + size * 0.2;
            link = x > k.left && x < k.right && y > k.bottom && y < k.top ? k.address : link;
        }
        const bool blank = str::is_blank(letter.text);
        if (!blank) {
            line_.size = std::max(line_.size, std::round(size * 10) / 10);
        }
        Marks marks;
        marks.bold = font.bold;
        marks.italic = font.italic;
        marks.code = font.fixed;
        line_.spans.push_back({blank ? " " : letter.text, marks, link});
        last_ = u;
        last_text_ = letter.text;
        end_ = u + width;
    }

    bool ends_with_tab() const { return !line_.spans.empty() && line_.spans.back().text == "\t"; }

    void end_line() {
        Spans spans = markup::join(line_.spans);
        for (Span& s : spans) {  // several spaces are one
            std::string text;
            for (const char c : s.text) {
                if (c != ' ' || !text.ends_with(' ')) {
                    text += c;
                }
            }
            s.text = text;
        }
        if (!markup::is_blank(spans)) {
            spans.front().text.erase(0, spans.front().text.find_first_not_of(" \t"));
            spans.back().text = str::trim_end(spans.back().text);
            line_.spans = markup::join(spans);
            lines.push_back(std::move(line_));
        }
        line_ = {};
        last_text_.clear();
    }

    const pdf::File& file_;
    std::map<const Object*, std::unique_ptr<pdf::Font>>& fonts_;
    std::vector<Link> links_;
    Line line_;
    double dx_ = 1, dy_ = 0, end_ = 0, last_ = 0;
    std::string last_text_;
};

// ==================================================================== lines -> blocks
struct Point {
    std::optional<int> number;
    size_t size = 0;  // in bytes, with the spaces
};

// "• text", "12. text"
std::optional<Point> point_of(const std::string& line) {
    const Text s = wide(line);
    size_t i = 0;
    Point out;
    if (!s.empty() && TextView(U"•●▪◦‣·■□○➢✓\uF0B7\uF0A7–").find(s[0]) != TextView::npos) {
        i = 1;
    } else {
        while (i < s.size() && i < 3 && s[i] >= U'0' && s[i] <= U'9') {
            ++i;
        }
        if (i == 0 || i >= s.size() || (s[i] != U'.' && s[i] != U')')) {
            return std::nullopt;
        }
        out.number = static_cast<int>(str::to_int(narrow(TextView(s).substr(0, i))));
        ++i;
    }
    const size_t sign = i;
    while (i < s.size() && (unicode::is_space(s[i]) || s[i] == U'\t')) {
        ++i;
    }
    if (i == sign || i == s.size()) {
        return std::nullopt;
    }
    out.size = narrow(TextView(s).substr(0, i)).size();
    return out;
}

class Paragraphs {
  public:
    // levels: sizes of headings
    Paragraphs(const std::vector<Line>& lines, const std::map<double, int>& levels, double usual)
        : levels_(levels) {
        std::vector<size_t> widths;
        std::map<long, int> steps;
        for (const Line& line : lines) {
            widths.push_back(str::length(line.text()));
            if (point_of(line.text())) {
                add_place(line.x);
            }
        }
        std::sort(places_.begin(), places_.end());
        std::sort(widths.begin(), widths.end());
        wide_ = widths.empty() ? 0 : static_cast<double>(widths[widths.size() * 4 / 5]);
        for (size_t i = 1; i < lines.size(); ++i) {
            const double step = lines[i - 1].y - lines[i].y;
            if (step > 0 &&
                step<4 * usual&& static_cast<double>(str::length(lines[i - 1].text()))> wide_ * 0.75) {
                ++steps[std::lround(step)];
            }
        }
        const auto most = std::max_element(steps.begin(), steps.end(),
                                           [](const auto& a, const auto& b) { return a.second < b.second; });
        step_ = most != steps.end() && most->second > 1 ? static_cast<double>(most->first) : usual * 1.35;
        for (const Line& line : lines) {
            add(line);
        }
        flush();
        table();
    }
    Blocks out;

  private:
    void add_place(double x) {
        if (std::none_of(places_.begin(), places_.end(), [&](double p) { return std::abs(p - x) < 6; })) {
            places_.push_back(x);
        }
    }

    int level(const Line& line) const {
        const auto found = levels_.find(line.size);
        return found == levels_.end() ? 0 : found->second;
    }

    void add(const Line& line) {
        const std::string text = line.text();
        if (text.find('\t') != text.npos && !point_of(text)) {
            flush();
            std::vector<Spans> cells(1);
            for (const Span& s : line.spans) {
                const std::vector<std::string> parts = str::split(s.text, '\t');
                for (size_t i = 0; i < parts.size(); ++i) {
                    if (i > 0) {
                        cells.emplace_back();
                    }
                    if (!parts[i].empty()) {
                        cells.back().push_back({parts[i], s.marks, s.link});
                    }
                }
            }
            if (!rows_.empty() && rows_.back().size() != cells.size()) {
                table();
            }
            rows_.push_back(std::move(cells));
            return;
        }
        if (!buffer_.empty()) {
            const Line& last = buffer_.back();
            const double gap = last.y - line.y;
            const bool other_size = line.size != last.size && (level(line) > 0 || level(last) > 0);
            const bool short_line =
                static_cast<double>(str::length(last.text())) < wide_ * 0.6 && level(last) == 0;
            if (other_size || point_of(text) || gap > step_ * 1.3 || gap < 0 ||
                std::abs(line.x - last.x) > 60 || short_line) {
                flush();
            }
        }
        buffer_.push_back(line);
    }

    // Lines with places between their words: a table if there are several
    void table() {
        if (rows_.size() > 1) {
            for (Spans& cell : rows_[0]) {
                for (Span& s : cell) {
                    s.marks.bold = false;
                }
            }
            out.push_back(Block::of_table(std::move(rows_)));
        } else if (!rows_.empty()) {
            Spans spans;
            for (const Spans& cell : rows_[0]) {
                if (!spans.empty()) {
                    spans.push_back({"   ", {}, ""});
                }
                spans.insert(spans.end(), cell.begin(), cell.end());
            }
            out.push_back(Block::of_text(markup::join(spans)));
        }
        rows_.clear();
    }

    void flush() {
        if (buffer_.empty()) {
            return;
        }
        table();
        Spans spans;
        for (const Line& line : buffer_) {
            if (!spans.empty()) {
                join_line(spans.back().text, line.text());
            }
            for (const Span& s : line.spans) {
                spans.push_back({str::replace(s.text, "\t", " "), s.marks, s.link});
            }
        }
        spans = markup::join(spans);
        const auto point = point_of(markup::plain(spans));
        const int heading = level(buffer_[0]);
        if (heading > 0) {
            for (Span& s : spans) {
                s.marks.bold = false;
            }
            out.push_back(Block::of_heading(heading, markup::join(spans)));
        } else if (point) {
            size_t left = point->size;
            while (left > 0 && !spans.empty()) {
                const size_t cut = std::min(left, spans[0].text.size());
                spans[0].text.erase(0, cut);
                left -= cut;
                if (spans[0].text.empty()) {
                    spans.erase(spans.begin());
                }
            }
            int depth = 0;
            for (size_t i = 0; i < places_.size(); ++i) {
                depth = std::abs(places_[i] - buffer_[0].x) <
                                std::abs(places_[static_cast<size_t>(depth)] - buffer_[0].x)
                            ? static_cast<int>(i)
                            : depth;
            }
            out.push_back(Block::of_item(std::min(depth, 5), point->number, spans));
        } else {
            out.push_back(Block::of_text(spans));
        }
        buffer_.clear();
    }

    // The end of a line before the next one: a space, or nothing in a divided word
    static void join_line(std::string& before, const std::string& next) {
        const Text a = wide(before), b = wide(next);
        const char32_t last = a.empty() ? U' ' : a.back();
        const bool divided = a.size() > 1 && (last == U'-' || last == U'\u2010' || last == U'\u00AD') &&
                             unicode::is_letter(a[a.size() - 2]) && !b.empty() && unicode::is_lower(b[0]);
        if (divided) {
            before = narrow(TextView(a).substr(0, a.size() - 1));
        } else if (!b.empty() && !(last >= 0x3000 && last < 0xE000 && b[0] >= 0x3000 &&
                                   b[0] < 0xE000)) {  // no spaces in Chinese
            before += " ";
        }
    }

    const std::map<double, int>& levels_;
    std::vector<double> places_;  // where the points of lists begin, from the left
    double wide_ = 0, step_ = 0;  // letters of a full line; between lines
    std::vector<Line> buffer_;
    std::vector<std::vector<Spans>> rows_;
};

}  // namespace

Document read_pdf(ByteView data) {
    const pdf::File file(data);
    std::map<const Object*, std::unique_ptr<pdf::Font>> fonts;
    std::vector<std::vector<Line>> pages;
    std::map<double, size_t> sizes;
    for (const Object* page : file.pages()) {
        pages.push_back(Page(file, *page, fonts).lines);
        for (const Line& line : pages.back()) {
            sizes[line.size] += line.text().size();
        }
    }
    if (sizes.empty()) {
        throw formats::Final(_s("There is no text in this PDF, only pictures of pages"));
    }
    const double usual = std::max_element(sizes.begin(), sizes.end(), [](const auto& a, const auto& b) {
                             return a.second < b.second;
                         })->first;
    std::set<double, std::greater<>> big;
    for (const auto& page : pages) {
        for (const Line& line : page) {
            if (line.size >= usual * 1.12 && line.text().size() < 300) {
                big.insert(line.size);
            }
        }
    }
    std::map<double, int> levels;
    for (const double size : big) {
        levels[size] = std::min(static_cast<int>(levels.size()) + 1, 6);
    }
    Document out;
    for (const auto& page : pages) {
        if (!out.blocks.empty() && out.blocks.back().kind != Block::page) {
            out.blocks.push_back(Block::of_kind(Block::page));
        }
        const Paragraphs paragraphs(page, levels, usual);
        out.blocks.insert(out.blocks.end(), paragraphs.out.begin(), paragraphs.out.end());
    }
    while (!out.blocks.empty() && out.blocks.back().kind == Block::page) {
        out.blocks.pop_back();
    }
    markup::tidy_depths(out.blocks);
    out.title = file.title();
    out.lost = {_s("the look of the pages"), _s("pictures")};
    return out;
}

}  // namespace dornix::documents
