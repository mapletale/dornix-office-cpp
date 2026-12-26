#include "pdf_fonts.h"

#include <algorithm>
#include <cstdlib>

#include "binary.h"
#include "builder.h"
#include "codepages.h"
#include "html_text.h"
#include "str.h"
#include "unicode.h"

namespace dornix::pdf {
namespace {

constexpr unsigned kMostRange = 0x10000;

unsigned code_of(ByteView bytes) {
    unsigned out = 0;
    for (const char c : bytes) {
        out = out << 8U | static_cast<unsigned char>(c);
    }
    return out;
}

// "Eacute", "afii10017", "uni0416", "a.sc"
std::string letter_by_name(std::string name) {
    static const std::map<std::string, const char*, std::less<>> kNames = {{"space", " "},
                                                                           {"exclam", "!"},
                                                                           {"quotedbl", "\""},
                                                                           {"numbersign", "#"},
                                                                           {"dollar", "$"},
                                                                           {"percent", "%"},
                                                                           {"ampersand", "&"},
                                                                           {"quotesingle", "'"},
                                                                           {"parenleft", "("},
                                                                           {"parenright", ")"},
                                                                           {"asterisk", "*"},
                                                                           {"plus", "+"},
                                                                           {"comma", ","},
                                                                           {"hyphen", "-"},
                                                                           {"period", "."},
                                                                           {"slash", "/"},
                                                                           {"zero", "0"},
                                                                           {"one", "1"},
                                                                           {"two", "2"},
                                                                           {"three", "3"},
                                                                           {"four", "4"},
                                                                           {"five", "5"},
                                                                           {"six", "6"},
                                                                           {"seven", "7"},
                                                                           {"eight", "8"},
                                                                           {"nine", "9"},
                                                                           {"colon", ":"},
                                                                           {"semicolon", ";"},
                                                                           {"less", "<"},
                                                                           {"equal", "="},
                                                                           {"greater", ">"},
                                                                           {"question", "?"},
                                                                           {"at", "@"},
                                                                           {"bracketleft", "["},
                                                                           {"backslash", "\\"},
                                                                           {"bracketright", "]"},
                                                                           {"asciicircum", "^"},
                                                                           {"underscore", "_"},
                                                                           {"grave", "`"},
                                                                           {"braceleft", "{"},
                                                                           {"bar", "|"},
                                                                           {"braceright", "}"},
                                                                           {"asciitilde", "~"},
                                                                           {"quoteleft", "‘"},
                                                                           {"quoteright", "’"},
                                                                           {"quotesinglbase", "‚"},
                                                                           {"quotedblleft", "“"},
                                                                           {"quotedblright", "”"},
                                                                           {"quotedblbase", "„"},
                                                                           {"guillemotleft", "«"},
                                                                           {"guillemotright", "»"},
                                                                           {"guilsinglleft", "‹"},
                                                                           {"guilsinglright", "›"},
                                                                           {"endash", "–"},
                                                                           {"emdash", "—"},
                                                                           {"bullet", "•"},
                                                                           {"ellipsis", "…"},
                                                                           {"fi", "fi"},
                                                                           {"fl", "fl"},
                                                                           {"ff", "ff"},
                                                                           {"ffi", "ffi"},
                                                                           {"ffl", "ffl"},
                                                                           {"dagger", "†"},
                                                                           {"daggerdbl", "‡"},
                                                                           {"section", "§"},
                                                                           {"paragraph", "¶"},
                                                                           {"degree", "°"},
                                                                           {"minus", "−"},
                                                                           {"multiply", "×"},
                                                                           {"divide", "÷"},
                                                                           {"plusminus", "±"},
                                                                           {"Euro", "€"},
                                                                           {"sterling", "£"},
                                                                           {"yen", "¥"},
                                                                           {"cent", "¢"},
                                                                           {"currency", "¤"},
                                                                           {"copyright", "©"},
                                                                           {"registered", "®"},
                                                                           {"trademark", "™"},
                                                                           {"germandbls", "ß"},
                                                                           {"dotlessi", "ı"},
                                                                           {"Lslash", "Ł"},
                                                                           {"lslash", "ł"},
                                                                           {"Dcroat", "Đ"},
                                                                           {"dcroat", "đ"},
                                                                           {"nbspace", " "},
                                                                           {"nonbreakingspace", " "},
                                                                           {"sfthyphen", ""},
                                                                           {"softhyphen", ""},
                                                                           {"exclamdown", "¡"},
                                                                           {"questiondown", "¿"},
                                                                           {"periodcentered", "·"},
                                                                           {"middot", "·"},
                                                                           {"onehalf", "½"},
                                                                           {"onequarter", "¼"},
                                                                           {"threequarters", "¾"},
                                                                           {"onesuperior", "¹"},
                                                                           {"twosuperior", "²"},
                                                                           {"threesuperior", "³"},
                                                                           {"ordfeminine", "ª"},
                                                                           {"ordmasculine", "º"},
                                                                           {"acute", "´"},
                                                                           {"dieresis", "¨"},
                                                                           {"cedilla", "¸"},
                                                                           {"macron", "¯"},
                                                                           {"circumflex", "ˆ"},
                                                                           {"tilde", "˜"},
                                                                           {"caron", "ˇ"},
                                                                           {"breve", "˘"},
                                                                           {"ring", "˚"},
                                                                           {"ogonek", "˛"},
                                                                           {"brokenbar", "¦"},
                                                                           {"logicalnot", "¬"},
                                                                           {"mu", "µ"},
                                                                           {"florin", "ƒ"},
                                                                           {"fraction", "⁄"},
                                                                           {"perthousand", "‰"},
                                                                           {"infinity", "∞"},
                                                                           {"notequal", "≠"},
                                                                           {"lessequal", "≤"},
                                                                           {"greaterequal", "≥"},
                                                                           {"summation", "∑"},
                                                                           {"product", "∏"},
                                                                           {"radical", "√"},
                                                                           {"integral", "∫"},
                                                                           {"partialdiff", "∂"},
                                                                           {"approxequal", "≈"},
                                                                           {"lozenge", "◊"},
                                                                           {"arrowright", "→"},
                                                                           {"arrowleft", "←"},
                                                                           {"arrowup", "↑"},
                                                                           {"arrowdown", "↓"},
                                                                           {"afii61352", "№"},
                                                                           {"afii10023", "Ё"},
                                                                           {"afii10071", "ё"},
                                                                           {"afii10050", "Ґ"},
                                                                           {"afii10098", "ґ"},
                                                                           {"afii10053", "Є"},
                                                                           {"afii10101", "є"},
                                                                           {"afii10055", "І"},
                                                                           {"afii10103", "і"},
                                                                           {"afii10056", "Ї"},
                                                                           {"afii10104", "ї"},
                                                                           {"afii10062", "Ў"},
                                                                           {"afii10110", "ў"},
                                                                           {"Scaron", "Š"},
                                                                           {"scaron", "š"},
                                                                           {"Zcaron", "Ž"},
                                                                           {"zcaron", "ž"},
                                                                           {"OE", "Œ"},
                                                                           {"oe", "œ"}};
    if (const size_t dot = name.find('.'); dot > 0) {
        name = name.substr(0, dot);
    }
    if (const auto found = kNames.find(name); found != kNames.end()) {
        return found->second;
    }
    if (name.size() == 1) {
        return name;
    }
    const auto from_hex = [](const std::string& s) -> std::string {
        if (s.size() < 4 || s.size() > 6 || s.find_first_not_of("0123456789ABCDEFabcdef") != s.npos) {
            return "";
        }
        const auto code = static_cast<char32_t>(std::strtol(s.c_str(), nullptr, 16));
        return code >= 32 && (code < 0xD800 || code > 0xDFFF) && code < 0x110000 ? narrow(Text(1, code)) : "";
    };
    if (name.starts_with("uni") && !from_hex(name.substr(3, 4)).empty()) {
        return from_hex(name.substr(3, 4));
    }
    if (name.starts_with("u") && !from_hex(name.substr(1)).empty()) {
        return from_hex(name.substr(1));
    }
    if (name.starts_with("afii100")) {  // the Russian alphabet
        const int n = static_cast<int>(str::to_int(name.substr(4)));
        const auto cyrillic = [](int code) { return narrow(Text(1, static_cast<char32_t>(code))); };
        if (n >= 10017 && n <= 10049) {
            return cyrillic(0x410 + n - 10017 - (n > 10023 ? 1 : 0));
        }
        if (n >= 10065 && n <= 10097) {
            return cyrillic(0x430 + n - 10065 - (n > 10071 ? 1 : 0));
        }
    }
    const std::string sign = "&" + name + ";";  // HTML knows "eacute" and "alpha" under the same names
    const std::string known = narrow(html::unescape(wide(sign)));
    return known == sign ? "" : known;
}

// Ligatures as ordinary letters
std::string plain_letters(const std::string& s) {
    static constexpr const char* kLigatures[] = {"ff", "fi", "fl", "ffi", "ffl", "st", "st"};
    if (s.find("\xEF\xAC") == s.npos) {
        return s;
    }
    std::string out;
    for (const char32_t c : wide(s)) {
        if (c >= 0xFB00 && c <= 0xFB06) {
            out += kLigatures[c - 0xFB00];
        } else {
            unicode::append_utf8(out, c);
        }
    }
    return out;
}

}  // namespace

Font::Font(const File& file, const Object& font) : file_(file) {
    std::string name = file.get(font, "BaseFont").text;
    is_composite_ = file.get(font, "Subtype").is_name("Type0");
    const std::string low = str::lower(name);
    bold = str::contains(low, "bold") || str::contains(low, "black") || str::contains(low, "heavy") ||
           str::contains(low, "demi");
    italic = str::contains(low, "italic") || str::contains(low, "oblique");
    name = name.size() > 7 && name[6] == '+' ? name.substr(7) : name;
    fixed = documents::is_fixed_font(name);
    is_composite_ ? read_composite(font) : read_simple(font);
    if (const Object& map = file.get(font, "ToUnicode"); map.is(Object::stream)) {
        read_unicode(file.content(map));
    }
}

void Font::read_simple(const Object& font) {
    const Object& encoding = file_.get(font, "Encoding");
    const std::string base =
        encoding.is(Object::name) ? encoding.text : file_.get(encoding, "BaseEncoding").text;
    const std::string name = str::lower(file_.get(font, "BaseFont").text);
    const bool pictures = base.empty() && (str::contains(name, "symbol") || str::contains(name, "dingbat"));
    names_.resize(256);
    for (int i = 0; i < 256; ++i) {
        const char c = static_cast<char>(i);
        names_[static_cast<size_t>(i)] =
            pictures ? documents::symbol(static_cast<char32_t>(i),
                                         str::contains(name, "symbol") ? "symbol" : "dingbats")
            : i < 32
                ? ""
                : codepages::decode(ByteView(&c, 1), base == "MacRomanEncoding" ? "mac_roman" : "cp1252");
    }
    if (encoding.dict) {
        int code = 0;
        for (const Object& item : file_.get(encoding, "Differences").items) {
            const Object& o = file_.follow(item);
            if (o.is(Object::number)) {
                code = o.integer();
            } else if (o.is(Object::name) && code >= 0 && code < 256) {
                const std::string letter = letter_by_name(o.text);
                if (!letter.empty() || o.text == ".notdef") {
                    names_[static_cast<size_t>(code)] = letter;
                }
                ++code;
            }
        }
    }
    const bool own_units = file_.get(font, "Subtype").is_name("Type3");
    const Object& matrix = file_.get(font, "FontMatrix");
    const double unit =
        own_units && matrix.items.size() == 6 ? std::abs(file_.follow(matrix.items[0]).value) : 0.001;
    unsigned code = static_cast<unsigned>(std::max(0, file_.get(font, "FirstChar").integer()));
    for (const Object& w : file_.get(font, "Widths").items) {
        widths_[code++] = file_.follow(w).value * unit;
    }
    const Object& missing = file_.get(file_.get(font, "FontDescriptor"), "MissingWidth");
    usual_width_ = fixed ? 0.6 : missing.value > 0 ? missing.value * unit : 0.5;
}

void Font::read_composite(const Object& font) {
    const Object& all = file_.get(font, "DescendantFonts");
    const Object& child = all.items.empty() ? all : file_.follow(all.items[0]);
    const Object& usual = file_.get(child, "DW");
    usual_width_ = usual.is(Object::number) ? usual.value * 0.001 : 1;
    const std::vector<Object>& w = file_.get(child, "W").items;
    for (size_t i = 0; i + 1 < w.size();) {
        const Object &first = file_.follow(w[i]), &second = file_.follow(w[i + 1]);
        auto code = static_cast<unsigned>(std::max(0, first.integer()));
        if (second.is(Object::array)) {
            for (const Object& one : second.items) {
                widths_[code++] = file_.follow(one).value * 0.001;
            }
            i += 2;
        } else {
            const auto last =
                std::min(static_cast<unsigned>(std::max(0, second.integer())), code + kMostRange);
            const double width = i + 2 < w.size() ? file_.follow(w[i + 2]).value * 0.001 : 1;
            for (; code <= last; ++code) {
                widths_[code] = width;
            }
            i += 3;
        }
    }
    bytes_ = 2;
    const Object& encoding = file_.get(font, "Encoding");
    const std::string& name = encoding.text;
    if (encoding.is(Object::name) && !name.starts_with("Identity")) {
        const auto has = [&](std::string_view s) { return name.find(s) != name.npos; };
        page_ = has("UCS2") || has("UTF16")                  ? "utf-16be"
                : has("RKSJ")                                ? "cp932"
                : has("GBK") || has("GB-EUC") || has("GBpc") ? "gb18030"
                : has("KSC")                                 ? "cp949"
                : has("B5") || has("HKscs")                  ? "cp950"
                                                             : "";
    }
}

// The table of Unicode letters: "<01> <0416>", "<01> <05> <0410>"
void Font::read_unicode(ByteView map) {
    Lexer lexer(map);
    std::vector<Object> before;
    const auto text = [](const Bytes& bytes) { return plain_letters(codepages::from_utf16(bytes, true)); };
    for (Object o = lexer.next(); !(o.is(Object::word) && o.text.empty()); o = lexer.next()) {
        if (!o.is(Object::word)) {
            before.push_back(std::move(o));
            continue;
        }
        if (o.text == "endcodespacerange" && !before.empty() && is_composite_ && page_.empty()) {
            bytes_ = std::clamp(before.back().text.size(), size_t{1}, size_t{4});
        } else if (o.text == "endbfchar") {
            for (size_t i = 0; i + 1 < before.size(); i += 2) {
                unicode_[code_of(before[i].text)] = before[i + 1].is(Object::name)
                                                        ? letter_by_name(before[i + 1].text)
                                                        : text(before[i + 1].text);
            }
        } else if (o.text == "endbfrange") {
            for (size_t i = 0; i + 2 < before.size(); i += 3) {
                const unsigned first = code_of(before[i].text),
                               last = std::min(code_of(before[i + 1].text), first + kMostRange);
                Bytes letter = before[i + 2].text;
                for (unsigned code = first; code <= last; ++code) {
                    if (before[i + 2].is(Object::array)) {
                        if (code - first < before[i + 2].items.size()) {
                            unicode_[code] = text(before[i + 2].items[code - first].text);
                        }
                        continue;
                    }
                    unicode_[code] = text(letter);
                    for (size_t k = letter.size(); k-- > 0;) {  // the next one
                        letter[k] = static_cast<char>(letter[k] + 1);
                        if (letter[k] != 0) {
                            break;
                        }
                    }
                }
            }
        }
        before.clear();
    }
}

std::vector<Font::Letter> Font::read(ByteView s) const {
    std::vector<Letter> out;
    if (!page_.empty() && unicode_.empty()) {
        for (const char32_t c : wide(codepages::decode(s, page_))) {
            out.push_back({narrow(Text(1, c)), c < 128 ? 0.5 : 1.0, false});
        }
        return out;
    }
    for (size_t i = 0; i < s.size(); i += bytes_) {
        const unsigned code = code_of(s.substr(i, bytes_));
        const auto known = unicode_.find(code);
        const auto width = widths_.find(code);
        Letter letter{"", width == widths_.end() ? usual_width_ : width->second, bytes_ == 1 && code == 32};
        if (known != unicode_.end()) {
            letter.text = known->second;
        } else if (!is_composite_) {
            letter.text = names_[code & 0xFFU];
        }
        out.push_back(std::move(letter));
    }
    return out;
}

}  // namespace dornix::pdf
