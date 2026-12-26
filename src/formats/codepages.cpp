#include "codepages.h"

#include <algorithm>
#include <map>

#include "embedded.h"
#include "encodings.h"
#include "gzip.h"
#include "str.h"
#include "unicode.h"

namespace dornix::codepages {
namespace {

struct Page {
    int bytes = 1;
    std::u16string letters;
};
constexpr size_t kTrails = 0xFF - 0x40;

// The file holds "name bytes count\n" and so many characters as UTF-16, for every page: the upper
// half of a page, and then the pairs of bytes from 81 40 to FE FE.
const std::map<std::string, Page>& pages() {
    static const std::map<std::string, Page> all = [] {
        std::map<std::string, Page> out;
        for (const embedded::File& file : embedded::files()) {
            if (file.name != "codepages.gz") {
                continue;
            }
            const Bytes data = gzip::unpack(file.data).value_or("");
            for (size_t at = 0; at < data.size();) {
                const size_t line = data.find('\n', at);
                const auto head = str::words(data.substr(at, line - at));
                Page page{static_cast<int>(str::to_int(head.at(1))), {}};
                const auto count = static_cast<size_t>(str::to_int(head.at(2)));
                at = line + 1;
                for (size_t i = 0; i < count; ++i, at += 2) {
                    page.letters += static_cast<char16_t>(static_cast<unsigned char>(data[at]) |
                                                          static_cast<unsigned char>(data[at + 1]) << 8);
                }
                out.emplace(head[0], std::move(page));
            }
        }
        return out;
    }();
    return all;
}

std::string usual_name(const std::string& given) {
    std::string s = str::lower(given);
    std::erase_if(s, [](char c) { return c == '-' || c == '_' || c == ' '; });
    static const std::map<std::string, std::string> kOther = {{"shiftjis", "cp932"},
                                                              {"sjis", "cp932"},
                                                              {"windows31j", "cp932"},
                                                              {"xsjis", "cp932"},
                                                              {"gb2312", "gb18030"},
                                                              {"gbk", "gb18030"},
                                                              {"cp936", "gb18030"},
                                                              {"gb18030", "gb18030"},
                                                              {"euckr", "cp949"},
                                                              {"ksc56011987", "cp949"},
                                                              {"ksc5601", "cp949"},
                                                              {"big5", "cp950"},
                                                              {"big5hkscs", "cp950"},
                                                              {"macintosh", "mac_roman"},
                                                              {"mac", "mac_roman"},
                                                              {"macroman", "mac_roman"},
                                                              {"xmacroman", "mac_roman"},
                                                              {"maccyrillic", "mac_cyrillic"},
                                                              {"xmaccyrillic", "mac_cyrillic"},
                                                              {"xmacce", "mac_latin2"},
                                                              {"maclatin2", "mac_latin2"},
                                                              {"macgreek", "mac_greek"},
                                                              {"macturkish", "mac_turkish"},
                                                              {"koi8r", "koi8_r"},
                                                              {"koi8u", "koi8_u"},
                                                              {"iso88591", "cp1252"},
                                                              {"latin1", "cp1252"},
                                                              {"ansi", "cp1252"},
                                                              {"usascii", "utf-8"},
                                                              {"ascii", "utf-8"},
                                                              {"utf8", "utf-8"},
                                                              {"tis620", "cp874"},
                                                              {"utf16", "utf-16"},
                                                              {"utf16le", "utf-16"},
                                                              {"unicode", "utf-16"},
                                                              {"utf16be", "utf-16be"}};
    if (const auto found = kOther.find(s); found != kOther.end()) {
        return found->second;
    }
    if (s.starts_with("windows")) {
        return "cp" + s.substr(7);
    }
    if (s.starts_with("ibm")) {
        return "cp" + s.substr(3);
    }
    if (s.starts_with("iso8859")) {
        return "iso8859_" + s.substr(7);
    }
    return s;
}

}  // namespace

bool known(const std::string& name) {
    const std::string s = usual_name(name);
    return s.starts_with("utf-") || pages().contains(s);
}

std::string decode(ByteView data, const std::string& given) {
    const std::string name = usual_name(given);
    if (name == "utf-16" || name == "utf-16be") {
        const bool mark = data.starts_with("\xFF\xFE") || data.starts_with("\xFE\xFF");
        return from_utf16(data.substr(mark ? 2 : 0), mark ? data[0] == '\xFE' : name == "utf-16be");
    }
    if (name == "utf-8") {
        if (unicode::is_utf8(data)) {
            return std::string(data);
        }
        Text t = unicode::from_utf8(data);
        std::replace_if(t.begin(), t.end(), [](char32_t c) { return c >= 0xD800 && c < 0xE000; }, U'\uFFFD');
        return unicode::to_utf8(t);
    }
    const auto found = pages().find(name);
    const Page& page = found == pages().end() ? pages().at("cp1252") : found->second;
    std::string out;
    out.reserve(data.size() * 2);
    for (size_t i = 0; i < data.size(); ++i) {
        const auto c = static_cast<unsigned char>(data[i]);
        if (c < 128) {
            out += static_cast<char>(c);
            continue;
        }
        char32_t ch = page.letters[c - 128];
        if (page.bytes == 2 && c >= 0x81 && c <= 0xFE && i + 1 < data.size()) {
            const auto d = static_cast<unsigned char>(data[i + 1]);
            const char32_t pair =
                d >= 0x40 && d < 0xFF ? page.letters[128 + (c - 0x81) * kTrails + (d - 0x40)] : U'\uFFFD';
            if (pair != U'\uFFFD' || ch == U'\uFFFD') {
                ch = pair;
                i += d >= 0x40 ? 1 : 0;
            }
        }
        unicode::append_utf8(out, ch);
    }
    return out;
}

std::string from_utf16(ByteView data, bool big) {
    std::string out;
    out.reserve(data.size());
    const auto unit = [&](size_t i) {
        const auto a = static_cast<unsigned char>(data[i]), b = static_cast<unsigned char>(data[i + 1]);
        return static_cast<char32_t>(big ? a << 8 | b : b << 8 | a);
    };
    for (size_t i = 0; i + 1 < data.size(); i += 2) {
        char32_t c = unit(i);
        if (c >= 0xD800 && c < 0xDC00 && i + 3 < data.size()) {
            const char32_t d = unit(i + 2);
            if (d >= 0xDC00 && d < 0xE000) {
                c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00);
                i += 2;
            }
        }
        unicode::append_utf8(out, c >= 0xD800 && c < 0xE000 ? U'\uFFFD' : c);
    }
    return out;
}

Bytes to_utf16(std::string_view utf8) {
    Bytes out;
    const auto add = [&](char32_t unit) {
        out += static_cast<char>(unit & 0xFF);
        out += static_cast<char>(unit >> 8 & 0xFF);
    };
    for (const char32_t c : wide(utf8)) {
        if (c >= 0x10000) {
            add(0xD800 + ((c - 0x10000) >> 10));
            add(0xDC00 + ((c - 0x10000) & 0x3FF));
        } else {
            add(c);
        }
    }
    return out;
}

std::string from_latin1(ByteView data) {
    std::string out;
    for (const char c : data) {
        unicode::append_utf8(out, static_cast<unsigned char>(c));
    }
    return out;
}

std::string of_charset(int charset) {
    static const std::map<int, const char*> all = {
        {77, "mac_roman"}, {128, "cp932"},  {129, "cp949"},  {134, "gb18030"}, {136, "cp950"},
        {161, "cp1253"},   {162, "cp1254"}, {163, "cp1258"}, {177, "cp1255"},  {178, "cp1256"},
        {186, "cp1257"},   {204, "cp1251"}, {222, "cp874"},  {238, "cp1250"}};
    const auto found = all.find(charset);
    return found == all.end() ? "" : found->second;
}

std::string of_language(int language) {
    static const std::map<int, const char*> all = {
        {0x19, "cp1251"}, {0x22, "cp1251"},  {0x23, "cp1251"}, {0x02, "cp1251"}, {0x2F, "cp1251"},
        {0x3F, "cp1251"}, {0x15, "cp1250"},  {0x05, "cp1250"}, {0x0E, "cp1250"}, {0x1B, "cp1250"},
        {0x18, "cp1250"}, {0x24, "cp1250"},  {0x08, "cp1253"}, {0x1F, "cp1254"}, {0x0D, "cp1255"},
        {0x01, "cp1256"}, {0x25, "cp1257"},  {0x26, "cp1257"}, {0x27, "cp1257"}, {0x11, "cp932"},
        {0x12, "cp949"},  {0x04, "gb18030"}, {0x1E, "cp874"}};
    if (language == 0x404) {
        return "cp950";
    }
    const auto found = all.find(language & 0x3FF);
    return found == all.end() ? "cp1252" : found->second;
}

std::string of_number(int page) {
    switch (page & 0xFFFF) {
        case 65001:
            return "utf-8";
        case 1200:
            return "utf-16";
        case 1201:
            return "utf-16be";
        case 936:
            return "gb18030";
        case 10000:
        case 0x8000:
            return "mac_roman";
        case 0x8001:
            return "cp1252";
        case 10007:
            return "mac_cyrillic";
        case 20866:
            return "koi8_r";
        case 21866:
            return "koi8_u";
        case 28591:
            return "cp1252";
        default:
            break;
    }
    const std::string name = "cp" + std::to_string(page & 0xFFFF);
    return known(name) ? name : "cp1252";
}

std::string guess(ByteView data) {
    std::string text = narrow(encodings::decode(data, encodings::detect(data)));
    return text.starts_with("\xEF\xBB\xBF") ? text.substr(3) : text;
}

}  // namespace dornix::codepages
