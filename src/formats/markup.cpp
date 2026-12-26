#include "markup.h"

#include <algorithm>

#include "html_page.h"
#include "str.h"
#include "unicode.h"

namespace dornix::markup {
namespace {

constexpr int kMarginOfText = 16;  // a text moved so far to the right stays there
constexpr int kDeepestItem = 12;   // spaces before a point of a list
constexpr int kWidestColumn = 40;
constexpr int kTab = 4;

bool is_space(char32_t ch) {
    return unicode::is_space(ch);
}

bool is_alnum(char32_t ch) {
    return unicode::is_letter(ch) || unicode::is_digit(ch) || unicode::is_other_number(ch);
}

Text strip(TextView s) {
    size_t from = 0, to = s.size();
    while (from < to && is_space(s[from])) {
        ++from;
    }
    while (to > from && is_space(s[to - 1])) {
        --to;
    }
    return Text(s.substr(from, to - from));
}

size_t run_of(TextView s, size_t at, char32_t ch) {
    size_t n = 0;
    while (at + n < s.size() && s[at + n] == ch) {
        ++n;
    }
    return n;
}

bool starts_same(TextView s, size_t at, TextView small) {
    if (at + small.size() > s.size()) {
        return false;
    }
    for (size_t i = 0; i < small.size(); ++i) {
        if (unicode::to_lower(s[at + i]) != small[i]) {
            return false;
        }
    }
    return true;
}

// ==================================================================== Markdown -> spans
constexpr TextView kEscaped = U"\\`*_{}[]()#+-.!~<>|=\n";

// The place after "\*" or `code`, or the same place
size_t after_whole(TextView s, size_t i) {
    if (s[i] == U'\\' && i + 1 < s.size() && kEscaped.find(s[i + 1]) != TextView::npos) {
        return i + 2;
    }
    if (s[i] == U'`') {
        const size_t n = run_of(s, i, U'`');
        const size_t end = s.find(Text(n, U'`'), i + n);
        return end == s.npos ? i + n : end + n;
    }
    return i;
}

struct LinkFound {
    size_t text_end, link_start, link_end, end;
};

// "[text](address "title")", from "["
std::optional<LinkFound> find_link(TextView s, size_t at) {
    size_t i = at + 1;
    while (i < s.size() && s[i] != U']') {
        i = std::max(i + 1, after_whole(s, i));
    }
    if (i + 1 >= s.size() || s[i + 1] != U'(') {
        return std::nullopt;
    }
    LinkFound out{i, i + 2, 0, 0};
    i += 2;
    while (i < s.size() && s[i] != U')' && !is_space(s[i])) {
        if (s[i] == U'(') {
            while (++i < s.size() && s[i] != U')') {
                if (s[i] == U'(' || is_space(s[i])) {
                    return std::nullopt;
                }
            }
        }
        ++i;
    }
    out.link_end = i;
    while (i < s.size() && is_space(s[i])) {
        ++i;
    }
    if (i > out.link_end && i < s.size() && s[i] == U'"') {
        i = s.find(U'"', i + 1);
        i = i == s.npos ? i : i + 1;
    } else {
        i = out.link_end;
    }
    if (i >= s.size() || s[i] != U')') {
        return std::nullopt;
    }
    out.end = i + 1;
    return out;
}

// Where the closing sign is
size_t find_closing(TextView s, size_t start, TextView sign) {
    for (size_t i = start; i < s.size();) {
        if (const size_t next = after_whole(s, i); next > i) {
            i = next;
            continue;
        }
        const size_t n = s[i] == sign[0] ? run_of(s, i, sign[0]) : 0;
        if (n == 0) {
            ++i;
            continue;
        }
        const size_t after = i + sign.size();
        const bool in_word = sign[0] == U'_' && after < s.size() && is_alnum(s[after]);
        if (n >= sign.size() && i > start && !is_space(s[i - 1]) && !in_word && (sign.size() > 1 || n != 2)) {
            return i;
        }
        i += n;
    }
    return s.npos;
}

// "</u>" for the tag at i, or npos
size_t find_end_tag(TextView s, size_t i, char32_t letter) {
    const Text open{U'<', letter, U'>'}, close{U'<', U'/', letter, U'>'};
    int depth = 1;
    while (i < s.size()) {
        if (const size_t next = after_whole(s, i); next > i) {
            i = next;
            continue;
        }
        depth += starts_same(s, i, open) ? 1 : starts_same(s, i, close) ? -1 : 0;
        if (depth == 0) {
            return i;
        }
        ++i;
    }
    return s.npos;
}

struct Sign {
    TextView text;
    Marks marks;
};
const Sign kSigns[] = {
    {U"***", {.bold = true, .code = false, .italic = true, .strike = false, .underline = false}},
    {U"**", {.bold = true, .code = false, .italic = false, .strike = false, .underline = false}},
    {U"__", {.bold = true, .code = false, .italic = false, .strike = false, .underline = false}},
    {U"~~", {.bold = false, .code = false, .italic = false, .strike = true, .underline = false}},
    {U"*", {.bold = false, .code = false, .italic = true, .strike = false, .underline = false}},
    {U"_", {.bold = false, .code = false, .italic = true, .strike = false, .underline = false}}};

void inline_spans(TextView s, Marks marks, const std::string& link, Spans& out) {
    Text buffer;
    const auto flush = [&] {
        if (!buffer.empty()) {
            out.push_back({narrow(buffer), marks, link});
            buffer.clear();
        }
    };
    const auto with_sign = [&](size_t i) -> size_t {  // where to go on, or 0
        for (const Sign& sign : kSigns) {
            const size_t inside = i + sign.text.size();
            if (s.substr(i, sign.text.size()) != sign.text || (sign.marks.bold     ? marks.bold
                                                               : sign.marks.strike ? marks.strike
                                                                                   : marks.italic)) {
                continue;
            }
            const bool in_word =
                i > 0 && (sign.text[0] == U'_' ? is_alnum(s[i - 1])
                                               : sign.text == U"*" && unicode::is_digit(s[i - 1]));
            if ((inside < s.size() && is_space(s[inside])) || in_word) {
                continue;
            }
            const size_t end = find_closing(s, inside, sign.text);
            if (end != s.npos) {
                flush();
                inline_spans(s.substr(inside, end - inside), marks | sign.marks, link, out);
                return end + sign.text.size();
            }
        }
        return 0;
    };
    for (size_t i = 0; i < s.size();) {
        const char32_t ch = s[i];
        if (ch == U'\\' && i + 1 < s.size() && kEscaped.find(s[i + 1]) != TextView::npos) {
            buffer += s[i + 1];
            i += 2;
            continue;
        }
        if (ch == U'_' && run_of(s, i, U'_') > 2) {  // a place to write in by hand
            const size_t n = run_of(s, i, U'_');
            buffer.append(n, U'_');
            i += n;
            continue;
        }
        if (ch == U'`') {
            const size_t n = run_of(s, i, U'`');
            const size_t end = s.find(Text(n, U'`'), i + n);
            if (end != s.npos) {
                flush();
                TextView inside = s.substr(i + n, end - i - n);
                if (inside.size() > 2 && inside.front() == U' ' && inside.back() == U' ') {
                    inside = inside.substr(1, inside.size() - 2);
                }
                Marks as_code = marks;
                as_code.code = true;
                out.push_back({narrow(inside), as_code, link});
                i = end + n;
                continue;
            }
        }
        if (ch == U'[' && link.empty()) {
            if (const auto found = find_link(s, i)) {
                flush();
                inline_spans(s.substr(i + 1, found->text_end - i - 1), marks,
                             narrow(s.substr(found->link_start, found->link_end - found->link_start)), out);
                i = found->end;
                continue;
            }
        }
        if (ch == U'<') {
            const size_t end = s.find(U'>', i);
            const TextView inside = end == s.npos ? TextView() : s.substr(i + 1, end - i - 1);
            const bool is_address = inside.starts_with(U"http:") || inside.starts_with(U"https:") ||
                                    inside.starts_with(U"mailto:") || inside.starts_with(U"ftp:");
            if (is_address && inside.find(U':') + 1 < inside.size() &&
                std::none_of(inside.begin(), inside.end(), is_space)) {
                flush();
                const std::string address = narrow(inside);
                out.push_back({address.starts_with("mailto:") ? address.substr(7) : address, marks, address});
                i = end + 1;
                continue;
            }
            const char32_t letter = inside.size() == 1 ? unicode::to_lower(inside[0]) : 0;
            if (letter == U'u' || letter == U'b' || letter == U'i' || letter == U's') {
                const size_t close = find_end_tag(s, i + 3, letter);
                if (close != s.npos) {
                    flush();
                    Marks more = marks;
                    (letter == U'u'   ? more.underline
                     : letter == U'b' ? more.bold
                     : letter == U'i' ? more.italic
                                      : more.strike) = true;
                    inline_spans(s.substr(i + 3, close - i - 3), more, link, out);
                    i = close + 4;
                    continue;
                }
            }
            if (starts_same(s, i, U"<br") && end != s.npos) {
                const Text rest = strip(s.substr(i + 3, end - i - 3));
                if (rest.empty() || rest == U"/") {
                    buffer += U'\n';
                    i = end + 1;
                    continue;
                }
            }
        }
        if (const size_t next = with_sign(i); next > 0) {
            i = next;
            continue;
        }
        buffer += ch;
        ++i;
    }
    flush();
}

Spans inline_of(TextView s) {
    Spans out;
    inline_spans(s, {}, "", out);
    return out;
}

// ==================================================================== Markdown -> blocks
bool is_rule(TextView line) {
    char32_t sign = 0;
    int count = 0;
    for (const char32_t ch : line) {
        if (is_space(ch)) {
            continue;
        }
        if ((ch != U'-' && ch != U'*' && ch != U'_') || (sign != 0 && ch != sign)) {
            return false;
        }
        sign = ch;
        ++count;
    }
    return count > 2;
}

bool is_row(TextView line) {
    const Text s = strip(line);
    return s.size() > 1 && s.front() == U'|' && s.back() == U'|';
}

std::vector<Text> cells_of(TextView line) {
    const Text all = strip(line);
    const TextView s = TextView(all).substr(1, all.size() - 2);
    std::vector<Text> out(1);
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == U'|' && (i == 0 || s[i - 1] != U'\\')) {
            out.emplace_back();
        } else if (s[i] == U'|') {
            out.back().back() = U'|';
        } else {
            out.back() += s[i];
        }
    }
    for (Text& cell : out) {
        cell = strip(cell);
    }
    return out;
}

// "---", ":--", ":-:"
bool is_ruler(const std::vector<Text>& cells) {
    return std::all_of(cells.begin(), cells.end(), [](const Text& c) {
        TextView s = c;
        s.remove_prefix(s.starts_with(U':') ? 1 : 0);
        s.remove_suffix(s.ends_with(U':') ? 1 : 0);
        return !s.empty() && s.find_first_not_of(U'-') == s.npos;
    });
}

// The point of a list at the beginning
struct Point {
    int space;                  // before it
    std::optional<int> number;  // nothing: a bullet
    Text rest;
};
std::optional<Point> point_of(TextView line) {
    size_t i = 0;
    int space = 0;
    for (; i < line.size() && is_space(line[i]); ++i) {
        space = line[i] == U'\t' ? (space / 4 + 1) * 4 : space + 1;
    }
    if (static_cast<int>(i) >= kDeepestItem || i >= line.size()) {
        return std::nullopt;
    }
    Point out{space, std::nullopt, {}};
    if (TextView(U"-*+•").find(line[i]) != TextView::npos) {
        ++i;
    } else {
        int number = 0;
        const size_t from = i;
        for (; i < line.size() && i - from < 4 && line[i] >= U'0' && line[i] <= U'9'; ++i) {
            number = number * 10 + static_cast<int>(line[i] - U'0');
        }
        if (i == from || i >= line.size() || (line[i] != U'.' && line[i] != U')')) {
            return std::nullopt;
        }
        out.number = number;
        ++i;
    }
    if (i >= line.size() || !is_space(line[i])) {
        return std::nullopt;
    }
    while (i < line.size() && is_space(line[i])) {
        ++i;
    }
    out.rest = Text(line.substr(i));
    return out;
}

class Parser {
  public:
    explicit Parser(std::string_view markdown) {
        const Text text = wide(markdown);
        for (size_t from = 0; from <= text.size();) {
            const size_t end = std::min(text.find(U'\n', from), text.size());
            lines_.push_back(text.substr(from, end - from));
            from = end + 1;
        }
    }

    Blocks run() {
        for (at_ = 0; at_ < lines_.size();) {
            step(lines_[at_]);
        }
        flush();
        return std::move(out_);
    }

  private:
    void step(const Text& line) {
        const Text s = strip(line);
        if (s.starts_with(U"```") || s.starts_with(U"~~~")) {
            return code(s.substr(0, 3));
        }
        if (s.empty()) {
            ++at_;
            return flush();
        }
        if (s == U"\\newpage") {
            flush();
            out_.push_back(Block::of_kind(Block::page));
            ++at_;
            return;
        }
        if (heading(s)) {
            return;
        }
        if (is_rule(line)) {
            flush();
            out_.push_back(Block::of_kind(Block::rule));
            ++at_;
            return;
        }
        if (is_row(line)) {
            return table();
        }
        if (auto point = point_of(line)) {
            return item(std::move(*point));
        }
        if (s[0] == U'>') {
            if (into_ != quotation) {
                flush();
                into_ = quotation;
            }
            paragraph_.push_back(s.substr(s.size() > 1 && is_space(s[1]) ? 2 : 1));
            if (line.ends_with(U"  ") && !paragraph_.back().empty()) {
                paragraph_.back() += U"  ";
            }
            ++at_;
            return;
        }
        if (into_ == quotation) {
            flush();
        }
        const int lead = static_cast<int>(std::min(line.find_first_not_of(U' '), line.size()));
        if (lead >= kMarginOfText && into_ == nothing) {  // moved to the right with spaces, as in a letter
            flush();
            out_.push_back(Block::of_text(inline_of(s), Align::left, lead));
            ++at_;
            return;
        }
        if (!paragraph_.empty() && s.starts_with(U"->")) {
            flush();
        }
        paragraph_.push_back(line);
        ++at_;
    }

    void code(TextView fence) {
        flush();
        std::vector<std::string> inside;
        for (++at_; at_ < lines_.size() && !strip(lines_[at_]).starts_with(fence); ++at_) {
            inside.push_back(narrow(lines_[at_]));
        }
        out_.push_back(Block::of_code(std::move(inside)));
        ++at_;
    }

    bool heading(const Text& s) {
        const size_t signs = run_of(s, 0, U'#');
        if (signs > 0 && signs < 7 && signs < s.size() && is_space(s[signs])) {
            flush();
            Text rest = strip(s.substr(signs));
            const size_t last = rest.find_last_not_of(U'#');
            if (last == rest.npos || is_space(rest[last])) {  // "# Title #", but not "# C#"
                rest.resize(last == rest.npos ? 0 : last);
            }
            out_.push_back(Block::of_heading(static_cast<int>(signs), inline_of(strip(rest))));
            ++at_;
            return true;
        }
        // a line of "=" or "-" under a line of text
        if (paragraph_.size() == 1 && into_ == nothing && (s[0] == U'=' || s[0] == U'-') &&
            run_of(s, 0, s[0]) == s.size()) {
            out_.push_back(Block::of_heading(s[0] == U'=' ? 1 : 2, inline_of(strip(paragraph_[0]))));
            paragraph_.clear();
            ++at_;
            return true;
        }
        return false;
    }

    void table() {
        flush();
        std::vector<std::vector<Text>> rows;
        for (; at_ < lines_.size() && is_row(lines_[at_]); ++at_) {
            rows.push_back(cells_of(lines_[at_]));
        }
        std::vector<Align> columns;
        if (rows.size() > 1 && is_ruler(rows[1])) {
            for (const Text& c : rows[1]) {
                columns.push_back(!c.ends_with(U':')    ? Align::left
                                  : c.starts_with(U':') ? Align::center
                                                        : Align::right);
            }
            rows.erase(rows.begin() + 1);
        }
        std::vector<std::vector<Spans>> cells;
        for (const auto& row : rows) {
            cells.emplace_back();
            for (const Text& c : row) {
                cells.back().push_back(inline_of(c));
            }
        }
        out_.push_back(Block::of_table(std::move(cells), std::move(columns)));
    }

    void item(Point point) {
        flush();
        if (out_.empty() || out_.back().kind != Block::item) {
            depths_.clear();
        }
        while (!depths_.empty() && depths_.back() > point.space) {
            depths_.pop_back();
        }
        if (depths_.empty() || depths_.back() < point.space) {
            depths_.push_back(point.space);
        }
        into_ = list;
        number_ = point.number;
        paragraph_.push_back(std::move(point.rest));
        ++at_;
    }

    void flush() {
        if (!paragraph_.empty()) {
            Text t;
            for (size_t i = 0; i < paragraph_.size(); ++i) {
                const bool last = i + 1 == paragraph_.size();
                TextView line = paragraph_[i];
                const bool backslash = !last && line.ends_with(U'\\');
                const bool hard = backslash || (!last && line.ends_with(U"  "));
                line.remove_suffix(backslash ? 1 : 0);
                t += strip(line);
                t += last ? U"" : hard ? U"\n" : U" ";
            }
            if (into_ == list) {
                out_.push_back(Block::of_item(static_cast<int>(depths_.size()) - 1, number_, inline_of(t)));
            } else if (into_ == quotation) {
                out_.push_back(Block::of_quote(inline_of(t)));
            } else if (t.starts_with(U"->")) {
                const bool centered = t.size() > 3 && t.ends_with(U"<-") && t[t.size() - 3] != U'\\';
                t = strip(TextView(t).substr(2, t.size() - (centered ? 4 : 2)));
                out_.push_back(Block::of_text(inline_of(t), centered ? Align::center : Align::right));
            } else {
                out_.push_back(Block::of_text(inline_of(t)));
            }
            paragraph_.clear();
        }
        into_ = nothing;
    }

    std::vector<Text> lines_;
    size_t at_ = 0;
    Blocks out_;
    std::vector<Text> paragraph_;                       // lines of what is being read
    enum { nothing, list, quotation } into_ = nothing;  // what they continue
    std::optional<int> number_;
    std::vector<int> depths_;  // spaces before the points of the lists that go on
};

// ==================================================================== blocks -> Markdown
// Signs that would mean something get "\".
Text escape(TextView s, bool in_link) {
    const auto is_word = [&](size_t i) { return i < s.size() && unicode::is_word(s[i]); };
    Text out;
    for (size_t i = 0; i < s.size(); ++i) {
        const char32_t ch = s[i];
        if (ch == U'_') {
            const size_t n = run_of(s, i, U'_');
            if (n > 2) {
                out.append(n, U'_');
                i += n - 1;
                continue;
            }
            out += (i == 0 || !is_word(i - 1) || !is_word(i + 1)) ? U"\\_" : U"_";
        } else if (ch == U'~' && i + 1 < s.size() && s[i + 1] == U'~') {
            out += U"\\~\\~";
            ++i;
        } else if (ch == U'\\' || ch == U'`' || ch == U'*' || (in_link && (ch == U'[' || ch == U']')) ||
                   (ch == U'(' && i > 0 && s[i - 1] == U']')) {
            out += U'\\';
            out += ch;
        } else if (ch == U'<' &&
                   (starts_same(s, i, U"<u>") || starts_same(s, i, U"<b>") || starts_same(s, i, U"<i>") ||
                    starts_same(s, i, U"<s>") || starts_same(s, i, U"<br") || starts_same(s, i, U"<http") ||
                    starts_same(s, i, U"<mailto:") || starts_same(s, i, U"<ftp:"))) {
            out += U"\\<";
        } else {
            out += ch;
        }
    }
    return out;
}

int width_of(const std::string& s) {
    return str::width(str::replace(s, "\t", "")) +
           kTab * static_cast<int>(std::count(s.begin(), s.end(), '\t'));
}

std::string link_text(const std::string& link) {
    std::string out = str::replace(str::replace(link, " ", "%20"), "\n", "%0A");
    int depth = 0;
    bool balanced = true;
    for (const char c : out) {
        depth += c == '(' ? 1 : c == ')' ? -1 : 0;
        balanced = balanced && depth >= 0 && depth < 2;
    }
    return balanced && depth == 0 ? out : str::replace(str::replace(out, ")", "%29"), "(", "%28");
}

// tags: <b> in place of **, for places where the stars would mean something else
std::string marked_text(const Spans& spans, bool tags) {
    std::string out;
    for (const Span& span : spans) {
        // marks around a run: spaces must stay outside
        const bool ticks = span.text.find('`') != span.text.npos;
        const std::string pad = ticks || (span.text.starts_with(" ") && span.text.ends_with(" ")) ? " " : "";
        const std::string fence = ticks ? "``" : "`";
        const Text t = span.marks.code ? wide(fence + pad + span.text + pad + fence)
                                       : escape(wide(span.text), !span.link.empty());
        std::string core = narrow(strip(t));
        size_t lead = 0;
        while (lead < t.size() && is_space(t[lead])) {
            ++lead;
        }
        const std::string before = narrow(TextView(t).substr(0, lead));
        const std::string all = narrow(t);
        const std::string after = all.substr(before.size() + core.size());
        if (!core.empty()) {
            const Marks& m = span.marks;
            const auto around = [&](bool on, const char* open, const char* close) {
                if (on) {
                    core = open + core + close;
                }
            };
            around(m.strike, tags ? "<s>" : "~~", tags ? "</s>" : "~~");
            around(m.italic, tags ? "<i>" : "*", tags ? "</i>" : "*");
            around(m.bold, tags ? "<b>" : "**", tags ? "</b>" : "**");
            around(m.underline, "<u>", "</u>");
            if (!span.link.empty()) {
                const bool same = span.link == span.text || span.link == "mailto:" + span.text;
                const bool has_scheme = span.link.starts_with("http:") || span.link.starts_with("https:") ||
                                        span.link.starts_with("mailto:") || span.link.starts_with("ftp:");
                const bool simple =
                    same && has_scheme && span.link.find_first_of("> \t\n") == span.link.npos && !m.any();
                core = simple ? "<" + span.link + ">" : "[" + core + "](" + link_text(span.link) + ")";
            }
        }
        out += before + core + after;
    }
    return out;
}

std::string spans_text(const Spans& spans, bool cell = false) {
    const Spans all = join(spans);
    std::string out = marked_text(all, false);
    const bool has_looks =
        std::any_of(all.begin(), all.end(), [](const Span& s) { return s.marks.any() || !s.link.empty(); });
    if (has_looks && !look_same(parse_inline(out), all)) {
        out = marked_text(all, true);
    }
    return cell ? str::replace(str::replace(out, "|", "\\|"), "\n", "<br>") : out;
}

// A line that begins like a list or a heading must stay a part of a paragraph.
std::string safe_line(const std::string& line) {
    const Text s = wide(line);
    if (s.empty()) {
        return line;
    }
    const auto space_at = [&](size_t i) { return i >= s.size() || is_space(s[i]); };
    const size_t signs = run_of(s, 0, U'#');
    size_t digits = 0;
    while (digits < s.size() && s[digits] >= U'0' && s[digits] <= U'9') {
        ++digits;
    }
    const bool number = digits > 0 && digits < 5 && digits < s.size() &&
                        (s[digits] == U'.' || s[digits] == U')') && space_at(digits + 1);
    const bool under = (s[0] == U'=' || s[0] == U'-') && strip(s).find_first_not_of(s[0]) == s.npos;
    if ((signs > 0 && signs < 7 && space_at(signs)) ||
        ((s[0] == U'-' || s[0] == U'+' || s[0] == U'•') && space_at(1)) || s[0] == U'>' || s[0] == U'|' ||
        s.starts_with(U"->") || (is_rule(s) && s[0] != U'*') || under) {
        return "\\" + line;
    }
    return number ? line.substr(0, digits) + "\\" + line.substr(digits) : line;
}

// Lines of one paragraph. An empty line would be its end.
std::string safe_lines(const std::vector<std::string>& lines, const std::string& pad,
                       bool first_is_safe = false) {
    std::string out;
    for (size_t i = 0; i < lines.size(); ++i) {
        out += first_is_safe && i == 0 ? lines[i]
                                       : (i > 0 && out.ends_with('\n') ? pad : "") + safe_line(lines[i]);
        if (i + 1 < lines.size()) {
            out += str::is_blank(lines[i]) || str::is_blank(lines[i + 1]) ? "<br>" : "  \n";
        }
    }
    return out;
}

std::string safe(const std::string& text) {
    return safe_lines(str::split(text, '\n'), "");
}

void show_table(const Block& b, std::vector<std::string>& out) {
    std::vector<std::vector<std::string>> rows;
    std::vector<int> widths(b.columns.size(), 3);
    for (const auto& row : b.rows) {
        rows.emplace_back();
        for (size_t i = 0; i < row.size(); ++i) {
            rows.back().push_back(spans_text(row[i], true));
            widths[i] = std::clamp(width_of(rows.back().back()), widths[i], kWidestColumn);
        }
    }
    for (size_t r = 0; r < rows.size(); ++r) {
        std::string line = "|";
        for (size_t i = 0; i < rows[r].size(); ++i) {
            const std::string gap = str::repeat(" ", widths[i] - width_of(rows[r][i]));
            line += " " + (b.columns[i] == Align::right ? gap + rows[r][i] : rows[r][i] + gap) + " |";
        }
        out.push_back(std::move(line));
        if (r == 0) {
            line = "|";
            for (size_t i = 0; i < widths.size(); ++i) {
                line += (b.columns[i] == Align::center ? ":" : "-") + str::repeat("-", widths[i]) +
                        (b.columns[i] == Align::left ? "-|" : ":|");
            }
            out.push_back(std::move(line));
        }
    }
}

}  // namespace

Marks Marks::operator|(const Marks& other) const {
    return {bold || other.bold, code || other.code, italic || other.italic, strike || other.strike,
            underline || other.underline};
}

Block Block::of_heading(int level, Spans spans) {
    Block b;
    b.kind = heading;
    b.level = level;
    b.spans = std::move(spans);
    return b;
}
Block Block::of_text(Spans spans, Align align, int indent) {
    Block b;
    b.align = align;
    b.indent = indent;
    b.spans = std::move(spans);
    return b;
}
Block Block::of_item(int depth, std::optional<int> number, Spans spans) {
    Block b;
    b.kind = item;
    b.level = depth;
    b.number = number;
    b.spans = std::move(spans);
    return b;
}
Block Block::of_quote(Spans spans) {
    Block b;
    b.kind = quote;
    b.spans = std::move(spans);
    return b;
}
Block Block::of_code(std::vector<std::string> lines) {
    Block b;
    b.kind = code;
    b.lines = std::move(lines);
    return b;
}
Block Block::of_table(std::vector<std::vector<Spans>> rows, std::vector<Align> columns) {
    Block b;
    b.kind = table;
    size_t width = 0;
    for (const auto& row : rows) {
        width = std::max(width, row.size());
    }
    for (auto& row : rows) {
        row.resize(width);
    }
    columns.resize(width);
    b.rows = std::move(rows);
    b.columns = std::move(columns);
    return b;
}
Block Block::of_kind(Kind kind) {
    Block b;
    b.kind = kind;
    return b;
}

Blocks parse(std::string_view markdown) {
    return Parser(markdown).run();
}

Spans parse_inline(std::string_view markdown) {
    return inline_of(wide(markdown));
}

size_t item_mark(std::string_view line) {
    const Text text = wide(line);
    const auto point = point_of(text);
    return point ? line.size() - narrow(point->rest).size() : 0;
}

std::string plain(const Spans& spans) {
    std::string out;
    for (const Span& s : spans) {
        out += s.text;
    }
    return out;
}

bool is_blank(const Spans& spans) {
    return std::all_of(spans.begin(), spans.end(), [](const Span& s) { return str::is_blank(s.text); });
}

bool look_same(const Spans& a, const Spans& b) {
    // letters with the spans they are in
    const auto letters = [](const Spans& spans) {
        std::vector<std::pair<char32_t, const Span*>> out;
        for (const Span& s : spans) {
            for (const char32_t ch : wide(s.text)) {
                out.emplace_back(ch, &s);
            }
        }
        return out;
    };
    const auto x = letters(a), y = letters(b);
    return std::equal(x.begin(), x.end(), y.begin(), y.end(), [](const auto& p, const auto& q) {
        return p.first == q.first && (is_space(p.first) || (p.second->marks == q.second->marks &&
                                                            p.second->link == q.second->link));
    });
}

Spans join(const Spans& spans) {
    Spans out;
    for (Span span : spans) {
        if (span.text.empty()) {
            continue;
        }
        if (!out.empty() && out.back().link == span.link && !span.marks.code && !out.back().marks.code &&
            str::is_blank(span.text)) {
            span.marks = out.back().marks;  // a space takes the look of its neighbour
        }
        if (!out.empty() && out.back().marks == span.marks && out.back().link == span.link) {
            out.back().text += span.text;
        } else {
            out.push_back(std::move(span));
        }
    }
    return out;
}

std::string show(const Blocks& blocks) {
    std::vector<std::string> out;
    const Block* before = nullptr;
    const Block* top = nullptr;  // the last item of the list on its highest level
    for (const Block& b : blocks) {
        const bool other_list = b.kind == Block::item && b.level == 0 && top != nullptr &&
                                top->number.has_value() != b.number.has_value();
        top = b.kind != Block::item ? nullptr : b.level == 0 ? &b : top;
        const bool same_list =
            before != nullptr && before->kind == Block::item && b.kind == Block::item && !other_list;
        const bool same_address = before != nullptr && before->indent > 0 && b.indent > 0;
        if (before != nullptr && !same_list && !same_address) {
            out.emplace_back();
        }
        before = &b;
        switch (b.kind) {
            case Block::heading: {
                std::string t = str::replace(spans_text(b.spans), "\n", " ");
                const size_t last = t.find_last_not_of('#');
                if (last + 1 < t.size() && (last == t.npos || t[last] == ' ')) {
                    t.insert(last + 1, "\\");
                }
                out.push_back(str::repeat("#", b.level) + " " + t);
                break;
            }
            case Block::paragraph: {
                std::string t = safe(spans_text(b.spans));
                if (b.indent > 0) {
                    t = str::replace(t, "  \n", "<br>");
                } else if (b.align == Align::right && t.ends_with("<-")) {
                    t.insert(t.size() - 2, "\\");
                }
                t = b.align == Align::center  ? "-> " + t + " <-"
                    : b.align == Align::right ? "-> " + t
                                              : str::repeat(" ", b.indent) + t;
                out.push_back(std::move(t));
                break;
            }
            case Block::item: {
                const std::string pad = str::repeat("   ", b.level);
                const std::string mark = b.number ? std::to_string(*b.number) + ". " : "- ";
                out.push_back(pad + mark +
                              safe_lines(str::split(spans_text(b.spans), '\n'),
                                         pad + std::string(mark.size(), ' '), true));
                break;
            }
            case Block::quote:
                out.push_back("> " + str::replace(safe_lines(str::split(spans_text(b.spans), '\n'), "", true),
                                                  "  \n", "  \n> "));
                break;
            case Block::code:
                out.emplace_back("```");
                out.insert(out.end(), b.lines.begin(), b.lines.end());
                out.emplace_back("```");
                break;
            case Block::rule:
                out.emplace_back("---");
                break;
            case Block::page:
                out.emplace_back(kPage);
                break;
            case Block::table:
                show_table(b, out);
                break;
        }
    }
    return str::join(out, "\n");
}

void tidy_depths(Blocks& blocks) {
    int before = -1;
    for (Block& b : blocks) {
        if (b.kind == Block::item) {
            b.level = std::clamp(b.level, 0, before + 1);
        }
        before = b.kind == Block::item ? b.level : -1;
    }
}

void trim(Spans& spans) {
    while (!spans.empty() && str::is_blank(spans.back().text)) {
        spans.pop_back();
    }
    while (!spans.empty() && spans.front().text.find_first_not_of(" \n") == std::string::npos &&
           str::contains(spans.front().text, "\n")) {
        spans.erase(spans.begin());
    }
    if (!spans.empty()) {
        std::string& first = spans.front().text;
        first.erase(0, first.find_first_not_of('\n'));
        spans.back().text = str::trim_end(spans.back().text);
    }
}

void add_notes(Blocks& blocks, const std::vector<Spans>& notes) {
    bool first = true;
    for (size_t i = 0; i < notes.size(); ++i) {
        if (is_blank(notes[i])) {
            continue;
        }
        if (first) {
            blocks.push_back(Block::of_kind(Block::rule));
            first = false;
        }
        Spans spans = notes[i];
        while (str::is_blank(spans[0].text)) {
            spans.erase(spans.begin());
        }
        spans[0].text.erase(0, spans[0].text.find_first_not_of(" \t\n"));
        spans.insert(spans.begin(), Span{"[" + std::to_string(i + 1) + "] ", {}, ""});
        blocks.push_back(Block::of_text(join(spans)));
    }
}

std::vector<int> column_widths(const Block& table) {
    std::vector<int> out(table.columns.size(), 4);
    for (const auto& row : table.rows) {
        for (size_t i = 0; i < row.size(); ++i) {
            out[i] = std::clamp(str::width(plain(row[i])), out[i], 60);
        }
    }
    return out;
}

// ==================================================================== HTML
std::string spans_html(const Spans& spans) {
    std::string out;
    for (const Span& s : spans) {
        std::string t = str::replace(str::escape(s.text), "\n", "<br>");
        const auto around = [&](bool on, const std::string& tag) {
            if (on) {
                t = "<" + tag + ">" + t + "</" + tag + ">";
            }
        };
        around(s.marks.code, "code");
        around(s.marks.strike, "s");
        around(s.marks.underline, "u");
        around(s.marks.italic, "em");
        around(s.marks.bold, "strong");
        out += s.link.empty() ? t : "<a href=\"" + str::escape(s.link) + "\">" + t + "</a>";
    }
    return out;
}

std::string to_html(const Blocks& blocks, const std::string& title) {
    std::vector<std::string> out, open;  // open lists
    std::vector<int> numbers;            // of their last items
    const auto close = [&](size_t depth) {
        while (open.size() > depth) {
            out.push_back("</li></" + open.back() + ">");
            open.pop_back();
        }
    };
    const auto style = [](Align align) {
        return align == Align::center  ? " style=\"text-align:center\""
               : align == Align::right ? " style=\"text-align:right\""
                                       : "";
    };
    for (const Block& b : blocks) {
        if (b.kind != Block::item) {
            close(0);
        }
        switch (b.kind) {
            case Block::heading: {
                const std::string tag = "h" + std::to_string(b.level) + ">";
                out.push_back("<" + tag + spans_html(b.spans) + "</" + tag);
                break;
            }
            case Block::paragraph: {
                const std::string how = b.indent > 0
                                            ? " style=\"margin:0 0 0 " + std::to_string(b.indent) + "ch\""
                                            : style(b.align);
                out.push_back("<p" + how + ">" + spans_html(b.spans) + "</p>");
                break;
            }
            case Block::item: {
                const std::string tag = b.number ? "ol" : "ul";
                const size_t want = static_cast<size_t>(b.level) + 1;
                close(want);
                if (open.size() == want && open.back() != tag) {
                    close(want - 1);
                }
                if (open.size() == want) {
                    out.emplace_back("</li>");
                }
                while (open.size() < want) {
                    out.push_back(
                        "<" + tag +
                        (b.number.value_or(1) != 1 ? " start=\"" + std::to_string(*b.number) + "\"" : "") +
                        ">");
                    open.push_back(tag);
                    numbers.resize(open.size());
                    numbers.back() = b.number.value_or(1) - 1;
                    if (open.size() < want) {
                        out.emplace_back("<li>");
                    }
                }
                const int next = ++numbers[want - 1];
                const bool jumps = b.number.value_or(next) != next;
                numbers[want - 1] = b.number.value_or(next);
                out.push_back((jumps ? "<li value=\"" + std::to_string(*b.number) + "\">" : "<li>") +
                              spans_html(b.spans));
                break;
            }
            case Block::quote:
                out.push_back("<blockquote>" + spans_html(b.spans) + "</blockquote>");
                break;
            case Block::code:
                out.push_back("<pre>" + str::escape(str::join(b.lines, "\n")) + "</pre>");
                break;
            case Block::rule:
                out.emplace_back("<hr>");
                break;
            case Block::page:
                out.emplace_back("<div class=\"page\"></div>");
                break;
            case Block::table: {
                out.emplace_back("<table>");
                std::string tag = "th";
                for (const auto& row : b.rows) {
                    std::string line = "<tr>";
                    for (size_t i = 0; i < row.size(); ++i) {
                        line += "<" + tag + style(b.columns[i]) + ">" + spans_html(row[i]) + "</" + tag + ">";
                    }
                    out.push_back(line + "</tr>");
                    tag = "td";
                }
                out.emplace_back("</table>");
                break;
            }
        }
    }
    close(0);
    return html_page(title, str::join(out, "\n"));
}

}  // namespace dornix::markup
