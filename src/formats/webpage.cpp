#include "webpage.h"

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <set>

#include "builder.h"
#include "codepages.h"
#include "documents.h"
#include "file_doc.h"
#include "html_text.h"
#include "str.h"

namespace dornix::webpage {
namespace {

using documents::Builder;
using markup::Align;
using markup::Block;
using markup::Marks;
using markup::Span;
using markup::Spans;
using Names = std::set<std::string, std::less<>>;

constexpr int kDeepestMail = 8;  // parts inside of parts

const Names kSkipped = {"script", "style",  "noscript", "template", "svg",    "math",  "head",
                        "xml",    "object", "select",   "textarea", "button", "iframe"};
const Names kBlocks = {"p",   "div",     "section", "article", "header",   "footer", "main",       "aside",
                       "nav", "address", "center",  "form",    "fieldset", "figure", "figcaption", "dl",
                       "dt",  "dd",      "body",    "legend",  "details",  "summary"};
const Names kVoid = {"br",   "hr",   "img", "input", "meta",   "link", "col",
                     "base", "area", "wbr", "param", "source", "embed"};
const Names kParts = {"li", "ul", "ol", "table", "tr", "td", "th", "blockquote", "pre", "caption"};

// ==================================================================== archives: letters with parts
struct Mail {
    Attributes headers;
    ByteView body;
};

Mail mail_of(ByteView data) {
    Mail out;
    std::string name;
    size_t at = 0;
    while (at < data.size()) {
        const size_t end = std::min(data.find('\n', at), data.size());
        const ByteView line = data.substr(at, end - at);
        at = std::min(end + 1, data.size());
        const std::string s = str::trim_end(line);
        if (s.empty()) {
            break;
        }
        const size_t colon = s.find(':');
        if (s[0] == ' ' || s[0] == '\t') {
            out.headers[name] += " " + str::trim(s);
        } else if (colon != s.npos) {
            name = str::lower(s.substr(0, colon));
            out.headers[name] = str::trim(s.substr(colon + 1));
        }
    }
    out.body = data.substr(at);
    return out;
}

// boundary="..." of a header
std::string parameter(const std::string& header, const std::string& name) {
    const size_t at = str::lower(header).find(name + "=");
    if (at == header.npos) {
        return "";
    }
    std::string rest = header.substr(at + name.size() + 1);
    return rest.starts_with("\"") ? rest.substr(1, rest.find('"', 1) - 1)
                                  : str::trim(rest.substr(0, rest.find(';')));
}

Bytes from_quoted(ByteView s) {
    Bytes out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '=') {
            out += s[i];
            continue;
        }
        const std::string code(s.substr(i + 1, 2));
        if (code.size() == 2 && code.find_first_not_of("0123456789abcdefABCDEF") == code.npos) {
            out += static_cast<char>(std::strtol(code.c_str(), nullptr, 16));
            i += 2;
        } else {
            i += code.starts_with("\r\n") ? 2 : code.starts_with("\n") ? 1 : 0;
        }
    }
    return out;
}

struct Page {
    Bytes data;
    std::string charset;
};

std::optional<Page> page_in(ByteView data, int depth = 0) {
    const Mail mail = mail_of(data);
    const std::string kind = get(mail.headers, "content-type"), low = str::lower(kind);
    if (low.starts_with("multipart/") && depth < kDeepestMail) {
        const std::string line = "--" + parameter(kind, "boundary");
        size_t at = mail.body.find(line);
        while (at != mail.body.npos && line.size() > 2) {
            at = mail.body.find('\n', at);
            if (at == mail.body.npos) {
                break;
            }
            const size_t end = mail.body.find("\n" + line, at);
            if (auto found = page_in(mail.body.substr(at + 1, end == mail.body.npos ? end : end - at - 1),
                                     depth + 1)) {
                return found;
            }
            at = end == mail.body.npos ? end : end + 1;
        }
        return std::nullopt;
    }
    if (!low.starts_with("text/html") && !low.starts_with("application/xhtml+xml")) {
        return std::nullopt;
    }
    const std::string how = str::lower(get(mail.headers, "content-transfer-encoding"));
    return Page{how == "base64"             ? str::from_base64(mail.body)
                : how == "quoted-printable" ? from_quoted(mail.body)
                                            : Bytes(mail.body),
                parameter(kind, "charset")};
}

std::string charset_of(ByteView data) {
    const std::string head = str::lower(codepages::from_latin1(data.substr(0, 4096)));
    for (const char* word : {"charset", "encoding"}) {
        for (size_t at = head.find(word); at != head.npos; at = head.find(word, at + 1)) {
            const size_t tag = head.rfind('<', at);
            if (tag == head.npos ||
                (!head.substr(tag).starts_with("<meta") && !head.substr(tag).starts_with("<?xml"))) {
                continue;
            }
            const std::string rest = str::trim(head.substr(at + std::string_view(word).size()));
            if (rest.starts_with("=")) {
                const std::string value = str::trim(rest.substr(1, 40), " \"'");
                return value.substr(0, value.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-_"));
            }
        }
    }
    return "";
}

// ==================================================================== a page as a document
bool is_bold(const std::string& weight) {
    return weight.starts_with("bold") || (str::is_digits(weight) && str::to_int(weight) >= 600);
}

int heading_level(const std::string& tag) {
    return tag.size() == 2 && tag[0] == 'h' && tag[1] >= '1' && tag[1] <= '6' ? tag[1] - '0' : 0;
}

bool is_block(const std::string& tag) {
    return kBlocks.contains(tag) || kParts.contains(tag) || heading_level(tag) > 0;
}

std::optional<Align> side(const Attributes& attributes, const Attributes& css) {
    const std::string own = get(css, "text-align");
    const std::string value = own.empty() ? str::lower(get(attributes, "align")) : own;
    return value == "center"                     ? std::optional(Align::center)
           : value == "right" || value == "end"  ? std::optional(Align::right)
           : value == "left" || value == "start" ? std::optional(Align::left)
                                                 : std::nullopt;
}

Marks marks_of(const std::string& tag, const Attributes& css) {
    static const std::map<std::string, int, std::less<>> kMarks = {
        {"b", 0},    {"strong", 0}, {"i", 1},   {"em", 1},  {"cite", 1},   {"var", 1},
        {"dfn", 1},  {"u", 2},      {"ins", 2}, {"s", 3},   {"strike", 3}, {"del", 3},
        {"code", 4}, {"tt", 4},     {"kbd", 4}, {"samp", 4}};
    const auto found = kMarks.find(tag);
    const int own = found == kMarks.end() ? -1 : found->second;
    const std::string line = get(css, "text-decoration"), slope = get(css, "font-style"),
                      weight = get(css, "font-weight");
    Marks out;
    out.bold = weight.empty() ? own == 0 : is_bold(weight);
    out.italic = own == 1 || slope == "italic" || slope == "oblique";
    out.underline = own == 2 || str::contains(line, "underline");
    out.strike = own == 3 || str::contains(line, "line-through");
    out.code = own == 4;
    return out;
}

// "20ch", "72pt" in 1/20 of a point
int length(const std::string& s) {
    static constexpr std::pair<const char*, double> kUnits[] = {
        {"ch", 120}, {"em", 240}, {"pt", 20}, {"px", 15}, {"cm", 567}, {"mm", 56.7}, {"in", 1440}};
    for (const auto& [unit, size] : kUnits) {
        if (s.ends_with(unit)) {
            return static_cast<int>(std::clamp(str::to_double(s.substr(0, s.size() - 2)) * size, -1e6, 1e6));
        }
    }
    return 0;
}

int left_margin(const Attributes& css) {
    const std::vector<std::string> all = str::words(get(css, "margin"));  // top, right, bottom, left
    const std::string own = get(css, "margin-left");
    return length(!own.empty()      ? own
                  : all.size() == 4 ? all[3]
                  : all.size() > 1  ? all[1]
                  : all.size() == 1 ? all[0]
                                    : "");
}

class Reader {
  public:
    documents::Document run(ByteView data) {
        parse(source(data),
              {.start = [this](const auto& tag, const auto& attributes) { start(tag, attributes); },
               .end = [this](const auto& tag) { end(tag); },
               .text = [this](const auto& text) { read(text); }});
        flush();
        documents::Document out;
        out.blocks = builder_.done();
        out.title = str::join(str::words(title_), " ");
        if (pictures_) {
            out.lost.push_back(_s("pictures"));
        }
        return out;
    }

  private:
    struct Open {
        std::string tag;
        Marks marks;
        std::string link;
        std::optional<Align> align;
        bool hidden = false;
        int left = 0;  // the margin
    };
    struct List {
        bool ordered = false;
        int number = 0;
    };

    // The end of a paragraph
    void flush() {
        Spans spans = std::move(spans_);
        spans_.clear();
        if (pre_ > 0 && tables_ == 0) {
            const std::string text = str::trim(markup::plain(spans), "\n");
            if (!text.empty()) {
                builder_.code(text);
            }
            return;
        }
        while (!spans.empty() && str::is_blank(spans.front().text)) {
            spans.erase(spans.begin());
        }
        while (!spans.empty() && str::is_blank(spans.back().text)) {
            spans.pop_back();
        }
        if (spans.empty()) {
            return;
        }
        spans.front().text.erase(0, spans.front().text.find_first_not_of(" \n"));
        spans.back().text = str::trim_end(spans.back().text, " \n");
        Align align = Align::left;
        for (const Open& e : open_) {
            align = e.align.value_or(align);
        }
        if (tables_ > 0) {
            builder_.in_cell(spans, align);
        } else if (level_ > 0) {
            builder_.heading(level_, spans);
        } else if (item_) {
            builder_.item(static_cast<int>(lists_.size()) - 1,
                          *item_ > 0 ? std::optional(*item_) : std::nullopt, spans);
            item_.reset();
        } else if (quotes_ > 0) {
            builder_.quote(spans);
        } else {
            const auto p =
                std::find_if(open_.rbegin(), open_.rend(), [](const Open& e) { return e.tag == "p"; });
            builder_.paragraph(spans, align, p == open_.rend() ? 0 : p->left);
        }
    }

    void start(const std::string& tag, const Attributes& attributes) {
        const Attributes css = style(get(attributes, "style"));
        if (tag == "title") {
            in_title_ = title_.empty();
        }
        if (tag == "body") {  // a head that was not closed
            skip_ = 0;
            std::erase_if(open_, [](const Open& e) { return kSkipped.contains(e.tag); });
        }
        const bool new_page = get(css, "page-break-before") == "always" || get(css, "break-before") == "page";
        if (kVoid.contains(tag)) {
            if (skip_ == 0) {
                read_void(tag, attributes, new_page);
            }
            return;
        }
        const bool hidden =
            kSkipped.contains(tag) || get(css, "display") == "none" || get(css, "mso-hide") == "all";
        if (skip_ == 0 && !hidden) {
            close_open(tag);
            if (is_block(tag)) {
                flush();
            }
        }
        const std::string address = str::trim(get(attributes, "href")),
                          low = str::lower(address.substr(0, 7));
        const bool is_link =
            tag == "a" && (low.starts_with("http:") || low.starts_with("https:") ||
                           low.starts_with("mailto:") || low.starts_with("ftp:") || low.starts_with("tel:"));
        std::optional<Align> align;
        if (is_block(tag)) {
            align = tag == "center" ? Align::center : side(attributes, css);
            align = tag == "table" && !align ? Align::left : align;
        }
        open_.push_back({tag, marks_of(tag, css), is_link ? address : "", align, hidden,
                         tag == "p" ? left_margin(css) : 0});
        skip_ += hidden ? 1 : 0;
        if (skip_ > 0) {
            return;
        }
        if (new_page && tables_ == 0) {
            builder_.page();
        }
        level_ = heading_level(tag) > 0 ? heading_level(tag) : level_;
        pre_ += tag == "pre" ? 1 : 0;
        quotes_ += tag == "blockquote" ? 1 : 0;
        tables_ += tag == "table" ? 1 : 0;
        if (tag == "ul" || tag == "ol") {
            const std::string first = get(attributes, "start");
            lists_.push_back(
                {tag == "ol", str::is_digits(first) ? static_cast<int>(str::to_int(first)) - 1 : 0});
        } else if (tag == "li") {
            if (lists_.empty()) {
                lists_.emplace_back();
            }
            const std::string own = get(attributes, "value");
            lists_.back().number =
                str::is_digits(own) ? static_cast<int>(str::to_int(own)) : lists_.back().number + 1;
            item_ = lists_.back().ordered ? lists_.back().number : 0;
        }
    }

    void read_void(const std::string& tag, const Attributes& attributes, bool new_page) {
        if (tag == "br" && !new_page) {
            spans_.push_back({"\n", {}, ""});
        } else if (tag == "br" || tag == "hr") {
            flush();
            if (tables_ == 0 && tag == "hr") {
                builder_.add(Block::of_kind(Block::rule));
            } else if (tables_ == 0) {
                builder_.page();
            }
        } else if (tag == "img") {
            pictures_ = true;
            const std::string about = str::trim(get(attributes, "alt"));
            if (!about.empty()) {
                add("[" + about + "]");
            }
        }
    }

    // Tags that nobody closes: the next one does it.
    void close_open(const std::string& tag) {
        struct Rule {
            Names same, ends;
        };
        static const std::map<std::string, Rule, std::less<>> kRules = {
            {"td", {{"td", "th"}, {"tr", "table"}}},
            {"th", {{"td", "th"}, {"tr", "table"}}},
            {"tr", {{"tr"}, {"table"}}},
            {"li", {{"li"}, {"ul", "ol", "table"}}},
            {"p", {{"p"}, {"td", "th", "li", "div", "table"}}},
            {"dt", {{"dt", "dd"}, {"dl"}}},
            {"dd", {{"dt", "dd"}, {"dl"}}}};
        const auto rule = kRules.find(tag);
        if (rule == kRules.end()) {
            return;
        }
        for (auto e = open_.rbegin(); e != open_.rend() && !rule->second.ends.contains(e->tag); ++e) {
            if (rule->second.same.contains(e->tag)) {
                end(std::string(e->tag));
                return;
            }
        }
    }

    void end(const std::string& tag) {
        if (tag == "title") {
            in_title_ = false;
        }
        const bool is_open =
            std::any_of(open_.begin(), open_.end(), [&](const Open& e) { return e.tag == tag; });
        if (!is_open) {
            if (tag == "p" && skip_ == 0) {
                flush();
            }
            return;
        }
        while (!open_.empty()) {
            if (skip_ == 0 && is_block(open_.back().tag)) {
                flush();
            }
            const Open top = std::move(open_.back());
            open_.pop_back();
            if (skip_ == 0) {
                closed(top.tag);
            }
            skip_ -= top.hidden && skip_ > 0 ? 1 : 0;
            if (top.tag == tag) {
                break;
            }
        }
    }

    void closed(const std::string& tag) {
        if (heading_level(tag) > 0) {
            level_ = 0;
        } else if (tag == "pre") {
            pre_ = std::max(0, pre_ - 1);
        } else if (tag == "blockquote") {
            quotes_ = std::max(0, quotes_ - 1);
        } else if (tag == "ul" || tag == "ol") {
            item_.reset();
            if (!lists_.empty()) {
                lists_.pop_back();
            }
        } else if (tag == "table") {
            tables_ = std::max(0, tables_ - 1);
            if (tables_ == 0) {
                builder_.end_table();
            }
        } else if (tables_ == 1 && (tag == "td" || tag == "th")) {
            builder_.end_cell();
        } else if (tables_ == 1 && tag == "tr") {
            builder_.end_row();
        }
    }

    void add(const std::string& text) {
        Marks marks;
        std::string link;
        for (const Open& e : open_) {
            marks = marks | e.marks;
            link = e.link.empty() ? link : e.link;
        }
        marks.underline = marks.underline && link.empty();
        spans_.push_back({text, marks, link});
    }

    void read(const std::string& text) {
        if (in_title_) {
            title_ += text;
        }
        if (skip_ > 0) {
            return;
        }
        if (pre_ > 0) {
            add(str::replace(text, "\r\n", "\n"));
            return;
        }
        std::string out;
        char before = spans_.empty() || spans_.back().text.empty() ? ' ' : spans_.back().text.back();
        for (const char c : text) {
            const bool space = c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f';
            if (!space || (before != ' ' && before != '\n')) {
                out += space ? ' ' : c;
                before = out.back();
            }
        }
        if (!out.empty()) {
            add(str::replace(out, "\u00A0", " "));
        }
    }

    Builder builder_;
    Spans spans_;
    std::vector<Open> open_;
    std::vector<List> lists_;
    std::optional<int> item_;  // the number of the point that begins, 0: a bullet
    int skip_ = 0, pre_ = 0, tables_ = 0, quotes_ = 0, level_ = 0;
    std::string title_;
    bool in_title_ = false, pictures_ = false;
};

// ==================================================================== tables of a page
// mso-number-format has quotes and ";" of its own.
std::string number_format(const std::string& css) {
    size_t at = str::lower(css).find("mso-number-format");
    at = at == css.npos ? at : css.find(':', at);
    if (at == css.npos) {
        return "";
    }
    const std::string rest = str::trim(css.substr(at + 1));
    if (rest.empty() || (rest[0] != '"' && rest[0] != '\'')) {
        return str::trim(rest.substr(0, rest.find(';')));
    }
    size_t end = 1;
    while (end < rest.size() && rest[end] != rest[0]) {
        end += rest[end] == '\\' ? 2 : 1;
    }
    return rest.substr(0, end + 1);
}

Attributes full_style(const std::string& css) {
    Attributes out = style(css);
    if (const std::string format = number_format(css); !format.empty()) {
        out["mso-number-format"] = format;
    }
    return out;
}

class TableReader {
  public:
    Tables run(ByteView data) {
        parse(source(data),
              {.start = [this](const auto& tag, const auto& attributes) { start(tag, attributes); },
               .end = [this](const auto& tag) { end(tag); },
               .text = [this](const auto& text) { read(text); },
               .comment = [this](const auto& inside) { comment(inside); }});
        end_cell();
        return std::move(out_);
    }

  private:
    static bool is_name(const std::string& tag) {
        return tag == "h1" || tag == "h2" || tag == "h3" || tag == "h4" || tag == "caption";
    }

    void start(const std::string& tag, const Attributes& attributes) {
        last_ = tag;
        if (tag == "title") {
            in_title_ = true;
        } else if (tag == "style") {
            in_style_ = true;
        } else if (tag == "script" || tag == "noscript") {
            ++skip_;
        } else if (is_name(tag) && !cell_) {
            in_name_ = true;
            name_.clear();
        } else if (tag == "table") {
            if (++depth_ == 1) {
                out_.tables.push_back({str::trim(name_), {}});
            }
        } else if (depth_ == 1 && tag == "tr") {
            end_cell();
            out_.tables.back().rows.emplace_back();
        } else if (depth_ == 1 && (tag == "td" || tag == "th")) {
            end_cell();
            cell_ = Cell{"", attributes, classes_["td"], tag == "th"};
            for (const std::string& name : str::words(get(attributes, "class"))) {
                add_style(classes_["." + str::lower(name)]);
            }
            add_style(full_style(get(attributes, "style")));
        } else if (cell_ && (tag == "br" || tag == "p" || tag == "div" || tag == "tr") &&
                   !cell_->text.empty()) {
            cell_->text += '\n';
        } else if (cell_ && (tag == "b" || tag == "strong") && str::is_blank(cell_->text)) {
            cell_->look.try_emplace("font-weight", "bold");
        }
    }

    void add_style(const Attributes& css) {
        for (const auto& [name, value] : css) {
            cell_->look[name] = value;
        }
    }

    void end_cell() {
        if (!cell_) {
            return;
        }
        std::vector<std::string> lines = str::split(cell_->text, '\n');
        for (std::string& line : lines) {
            line = str::join(str::words(str::replace(line, "\u00A0", " ")), " ");
        }
        cell_->text = str::trim(str::join(lines, "\n"));
        auto& rows = out_.tables.back().rows;
        if (rows.empty()) {
            rows.emplace_back();
        }
        rows.back().push_back(std::move(*cell_));
        cell_.reset();
    }

    void end(const std::string& tag) {
        if (tag == "title") {
            in_title_ = false;
        } else if (tag == "style") {
            in_style_ = false;
        } else if (tag == "script" || tag == "noscript") {
            skip_ = std::max(0, skip_ - 1);
        } else if (is_name(tag)) {
            if (tag == "caption" && depth_ == 1) {
                out_.tables.back().name = str::trim(name_);
            }
            in_name_ = false;
        } else if (tag == "table" && depth_ > 0) {
            if (depth_ == 1) {
                end_cell();
                name_.clear();
            }
            --depth_;
        } else if (depth_ == 1 && (tag == "td" || tag == "th" || tag == "tr")) {
            end_cell();
        }
    }

    void comment(const std::string& inside) {
        if (in_style_) {
            read(inside);
        }
        constexpr std::string_view kName = "<x:Name>";
        for (size_t at = inside.find(kName); at != inside.npos; at = inside.find(kName, at + 1)) {
            const size_t from = at + kName.size();
            out_.sheets.push_back(
                narrow(html::unescape(wide(inside.substr(from, inside.find('<', from) - from)))));
        }
    }

    void read_classes(const std::string& css) {
        for (size_t at = 0; at < css.size();) {
            const size_t open = css.find('{', at), close = css.find('}', at);
            if (open == css.npos || close == css.npos) {
                break;
            }
            if (open < close) {
                const Attributes look = full_style(css.substr(open + 1, close - open - 1));
                for (const std::string& name : str::split(css.substr(at, open - at), ',')) {
                    std::string clean = str::lower(str::trim(name));
                    clean = clean.substr(clean.starts_with("<!--") ? 4 : 0);
                    for (const auto& [key, value] : look) {
                        classes_[str::trim(clean)][key] = value;
                    }
                }
            }
            at = close + 1;
        }
    }

    void read(const std::string& text) {
        if (in_style_) {
            read_classes(text);
        } else if (in_title_) {
            out_.title += text;
        } else if (last_ == "x:name" && !cell_) {
            if (!str::is_blank(text)) {
                out_.sheets.push_back(str::trim(text));
            }
        } else if (in_name_) {
            name_ += text;
        } else if (cell_ && skip_ == 0) {
            cell_->text += str::replace(str::replace(text, "\r", " "), "\n", " ");
        }
    }

    Tables out_;
    int depth_ = 0, skip_ = 0;
    std::optional<Cell> cell_;
    std::string name_, last_;
    bool in_name_ = false, in_title_ = false, in_style_ = false;
    std::map<std::string, Attributes> classes_;
};

}  // namespace

std::string get(const Attributes& all, std::string_view name) {
    const auto found = all.find(name);
    return found == all.end() ? "" : found->second;
}

Attributes style(std::string_view css) {
    Attributes out;
    for (const std::string& part : str::split(css, ';')) {
        const size_t colon = part.find(':');
        if (colon != part.npos) {
            out[str::lower(str::trim(part.substr(0, colon)))] = str::lower(str::trim(part.substr(colon + 1)));
        }
    }
    return out;
}

void parse(const std::string& page, const Handler& handler) {
    const auto usual = [](const Text& tag) {
        const std::string name = str::lower(narrow(tag));
        return name.starts_with("html:") || name.starts_with("xhtml:") ? name.substr(name.find(':') + 1)
                                                                       : name;
    };
    html::Handler inner;
    inner.start = [&](const Text& tag, const std::vector<html::Attribute>& attributes, bool is_complete) {
        const std::string name = usual(tag);
        Attributes all;
        for (const html::Attribute& a : attributes) {
            all.try_emplace(str::lower(narrow(a.name)), narrow(a.value));
        }
        handler.start(name, all);
        if (is_complete && !kVoid.contains(name)) {
            handler.end(name);
        }
    };
    inner.end = [&](const Text& tag) { handler.end(usual(tag)); };
    inner.text = [&](Text text) {
        if (!text.empty()) {
            handler.text(narrow(text));
        }
    };
    if (handler.comment) {
        inner.comment = [&](TextView inside) { handler.comment(narrow(inside)); };
    }
    html::parse(wide(page), inner);
}

std::string source(ByteView data) {
    Page page{{}, ""};
    const size_t begin = std::min(data.find_first_not_of(" \t\r\n"), data.size());
    const std::string head = str::lower(codepages::from_latin1(data.substr(begin, 40)));
    const Names mails = {"from ", "mime-version:", "content-type:", "subject:", "date:", "x-"};
    if (std::any_of(mails.begin(), mails.end(), [&](const std::string& m) { return head.starts_with(m); })) {
        auto found = page_in(data.substr(begin));
        if (!found) {
            throw FormatError(_s("The file is damaged or is not a document"));
        }
        page = std::move(*found);
        data = page.data;
    }
    const bool marked =
        data.starts_with("\xEF\xBB\xBF") || data.starts_with("\xFF\xFE") || data.starts_with("\xFE\xFF");
    if (!marked) {
        std::string charset = str::lower(page.charset.empty() ? charset_of(data) : page.charset);
        charset =
            charset == "iso-8859-1" || charset == "us-ascii" || charset == "latin1" ? "cp1252" : charset;
        if (!charset.empty() && charset != "utf-8" && charset != "utf8" && !charset.starts_with("utf-16") &&
            !charset.starts_with("unicode") && codepages::known(charset)) {
            return codepages::decode(data, charset);
        }
    }
    return codepages::guess(data);
}

Tables tables(ByteView data) {
    return TableReader().run(data);
}

}  // namespace dornix::webpage

namespace dornix::documents {

Document read_html(ByteView data) {
    return webpage::Reader().run(data);
}

}  // namespace dornix::documents
