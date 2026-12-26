#include "pdf_writer.h"

#include <zlib.h>
#include <cstdlib>

#include <algorithm>
#include <cmath>
#include <optional>
#include <set>

#include "picture.h"
#include "str.h"
#include "unicode.h"

namespace dornix::pdf {
namespace {

constexpr double kRound = 0.5522847498;  // a quarter of a circle as a curve of Bezier

// Numbers do not depend on the language of the system.
std::string number(double v) {
    const double thousand = std::round(std::clamp(v, -30000.0, 30000.0) * 1000);
    if (!std::isfinite(v) || thousand == 0) {
        return "0";
    }
    const auto n = static_cast<long long>(std::abs(thousand));
    std::string out = (thousand < 0 ? "-" : "") + std::to_string(n / 1000);
    if (n % 1000 != 0) {
        out += "." + str::trim_end(str::format("%03lld", n % 1000), "0");
    }
    return out;
}

std::string place(double x, double y) {
    return number(x) + " " + number(y) + " ";
}

std::string color_of(uint32_t rgb, const char* command) {
    std::string out;
    for (const unsigned shift : {16U, 8U, 0U}) {
        out += number((rgb >> shift & 255U) / 255.0) + " ";
    }
    return out + command + "\n";
}

std::string pack(const std::string& data) {
    uLongf size = compressBound(static_cast<uLong>(data.size()));
    std::string out(size, '\0');
    compress2(reinterpret_cast<Bytef*>(out.data()), &size, reinterpret_cast<const Bytef*>(data.data()),
              static_cast<uLong>(data.size()), Z_DEFAULT_COMPRESSION);
    out.resize(size);
    return out;
}

std::string utf16(TextView text) {  // as hexadecimal digits
    std::string out;
    for (const char32_t ch : text) {
        const auto code = static_cast<unsigned>(ch);
        out += code < 0x10000 ? str::format("%04X", code)
                              : str::format("%04X%04X", 0xD7C0U + (code >> 10U), 0xDC00U + (code & 0x3FFU));
    }
    return out;
}

std::string pdf_text(const std::string& text) {
    return "<FEFF" + utf16(wide(text)) + ">";
}

// The text of an address: only what is allowed there
std::string pdf_address(const std::string& address) {
    std::string out = "(";
    for (const char c : address) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte <= ' ' || byte >= 127) {
            out += str::format("%%%02X", static_cast<unsigned>(byte));
        } else {
            out += (c == '(' || c == ')' || c == '\\' ? "\\" : "") + std::string(1, c);
        }
    }
    return out + ")";
}

bool is_invisible(char32_t ch) {
    return ch < U' ' || (ch >= 0x7F && ch < 0xA0) || ch == 0xAD || (ch >= 0x200B && ch <= 0x200F) ||
           (ch >= 0x2028 && ch <= 0x202E) || (ch >= 0x2060 && ch <= 0x206F) ||
           (ch >= 0xFE00 && ch <= 0xFE0F) || ch == 0xFEFF;
}

// Hebrew, Arabic, languages of India, Thai and so on
bool needs_shaping(char32_t ch) {
    return (ch >= 0x590 && ch < 0x10A0) || (ch >= 0x1780 && ch < 0x1800) || (ch >= 0x1A00 && ch < 0x1C80) ||
           (ch >= 0xFB1D && ch < 0xFE00) || (ch >= 0xFE70 && ch < 0xFF00);
}

struct Letter {
    FontPtr font;
    uint16_t glyph = 0;
};

// Mathematical letters: 𝐀 is a bold A, 𝘈 an italic one
struct Styled {
    char32_t letter;
    Font font;
    bool usual;  // the look is only bold or italic
};
std::optional<Styled> styled(char32_t ch, Font font) {
    if (ch < 0x1D400 || ch > 0x1D7FF || unicode::plain(ch) == ch) {
        return std::nullopt;
    }
    bool usual = true;
    if (ch < 0x1D6A4) {
        const unsigned set = (static_cast<unsigned>(ch) - 0x1D400U) / 52U;
        font.bold = set == 0 || set == 2 || set == 4 || set == 7 || set == 9 || set == 11;
        font.italic = (set >= 1 && set <= 4) || set == 10 || set == 11;
        font.mono = set == 12;
        usual = set < 3 || set > 7;
    } else if (ch >= 0x1D7CE) {
        const unsigned set = (static_cast<unsigned>(ch) - 0x1D7CEU) / 10U;
        font.bold = set == 0 || set == 3;
        font.mono = set == 4;
        usual = set != 1;
    }
    return Styled{unicode::plain(ch), font, usual};
}

const FontPtr& main_font(const Font& font) {
    static const FontPtr kFonts[] = {own_font("sans"),        own_font("sans-bold"),
                                     own_font("sans-italic"), own_font("sans-bold-italic"),
                                     own_font("mono"),        own_font("mono-bold")};
    return kFonts[font.mono ? (font.bold ? 5 : 4) : (font.bold ? 1 : 0) + (font.italic ? 2 : 0)];
}

const FontPtr& symbols() {
    static const FontPtr kFont = own_font("symbols");
    return kFont;
}

Letter letter_of(char32_t ch, const Font& font) {
    if (ch == U'\t' || ch == 0xA0 || (ch >= 0x2000 && ch <= 0x200A) || ch == 0x202F) {
        ch = U' ';
    } else if (ch == 0x2011) {
        ch = U'-';
    }
    const std::optional<Styled> look = styled(ch, font);
    if (look && look->usual) {
        return letter_of(look->letter, look->font);
    }
    if (const uint16_t glyph = main_font(font)->glyph(ch); glyph != 0) {
        return {main_font(font), glyph};
    }
    if (const uint16_t glyph = symbols()->glyph(ch); glyph != 0) {
        return {symbols(), glyph};
    }
    if (look) {
        return letter_of(look->letter, look->font);
    }
    if (const FontPtr other = needs_shaping(ch) ? nullptr : system_font(ch)) {
        return {other, other->glyph(ch)};
    }
    if (const char32_t simple = unicode::plain(ch); simple != ch) {  // wide and small forms
        return letter_of(simple, font);
    }
    return {nullptr, 0};
}

// Hebrew is written from right to left: the letters of every stretch of it are turned around.
Text turned(TextView text) {
    const auto is_hebrew = [](char32_t ch) { return ch >= 0x590 && ch < 0x600; };
    Text out(text);
    for (size_t i = 0; i < out.size(); ++i) {
        if (!is_hebrew(out[i])) {
            continue;
        }
        size_t end = i;  // with the spaces between its words
        for (size_t k = i; k < out.size() && (is_hebrew(out[k]) || !unicode::is_word(out[k])); ++k) {
            end = is_hebrew(out[k]) ? k + 1 : end;
        }
        std::reverse(out.begin() + static_cast<std::ptrdiff_t>(i),
                     out.begin() + static_cast<std::ptrdiff_t>(end));
        i = end - 1;
    }
    return out;
}

// For what no font has: an empty frame
Letter unknown_letter() {
    return {symbols(), symbols()->glyph(U'□')};
}

// How many colors a JPEG has, if a reader of PDF will show it right
int jpeg_colors(ByteView data) {
    const auto at = [&](size_t i) {
        return i < data.size() ? static_cast<unsigned>(static_cast<unsigned char>(data[i])) : 0U;
    };
    for (size_t i = 2; i + 9 < data.size() && at(i) == 0xFF;) {
        const unsigned kind = at(i + 1);
        if (kind == 0xFF) {
            ++i;
            continue;
        }
        if (kind >= 0xC0 && kind <= 0xC2) {
            return at(i + 4) == 8 ? static_cast<int>(at(i + 9)) : 0;
        }
        i += 2 + size_t{at(i + 2) << 8U | at(i + 3)};
    }
    return 0;
}

}  // namespace

double width_of(TextView text, const Font& font) {
    double out = 0;
    for (const char32_t ch : text) {
        if (!is_invisible(ch)) {
            const Letter found = letter_of(ch, font),
                         letter = found.font != nullptr ? found : unknown_letter();
            out += letter.font->advance(letter.glyph);
        }
    }
    return out * font.size / 1000;
}

// ==================================================================== drawing
void Writer::add_page(double width, double height) {
    page_ = pages_.size();
    pages_.push_back({{0, 0, width, height}, {}, {}});
}

uint16_t Writer::Used::code(char32_t ch, uint16_t glyph) {
    const auto [place, fresh] = codes.emplace(ch, static_cast<uint16_t>(letters.size() + 1));
    if (fresh) {
        letters.emplace_back(ch, glyph);
    }
    return place->second;
}

void Writer::text(double x, double y, TextView text, const Font& font, uint32_t color) {
    std::string out;
    size_t now = fonts_.size();
    double pen = x;
    const auto close = [&] { out += now < fonts_.size() ? "> Tj\n" : ""; };
    for (const char32_t ch : turned(text)) {
        if (is_invisible(ch)) {
            continue;
        }
        Letter letter = letter_of(ch, font);
        if (letter.font == nullptr) {
            letter = unknown_letter();
            if (missing_.find(ch) == Text::npos) {
                missing_ += ch;
            }
        }
        const auto known = std::find_if(fonts_.begin(), fonts_.end(), [&](const Used& u) {
            return u.font == letter.font && u.letters.size() < 65000;
        });
        const auto which = static_cast<size_t>(known - fonts_.begin());
        if (which != now || known == fonts_.end()) {
            close();
            if (known == fonts_.end()) {
                fonts_.push_back({letter.font, {}, {}});
            }
            now = which;
            out += "/F" + std::to_string(now) + " " + number(font.size) + " Tf 1 0 0 1 " + place(pen, up(y)) +
                   "Tm <";
        }
        out += str::format("%04X", static_cast<unsigned>(fonts_[now].code(ch, letter.glyph)));
        pen += letter.font->advance(letter.glyph) * font.size / 1000;
    }
    if (!out.empty()) {
        close();
        content() += "BT " + color_of(color, "rg") + out + "ET\n";
    }
}

void Writer::fill(const Box& box, uint32_t color) {
    content() += color_of(color, "rg") + place(box.x, up(box.y + box.height)) + place(box.width, box.height) +
                 "re f\n";
}

void Writer::line(Point from, Point to, uint32_t color, double width) {
    polyline({from, to}, color, width);
}

void Writer::polyline(const std::vector<Point>& points, uint32_t color, double width) {
    if (points.size() < 2) {
        return;
    }
    std::string out = color_of(color, "RG") + number(width) + " w 1 j\n";
    for (size_t i = 0; i < points.size(); ++i) {
        out += place(points[i].x, up(points[i].y)) + (i == 0 ? "m\n" : "l\n");
    }
    content() += out + "S\n";
}

void Writer::polygon(const std::vector<Point>& points, uint32_t color) {
    if (points.size() < 3) {
        return;
    }
    std::string out = color_of(color, "rg");
    for (size_t i = 0; i < points.size(); ++i) {
        out += place(points[i].x, up(points[i].y)) + (i == 0 ? "m\n" : "l\n");
    }
    content() += out + "f\n";
}

void Writer::circle(Point c, double r, uint32_t color) {
    const double y = up(c.y), k = r * kRound;
    const auto curve = [](Point a, Point b, Point end) {
        return place(a.x, a.y) + place(b.x, b.y) + place(end.x, end.y) + "c\n";
    };
    content() += color_of(color, "rg") + place(c.x + r, y) + "m\n" +
                 curve({c.x + r, y + k}, {c.x + k, y + r}, {c.x, y + r}) +
                 curve({c.x - k, y + r}, {c.x - r, y + k}, {c.x - r, y}) +
                 curve({c.x - r, y - k}, {c.x - k, y - r}, {c.x, y - r}) +
                 curve({c.x + k, y - r}, {c.x + r, y - k}, {c.x + r, y}) + "f\n";
}

void Writer::begin_clip(const Box& box) {
    content() += "q " + place(box.x, up(box.y + box.height)) + place(box.width, box.height) + "re W n\n";
}

void Writer::end_clip() {
    content() += "Q\n";
}

bool Writer::picture(const Box& box, const Bytes& data) {
    auto known = known_pictures_.find(data);
    if (known == known_pictures_.end()) {
        const auto size = pictures::size_of(data);
        if (!size) {
            return false;
        }
        Picture out{size->width, size->height, "DCTDecode", data, {}, "DeviceRGB"};
        const int colors = size->type == "jpeg" ? jpeg_colors(data) : 0;
        if (colors == 1) {
            out.colors = "DeviceGray";
        } else if (colors != 3) {
            const auto image = pictures::read(data);
            if (!image) {
                return false;
            }
            out.filter = "FlateDecode";
            out.data.clear();
            bool holes = false;
            for (const pictures::Dot& dot : image->dots) {
                out.data +=
                    {static_cast<char>(dot.red), static_cast<char>(dot.green), static_cast<char>(dot.blue)};
                out.mask += dot.opaque ? '\xFF' : '\0';
                holes = holes || !dot.opaque;
            }
            out.width = image->width;
            out.height = image->height;
            out.data = pack(out.data);
            out.mask = holes ? pack(out.mask) : "";
        }
        known = known_pictures_.emplace(data, pictures_.size()).first;
        pictures_.push_back(std::move(out));
    }
    content() += "q " + number(box.width) + " 0 0 " + number(box.height) + " " +
                 place(box.x, up(box.y + box.height)) + "cm /P" + std::to_string(known->second) + " Do Q\n";
    return true;
}

void Writer::link(const Box& box, const std::string& address) {
    for (const char* scheme : {"http:", "https:", "mailto:", "ftp:"}) {
        if (address.starts_with(scheme)) {
            pages_[page_].links.emplace_back(box, address);
            return;
        }
    }
}

void Writer::bookmark(double y, const std::string& title, int level) {
    if (!str::is_blank(title)) {
        bookmarks_.push_back({page_, y, str::join(str::words(title), " "), level});
    }
}

// ==================================================================== the file
int Writer::reserve() {
    objects_.emplace_back();
    return static_cast<int>(objects_.size());
}

int Writer::add(const std::string& object) {
    const int out = reserve();
    set(out, object);
    return out;
}

int Writer::add_stream(const std::string& about, const std::string& data) {
    return add("<<" + about + "/Length " + std::to_string(data.size()) + ">>\nstream\n" + data +
               "\nendstream");
}

int Writer::write_font(const Used& used) {
    std::set<uint16_t> glyphs;
    std::string places(2, '\0'), widths, texts;
    unsigned sum = 0;
    size_t code = 0;
    std::vector<std::string> rows;
    for (const auto& [ch, glyph] : used.letters) {
        ++code;
        glyphs.insert(glyph);
        places += {static_cast<char>(glyph >> 8U), static_cast<char>(glyph & 0xFFU)};
        widths += std::to_string(used.font->advance(glyph)) + " ";
        rows.push_back(str::format("<%04X> <", static_cast<unsigned>(code)) + utf16(Text(1, ch)) + ">\n");
        sum = sum * 31 + static_cast<unsigned>(ch);
    }
    for (size_t i = 0; i < rows.size(); i += 100) {
        const size_t count = std::min<size_t>(100, rows.size() - i);
        texts += std::to_string(count) + " beginbfchar\n";
        for (size_t k = i; k < i + count; ++k) {
            texts += rows[k];
        }
        texts += "endbfchar\n";
    }
    const std::string map =
        "/CIDInit /ProcSet findresource begin 12 dict begin begincmap\n"
        "/CIDSystemInfo <</Registry (Adobe) /Ordering (UCS) /Supplement 0>> def\n"
        "/CMapName /Adobe-Identity-UCS def /CMapType 2 def\n"
        "1 begincodespacerange <0000> <FFFF> endcodespacerange\n" +
        texts + "endcmap CMapName currentdict /CMap defineresource pop end end";
    std::string name;  // every part of a font has a name of its own
    for (int i = 0; i < 6; ++i, sum /= 26) {
        name += static_cast<char>('A' + sum % 26);
    }
    name += "+Dornix" + std::to_string(objects_.size());
    const Bytes file = used.font->subset(glyphs);
    const int data = add_stream("/Filter/FlateDecode/Length1 " + std::to_string(file.size()), pack(file));
    const FontFile::Bounds b = used.font->bounds();
    const int descriptor =
        add("<</Type/FontDescriptor/FontName/" + name + "/Flags 4/ItalicAngle 0/StemV 80/Ascent " +
            std::to_string(used.font->ascent()) + "/Descent " + std::to_string(used.font->descent()) +
            "/CapHeight 716/FontBBox[" + std::to_string(b.left) + " " + std::to_string(b.bottom) + " " +
            std::to_string(b.right) + " " + std::to_string(b.top) + "]/FontFile2 " + std::to_string(data) +
            " 0 R>>");
    const int glyph_places = add_stream("/Filter/FlateDecode", pack(places));
    const int characters = add_stream("/Filter/FlateDecode", pack(map));
    const int inner =
        add("<</Type/Font/Subtype/CIDFontType2/BaseFont/" + name +
            "/CIDSystemInfo<</Registry(Adobe)/Ordering(Identity)/Supplement 0>>/FontDescriptor " +
            std::to_string(descriptor) + " 0 R/DW 500/W[1[" + widths + "]]/CIDToGIDMap " +
            std::to_string(glyph_places) + " 0 R>>");
    return add("<</Type/Font/Subtype/Type0/BaseFont/" + name + "/Encoding/Identity-H/DescendantFonts[" +
               std::to_string(inner) + " 0 R]/ToUnicode " + std::to_string(characters) + " 0 R>>");
}

int Writer::write_picture(const Picture& p) {
    const std::string size = "/Type/XObject/Subtype/Image/Width " + std::to_string(p.width) + "/Height " +
                             std::to_string(p.height) + "/BitsPerComponent 8";
    std::string about = size + "/ColorSpace/" + p.colors + "/Filter/" + p.filter;
    if (!p.mask.empty()) {
        about += "/SMask " +
                 std::to_string(add_stream(size + "/ColorSpace/DeviceGray/Filter/FlateDecode", p.mask)) +
                 " 0 R";
    }
    return add_stream(about, p.data);
}

int Writer::write_bookmarks(const std::vector<int>& pages) {
    const int root = reserve();
    struct Node {
        int number, parent, first = 0, last = 0, before = 0, next = 0, inside = 0;
    };
    std::vector<Node> nodes{{root, 0}};
    std::vector<std::pair<int, size_t>> path{{0, 0}};  // level and place in nodes
    for (const Bookmark& mark : bookmarks_) {
        while (path.back().first >= mark.level && path.size() > 1) {
            path.pop_back();
        }
        const size_t parent = path.back().second, self = nodes.size();
        Node node{reserve(), nodes[parent].number};
        if (nodes[parent].last != 0) {
            node.before = nodes[parent].last;
            const auto elder = std::find_if(nodes.begin(), nodes.end(),
                                            [&](const Node& n) { return n.number == node.before; });
            elder->next = node.number;
        } else {
            nodes[parent].first = node.number;
        }
        nodes[parent].last = node.number;
        for (const auto& [level, i] : path) {
            ++nodes[i].inside;
        }
        nodes.push_back(node);
        path.emplace_back(mark.level, self);
    }
    const auto reference = [](const char* key, int number) {
        return number == 0 ? "" : key + std::to_string(number) + " 0 R";
    };
    for (size_t i = 0; i < nodes.size(); ++i) {
        const Node& n = nodes[i];
        std::string out = "<<" + reference("/First ", n.first) + reference("/Last ", n.last) +
                          reference("/Parent ", n.parent) + reference("/Prev ", n.before) +
                          reference("/Next ", n.next) +
                          (n.inside > 0 ? "/Count " + std::to_string(n.inside) : "");
        if (i > 0) {
            const Bookmark& mark = bookmarks_[i - 1];
            out += "/Title" + pdf_text(mark.title) + "/Dest[" + std::to_string(pages[mark.page]) +
                   " 0 R/XYZ 0 " + number(pages_[mark.page].box.height - mark.y) + " 0]";
        }
        set(n.number, out + ">>");
    }
    return root;
}

Bytes Writer::finish() {
    if (pages_.empty()) {
        add_page(595.276, 841.89);
    }
    objects_.clear();
    const int catalog = reserve(), tree = reserve(), resources = reserve();
    std::string fonts, images;
    for (size_t i = 0; i < fonts_.size(); ++i) {
        fonts += "/F" + std::to_string(i) + " " + std::to_string(write_font(fonts_[i])) + " 0 R";
    }
    for (size_t i = 0; i < pictures_.size(); ++i) {
        images += "/P" + std::to_string(i) + " " + std::to_string(write_picture(pictures_[i])) + " 0 R";
    }
    set(resources, "<</Font<<" + fonts + ">>/XObject<<" + images + ">>>>");
    std::vector<int> numbers;
    std::string kids;
    for (const Page& page : pages_) {
        const int content = add_stream("/Filter/FlateDecode", pack(page.content));
        std::string links;
        for (const auto& [box, address] : page.links) {
            links += "<</Type/Annot/Subtype/Link/Border[0 0 0]/Rect[" +
                     place(box.x, page.box.height - box.y - box.height) +
                     place(box.x + box.width, page.box.height - box.y) + "]/A<</S/URI/URI" +
                     pdf_address(address) + ">>>>";
        }
        numbers.push_back(add("<</Type/Page/Parent " + std::to_string(tree) + " 0 R/MediaBox[0 0 " +
                              place(page.box.width, page.box.height) + "]/Resources " +
                              std::to_string(resources) + " 0 R/Contents " + std::to_string(content) +
                              " 0 R" + (links.empty() ? "" : "/Annots[" + links + "]") + ">>"));
        kids += std::to_string(numbers.back()) + " 0 R ";
    }
    set(tree, "<</Type/Pages/Count " + std::to_string(pages_.size()) + "/Kids[" + kids + "]>>");
    set(catalog,
        "<</Type/Catalog/Pages " + std::to_string(tree) + " 0 R" +
            (bookmarks_.empty() ? "" : "/Outlines " + std::to_string(write_bookmarks(numbers)) + " 0 R") +
            (title_.empty() ? "" : "/ViewerPreferences<</DisplayDocTitle true>>") + ">>");
    const int info =
        add("<</Producer(Dornix Office)" + (title_.empty() ? "" : "/Title" + pdf_text(title_)) + ">>");

    Bytes out = "%PDF-1.7\n%\xE2\xE3\xCF\xD3\n";
    std::string table;
    for (size_t i = 0; i < objects_.size(); ++i) {
        table += str::format("%010llu 00000 n \n", static_cast<unsigned long long>(out.size()));
        out += std::to_string(i + 1) + " 0 obj\n" + objects_[i] + "\nendobj\n";
    }
    const size_t start = out.size(), count = objects_.size() + 1;
    return out + "xref\n0 " + std::to_string(count) + "\n0000000000 65535 f \n" + table +
           "trailer\n<</Size " + std::to_string(count) + "/Root " + std::to_string(catalog) + " 0 R/Info " +
           std::to_string(info) + " 0 R>>\nstartxref\n" + std::to_string(start) + "\n%%EOF\n";
}

}  // namespace dornix::pdf
