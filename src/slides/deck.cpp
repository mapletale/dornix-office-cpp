#include "deck.h"

#include <algorithm>
#include <cstdlib>

#include "encodings.h"
#include "open_up.h"
#include "paths.h"
#include "picture.h"
#include "str.h"

namespace dornix {
namespace {

using markup::Block;

constexpr uint64_t kBiggestPicture = 50 << 20;

std::vector<std::string> lines_of(const std::string& text) {
    return str::split(text, '\n');
}

std::string without_empty_lines(const std::string& text) {
    return str::trim(text, "\n");
}

// Follows blocks of code. True for the lines inside of them and for their marks.
class Fence {
  public:
    bool holds(const std::string& line) {
        const std::string s = str::trim(line);
        if (!mark_.empty()) {
            if (s.starts_with(mark_)) {
                mark_.clear();
            }
            return true;
        }
        if (s.starts_with("```") || s.starts_with("~~~")) {
            mark_ = s.substr(0, 3);
            return true;
        }
        return false;
    }

  private:
    std::string mark_;
};

bool is_rule(const std::string& line) {
    const std::string s = str::trim(line);
    return s.size() > 2 && std::string_view("-*_").find(s[0]) != std::string_view::npos &&
           s.find_first_not_of(s[0]) == s.npos;
}

// "## Title ##": the number of signs and the text; 0: not a heading
std::pair<size_t, std::string> heading_of(const std::string& line) {
    const std::string s = str::trim(line);
    const size_t signs = std::min(s.find_first_not_of('#'), s.size());
    if (signs == 0 || (signs < s.size() && s[signs] != ' ' && s[signs] != '\t')) {
        return {0, ""};
    }
    std::string text = str::trim(s.substr(signs));
    const size_t last = text.find_last_not_of('#');
    if (last != text.npos && last + 1 < text.size() && text[last] == ' ') {
        text = str::trim(text.substr(0, last));
    } else if (last == text.npos) {
        text.clear();
    }
    return {signs, text};
}

// What follows "Note:" on the line; nothing: the line does not begin the notes
std::optional<std::string> notes_of(const std::string& line) {
    static constexpr const char* kWords[] = {"Notes", "Note", "Заметки", "Remarques", "Remarque"};
    if (line.starts_with("???") && str::is_blank(line.substr(3))) {
        return "";
    }
    for (const std::string_view word : kWords) {
        if (line.starts_with(word)) {
            const std::string rest = str::trim(line.substr(word.size()));
            if (rest.starts_with(":")) {
                return str::trim(rest.substr(1));
            }
        }
    }
    return std::nullopt;
}

// "![alt](name)" alone on a line
std::optional<Chunk> picture_of(const std::string& line) {
    const std::string s = str::trim(line);
    if (!s.starts_with("![") || !s.ends_with(")")) {
        return std::nullopt;
    }
    const size_t middle = s.find("](");
    if (middle == s.npos || s.find(')') != s.size() - 1 || s.substr(2, middle - 2).find(']') != s.npos ||
        middle + 3 >= s.size()) {
        return std::nullopt;
    }
    return Chunk{
        Chunk::picture, {}, s.substr(2, middle - 2), str::trim(s.substr(middle + 2, s.size() - middle - 3))};
}

// Settings at the beginning of a Markdown file, between two lines "---"
size_t front_matter(const std::vector<std::string>& lines) {
    if (lines.empty() || str::trim_end(lines[0]) != "---") {
        return 0;
    }
    for (size_t i = 1; i < lines.size(); ++i) {
        if (str::trim_end(lines[i]) == "---") {
            return i > 1 ? i + 1 : 0;
        }
        const size_t colon = lines[i].find(':');
        const bool is_setting =
            colon != 0 && colon != std::string::npos &&
            std::all_of(lines[i].begin(), lines[i].begin() + static_cast<std::ptrdiff_t>(colon), [](char c) {
                return c == '-' || c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                       (c >= 'A' && c <= 'Z');
            });
        if (!is_setting && !str::is_blank(lines[i])) {
            return 0;
        }
    }
    return 0;
}

Slide slide_of(const std::vector<std::string>& part, bool is_first) {
    Slide out;
    size_t i = 0;
    while (i < part.size() && str::is_blank(part[i])) {
        ++i;
    }
    if (i < part.size()) {
        if (const auto [level, text] = heading_of(part[i]); level > 0 && level < 4) {
            out.title = text;
            out.cover = level == 1;
            ++i;
        }
    }
    std::vector<std::string> body, notes;
    bool in_notes = false, has_list = false;
    Fence fence;
    for (; i < part.size(); ++i) {
        const bool code = !in_notes && fence.holds(part[i]);
        if (const auto rest = in_notes || code ? std::nullopt : notes_of(part[i])) {
            in_notes = true;
            if (!rest->empty()) {
                notes.push_back(*rest);
            }
            continue;
        }
        (in_notes ? notes : body).push_back(part[i]);
        has_list = has_list || (!in_notes && !code && markup::item_mark(part[i]) > 0);
    }
    out.cover = out.cover && (is_first || !has_list);
    out.body = without_empty_lines(str::join(body, "\n"));
    out.notes = without_empty_lines(str::join(notes, "\n"));
    return out;
}

}  // namespace

// ==================================================================== themes
const std::vector<DeckTheme>& deck_themes() {
    static const std::vector<DeckTheme> all{
        {"Light", N_("Light"), 0xFFFFFF, 0x262626, 0x1F3864, 0x2F6FDE},
        {"Dark", N_("Dark"), 0x1E2430, 0xE8EAED, 0xFFFFFF, 0xF2A93B},
        {"Blue", N_("Blue"), 0x123B7A, 0xFFFFFF, 0xFFE08A, 0x7FB2FF},
        {"Green", N_("Green"), 0xF4F9F1, 0x24352A, 0x1E6B3A, 0x4CA66B},
        {"Warm", N_("Warm"), 0xFFF8EC, 0x3A2E25, 0xA33B20, 0xD9822B},
        {"Paper", N_("Black and white"), 0xFAFAF7, 0x111111, 0x111111, 0x777777},
    };
    return all;
}

const DeckTheme& deck_theme(const std::string& name) {
    const auto& all = deck_themes();
    const auto found =
        std::find_if(all.begin(), all.end(), [&](const DeckTheme& t) { return name == t.name; });
    return found == all.end() ? all[0] : *found;
}

// ==================================================================== Markdown
std::vector<std::string> Slide::columns() const {
    std::vector<std::string> out(1);
    bool first = true;
    for (const std::string& line : lines_of(body)) {
        if (str::trim(line) == kColumns) {
            if (out.size() == 1) {
                out.emplace_back();
            }
            first = true;
            continue;
        }
        out.back() += (first && out.back().empty() ? "" : "\n") + line;
        first = false;
    }
    return out;
}

std::string to_markdown(const Slides& slides) {
    std::vector<std::string> out;
    for (const Slide& s : slides) {
        std::vector<std::string> part;
        if (!s.title.empty() || s.cover) {
            part.push_back((s.cover ? "# " : "## ") + s.title);
        }
        if (!str::is_blank(s.body)) {
            part.push_back(without_empty_lines(s.body));
        }
        if (!str::is_blank(s.notes)) {
            part.push_back("Note:\n" + without_empty_lines(s.notes));
        }
        out.push_back(str::join(part, "\n\n"));
    }
    return str::join(out, "\n\n---\n\n");
}

// Slides are separated by "---"; without these every heading begins a new one.
Slides from_markdown(const std::string& text) {
    std::vector<std::string> lines = lines_of(text);
    lines.erase(lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(front_matter(lines)));
    std::vector<std::vector<std::string>> parts(1);
    Fence fence;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (!fence.holds(lines[i]) && is_rule(lines[i]) && (i == 0 || str::is_blank(lines[i - 1]))) {
            parts.emplace_back();
        } else {
            parts.back().push_back(lines[i]);
        }
    }
    if (parts.size() == 1) {
        parts.assign(1, {});
        Fence other;
        for (const std::string& line : lines) {
            const auto is_text = [](const std::string& s) { return !str::is_blank(s); };
            if (const size_t level = other.holds(line) ? 0 : heading_of(line).first;
                level > 0 && level < 3 && std::any_of(parts.back().begin(), parts.back().end(), is_text)) {
                parts.emplace_back();
            }
            parts.back().push_back(line);
        }
    }
    Slides out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (parts.size() == 1 || !std::all_of(parts[i].begin(), parts[i].end(),
                                              [](const std::string& s) { return str::is_blank(s); })) {
            out.push_back(slide_of(parts[i], i == 0));
        }
    }
    return out;
}

// ==================================================================== parts of a slide
std::vector<Chunk> chunks(const std::string& body) {
    std::vector<Chunk> out;
    std::vector<std::string> lines;
    const auto flush = [&] {
        for (Block& b : markup::parse(str::join(lines, "\n"))) {
            if (b.kind == Block::code) {
                out.push_back({Chunk::code, {std::move(b)}});
            } else if (b.kind == Block::table) {
                out.push_back({Chunk::table, {std::move(b)}});
            } else if (b.kind != Block::page && b.kind != Block::rule) {
                if (out.empty() || out.back().kind != Chunk::text) {
                    out.push_back({Chunk::text, {}});
                }
                out.back().blocks.push_back(std::move(b));
            }
        }
        lines.clear();
    };
    // On a slide every line stays a line, although in Markdown lines of a paragraph are one text.
    const auto is_plain = [](const std::string& line, bool after) {
        const std::string s = str::trim(line);
        return !s.empty() && markup::item_mark(line) == 0 &&
               std::string_view(after ? ">|`~" : ">|`~#").find(s[0]) == std::string_view::npos;
    };
    Fence fence;
    for (const std::string& line : lines_of(body)) {
        const bool code = fence.holds(line);
        if (auto picture = code ? std::nullopt : picture_of(line)) {
            flush();
            out.push_back(std::move(*picture));
            continue;
        }
        if (!code && !lines.empty() && is_plain(line, true) && is_plain(lines.back(), false)) {
            lines.back() = str::trim_end(lines.back()) + "  ";
        }
        lines.push_back(line);
    }
    flush();
    return out;
}

// ==================================================================== the document
void Deck::load(ByteView data, const std::string& ext) {
    if (ext == ".md" || ext == ".markdown" || ext == ".txt") {
        std::string text = narrow(encodings::decode(data, encodings::detect(data)));
        text = str::replace(text.starts_with("\xEF\xBB\xBF") ? text.substr(3) : text, "\r\n", "\n");
        slides = from_markdown(text);
    } else if (data.empty()) {
        return;
    } else {
        Presentation found = read_presentation(data, ext);
        slides = std::move(found.slides);
        media = std::move(found.media);
        theme = deck_theme(found.theme).name;
        lossy = found.is_own ? "" : _s("the design, places on the slide, animation, charts");
    }
    if (slides.empty()) {
        slides.push_back({.title = {}, .body = {}, .notes = {}, .cover = true});
    }
    at = std::min(at, slides.size() - 1);
}

Bytes Deck::dump(const std::string& ext) {
    return ext == ".md" || ext == ".markdown" ? to_markdown(slides) + "\n"
           : ext == ".html"                   ? deck_to_html(*this)
                                              : write_pptx(*this);
}

std::string Deck::losses(const std::string& ext) const {
    return ext == ".md" && !media.empty()
               ? _s("Markdown keeps only the names of the pictures, not the pictures.")
               : "";
}

bool Deck::is_empty() const {
    return slides.size() == 1 && slides[0] == Slide{.title = {}, .body = {}, .notes = {}, .cover = true};
}

void Deck::go(const Spot& spot) {
    at = std::min(static_cast<size_t>(std::max(0, spot[0])), slides.size() - 1);
}

std::string Deck::heading() const {
    for (const Slide& s : slides) {
        if (!s.title.empty()) {
            return markup::plain(markup::parse_inline(s.title));
        }
    }
    return name();
}

Bytes Deck::picture(const std::string& picture) const {
    if (const auto found = media.find(picture); found != media.end()) {
        return found->second;
    }
    if (str::contains(picture, "://")) {
        return {};
    }
    const path folder = file.empty() ? paths::current_folder() : paths::absolute(file).parent_path();
    const path place = folder / paths::expand_user(paths::from_text(wide(picture)));
    try {
        std::error_code error;
        const auto size = std::filesystem::file_size(place, error);
        return error || size > kBiggestPicture ? Bytes() : files::read(place).data;
    } catch (const std::system_error&) {
        return {};
    }
}

void Deck::change(const Slide& now) {
    if (now != slide()) {
        Slides all = slides;
        all[at] = now;
        assign(slides, std::move(all));
    }
}

void Deck::insert(size_t before, const Slides& more) {
    Slides all = slides;
    all.insert(all.begin() + static_cast<std::ptrdiff_t>(before), more.begin(), more.end());
    assign(slides, std::move(all));
    at = before;
}

void Deck::erase(size_t which) {
    Slides all = slides;
    all.erase(all.begin() + static_cast<std::ptrdiff_t>(which));
    if (all.empty()) {
        all.emplace_back();
    }
    assign(slides, std::move(all));
    at = std::min(which, slides.size() - 1);
}

void Deck::move(int step) {
    const auto other = static_cast<std::ptrdiff_t>(at) + step;
    if (other >= 0 && other < std::ssize(slides)) {
        Slides all = slides;
        std::swap(all[at], all[static_cast<size_t>(other)]);
        assign(slides, std::move(all));
        at = static_cast<size_t>(other);
    }
}

// ==================================================================== reading
Presentation read_presentation(ByteView data, const std::string& ext) {
    Presentation out;
    formats::read_or_convert(data, ext, ".pptx", [&](ByteView bytes, const std::string& name) {
        const formats::Opened got = formats::open_up(bytes, name);
        formats::check_program(got.kind, formats::Program::slides);
        switch (got.kind) {
            case formats::Kind::pptx:
                out = read_pptx(*got.package);
                return;
            case formats::Kind::odp:
                out = read_odp(*got.package);
                return;
            case formats::Kind::ppt:
                out = read_ppt(got.data);
                return;
            default:
                throw FormatError(_s("The format of this file is unknown, or only LibreOffice can read it."));
        }
    });
    return out;
}

std::string slide_text(const markup::Blocks& blocks) {
    std::vector<std::pair<const Block*, std::string>> out;
    for (const Block& b : blocks) {
        std::string text = markup::show({b});
        if (b.kind == Block::paragraph) {
            text = str::replace(text, "  \n", "\n");
        }
        const Block* before = out.empty() ? nullptr : out.back().first;
        const bool together =
            before != nullptr && before->kind == b.kind &&
            ((b.kind == Block::paragraph && b.align == markup::Align::left && before->align == b.align) ||
             b.kind == Block::item);
        if (together) {
            out.back().second += "\n" + text;
        } else {
            out.emplace_back(&b, std::move(text));
        }
    }
    std::vector<std::string> parts;
    for (auto& [block, text] : out) {
        parts.push_back(std::move(text));
    }
    return str::join(parts, "\n\n");
}

std::string title_text(markup::Spans spans) {
    for (markup::Span& s : spans) {
        s.text = str::replace(s.text, "\n", " ");
    }
    spans = markup::join(spans);
    if (std::all_of(spans.begin(), spans.end(),
                    [](const markup::Span& s) { return s.marks.bold || str::is_blank(s.text); })) {
        for (markup::Span& s : spans) {  // titles are bold anyway
            s.marks.bold = false;
        }
        spans = markup::join(spans);
    }
    if (!spans.empty()) {
        spans.front().text = str::trim_start(spans.front().text);
    }
    markup::trim(spans);
    return markup::is_blank(spans) ? "" : markup::show({Block::of_heading(1, spans)}).substr(2);
}

std::string title_from(std::vector<Placed>& found) {
    if (found.size() < 2) {
        return "";
    }
    const auto top = std::min_element(found.begin(), found.end(),
                                      [](const Placed& a, const Placed& b) { return a.y < b.y; });
    std::string line = str::trim(top->text);
    if (line.starts_with("-> ")) {
        line = str::trim(line.ends_with(" <-") ? line.substr(3, line.size() - 6) : line.substr(3));
    }
    const bool alone = std::none_of(found.begin(), found.end(),
                                    [&](const Placed& p) { return &p != &*top && p.y == top->y; });
    if (!alone || line.empty() || str::contains(line, "\n") || wide(line).size() > 90 ||
        markup::item_mark(line) > 0 || std::string_view(">#|!`").find(line[0]) != std::string_view::npos) {
        return "";
    }
    found.erase(top);
    return title_text(markup::parse_inline(line));
}

// From top to bottom, in one or two columns.
std::string arrange(const std::vector<Placed>& found, const Arrangement& how) {
    constexpr double kMiddle = 0.42;
    const auto all = [](const std::vector<Placed>& parts) {
        std::vector<std::string> texts;
        for (const Placed& p : parts) {
            texts.push_back(p.text);
        }
        return str::join(texts, "\n\n");
    };
    std::vector<Placed> left, right, sorted = found;
    for (const Placed& p : found) {
        (p.x < how.width * kMiddle ? left : right).push_back(p);
    }
    const bool side_by_side = std::any_of(left.begin(), left.end(), [&](const Placed& a) {
        return std::any_of(right.begin(), right.end(),
                           [&](const Placed& b) { return std::abs(a.y - b.y) < how.near; });
    });
    if (!left.empty() && !right.empty() && !how.cover && (how.two_columns || side_by_side)) {
        return all(left) + "\n\n" + kColumns + "\n\n" + all(right);
    }
    if (!how.in_order) {
        std::stable_sort(sorted.begin(), sorted.end(),
                         [](const Placed& a, const Placed& b) { return a.y < b.y; });
    }
    return all(sorted);
}

void find_code(markup::Blocks& blocks) {
    markup::Blocks out;
    for (Block& b : blocks) {
        const bool code =
            b.kind == Block::paragraph && !b.spans.empty() &&
            std::all_of(b.spans.begin(), b.spans.end(), [](const markup::Span& s) { return s.marks.code; });
        if (!code) {
            out.push_back(std::move(b));
            continue;
        }
        for (const std::string& line : lines_of(markup::plain(b.spans))) {
            if (out.empty() || out.back().kind != Block::code) {
                out.push_back(Block::of_code({}));
            }
            out.back().lines.push_back(str::trim_end(line));
        }
    }
    blocks = std::move(out);
}

}  // namespace dornix
