#include "pdf_file.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>

#include "ciphers.h"
#include "codepages.h"
#include "file_doc.h"
#include "str.h"
#include "zip.h"

namespace dornix::pdf {
namespace {

constexpr int kDeepest = 60;                     // arrays in arrays
constexpr size_t kMostData = size_t{200} << 20;  // of one stream

bool is_space(char c) {
    return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f' || c == '\0';
}
bool is_sign(char c) {
    return ByteView("()<>[]{}/%").find(c) != ByteView::npos;
}
bool is_digit(char c) {
    return c >= '0' && c <= '9';
}
int hex(char c) {
    return is_digit(c)            ? c - '0'
           : c >= 'a' && c <= 'f' ? c - 'a' + 10
           : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                  : -1;
}

Object of_kind(Object::Kind kind) {
    Object o;
    o.kind = kind;
    return o;
}

// "1 0 R" in arrays and dictionaries
void join_references(std::vector<Object>& items) {
    if (items.size() > 2 && items.back().is(Object::word) && items.back().text == "R" &&
        items[items.size() - 2].is(Object::number) && items[items.size() - 3].is(Object::number)) {
        items.resize(items.size() - 2);
        items.back().kind = Object::reference;
    }
}

// ==================================================================== filters
Bytes from_lzw(ByteView data, bool early) {
    std::vector<Bytes> table;
    const auto reset = [&] {
        table.resize(258);
        for (size_t i = 0; i < 256; ++i) {
            table[i] = Bytes(1, static_cast<char>(i));
        }
    };
    reset();
    Bytes out, before;
    uint32_t bits = 0;
    int count = 0, width = 9;
    for (const char c : data) {
        bits = bits << 8U | static_cast<unsigned char>(c);
        count += 8;
        if (count < width) {
            continue;
        }
        count -= width;
        const uint32_t code = bits >> count & ((1U << width) - 1);
        if (code == 257 || out.size() > kMostData) {
            break;
        }
        if (code == 256) {
            reset();
            before.clear();
            width = 9;
            continue;
        }
        if (code > table.size() || (code == table.size() && before.empty())) {
            break;
        }
        const Bytes now = code < table.size() ? table[code] : before + before[0];
        if (!before.empty() && table.size() < 4096) {
            table.push_back(before + now[0]);
        }
        out += now;
        before = now;
        const size_t next = table.size() + (early ? 1 : 0);
        width = next >= 2048 ? 12 : next >= 1024 ? 11 : next >= 512 ? 10 : 9;
    }
    return out;
}

Bytes from_ascii85(ByteView data) {
    Bytes out;
    uint32_t value = 0;
    int count = 0;
    const auto flush = [&](int bytes) {
        for (int i = 0; i < bytes; ++i) {
            out += static_cast<char>(value >> (24 - 8 * i) & 0xFFU);
        }
        value = 0;
        count = 0;
    };
    for (const char c : data) {
        if (c == '~') {
            break;
        }
        if (c == 'z' && count == 0) {
            out.append(4, '\0');
        } else if (c >= '!' && c <= 'u') {
            value = value * 85 + static_cast<uint32_t>(c - '!');
            if (++count == 5) {
                flush(4);
            }
        }
    }
    if (count > 1) {
        const int bytes = count - 1;
        for (; count < 5; ++count) {
            value = value * 85 + 84;
        }
        flush(bytes);
    }
    return out;
}

Bytes from_ascii_hex(ByteView data) {
    Bytes out;
    int first = -1;
    for (const char c : data) {
        const int v = hex(c);
        if (c == '>') {
            break;
        }
        if (v >= 0 && first >= 0) {
            out += static_cast<char>(first << 4 | v);
            first = -1;
        } else if (v >= 0) {
            first = v;
        }
    }
    return first >= 0 ? out + static_cast<char>(first << 4) : out;
}

Bytes from_run_length(ByteView data) {
    Bytes out;
    for (size_t i = 0; i < data.size() && data[i] != '\x80';) {
        const auto n = static_cast<unsigned char>(data[i]);
        if (n < 128) {
            out += data.substr(i + 1, n + size_t{1});
            i += n + size_t{2};
        } else {
            out.append(257 - n, i + 1 < data.size() ? data[i + 1] : '\0');
            i += 2;
        }
    }
    return out;
}

Bytes inflate(ByteView data) {
    // two bytes of a heading, sometimes after a line end
    while (!data.empty() && (data[0] == '\r' || data[0] == '\n')) {
        data.remove_prefix(1);
    }
    return data.size() < 3 ? Bytes() : zip::inflate_some(data.substr(2), kMostData);
}

// Rows were written as differences from their neighbours.
Bytes unpredict(const Bytes& data, int how, int colors, int bits, int columns) {
    if (how < 2) {
        return data;
    }
    const size_t pixel = static_cast<size_t>(std::max(1, colors * bits / 8));
    const size_t width =
        (static_cast<size_t>(colors) * static_cast<size_t>(bits) * static_cast<size_t>(columns) + 7) / 8;
    if (width == 0 || width > data.size() + 1) {
        return data;
    }
    Bytes out, above(width, '\0'), row;
    const size_t step = width + (how >= 10 ? 1 : 0);
    for (size_t at = 0; at < data.size(); at += step) {
        const int kind = how >= 10 ? data[at] : 1;
        row = data.substr(at + (how >= 10 ? 1 : 0), width);
        row.resize(width);
        for (size_t i = 0; i < width; ++i) {
            const int a = i >= pixel ? static_cast<unsigned char>(row[i - pixel]) : 0,
                      b = static_cast<unsigned char>(above[i]);
            const int c = i >= pixel ? static_cast<unsigned char>(above[i - pixel]) : 0;
            const int pa = std::abs(b - c), pb = std::abs(a - c), pc = std::abs(a + b - 2 * c);
            const int paeth = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
            const int add = kind == 1 ? a : kind == 2 ? b : kind == 3 ? (a + b) / 2 : kind == 4 ? paeth : 0;
            row[i] = static_cast<char>(static_cast<unsigned char>(row[i]) + add);
        }
        out += row;
        above = row;
    }
    return out;
}

}  // namespace

// ==================================================================== words
void Lexer::skip_space() {
    while (at_ < data_.size()) {
        if (data_[at_] == '%') {
            at_ = std::min(data_.find_first_of("\r\n", at_), data_.size());
        } else if (is_space(data_[at_])) {
            ++at_;
        } else {
            return;
        }
    }
}

Object Lexer::string() {
    Object out = of_kind(Object::string);
    int depth = 1;
    for (++at_; at_ < data_.size(); ++at_) {
        char c = data_[at_];
        depth += c == '(' ? 1 : c == ')' ? -1 : 0;
        if (depth == 0) {
            ++at_;
            break;
        }
        if (c == '\\' && at_ + 1 < data_.size()) {
            c = data_[++at_];
            if (c >= '0' && c < '8') {
                int code = 0;
                for (int i = 0; i < 3 && at_ < data_.size() && data_[at_] >= '0' && data_[at_] < '8'; ++i) {
                    code = code * 8 + (data_[at_++] - '0');
                }
                --at_;
                out.text += static_cast<char>(code);
            } else if (c == '\r' || c == '\n') {
                at_ += c == '\r' && at_ + 1 < data_.size() && data_[at_ + 1] == '\n' ? 1 : 0;
            } else {
                out.text += c == 'n'   ? '\n'
                            : c == 'r' ? '\r'
                            : c == 't' ? '\t'
                            : c == 'b' ? '\b'
                            : c == 'f' ? '\f'
                                       : c;
            }
            continue;
        }
        out.text += c;
    }
    return out;
}

Object Lexer::hex_string() {
    const size_t end = std::min(data_.find('>', at_), data_.size());
    Object out = of_kind(Object::string);
    out.text = from_ascii_hex(data_.substr(at_ + 1, end - at_ - 1));
    at_ = std::min(end + 1, data_.size());
    return out;
}

Object Lexer::next(int depth) {
    skip_space();
    if (at_ >= data_.size()) {
        return of_kind(Object::word);
    }
    const char c = data_[at_];
    const char d = at_ + 1 < data_.size() ? data_[at_ + 1] : ' ';
    if (c == '(') {
        return string();
    }
    if (c == '<' && d != '<') {
        return hex_string();
    }
    if (c == '/') {
        Object out = of_kind(Object::name);
        for (++at_; at_ < data_.size() && !is_space(data_[at_]) && !is_sign(data_[at_]); ++at_) {
            if (data_[at_] == '#' && at_ + 2 < data_.size() && hex(data_[at_ + 1]) >= 0 &&
                hex(data_[at_ + 2]) >= 0) {
                out.text += static_cast<char>(hex(data_[at_ + 1]) << 4 | hex(data_[at_ + 2]));
                at_ += 2;
            } else {
                out.text += data_[at_];
            }
        }
        return out;
    }
    if (c == '[' || c == '<') {
        const std::string_view close = c == '[' ? "]" : ">>";
        at_ += close.size();
        std::vector<Object> items;
        while (depth < kDeepest) {
            const size_t before = at_;
            Object o = next(depth + 1);
            if (o.is(Object::word) && (o.text.empty() || o.text == close)) {
                break;
            }
            if (o.is(Object::word) && (o.text == "endobj" || o.text == "stream")) {  // not closed
                at_ = before;
                break;
            }
            items.push_back(std::move(o));
            join_references(items);
        }
        if (c == '[') {
            Object out = of_kind(Object::array);
            out.items = std::move(items);
            return out;
        }
        Object out = of_kind(Object::dictionary);
        out.dict = std::make_shared<Dictionary>();
        for (size_t i = 0; i + 1 < items.size(); i += 2) {
            if (items[i].is(Object::name)) {
                (*out.dict)[items[i].text] = std::move(items[i + 1]);
            } else {
                --i;  // go on with the next name
            }
        }
        return out;
    }
    Object out = of_kind(Object::word);
    if (is_sign(c)) {
        out.text = c == '>' && d == '>' ? ">>" : std::string(1, c);
        at_ += out.text.size();
        return out;
    }
    const size_t from = at_;
    while (at_ < data_.size() && !is_space(data_[at_]) && !is_sign(data_[at_])) {
        ++at_;
    }
    out.text = std::string(data_.substr(from, at_ - from));
    if (is_digit(c) || c == '-' || c == '+' || c == '.') {
        if (out.text.find_first_not_of("0123456789+-.") == out.text.npos) {
            out.kind = Object::number;
            out.value = str::to_double(str::trim(out.text.substr(0, out.text.find('-', 1)), "+"));
        }
    } else if (out.text == "true" || out.text == "false") {
        out.kind = Object::boolean;
        out.value = out.text == "true" ? 1 : 0;
    } else if (out.text == "null") {
        out.kind = Object::null;
    }
    return out;
}

// ==================================================================== the file
File::File(ByteView data) : data_(data) {
    scan();
    unlock();
    read_containers();
    if (places_.empty()) {
        throw FormatError(_s("The file is damaged or is not a document"));
    }
}

// Where all objects begin. A table of places can be wrong, this cannot.
void File::scan() {
    size_t order = 0;
    for (size_t at = data_.find("obj"); at != data_.npos; at = data_.find("obj", at)) {
        // "12 0 obj", backwards
        size_t i = at;
        const auto back = [&](auto test) {
            const size_t end = i;
            while (i > 0 && test(data_[i - 1])) {
                --i;
            }
            return end > i;
        };
        at += 3;
        back(is_space);
        if (!back(is_digit) || !back(is_space)) {
            continue;
        }
        const size_t end = i;
        if (!back(is_digit) || end - i > 9) {
            continue;
        }
        const int number = static_cast<int>(str::to_int(data_.substr(i, end - i)));
        places_[number] = {at, 0, ++order};
        // over the bytes of a stream: they can have anything in them
        Lexer lexer(data_, at);
        const Object o = lexer.next();
        lexer.skip_space();
        if (o.is(Object::dictionary) && data_.substr(lexer.at()).starts_with("stream")) {
            const auto length = o.dict->find("Length");
            const size_t begin = lexer.at() + 6;
            size_t next = begin + (length != o.dict->end() && length->second.is(Object::number)
                                       ? static_cast<size_t>(std::max(0, length->second.integer()))
                                       : 0);
            next = next < data_.size() && data_.substr(next, 20).find("endstream") != data_.npos
                       ? next
                       : data_.find("endstream", begin);
            at = std::min(next, data_.size());
            const auto type = o.dict->find("Type");
            if (type != o.dict->end() && type->second.is_name("XRef")) {
                for (const auto& [name, value] : *o.dict) {
                    trailer_[name] = value;
                }
            }
        } else {
            at = std::max(at, lexer.at());
        }
    }
    for (size_t at = data_.find("trailer"); at != data_.npos; at = data_.find("trailer", at + 7)) {
        const Object o = Lexer(data_, at + 7).next();
        if (o.is(Object::dictionary)) {
            for (const auto& [name, value] : *o.dict) {
                trailer_[name] = value;
            }
        }
    }
}

// Objects inside of streams
void File::read_containers() {
    std::vector<std::pair<int, Place>> all(places_.begin(), places_.end());
    std::sort(all.begin(), all.end(),
              [](const auto& a, const auto& b) { return a.second.order < b.second.order; });
    for (const auto& [number, place] : all) {
        if (data_.substr(place.at, 400).find("ObjStm") == data_.npos) {
            continue;
        }
        const Object& stream = follow([&] {
            Object o = of_kind(Object::reference);
            o.value = number;
            return o;
        }());
        if (!stream.is(Object::stream) || !get(stream, "Type").is_name("ObjStm")) {
            continue;
        }
        const Bytes& inside = containers_[number] = content(stream);
        const auto first = static_cast<size_t>(std::max(0, get(stream, "First").integer()));
        Lexer lexer(inside);
        for (int i = get(stream, "N").integer(); i > 0; --i) {
            const Object id = lexer.next(), offset = lexer.next();
            if (!id.is(Object::number) || !offset.is(Object::number)) {
                break;
            }
            Place& known = places_[id.integer()];
            if (known.order < place.order) {
                known = {first + static_cast<size_t>(std::max(0, offset.integer())), number, place.order};
                known_.erase(id.integer());
            }
        }
    }
}

Object File::read_object(int number, const Place& place) const {
    if (place.container > 0) {
        const auto inside = containers_.find(place.container);
        return inside == containers_.end() ? Object() : Lexer(inside->second, place.at).next();
    }
    Lexer lexer(data_, place.at);
    Object o = lexer.next();
    if (o.is(Object::number)) {  // "5 0 R" as a whole object
        const Object generation = lexer.next(), sign = lexer.next();
        if (generation.is(Object::number) && sign.text == "R") {
            o.kind = Object::reference;
        }
        return o;
    }
    if (lock_ != open) {
        decrypt_strings(o, number);
    }
    lexer.skip_space();
    if (o.is(Object::dictionary) && data_.substr(lexer.at()).starts_with("stream")) {
        size_t begin = lexer.at() + 6;
        begin += data_.substr(begin).starts_with("\r\n")                                          ? 2
                 : data_.substr(begin).starts_with("\n") || data_.substr(begin).starts_with("\r") ? 1
                                                                                                  : 0;
        const size_t length = static_cast<size_t>(std::max(0, get(o, "Length").integer()));
        const bool good = begin + length <= data_.size() &&
                          data_.substr(begin + length, 20).find("endstream") != data_.npos;
        o.kind = Object::stream;
        o.owner = number;
        o.data = data_.substr(begin,
                              good ? length : std::min(data_.find("endstream", begin), data_.size()) - begin);
    }
    return o;
}

const Object& File::follow(const Object& o) const {
    static const Object kNothing;
    const Object* now = &o;
    for (int i = 0; i < 20 && now->is(Object::reference); ++i) {
        const int number = now->integer();
        const auto place = places_.find(number);
        if (place == places_.end()) {
            return kNothing;
        }
        auto& known = known_[number];
        if (!known) {
            known = std::make_unique<Object>();  // a circle ends here
            *known = read_object(number, place->second);
        }
        now = known.get();
    }
    return now->is(Object::reference) ? kNothing : *now;
}

const Object& File::get(const Object& dictionary, std::string_view key) const {
    static const Object kNothing;
    if (!dictionary.dict) {
        return kNothing;
    }
    const auto found = dictionary.dict->find(key);
    return found == dictionary.dict->end() ? kNothing : follow(found->second);
}

Bytes File::content(const Object& stream) const {
    if (!stream.is(Object::stream)) {
        return "";
    }
    const auto listed = [&](std::string_view key, std::string_view brief) {
        const Object& o = get(stream, key).is(Object::null) ? get(stream, brief) : get(stream, key);
        return o.is(Object::array) ? o.items : std::vector<Object>{o};
    };
    Bytes out = lock_ == open || get(stream, "Type").is_name("XRef") ? Bytes(stream.data)
                                                                     : decrypt(stream.data, stream.owner);
    const std::vector<Object> filters = listed("Filter", "F"), parameters = listed("DecodeParms", "DP");
    for (size_t i = 0; i < filters.size(); ++i) {
        const std::string name = follow(filters[i]).text;
        const Object how = i < parameters.size() ? follow(parameters[i]) : Object();
        const auto parameter = [&](std::string_view key, int otherwise) {
            const Object& o = get(how, key);
            return o.is(Object::number) ? std::clamp(o.integer(), 0, 100000) : otherwise;
        };
        if (name == "FlateDecode" || name == "Fl" || name == "LZWDecode" || name == "LZW") {
            out = name[0] == 'F' ? inflate(out) : from_lzw(out, parameter("EarlyChange", 1) != 0);
            out = unpredict(out, parameter("Predictor", 1), parameter("Colors", 1),
                            parameter("BitsPerComponent", 8), parameter("Columns", 1));
        } else if (name == "ASCII85Decode" || name == "A85") {
            out = from_ascii85(out);
        } else if (name == "ASCIIHexDecode" || name == "AHx") {
            out = from_ascii_hex(out);
        } else if (name == "RunLengthDecode" || name == "RL") {
            out = from_run_length(out);
        } else if (!name.empty() && name != "Crypt") {
            return "";  // a picture
        }
    }
    return out;
}

// ==================================================================== passwords: only the empty one
void File::unlock() {
    const auto encrypt = trailer_.find("Encrypt");
    if (encrypt == trailer_.end()) {
        return;
    }
    const Object how = follow(encrypt->second);
    if (!how.is(Object::dictionary)) {
        return;
    }
    const FormatError locked(_s("The file is protected by a password of another program"));
    const int version = get(how, "V").integer(), revision = get(how, "R").integer();
    size_t length = static_cast<size_t>(std::clamp(get(how, "Length").integer(), 40, 256)) / 8;
    std::string method = version == 4 || version == 5 ? "" : "V2";
    if (method.empty()) {
        const Object& filter = get(get(how, "CF"), get(how, "StmF").text);
        method = get(filter, "CFM").text;
        length = version == 4 ? 16 : 32;
    }
    if (!get(how, "Filter").is_name("Standard")) {
        throw locked;
    }
    if (method.empty() || method == "None") {
        return;
    }
    const Bytes owner = get(how, "O").text, user = get(how, "U").text;
    if (version == 5) {  // the key lies in the file, locked with the password
        const auto eight = [](const Bytes& s, size_t from) { return s.substr(std::min(from, s.size()), 8); };
        const auto hash = [&](const Bytes& salt, const Bytes& more) {
            Bytes k = ciphers::sha256(salt + more);
            for (int i = 0; revision >= 6; ++i) {
                const Bytes e =
                    ciphers::aes_cbc_encrypt(k.substr(0, 16), k.substr(16, 16), str::repeat(k + more, 64));
                int sum = 0;
                for (size_t b = 0; b < 16; ++b) {
                    sum += static_cast<unsigned char>(e[b]);
                }
                k = sum % 3 == 0   ? ciphers::sha256(e)
                    : sum % 3 == 1 ? ciphers::sha384(e)
                                   : ciphers::sha512(e);
                if (i >= 63 && static_cast<unsigned char>(e.back()) <= i - 31) {
                    break;
                }
            }
            return k.substr(0, 32);
        };
        const Bytes known = user.substr(0, 48);
        if (hash(eight(user, 32), "") == user.substr(0, 32)) {
            key_ = ciphers::aes_cbc_decrypt(hash(eight(user, 40), ""), Bytes(16, '\0'),
                                            get(how, "UE").text.substr(0, 32));
        } else if (hash(eight(owner, 32), known) ==
                   owner.substr(0, 32)) {  // the password of the owner is empty
            key_ = ciphers::aes_cbc_decrypt(hash(eight(owner, 40), known), Bytes(16, '\0'),
                                            get(how, "OE").text.substr(0, 32));
        } else {
            throw locked;
        }
        lock_ = aes256;
        return;
    }
    static constexpr unsigned char kPadding[] = {
        0x28, 0xBF, 0x4E, 0x5E, 0x4E, 0x75, 0x8A, 0x41, 0x64, 0x00, 0x4E, 0x56, 0xFF, 0xFA, 0x01, 0x08,
        0x2E, 0x2E, 0x00, 0xB6, 0xD0, 0x68, 0x3E, 0x80, 0x2F, 0x0C, 0xA9, 0xFE, 0x64, 0x53, 0x69, 0x7A};
    const Bytes padding(reinterpret_cast<const char*>(kPadding), 32);
    const auto rights = static_cast<uint32_t>(static_cast<int64_t>(get(how, "P").value));
    Bytes id;
    if (const auto ids = trailer_.find("ID"); ids != trailer_.end()) {
        const Object& all = follow(ids->second);
        id = all.items.empty() ? "" : follow(all.items[0]).text;
    }
    Bytes seed = padding + owner.substr(0, 32);
    for (int i = 0; i < 4; ++i) {
        seed += static_cast<char>(rights >> (8 * i) & 0xFFU);
    }
    seed += id;
    const Object& metadata = get(how, "EncryptMetadata");
    if (revision >= 4 && metadata.is(Object::boolean) && metadata.value == 0) {
        seed += "\xFF\xFF\xFF\xFF";
    }
    length = revision < 3 ? 5 : std::min(length, size_t{16});
    key_ = ciphers::md5(seed);
    for (int i = 0; i < 50 && revision >= 3; ++i) {
        key_ = ciphers::md5(key_.substr(0, length));
    }
    key_.resize(length);
    // is the password right?
    Bytes check = revision < 3 ? padding : ciphers::md5(padding + id);
    for (int i = 0; i < (revision < 3 ? 1 : 20); ++i) {
        Bytes one = key_;
        for (char& c : one) {
            c = static_cast<char>(c ^ i);
        }
        check = ciphers::Rc4(one).apply(check);
    }
    if (!user.starts_with(check.substr(0, 16))) {
        throw locked;
    }
    lock_ = method == "AESV2" ? aes128 : rc4;
    known_.clear();
}

Bytes File::decrypt(ByteView data, int number) const {
    Bytes key = key_;
    if (lock_ != aes256) {
        for (const int shift : {0, 8, 16}) {
            key += static_cast<char>(number >> shift & 0xFF);
        }
        key.append(2, '\0');  // the generation; it is 0 in all files of this century
        key += lock_ == aes128 ? "sAlT" : "";
        key = ciphers::md5(key).substr(0, std::min(key_.size() + 5, size_t{16}));
    }
    if (lock_ == rc4) {
        return ciphers::Rc4(key).apply(data);
    }
    if (data.size() < 32) {
        return "";
    }
    Bytes out = ciphers::aes_cbc_decrypt(key, data.substr(0, 16), data.substr(16));
    const size_t padding = out.empty() ? 0 : static_cast<unsigned char>(out.back());
    out.resize(out.size() - (padding <= 16 ? std::min(padding, out.size()) : 0));
    return out;
}

void File::decrypt_strings(Object& o, int number) const {
    if (o.is(Object::string)) {
        o.text = decrypt(o.text, number);
    }
    for (Object& item : o.items) {
        decrypt_strings(item, number);
    }
    if (o.dict) {
        for (auto& [name, value] : *o.dict) {
            decrypt_strings(value, number);
        }
    }
}

// ==================================================================== pages
void File::add_pages(const Object& node, std::vector<const Object*>& out, int depth) const {
    const Object& kids = get(node, "Kids");
    if (!kids.is(Object::array)) {
        if (node.is(Object::dictionary)) {
            out.push_back(&node);
        }
        return;
    }
    for (const Object& kid : kids.items) {
        if (depth < kDeepest && out.size() < 100000) {
            const Object& page = follow(kid);
            for (const char* name : {"Resources", "Rotate"}) {  // what a page has from its parents
                if (page.dict && node.dict && !page.dict->contains(name) && node.dict->contains(name)) {
                    (*page.dict)[name] = node.dict->at(name);
                }
            }
            add_pages(page, out, depth + 1);
        }
    }
}

std::vector<const Object*> File::pages() const {
    std::vector<const Object*> out;
    if (const auto root = trailer_.find("Root"); root != trailer_.end()) {
        const Object& tree = get(follow(root->second), "Pages");
        if (tree.is(Object::dictionary)) {
            add_pages(tree, out, 0);
        }
    }
    for (auto place = places_.begin(); out.empty() && place != places_.end(); ++place) {
        Object o = of_kind(Object::reference);
        o.value = place->first;
        const Object& page = follow(o);
        if (get(page, "Type").is_name("Pages") && get(page, "Parent").is(Object::null)) {
            add_pages(page, out, 0);
        }
    }
    if (out.empty()) {
        for (const auto& [number, place] : places_) {
            Object o = of_kind(Object::reference);
            o.value = number;
            const Object& page = follow(o);
            if (get(page, "Type").is_name("Page")) {
                out.push_back(&page);
            }
        }
    }
    return out;
}

std::string File::title() const {
    const auto info = trailer_.find("Info");
    return info == trailer_.end() ? "" : str::trim(text_of(get(follow(info->second), "Title").text));
}

std::string text_of(ByteView s) {
    std::string out = s.starts_with("\xFE\xFF") || s.starts_with("\xFF\xFE") ? codepages::decode(s, "utf-16")
                      : s.starts_with("\xEF\xBB\xBF")                        ? std::string(s.substr(3))
                                                                             : codepages::decode(s, "cp1252");
    std::erase_if(out, [](char c) { return static_cast<unsigned char>(c) < 32 && c != '\t'; });
    return out;
}

}  // namespace dornix::pdf
