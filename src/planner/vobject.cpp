#include "vobject.h"

#include <algorithm>

#include "codepages.h"
#include "str.h"
#include "unicode.h"

namespace dornix::vobject {
namespace {

bool is_name(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
}

std::string to_text(ByteView data) {
    if (data.starts_with("\xFF\xFE") || data.starts_with("\xFE\xFF")) {
        return codepages::decode(data, "utf-16");
    }
    if (data.starts_with("\xEF\xBB\xBF")) {
        data.remove_prefix(3);
    }
    return codepages::decode(data, unicode::is_utf8(data) ? "utf-8" : "cp1251");
}

// Whole lines again; also the soft line breaks of quoted-printable in vCard 2.1.
std::vector<std::string> unfold(const std::string& text) {
    std::vector<std::string> out;
    for (const std::string& line :
         str::split(str::replace(str::replace(text, "\r\n", "\n"), "\r", "\n"), '\n')) {
        if (!out.empty() && (line.starts_with(' ') || line.starts_with('\t'))) {
            out.back().append(line, 1);
        } else if (!out.empty() && out.back().ends_with('=') &&
                   str::contains(str::upper(out.back().substr(0, out.back().find(':'))),
                                 "QUOTED-PRINTABLE")) {
            out.back().pop_back();
            out.back() += line;
        } else {
            out.push_back(line);
        }
    }
    std::erase_if(out, [](const std::string& line) { return str::is_blank(line); });
    return out;
}

std::string from_quoted(std::string_view text) {
    const auto digit = [&](size_t i) -> int {
        const char c = i < text.size() ? text[i] : ' ';
        return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1;
    };
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '=' && digit(i + 1) >= 0 && digit(i + 2) >= 0) {
            out += static_cast<char>(digit(i + 1) * 16 + digit(i + 2));
            i += 2;
        } else {
            out += text[i];
        }
    }
    return out;
}

struct Reader {
    const std::string& s;
    size_t at = 0;

    std::string name() {
        const size_t begin = at;
        while (at < s.size() && is_name(s[at])) {
            ++at;
        }
        return str::upper(std::string_view(s).substr(begin, at - begin));
    }
    // Values of a parameter: a,b,"c;d"
    std::vector<std::string> values() {
        std::vector<std::string> out{""};
        for (bool quoted = false; at < s.size(); ++at) {
            const char c = s[at];
            if (c == '"') {
                quoted = !quoted;
            } else if (!quoted && (c == ';' || c == ':')) {
                break;
            } else if (!quoted && c == ',') {
                out.emplace_back();
            } else {
                out.back() += c;
            }
        }
        std::erase(out, "");
        return out;
    }
};

std::optional<Line> parse(const std::string& text) {
    Reader in{text};
    Line line{in.name(), ""};
    if (!line.name.empty() && in.at < text.size() && text[in.at] == '.') {  // item1.EMAIL
        ++in.at;
        line.name = in.name();
    }
    while (!line.name.empty() && in.at < text.size() && text[in.at] == ';') {
        ++in.at;
        std::string key = in.name();
        std::vector<std::string> values;
        if (in.at < text.size() && text[in.at] == '=') {
            ++in.at;
            values = in.values();
        } else {  // vCard 2.1: ;CELL instead of ;TYPE=CELL
            const bool is_encoding = key == "QUOTED-PRINTABLE" || key == "BASE64";
            values.push_back(std::exchange(key, is_encoding ? "ENCODING" : "TYPE"));
        }
        const auto same = std::find_if(line.params.begin(), line.params.end(),
                                       [&](const auto& p) { return p.first == key; });
        if (same != line.params.end()) {
            same->second.insert(same->second.end(), values.begin(), values.end());
        } else {
            line.params.emplace_back(key, std::move(values));
        }
    }
    if (line.name.empty() || in.at >= text.size() || text[in.at] != ':') {
        return std::nullopt;
    }
    line.value = text.substr(in.at + 1);
    line.raw = text;
    const auto* encoding = line.param("ENCODING");
    if (encoding != nullptr && std::any_of(encoding->begin(), encoding->end(), [](const std::string& v) {
            return str::upper(v) == "QUOTED-PRINTABLE";
        })) {
        const auto* charset = line.param("CHARSET");
        const std::string page =
            charset != nullptr && !charset->empty() ? str::lower(charset->front()) : "utf-8";
        const std::string plain = from_quoted(line.value);
        line.value = codepages::decode(plain, codepages::known(page) ? page : "utf-8");
        line.value = str::replace(str::replace(line.value, "\r\n", "\n"), "\n", "\\n");
    }
    return line;
}

// No line longer than 75 bytes, and no character cut in two
void fold(const std::string& line, Bytes& out) {
    size_t size = 0;
    for (size_t i = 0; i < line.size();) {
        size_t n = 1;
        while (i + n < line.size() && (static_cast<unsigned char>(line[i + n]) & 0xC0) == 0x80) {
            ++n;
        }
        if (size + n > 74) {
            out += "\r\n ";
            size = 1;
        }
        out.append(line, i, n);
        size += n;
        i += n;
    }
    out += "\r\n";
}

void write(const Component& component, Bytes& out) {
    fold("BEGIN:" + component.name, out);
    for (const Node& node : component.content) {
        if (const Line* line = node.line()) {
            fold(line->text(), out);
        } else {
            write(*node.component(), out);
        }
    }
    fold("END:" + component.name, out);
}

}  // namespace

const std::vector<std::string>* Line::param(std::string_view key) const {
    for (const auto& [known, values] : params) {
        if (known == key) {
            return &values;
        }
    }
    return nullptr;
}

std::string Line::text() const {
    if (raw) {
        return *raw;
    }
    std::string out = name;
    for (const auto& [key, values] : params) {
        std::vector<std::string> shown;
        for (const std::string& v : values) {
            shown.push_back(v.find_first_of(";:,") != v.npos ? "\"" + v + "\"" : v);
        }
        out += ";" + key + "=" + str::join(shown, ",");
    }
    return out + ":" + value;
}

std::vector<Node> read(ByteView data) {
    constexpr size_t kDeepest = 50;
    Component top;
    std::vector<Component> open;  // the innermost one is the last
    const auto put = [&](Node node) {
        (open.empty() ? top : open.back()).content.push_back(std::move(node));
    };
    const auto close = [&] {
        Component done = std::move(open.back());
        open.pop_back();
        put(std::move(done));
    };
    for (const std::string& text : unfold(to_text(data))) {
        auto line = parse(text);
        if (!line) {
            continue;
        }
        if (line->name == "BEGIN" && open.size() < kDeepest) {
            open.push_back({str::upper(str::trim(line->value)), {}});
        } else if (line->name == "END") {
            if (!open.empty()) {
                close();
            }
        } else {
            put(std::move(*line));
        }
    }
    while (!open.empty()) {
        close();
    }
    return std::move(top.content);
}

Bytes write(const std::vector<Component>& components) {
    Bytes out;
    for (const Component& component : components) {
        write(component, out);
    }
    return out;
}

std::string escape(std::string_view text) {
    std::string out;
    for (const char c : text) {
        if (c == '\\' || c == ',' || c == ';') {
            out += '\\';
        }
        out += c == '\n' ? "\\n" : std::string(1, c);
    }
    return out;
}

std::string unescape(std::string_view text) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size()) {
            ++i;
            out += text[i] == 'n' || text[i] == 'N' ? '\n' : text[i];
        } else {
            out += text[i];
        }
    }
    return out;
}

std::vector<std::string> split(std::string_view value, char at) {
    std::vector<std::string> out{""};
    for (size_t i = 0; i < value.size(); ++i) {
        if (value[i] == at) {
            out.emplace_back();
            continue;
        }
        out.back() += value[i];
        if (value[i] == '\\' && i + 1 < value.size()) {
            out.back() += value[++i];
        }
    }
    for (std::string& part : out) {
        part = unescape(part);
    }
    return out;
}

}  // namespace dornix::vobject
