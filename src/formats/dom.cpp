#include "dom.h"

#include <algorithm>
#include <cstdlib>
#include <map>

#include "codepages.h"
#include "file_doc.h"
#include "str.h"
#include "unicode.h"

namespace dornix::dom {
namespace {

const char* usual_prefix(std::string_view uri) {
    static const std::map<std::string, const char*, std::less<>> kKnown = {
        {"http://schemas.openxmlformats.org/wordprocessingml/2006/main", "w"},
        {"http://schemas.openxmlformats.org/spreadsheetml/2006/main", "s"},
        {"http://schemas.microsoft.com/office/excel/2006/2", "s"},  // of a beta version
        {"http://schemas.openxmlformats.org/presentationml/2006/main", "p"},
        {"http://schemas.openxmlformats.org/drawingml/2006/main", "a"},
        {"http://schemas.openxmlformats.org/drawingml/2006/chart", "c"},
        {"http://schemas.openxmlformats.org/drawingml/2006/spreadsheetDrawing", "xdr"},
        {"http://schemas.openxmlformats.org/drawingml/2006/wordprocessingDrawing", "wp"},
        {"http://schemas.openxmlformats.org/officeDocument/2006/relationships", "r"},
        {"http://schemas.openxmlformats.org/officeDocument/2006/math", "m"},
        {"http://schemas.openxmlformats.org/package/2006/relationships", "rel"},
        {"http://schemas.openxmlformats.org/package/2006/content-types", "ct"},
        {"http://schemas.openxmlformats.org/package/2006/metadata/core-properties", "cp"},
        {"http://schemas.openxmlformats.org/markup-compatibility/2006", "mc"},
        {"http://schemas.microsoft.com/office/2006/xmlPackage", "pkg"},
        {"http://schemas.microsoft.com/office/word/2003/wordml", "w03"},
        {"http://schemas.microsoft.com/office/word/2003/auxHint", "wx"},
        {"urn:schemas-microsoft-com:office:spreadsheet", "ss"},
        {"urn:schemas-microsoft-com:office:office", "o"},
        {"urn:schemas-microsoft-com:office:excel", "x"},
        {"urn:schemas-microsoft-com:vml", "v"},
        {"http://purl.org/dc/elements/1.1/", "dc"},
        {"http://www.w3.org/1999/xlink", "xlink"},
        {"http://www.w3.org/1999/xhtml", "html"},
        {"http://www.w3.org/1999/XSL/Format", "fo"},
        {"http://www.w3.org/2000/svg", "svg"},
        {"http://www.w3.org/XML/1998/namespace", "xml"}};
    if (const auto found = kKnown.find(uri); found != kKnown.end()) {
        return found->second;
    }
    static const std::map<std::string, const char*, std::less<>> kOdf = {{"office", "office"},
                                                                         {"text", "text"},
                                                                         {"table", "table"},
                                                                         {"style", "style"},
                                                                         {"drawing", "draw"},
                                                                         {"presentation", "presentation"},
                                                                         {"datastyle", "number"},
                                                                         {"xsl-fo-compatible", "fo"},
                                                                         {"svg-compatible", "svg"},
                                                                         {"manifest", "manifest"},
                                                                         {"config", "config"},
                                                                         {"meta", "meta"},
                                                                         {"chart", "chart"},
                                                                         {"form", "form"},
                                                                         {"script", "script"},
                                                                         {"dr3d", "dr3d"},
                                                                         {"of", "of"}};
    const auto odf = [&](std::string_view rest) -> const char* {
        const auto found = kOdf.find(rest);
        return found == kOdf.end() ? nullptr : found->second;
    };
    for (const std::string_view head : {"urn:oasis:names:tc:opendocument:xmlns:",
                                        "http://openoffice.org/2000/", "http://openoffice.org/2001/"}) {
        if (uri.starts_with(head)) {
            const std::string_view rest = uri.substr(head.size());
            return odf(rest.substr(0, rest.find(':')));
        }
    }
    constexpr std::string_view kStrict = "http://purl.oclc.org/ooxml/";
    if (uri.starts_with(kStrict)) {
        const std::string_view rest = uri.substr(kStrict.size());
        const size_t slash = rest.find('/');
        if (slash != rest.npos) {
            return usual_prefix("http://schemas.openxmlformats.org/" + std::string(rest.substr(0, slash)) +
                                "/2006" + std::string(rest.substr(slash)));
        }
    }
    return nullptr;
}

bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

// "&lt;" and "&#60;"; what is not known stays as it is.
void unescape(std::string_view s, std::string& out) {
    size_t from = 0;
    while (true) {
        const size_t at = s.find('&', from);
        out += s.substr(from, at - from);
        if (at == s.npos) {
            return;
        }
        const size_t end = s.find(';', at);
        const std::string_view name =
            end == s.npos || end - at > 12 ? std::string_view() : s.substr(at + 1, end - at - 1);
        from = end + 1;
        if (name == "lt") {
            out += '<';
        } else if (name == "gt") {
            out += '>';
        } else if (name == "amp") {
            out += '&';
        } else if (name == "quot") {
            out += '"';
        } else if (name == "apos") {
            out += '\'';
        } else if (name.size() > 1 && name[0] == '#') {
            const bool hex = name[1] == 'x' || name[1] == 'X';
            const long code =
                std::strtol(std::string(name.substr(hex ? 2 : 1)).c_str(), nullptr, hex ? 16 : 10);
            const bool good = (code >= 32 && code < 0xD800) || code == 9 || code == 10 || code == 13 ||
                              (code > 0xDFFF && code < 0x110000);
            if (good) {
                unicode::append_utf8(out, static_cast<char32_t>(code));
            }
        } else {
            out += '&';
            from = at + 1;
        }
    }
}

void add_text(std::string& out, std::string_view s) {
    if (s.find('\r') == s.npos) {
        unescape(s, out);
    } else {
        unescape(str::replace(str::replace(s, "\r\n", "\n"), "\r", "\n"), out);
    }
}

}  // namespace

// ==================================================================== nodes
std::string_view Node::local() const {
    const size_t at = name.find(':');
    return at == name.npos ? std::string_view(name) : std::string_view(name).substr(at + 1);
}

const std::string* Node::find(std::string_view attribute) const {
    for (const auto& [key, value] : attributes) {
        if (key == attribute) {
            return &value;
        }
    }
    return nullptr;
}

std::string Node::get(std::string_view attribute, const char* otherwise) const {
    const std::string* found = find(attribute);
    return found != nullptr ? *found : otherwise;
}

int Node::number(std::string_view attribute, int otherwise) const {
    const std::string* found = find(attribute);
    if (found == nullptr) {
        return otherwise;
    }
    const long long n = str::to_int(str::trim(*found), otherwise);
    return static_cast<int>(std::clamp<long long>(n, INT32_MIN, INT32_MAX));
}

bool Node::flag(std::string_view attribute, bool otherwise) const {
    const std::string* found = find(attribute);
    return found == nullptr ? otherwise
                            : !(*found == "0" || *found == "false" || *found == "off" || *found == "none");
}

void Node::set(const std::string& attribute, std::string value) {
    for (auto& [key, old] : attributes) {
        if (key == attribute) {
            old = std::move(value);
            return;
        }
    }
    attributes.emplace_back(attribute, std::move(value));
}

const Node* Node::child(std::string_view n) const {
    for (const Node& k : kids) {
        if (k.name == n) {
            return &k;
        }
    }
    return nullptr;
}
Node* Node::child(std::string_view n) {
    return const_cast<Node*>(std::as_const(*this).child(n));
}

const Node* Node::at(std::string_view path) const {
    const Node* here = this;
    while (here != nullptr && !path.empty()) {
        const size_t slash = path.find('/');
        here = here->child(path.substr(0, slash));
        path = slash == path.npos ? "" : path.substr(slash + 1);
    }
    return here;
}

std::vector<const Node*> Node::all(std::string_view n) const {
    std::vector<const Node*> out;
    for (const Node& k : kids) {
        if (k.name == n) {
            out.push_back(&k);
        }
    }
    return out;
}

std::string Node::all_text() const {
    std::string out = text;
    for (const Node& k : kids) {
        out += k.all_text();
    }
    return out;
}

void Node::visit(const std::function<bool(const Node&)>& action) const {
    if (action(*this)) {
        for (const Node& k : kids) {
            k.visit(action);
        }
    }
}
void Node::visit(const std::function<bool(Node&)>& action) {
    if (action(*this)) {
        for (Node& k : kids) {
            k.visit(action);
        }
    }
}

const Node* Node::first(std::string_view n) const {
    for (const Node& k : kids) {
        if (k.name == n) {
            return &k;
        }
        if (const Node* found = k.first(n)) {
            return found;
        }
    }
    return nullptr;
}

// ==================================================================== reading
Scanner::Scanner(ByteView xml) : data_(xml) {
    spaces_.emplace_back("xml", "xml");
}

std::string Scanner::canonical(std::string_view raw, bool attribute) const {
    const size_t colon = raw.find(':');
    const std::string_view prefix = colon == raw.npos ? std::string_view() : raw.substr(0, colon);
    if (attribute && prefix.empty()) {
        return std::string(raw);
    }
    for (size_t i = spaces_.size(); i-- > 0;) {
        if (spaces_[i].first == prefix) {
            const std::string& usual = spaces_[i].second;
            const std::string_view local = colon == raw.npos ? raw : raw.substr(colon + 1);
            return usual.empty() ? std::string(local) : usual + ":" + std::string(local);
        }
    }
    return std::string(raw);
}

void Scanner::read_tag() {
    const auto word = [&] {
        const size_t from = at_;
        while (at_ < data_.size() && !is_space(data_[at_]) && data_[at_] != '=' && data_[at_] != '>' &&
               data_[at_] != '/') {
            ++at_;
        }
        return data_.substr(from, at_ - from);
    };
    const auto spaces = [&] {
        while (at_ < data_.size() && is_space(data_[at_])) {
            ++at_;
        }
    };
    const std::string_view raw = word();
    std::vector<std::pair<std::string_view, std::string>> found;
    const size_t known = spaces_.size();
    closed_ = false;
    while (true) {
        spaces();
        if (at_ >= data_.size()) {
            break;
        }
        if (data_[at_] == '>') {
            ++at_;
            break;
        }
        if (data_[at_] == '/') {
            closed_ = true;
            ++at_;
            continue;
        }
        closed_ = false;
        const std::string_view name = word();
        spaces();
        std::string value;
        if (at_ < data_.size() && data_[at_] == '=') {
            ++at_;
            spaces();
            if (at_ < data_.size() && (data_[at_] == '"' || data_[at_] == '\'')) {
                const size_t end = std::min(data_.find(data_[at_], at_ + 1), data_.size());
                unescape(data_.substr(at_ + 1, end - at_ - 1), value);
                at_ = std::min(end + 1, data_.size());
            } else {
                unescape(word(), value);
            }
        } else if (name.empty()) {
            ++at_;
            continue;
        }
        if (name == "xmlns" || name.starts_with("xmlns:")) {
            const std::string prefix(name.size() > 6 ? name.substr(6) : "");
            const char* usual = usual_prefix(value);
            spaces_.emplace_back(prefix, usual != nullptr ? usual : prefix);
        } else {
            found.emplace_back(name, std::move(value));
        }
    }
    node_ = Node{canonical(raw, false), "", {}, {}};
    for (auto& [name, value] : found) {
        node_.attributes.emplace_back(canonical(name, true), std::move(value));
    }
    open_.push_back({std::string(raw), node_.name, known});
}

Scanner::Event Scanner::next() {
    if (closed_) {
        closed_ = false;
        spaces_.resize(open_.back().spaces);
        node_ = Node{open_.back().name, "", {}, {}};
        open_.pop_back();
        return end;
    }
    text_.clear();
    while (at_ < data_.size()) {
        if (data_[at_] != '<') {
            const size_t to = std::min(data_.find('<', at_), data_.size());
            add_text(text_, data_.substr(at_, to - at_));
            at_ = to;
            continue;
        }
        const std::string_view rest = data_.substr(at_);
        const auto past = [&](std::string_view sign, size_t from) {
            const size_t found = data_.find(sign, at_ + from);
            return found == data_.npos ? data_.size() : found + sign.size();
        };
        if (rest.starts_with("<![CDATA[")) {
            const size_t to = std::min(data_.find("]]>", at_), data_.size());
            text_ += data_.substr(at_ + 9, to - std::min(to, at_ + 9));
            at_ = std::min(to + 3, data_.size());
            continue;
        }
        if (rest.starts_with("<!--")) {
            at_ = past("-->", 4);
            continue;
        }
        if (rest.starts_with("<?")) {
            at_ = past("?>", 2);
            continue;
        }
        if (rest.starts_with("<!")) {  // <!DOCTYPE ... [ ... ]>
            size_t to = data_.find('>', at_);
            const size_t inside = data_.find('[', at_);
            if (inside < to) {
                to = data_.find('>', std::min(data_.find(']', inside), data_.size()));
            }
            at_ = to == data_.npos ? data_.size() : to + 1;
            continue;
        }
        if (!text_.empty() && !open_.empty()) {
            return text;
        }
        text_.clear();
        if (rest.starts_with("</")) {
            const size_t to = std::min(data_.find('>', at_), data_.size());
            std::string_view raw = data_.substr(at_ + 2, to - at_ - 2);
            while (!raw.empty() && is_space(raw.back())) {
                raw.remove_suffix(1);
            }
            at_ = std::min(to + 1, data_.size());
            const auto found =
                std::find_if(open_.rbegin(), open_.rend(), [&](const Open& o) { return o.raw == raw; });
            if (found == open_.rend()) {
                continue;  // there was no such start
            }
            if (found != open_.rbegin()) {  // elements inside were not closed: this end comes again
                at_ -= raw.size() + 3;
                at_ = data_.rfind("</", at_ + 2);
            }
            spaces_.resize(open_.back().spaces);
            node_ = Node{open_.back().name, "", {}, {}};
            open_.pop_back();
            return end;
        }
        ++at_;
        read_tag();
        return start;
    }
    if (!open_.empty()) {
        if (!text_.empty()) {
            return text;
        }
        node_ = Node{open_.back().name, "", {}, {}};
        open_.pop_back();
        return end;
    }
    return done;
}

Node Scanner::take() {
    Node root = std::move(node_);
    std::vector<Node*> path = {&root};
    while (!path.empty()) {
        switch (next()) {
            case start:
                if (path.size() > 2000) {
                    throw FormatError(_s("The file is damaged or is not a document"));
                }
                path.back()->kids.push_back(std::move(node_));
                path.push_back(&path.back()->kids.back());
                break;
            case end:
                path.pop_back();
                break;
            case text:
                path.back()->kids.push_back(Node{"", std::move(text_), {}, {}});
                break;
            case done:
                return root;
        }
    }
    return root;
}

void Scanner::skip() {
    for (int depth = 1; depth > 0;) {
        const Event e = next();
        depth += e == start ? 1 : e == end ? -1 : 0;
        if (e == done) {
            return;
        }
    }
}

Bytes to_utf8(ByteView xml) {
    if (xml.starts_with("\xEF\xBB\xBF")) {
        return Bytes(xml.substr(3));
    }
    if (xml.starts_with("\xFF\xFE") || xml.starts_with("\xFE\xFF") || xml.starts_with(ByteView("<\0", 2)) ||
        xml.starts_with(ByteView("\0<", 2))) {
        const bool big = xml[0] == '\xFE' || xml[0] == '\0';
        const bool mark = xml[0] != '<' && xml[0] != '\0';
        return codepages::from_utf16(xml.substr(mark ? 2 : 0), big);
    }
    const ByteView head = xml.substr(0, 200);
    const size_t at = head.find("encoding=");
    if (at != head.npos && head.find("?>") > at) {
        const std::string name = str::lower(head.substr(at + 10, head.find(head[at + 9], at + 10) - at - 10));
        if (!name.empty() && name != "utf-8" && name != "utf8" && name != "us-ascii") {
            return codepages::decode(xml, name);
        }
    }
    return unicode::is_utf8(xml) ? Bytes(xml) : codepages::decode(xml, "utf-8");
}

Node parse(ByteView xml) {
    const Bytes text = to_utf8(xml);
    Scanner scanner(text);
    for (auto e = scanner.next(); e != Scanner::done; e = scanner.next()) {
        if (e == Scanner::start) {
            return scanner.take();
        }
    }
    throw FormatError(_s("The file is damaged or is not a document"));
}

// ==================================================================== writing
std::string x(std::string_view s) {
    std::string out;
    out.reserve(s.size() + s.size() / 8);
    for (size_t i = 0; i < s.size(); ++i) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (c == '&') {
            out += "&amp;";
        } else if (c == '<') {
            out += "&lt;";
        } else if (c == '>') {
            out += "&gt;";
        } else if (c < 32 && c != '\t' && c != '\n' && c != '\r') {
            continue;
        } else if (c == 0xEF && i + 2 < s.size() && s[i + 1] == '\xBF' &&
                   (s[i + 2] == '\xBE' || s[i + 2] == '\xBF')) {
            i += 2;  // U+FFFE and U+FFFF
        } else {
            out += static_cast<char>(c);
        }
    }
    return unicode::is_utf8(out) ? out : codepages::decode(out, "utf-8");
}

std::string attr(std::string_view s) {
    return "\"" +
           str::replace(str::replace(str::replace(x(s), "\"", "&quot;"), "\n", "&#10;"), "\t", "&#9;") + "\"";
}

Bytes write(const Node& node) {
    if (node.name.empty()) {
        return x(node.text);
    }
    Bytes out = "<" + node.name;
    for (const auto& [name, value] : node.attributes) {
        out += " " + name + "=" + attr(value);
    }
    if (node.kids.empty()) {
        return out + "/>";
    }
    out += ">";
    for (const Node& k : node.kids) {
        out += write(k);
    }
    return out + "</" + node.name + ">";
}

}  // namespace dornix::dom
