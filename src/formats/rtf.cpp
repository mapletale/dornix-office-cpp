// RTF, the format that all text editors of the nineties could exchange.
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <set>

#include "builder.h"
#include "codepages.h"
#include "documents.h"
#include "str.h"
#include "unicode.h"

namespace dornix::documents {
namespace {

using markup::Align;
using markup::Block;
using markup::Marks;
using markup::Span;
using markup::Spans;

// groups without text for the reader
const std::set<std::string, std::less<>> kSkipped = {
    "colortbl",  "info",         "pict",          "object",       "objdata",    "header",
    "headerl",   "headerr",      "headerf",       "footer",       "footerl",    "footerr",
    "footerf",   "revtbl",       "rsidtbl",       "generator",    "themedata",  "colorschememapping",
    "datastore", "latentstyles", "xmlnstbl",      "filetbl",      "bkmkstart",  "bkmkend",
    "comment",   "annotation",   "atnid",         "atnauthor",    "atndate",    "atnref",
    "atntime",   "atnparent",    "template",      "userprops",    "mmathPr",    "pntext",
    "pntxta",    "pntxtb",       "pnseclvl",      "listtext",     "nonshppict", "shpinst",
    "panose",    "falt",         "wgrffmtfilter", "private1",     "background", "do",
    "ftnsep",    "ftnsepc",      "ftncn",         "aftnsep",      "aftnsepc",   "aftncn",
    "defchp",    "defpap",       "docvar",        "nonesttables", "sp"};
// extensions that are read; others are passed over with their group
const std::set<std::string, std::less<>> kExtensions = {
    "shppict", "listtable", "listoverridetable", "fldinst", "cs", "ts", "pn",
    "shpinst", "shptxt",    "listpicture",       "upr",     "ud"};
const std::map<std::string, const char*, std::less<>> kLetters = {
    {"line", "\n"},  {"tab", "\t"},         {"emdash", "—"},       {"endash", "–"},
    {"lquote", "‘"}, {"rquote", "’"},       {"ldblquote", "“"},    {"rdblquote", "”"},
    {"bullet", "•"}, {"emspace", "\u2003"}, {"enspace", "\u2002"}, {"qmspace", "\u2005"}};

constexpr int kNoOutline = 9;

bool is_bullet(int kind) {
    return kind == 23 || kind == 255;
}

struct Token {
    enum Kind { word, byte, sign, open, close, text, end } kind = end;
    std::string_view name;     // of the word; the text
    std::optional<int> value;  // of the word; the byte; the sign
};

class Reader {
  public:
    explicit Reader(ByteView data) : data_(data) {}

    Document run() {
        for (Token t = next(); t.kind != Token::end; t = next()) {
            switch (t.kind) {
                case Token::text:
                    read_text(t.name);
                    break;
                case Token::byte:
                    read_byte(static_cast<char>(*t.value));
                    break;
                case Token::open:
                    open_group();
                    break;
                case Token::close:
                    if (stack_.empty()) {
                        at_ = data_.size();
                    } else {
                        close_group();
                    }
                    break;
                case Token::sign:
                    read_sign(static_cast<char>(*t.value));
                    break;
                case Token::word:
                    read_word(std::string(t.name), t.value);
                    break;
                case Token::end:
                    break;
            }
        }
        flush();
        if (!spans_.empty()) {
            end_paragraph();
        }
        Document out;
        out.blocks = builder_.done();
        markup::add_notes(out.blocks, notes_);
        out.title = str::trim(title_);
        out.lost.assign(lost_.begin(), lost_.end());
        return out;
    }

  private:
    enum class Place { text, fonts, styles, lists, overrides, title, instruction, field, note };
    struct State {
        Marks marks;
        int font = -1;
        int uc = 1;  // so many bytes stand for a letter of Unicode
        bool skip = false, hidden = false;
        Place place = Place::text;
    };
    struct Look {  // of a paragraph
        Align align = Align::left;
        int style = -1, outline = kNoOutline, list = -1, level = 0, left = 0;
        bool table = false, ruled = false;
        std::optional<bool> numbered;  // an old list: with numbers or with bullets
        std::optional<int> shown;      // the number as the other program has written it
    };
    struct Font {
        std::string name;
        int charset = -1;
        bool is_fixed = false;
    };
    struct Style {
        int level = 0;
        std::string name;
    };
    struct Level {
        int kind = 23, start = 1;
    };
    struct Note {
        Spans before;
        Look look;
        size_t number;
    };

    // ---------------------------------------------------------------- the smallest parts
    Token next() {
        while (at_ < data_.size() && (data_[at_] == '\r' || data_[at_] == '\n')) {
            ++at_;
        }
        if (at_ >= data_.size()) {
            return {};
        }
        const char c = data_[at_];
        if (c == '{' || c == '}') {
            ++at_;
            return {c == '{' ? Token::open : Token::close, {}, {}};
        }
        if (c != '\\') {
            const size_t from = at_;
            at_ = std::min(data_.find_first_of("\\{}\r\n", at_), data_.size());
            return {Token::text, data_.substr(from, at_ - from), {}};
        }
        ++at_;
        const char d = at_ < data_.size() ? data_[at_] : ' ';
        const auto is_letter = [](char k) { return (k >= 'a' && k <= 'z') || (k >= 'A' && k <= 'Z'); };
        const auto is_digit = [&](size_t i) {
            return i < data_.size() && data_[i] >= '0' && data_[i] <= '9';
        };
        if (is_letter(d)) {
            const size_t from = at_;
            while (at_ < data_.size() && is_letter(data_[at_])) {
                ++at_;
            }
            Token out{Token::word, data_.substr(from, at_ - from), {}};
            if (is_digit(at_) || (at_ < data_.size() && data_[at_] == '-' && is_digit(at_ + 1))) {
                const bool minus = data_[at_] == '-';
                at_ += minus ? 1 : 0;
                long long value = 0;
                for (; is_digit(at_); ++at_) {
                    value = std::min(value * 10 + (data_[at_] - '0'), 2147483647LL);
                }
                out.value = static_cast<int>(minus ? -value : value);
            }
            at_ += at_ < data_.size() && data_[at_] == ' ' ? 1 : 0;
            return out;
        }
        if (d == '\'' && at_ + 2 < data_.size()) {
            const std::string digits(data_.substr(at_ + 1, 2));
            if (digits.find_first_not_of("0123456789abcdefABCDEF") == digits.npos) {
                at_ += 3;
                return {Token::byte, {}, static_cast<int>(std::strtol(digits.c_str(), nullptr, 16))};
            }
        }
        ++at_;
        return {Token::sign, {}, d};
    }

    // ---------------------------------------------------------------- text
    bool in_table_of_file() const { return s_.place != Place::text && s_.place != Place::note; }

    void put(std::string_view text) {
        if (s_.skip || s_.hidden || text.empty()) {
            return;
        }
        std::string link;
        for (const std::string& f : fields_) {
            link = f.empty() ? link : f;
        }
        const Font font = font_now();
        Marks marks = s_.marks;
        marks.underline = marks.underline && link.empty();
        marks.code = font.is_fixed || is_fixed_font(font.name);
        spans_.push_back({std::string(text), marks, link});
    }

    Font font_now() const {
        const auto found = fonts_.find(s_.font);
        return found == fonts_.end() ? Font() : found->second;
    }

    // Bytes in an old code page are decoded together.
    void flush() {
        if (raw_.empty()) {
            return;
        }
        const Font font = font_now();
        const Bytes raw = std::move(raw_);
        raw_.clear();
        if (font.charset == 2) {
            for (const char c : raw) {
                put(symbol(static_cast<unsigned char>(c), font.name));
            }
            return;
        }
        const std::string page = codepages::of_charset(font.charset);
        put(codepages::decode(raw, page.empty() ? page_ : page));
    }

    void add_raw(ByteView bytes) {
        if (s_.place == Place::title) {
            title_ += codepages::decode(bytes, page_);
        } else if (in_table_of_file()) {
            name_ += bytes;
            if (s_.place == Place::fonts && bytes.find(';') != bytes.npos) {
                end_font();
            }
        } else if (!s_.skip) {
            raw_ += bytes;
        }
    }

    void read_text(ByteView text) {
        const auto skipped = std::min(static_cast<size_t>(skip_), text.size());
        skip_ -= static_cast<int>(skipped);
        add_raw(text.substr(skipped));
    }

    void read_byte(char c) {
        if (skip_ > 0) {
            --skip_;
        } else {
            add_raw(ByteView(&c, 1));
        }
    }

    void read_letter(int code) {  // of Unicode; halves of big ones come one after another
        flush();
        skip_ = s_.uc;
        auto ch = static_cast<char32_t>(code & 0xFFFF);
        if (ch >= 0xD800 && ch < 0xDC00) {
            half_ = ch;
            return;
        }
        if (ch >= 0xDC00 && ch < 0xE000) {
            ch = half_ == 0 ? U'\uFFFD' : 0x10000 + ((half_ - 0xD800) << 10) + (ch - 0xDC00);
        }
        half_ = 0;
        const std::string text =
            ch >= 0xF000 && ch <= 0xF0FF ? symbol(ch, font_now().name) : narrow(Text(1, ch));
        if (s_.place == Place::title) {
            title_ += text;
        } else if (!in_table_of_file()) {
            put(text);
        }
    }

    // ---------------------------------------------------------------- groups
    void open_group() {
        flush();
        stack_.push_back(s_);
        const bool goes_on = s_.place == Place::fonts || s_.place == Place::styles ||
                             s_.place == Place::lists || s_.place == Place::overrides;
        if (!goes_on) {
            s_.place = Place::text;
        } else if (s_.place != Place::lists) {
            name_.clear();
        }
        skip_ = 0;
    }

    void end_font() {
        std::string name = codepages::decode(name_, "cp1252");
        name = str::trim(name.substr(0, name.find(';')));
        if (now_font_ >= 0 && !name.empty()) {
            font_.name = name;
            fonts_[now_font_] = font_;
            now_font_ = -1;
            font_ = {};
        }
        name_.clear();
    }

    void end_style() {
        const std::string name = str::lower(str::trim(str::trim(codepages::decode(name_, page_)), " ;"));
        if (style_is_paragraph_) {
            int level = style_outline_ < kNoOutline ? style_outline_ + 1 : 0;
            for (const char* word : {"heading ", "заголовок ", "titre "}) {
                const std::string_view w = word;
                if (name.starts_with(w) && name.size() > w.size() && name[w.size()] > '0' &&
                    name[w.size()] <= '9') {
                    level = name[w.size()] - '0';
                }
            }
            level = name == "title" || name == "название" || name == "titre" ? 1 : level;
            styles_[now_style_] = {level, name};
        }
        now_style_ = 0;
        style_outline_ = kNoOutline;
        style_is_paragraph_ = true;
        name_.clear();
    }

    void close_group() {
        flush();
        skip_ = 0;
        const State old = s_;
        s_ = stack_.back();
        stack_.pop_back();
        if (old.place == Place::fonts && !old.skip) {
            end_font();
        } else if (old.place == Place::styles && s_.place == Place::styles) {
            end_style();
        } else if (old.place == Place::instruction && !fields_.empty()) {
            if (const std::string link = field_link(codepages::decode(instruction_, page_)); !link.empty()) {
                fields_.back() = link;
            }
        } else if (old.place == Place::field && !fields_.empty()) {
            fields_.pop_back();
        } else if (old.place == Place::note && !open_notes_.empty()) {
            Note note = std::move(open_notes_.back());
            open_notes_.pop_back();
            Spans text = markup::join(spans_);
            while (!text.empty() && str::is_blank(text.back().text)) {
                text.pop_back();
            }
            notes_[note.number] = std::move(text);
            spans_ = std::move(note.before);
            look_ = note.look;
        }
    }

    // The instruction of a field as plain text, up to the end of its group
    void read_instruction() {
        size_t i = at_;
        instruction_.clear();
        for (int depth = 1; i < data_.size(); ++i) {
            const char c = data_[i];
            if (c == '{') {
                ++depth;
            } else if (c == '}') {
                if (--depth == 0) {
                    break;
                }
            } else if (c == '\\' && i + 1 < data_.size()) {
                const char d = data_[i + 1];
                if ((d >= 'a' && d <= 'z') || (d >= 'A' && d <= 'Z')) {
                    size_t end = i + 1;
                    while (end < data_.size() &&
                           ((data_[end] >= 'a' && data_[end] <= 'z') ||
                            (data_[end] >= 'A' && data_[end] <= 'Z') ||
                            (data_[end] >= '0' && data_[end] <= '9') || data_[end] == '-')) {
                        ++end;
                    }
                    if (data_.substr(i, end - i) == "\\l") {
                        instruction_ += "\\l ";
                    }
                    i = end < data_.size() && data_[end] == ' ' ? end : end - 1;
                } else if (d == '\'' && i + 3 < data_.size()) {
                    instruction_ += static_cast<char>(
                        std::strtol(std::string(data_.substr(i + 2, 2)).c_str(), nullptr, 16));
                    i += 3;
                } else {
                    instruction_ += d == '*' ? "" : std::string(1, d);
                    ++i;
                }
            } else if (c != '\r' && c != '\n') {
                instruction_ += c;
            }
        }
        at_ = i;
        s_.skip = true;
        s_.place = Place::instruction;
    }

    // "3." before an item of a list, for programs that know no lists; it is better than our own counting
    void read_shown_number() {
        std::string text;
        for (size_t i = at_; i < data_.size() && data_[i] != '}' && data_[i] != '{'; ++i) {
            if (data_[i] != '\\') {
                text += data_[i];
                continue;
            }
            while (i + 1 < data_.size() &&
                   (data_[i + 1] == '-' || std::isalnum(static_cast<unsigned char>(data_[i + 1])) != 0)) {
                ++i;
            }
            i += i + 1 < data_.size() && data_[i + 1] == ' ' ? 1 : 0;
        }
        text = str::trim(text, " .)\r\n");
        if (str::is_digits(text) && text.size() < 5) {
            look_.shown = static_cast<int>(str::to_int(text));
        }
    }

    int number(const std::string& list, int start) {
        const int counted = builder_.count(list, look_.level, start);
        return look_.shown.value_or(counted);
    }

    // ---------------------------------------------------------------- paragraphs
    void end_paragraph(bool new_page = false) {
        flush();
        const Spans line = std::move(spans_);
        spans_.clear();
        if (look_.table) {
            builder_.in_cell(line, look_.align);
            return;
        }
        const auto found = styles_.find(look_.style);
        const Style style = found == styles_.end() ? Style() : found->second;
        const int level = style.level > 0 ? style.level : look_.outline < kNoOutline ? look_.outline + 1 : 0;
        const std::string plain = markup::plain(line);
        const auto list = lists_.find(look_.list);
        const auto levels = list == lists_.end() ? levels_.end() : levels_.find(list->second);
        if (str::is_blank(plain)) {
            builder_.end_table();
            if (look_.ruled) {
                builder_.add(Block::of_kind(Block::rule));
            } else if (levels != levels_.end() && !levels->second.empty()) {  // it has a number too
                number(std::to_string(look_.list), levels->second[0].start);
            }
        } else if (level > 0) {
            builder_.heading(level, line);
        } else if (style.name == "code" || style.name == "html preformatted" || style.name == "macro") {
            builder_.code(plain);
        } else if (str::contains(style.name, "quote")) {
            builder_.quote(line);
        } else if (levels != levels_.end() && !levels->second.empty()) {
            const Level& how =
                levels->second[std::min(static_cast<size_t>(look_.level), levels->second.size() - 1)];
            builder_.item(look_.level,
                          is_bullet(how.kind) ? std::nullopt
                                              : std::optional(number(std::to_string(look_.list), how.start)),
                          line);
        } else if (look_.numbered) {
            builder_.item(look_.level, *look_.numbered ? std::optional(number("pn", 1)) : std::nullopt, line);
        } else {
            builder_.paragraph(line, look_.align, look_.left);
        }
        look_.shown.reset();
        if (new_page) {
            builder_.page();
        }
    }

    void read_sign(char c) {
        if (skip_ > 0 && c != '*') {
            --skip_;
        } else if (c == '*') {
            size_t i = at_;
            while (i < data_.size() && (data_[i] == ' ' || data_[i] == '\r' || data_[i] == '\n')) {
                ++i;
            }
            size_t end = i + 1;
            while (end < data_.size() && data_[end] >= 'a' && data_[end] <= 'z') {
                ++end;
            }
            const std::string_view word =
                i < data_.size() && data_[i] == '\\' ? data_.substr(i + 1, end - i - 1) : ByteView();
            s_.skip = s_.skip || !kExtensions.contains(word);
            if (word == "ud") {  // the same once more, in Unicode
                title_.clear();
            }
        } else if (c == '\\' || c == '{' || c == '}') {
            add_raw(ByteView(&c, 1));
        } else if (c == '~' || c == '_') {
            flush();
            if (!in_table_of_file()) {
                put(c == '~' ? "\u00A0" : "\u2011");
            }
        } else if ((c == '\r' || c == '\n') && !s_.skip && !in_table_of_file()) {
            end_line(false);
        }
    }

    void end_line(bool new_page) {
        if (!open_notes_.empty()) {
            flush();
            spans_.push_back({"\n", {}, ""});
        } else {
            end_paragraph(new_page);
        }
    }

    // ---------------------------------------------------------------- words
    void read_word(const std::string& w, std::optional<int> v) {
        if (w == "bin") {
            at_ = std::min(data_.size(), at_ + static_cast<size_t>(std::max(0, v.value_or(0))));
        } else if (w == "uc") {
            s_.uc = std::max(0, v.value_or(0));
        } else if (w == "u") {
            read_letter(v.value_or(0));
        } else if (skip_ > 0) {
            --skip_;
        } else if (w == "fonttbl") {
            s_.place = Place::fonts;
        } else if (w == "stylesheet") {
            s_.place = Place::styles;
        } else if (w == "listtable") {
            s_.place = Place::lists;
        } else if (w == "listoverridetable") {
            s_.place = Place::overrides;
        } else if (w == "title") {
            s_.place = Place::title;
            s_.skip = false;
        } else if (s_.place == Place::fonts) {
            word_of_fonts(w, v);
        } else if (s_.place == Place::styles) {
            word_of_styles(w, v);
        } else if (s_.place == Place::lists) {
            word_of_lists(w, v);
        } else if (s_.place == Place::overrides) {
            if (w == "listid") {
                now_list_ = v.value_or(0);
            } else if (w == "ls") {
                lists_[v.value_or(0)] = now_list_;
            }
        } else if (s_.skip) {
            if (w == "pict") {
                lost_.insert(_s("pictures"));
            }
        } else if (!word_of_groups(w) && !word_of_letters(w, v)) {
            word_of_paragraphs(w, v);
        }
    }

    void word_of_fonts(const std::string& w, std::optional<int> v) {
        if (w == "f") {
            now_font_ = v.value_or(0);
        } else if (w == "fcharset") {
            font_.charset = v.value_or(-1);
        } else if (w == "fmodern") {
            font_.is_fixed = true;
        } else if (w == "falt" || w == "panose" || w == "fontemb") {
            s_.skip = true;
            s_.place = Place::text;
        }
    }

    void word_of_styles(const std::string& w, std::optional<int> v) {
        if (w == "s") {
            now_style_ = v.value_or(0);
            style_is_paragraph_ = true;
        } else if (w == "cs" || w == "ts" || w == "ds") {
            style_is_paragraph_ = false;
        } else if (w == "outlinelevel") {
            style_outline_ = v.value_or(kNoOutline);
        }
    }

    void word_of_lists(const std::string& w, std::optional<int> v) {
        if (w == "list") {
            now_levels_.clear();
        } else if (w == "listlevel") {
            now_levels_.emplace_back();
        } else if ((w == "levelnfc" || w == "levelnfcn") && !now_levels_.empty()) {
            now_levels_.back().kind = v.value_or(0);
        } else if (w == "levelstartat" && !now_levels_.empty()) {
            now_levels_.back().start = v.value_or(1);
        } else if (w == "listid") {
            levels_[v.value_or(0)] = std::move(now_levels_);
            now_levels_.clear();
        }
    }

    bool word_of_groups(const std::string& w) {
        if (w == "fldinst") {
            read_instruction();
        } else if (w == "field") {
            flush();
            s_.place = Place::field;
            fields_.emplace_back();
        } else if (w == "footnote") {
            flush();
            const size_t number = notes_.size();
            notes_.emplace_back();
            spans_.push_back({"[" + std::to_string(number + 1) + "]", {}, ""});
            open_notes_.push_back({std::move(spans_), look_, number});
            spans_.clear();
            s_.marks = {};
            s_.place = Place::note;
        } else if (kSkipped.contains(w)) {
            if (w == "pntext" || w == "listtext") {
                read_shown_number();
            } else if (w == "pict" || w == "object") {
                lost_.insert(_s("pictures"));
            } else if (w.starts_with("header") || w.starts_with("footer")) {
                lost_.insert(_s("headers and footers"));
            } else if (w == "annotation") {
                lost_.insert(_s("comments"));
            }
            s_.skip = true;
        } else {
            return false;
        }
        return true;
    }

    bool word_of_letters(const std::string& w, std::optional<int> v) {
        const bool on = v.value_or(1) != 0;
        if (const auto letter = kLetters.find(w); letter != kLetters.end()) {
            flush();
            put(letter->second);
            return true;
        }
        if (w == "ansicpg") {
            page_ = v.value_or(0) != 0 ? codepages::of_number(*v) : page_;
            return true;
        }
        if (w == "mac" || w == "pc" || w == "pca") {
            page_ = w == "mac" ? "mac_roman" : w == "pc" ? "cp437" : "cp850";
            return true;
        }
        static const std::set<std::string, std::less<>> kLooks = {
            "b",   "i",     "ul", "strike", "striked", "ulnone",  "uld", "uldb",
            "ulw", "plain", "f",  "v",      "deleted", "revised", "deff"};
        if (!kLooks.contains(w)) {
            return false;
        }
        flush();
        if (w == "b") {
            s_.marks.bold = on;
        } else if (w == "i") {
            s_.marks.italic = on;
        } else if (w == "strike" || w == "striked") {
            s_.marks.strike = on;
        } else if (w == "plain") {
            s_.marks = {};
            s_.hidden = false;
            s_.font = usual_font_;
        } else if (w == "f") {
            s_.font = v.value_or(0);
        } else if (w == "deff") {
            usual_font_ = s_.font = v.value_or(0);
        } else if (w == "v") {
            s_.hidden = on;
        } else if (w == "deleted" || w == "revised") {
            s_.hidden = w == "deleted" ? on : s_.hidden;
            lost_.insert(_s("marks of changes"));
        } else {
            s_.marks.underline = on && w != "ulnone";
        }
        return true;
    }

    void word_of_paragraphs(const std::string& w, std::optional<int> v) {
        if (w == "par" || w == "sect" || w == "page") {
            end_line(w != "par");
        } else if (w == "cell") {
            look_.table = true;
            end_paragraph();
            builder_.end_cell();
        } else if (w == "nestcell") {
            flush();
            spans_.push_back({"\n", {}, ""});
        } else if (w == "row") {
            flush();
            spans_.clear();
            builder_.end_row();
        } else if (w == "pard") {
            look_ = {};
        } else if (w == "intbl") {
            look_.table = true;
        } else if (w == "ql" || w == "qj" || w == "qc" || w == "qr") {
            look_.align = w == "qc" ? Align::center : w == "qr" ? Align::right : Align::left;
        } else if (w == "s") {
            look_.style = v.value_or(0);
        } else if (w == "outlinelevel") {
            look_.outline = v.value_or(kNoOutline);
        } else if (w == "li") {
            look_.left = v.value_or(0);
        } else if (w == "ls") {
            look_.list = v.value_or(0);
        } else if (w == "ilvl") {
            look_.level = std::clamp(v.value_or(0), 0, 8);
        } else if (w == "pnlvlblt") {
            look_.numbered = false;
        } else if (w == "pnlvlbody" || w == "pndec") {
            look_.numbered = look_.numbered.value_or(true);
        } else if (w == "brdrb") {
            look_.ruled = true;
        } else if (w == "pagebb") {
            builder_.page();
        }
    }

    ByteView data_;
    size_t at_ = 0;
    State s_;
    std::vector<State> stack_;
    Look look_;
    Builder builder_;
    Spans spans_;
    Bytes raw_;          // in an old code page, waiting to be decoded
    int skip_ = 0;       // so many bytes stand for a letter that is read already
    char32_t half_ = 0;  // the first half of a letter outside of the main plane
    std::string page_ = "cp1252";
    std::string title_;
    std::set<std::string> lost_;

    std::map<int, Font> fonts_;
    std::map<int, Style> styles_;
    std::map<int, std::vector<Level>> levels_;
    std::map<int, int> lists_;  // number in the text: number in the table
    int usual_font_ = -1;

    Bytes name_;  // what is being read in the tables
    int now_font_ = -1, now_style_ = 0, now_list_ = 0, style_outline_ = kNoOutline;
    Font font_;
    bool style_is_paragraph_ = true;
    std::vector<Level> now_levels_;

    std::vector<std::string> fields_;  // links of the open fields, or empty
    Bytes instruction_;
    std::vector<Note> open_notes_;
    std::vector<Spans> notes_;
};

// ==================================================================== writing
std::string escaped(std::string_view text) {
    std::string out;
    for (const char32_t c : wide(text)) {
        if (c == U'\\' || c == U'{' || c == U'}') {
            out += '\\';
            out += static_cast<char>(c);
        } else if (c == U'\n') {
            out += "\\line ";
        } else if (c == U'\t') {
            out += "\\tab ";
        } else if (c == 0xA0) {
            out += "\\~";
        } else if (c >= 32 && c < 127) {
            out += static_cast<char>(c);
        } else if (c > 0xFFFF) {
            out += str::format("\\u%d?\\u%d?", static_cast<int16_t>(0xD800 + ((c - 0x10000) >> 10)),
                               static_cast<int16_t>(0xDC00 + ((c - 0x10000) & 0x3FF)));
        } else if (c >= 127) {
            out += str::format("\\u%d?", static_cast<int16_t>(c));
        }
    }
    return out;
}

std::string runs(const Spans& spans, bool bold = false) {
    std::string out;
    for (const Span& s : spans) {
        std::string look = s.marks.bold || bold ? "\\b" : "";
        look += s.marks.code ? "\\f1" : "";
        look += s.marks.italic ? "\\i" : "";
        look += s.marks.strike ? "\\strike" : "";
        look += s.marks.underline ? "\\ul" : "";
        std::string run = look.empty() ? escaped(s.text) : "{" + look + " " + escaped(s.text) + "}";
        if (!s.link.empty()) {
            const std::string address = escaped(str::replace(s.link, "\"", "%22"));
            run = "{\\field{\\*\\fldinst{HYPERLINK \"" + address + "\"}}{\\fldrslt{\\cf1\\ul " + run + "}}}";
        }
        out += run;
    }
    return out;
}

const char* side(Align align) {
    return align == Align::center ? "\\qc" : align == Align::right ? "\\qr" : "";
}

std::string table(const Block& b) {
    constexpr int kWidth = 9600;
    const std::vector<int> widths = markup::column_widths(b);
    int all = 0;
    for (const int w : widths) {
        all += w;
    }
    std::string places;
    int right = 0;
    for (const int w : widths) {
        right += w;
        for (const char edge : {'t', 'l', 'b', 'r'}) {
            places += str::format("\\clbrdr%c\\brdrs\\brdrw10", edge);
        }
        places += str::format("\\cellx%d", right * kWidth / all);
    }
    std::string out;
    bool heading = true;
    for (const auto& row : b.rows) {
        out += std::string("\\trowd\\trgaph108") + (heading ? "\\trhdr" : "") + places;
        for (size_t i = 0; i < row.size(); ++i) {
            out += std::string("\\pard\\intbl") + side(b.columns[i]) + " " + runs(row[i], heading) + "\\cell";
        }
        out += "\\row\n";
        heading = false;
    }
    return out + "\\pard\\par\n";
}

}  // namespace

Document read_rtf(ByteView data) {
    return Reader(data).run();
}

Bytes to_rtf(const Blocks& blocks, const std::string& title) {
    static constexpr int kSizes[] = {36, 30, 26, 24, 24, 24};
    std::string out =
        "{\\rtf1\\ansi\\ansicpg1252\\uc1\\deff0{\\fonttbl{\\f0\\fswiss\\fcharset0 "
        "Calibri;}{\\f1\\fmodern\\fcharset0 Courier New;}}"
        "{\\colortbl;\\red31\\green79\\blue191;}{\\stylesheet{\\s0 Normal;}{\\s10 Quote;}{\\s11 Code;}";
    for (int i = 1; i <= 6; ++i) {
        out += str::format("{\\s%d\\outlinelevel%d\\b\\fs%d heading %d;}", i, i - 1, kSizes[i - 1], i);
    }
    out += "}" + (title.empty() ? "" : "{\\info{\\title " + escaped(title) + "}}") +
           "\\paperw11906\\paperh16838\\margl1134\\margr1134\\margt1134\\margb1134\\fs22\n";
    for (const Block& b : blocks) {
        switch (b.kind) {
            case Block::heading: {
                const int level = std::clamp(b.level, 1, 6);
                out += str::format("\\pard\\s%d\\outlinelevel%d\\keepn\\sb240\\sa80{\\b\\fs%d ", level,
                                   level - 1, kSizes[level - 1]) +
                       runs(b.spans) + "}\\par\n";
                break;
            }
            case Block::paragraph:
                out += "\\pard" + (b.indent > 0 ? "\\li" + std::to_string(b.indent * 120) : side(b.align)) +
                       "\\sa120 " + runs(b.spans) + "\\par\n";
                break;
            case Block::item:
                out += b.number
                           ? str::format(
                                 "\\pard{\\pntext %d.\\tab}{\\*\\pn\\pnlvlbody\\pndec\\pnstart%d{\\pntxta.}}",
                                 *b.number, *b.number)
                           : "\\pard{\\pntext \\bullet\\tab}{\\*\\pn\\pnlvlblt\\pnf0{\\pntxtb\\bullet}}";
                out += str::format("\\ilvl%d\\li%d\\fi-360 ", b.level, 360 * (b.level + 1)) + runs(b.spans) +
                       "\\par\n";
                break;
            case Block::quote:
                out += "\\pard\\s10\\li720\\sa120 " + runs(b.spans) + "\\par\n";
                break;
            case Block::code:
                out += "\\pard\\s11\\sa120{\\f1\\fs20 " + escaped(str::join(b.lines, "\n")) + "}\\par\n";
                break;
            case Block::rule:
                out += "\\pard\\brdrb\\brdrs\\brdrw10\\brsp20\\par\\pard\n";
                break;
            case Block::page:
                out += "\\page\n";
                break;
            case Block::table:
                out += table(b);
                break;
        }
    }
    return out + "}";
}

}  // namespace dornix::documents
