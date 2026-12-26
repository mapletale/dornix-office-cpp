#include "looks.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "dates.h"
#include "str.h"

namespace dornix::looks {
namespace {

const std::map<std::string, std::string> kFont = {
    {"red", "C00000"},  {"green", "00803C"},   {"blue", "1F4FBF"}, {"yellow", "B8860B"},
    {"cyan", "007F8F"}, {"magenta", "8B2FA0"}, {"gray", "808080"}, {"white", "FFFFFF"}};
const std::map<std::string, std::string> kFill = {
    {"red", "F8CBCB"},  {"green", "CDEBCF"},   {"blue", "CFE0F8"}, {"yellow", "FFF2B3"},
    {"cyan", "C9EEF0"}, {"magenta", "EBD3F3"}, {"gray", "E0E0E0"}, {"white", "FFFFFF"}};
constexpr const char* kLines[] = {"",
                                  "thin",
                                  "medium",
                                  "dashed",
                                  "dotted",
                                  "thick",
                                  "double",
                                  "hair",
                                  "mediumDashed",
                                  "dashDot",
                                  "mediumDashDot",
                                  "dashDotDot",
                                  "mediumDashDotDot",
                                  "slantDashDot"};
const std::map<int, const char*> kFormats = {
#include "number_formats.inc"
};

struct Rgb {
    int r, g, b;
};
std::optional<Rgb> parts(std::string_view rgb) {
    if (rgb.size() < 6) {
        return std::nullopt;
    }
    rgb.remove_prefix(rgb.size() - 6);
    if (rgb.find_first_not_of("0123456789abcdefABCDEF") != rgb.npos) {
        return std::nullopt;
    }
    const long v = std::strtol(std::string(rgb).c_str(), nullptr, 16);
    return Rgb{static_cast<int>(v >> 16), static_cast<int>(v >> 8 & 255), static_cast<int>(v & 255)};
}

std::string color_xml(const std::string& tag, const std::string& rgb) {
    return rgb.empty() ? "" : "<" + tag + " rgb=\"FF" + rgb + "\"/>";
}

const char* underline_name(int n) {
    return n == 2 ? "double" : n == 33 ? "singleAccounting" : n == 34 ? "doubleAccounting" : "single";
}

}  // namespace

std::string font_rgb(const std::string& color) {
    const auto found = kFont.find(color);
    return found == kFont.end() ? "000000" : found->second;
}

std::string fill_rgb(const std::string& color) {
    const auto found = kFill.find(color);
    return found == kFill.end() ? "FFFFFF" : found->second;
}

std::string hue(const std::string& rgb, bool fill) {
    const auto got = parts(rgb);
    if (!got) {
        return "";
    }
    const auto [r, g, b] = *got;
    const int hi = std::max({r, g, b}), lo = std::min({r, g, b});
    if (hi - lo < 24) {
        if (fill) {
            return lo > 245 || hi < 10 ? "" : "gray";
        }
        return hi < 90 ? "" : lo > 230 ? "white" : "gray";
    }
    const double d = hi - lo;
    double h = hi == r ? (g - b) / d : hi == g ? 2 + (b - r) / d : 4 + (r - g) / d;
    h = h < 0 ? h * 60 + 360 : h * 60;
    for (const auto& [limit, name] : {std::pair(22, "red"),
                                      {68, "yellow"},
                                      {165, "green"},
                                      {198, "cyan"},
                                      {262, "blue"},
                                      {335, "magenta"}}) {
        if (h < limit) {
            return name;
        }
    }
    return "red";
}

const Palette& usual_palette() {
    static const Palette all = {
        "000000", "FFFFFF", "FF0000", "00FF00", "0000FF", "FFFF00", "FF00FF", "00FFFF", "000000", "FFFFFF",
        "FF0000", "00FF00", "0000FF", "FFFF00", "FF00FF", "00FFFF", "800000", "008000", "000080", "808000",
        "800080", "008080", "C0C0C0", "808080", "9999FF", "993366", "FFFFCC", "CCFFFF", "660066", "FF8080",
        "0066CC", "CCCCFF", "000080", "FF00FF", "FFFF00", "00FFFF", "800080", "800000", "008080", "0000FF",
        "00CCFF", "CCFFFF", "CCFFCC", "FFFF99", "99CCFF", "FF99CC", "CC99FF", "FFCC99", "3366FF", "33CCCC",
        "99CC00", "FFCC00", "FF9900", "FF6600", "666699", "969696", "003366", "339966", "003300", "333300",
        "993300", "993366", "333399", "333333"};
    return all;
}

std::string tinted(const std::string& rgb, double tint) {
    const auto got = parts(rgb);
    if (!got || tint == 0) {
        return rgb;
    }
    // Only the lightness changes, as in HLS
    const double r = got->r / 255.0, g = got->g / 255.0, b = got->b / 255.0;
    const double hi = std::max({r, g, b}), lo = std::min({r, g, b}), l = (hi + lo) / 2, d = hi - lo;
    double h = 0, s = 0;
    if (d > 0) {
        s = l <= 0.5 ? d / (hi + lo) : d / (2 - hi - lo);
        h = hi == r ? (g - b) / d : hi == g ? 2 + (b - r) / d : 4 + (r - g) / d;
        h = h < 0 ? h / 6 + 1 : h / 6;
    }
    const double now = std::clamp(tint < 0 ? l * (1 + tint) : l * (1 - tint) + tint, 0.0, 1.0);
    const double q = now <= 0.5 ? now * (1 + s) : now + s - now * s, p = 2 * now - q;
    const auto channel = [&](double t) {
        t = t < 0 ? t + 1 : t > 1 ? t - 1 : t;
        const double v = t < 1.0 / 6   ? p + (q - p) * 6 * t
                         : t < 0.5     ? q
                         : t < 2.0 / 3 ? p + (q - p) * (2.0 / 3 - t) * 6
                                       : p;
        return static_cast<int>(std::lround(v * 255));
    };
    return str::format("%02X%02X%02X", channel(h + 1.0 / 3), channel(h), channel(h - 1.0 / 3));
}

std::optional<std::string> number_format(int id) {
    if (id == 14 || id == 22) {  // the date as it is usual in the country
        return dates::date_code() + (id == 22 ? " h:mm" : "");
    }
    const auto found = kFormats.find(id);
    return found == kFormats.end() ? std::nullopt : std::optional<std::string>(found->second);
}

int number_format(const std::string& code) {
    if (code.empty()) {
        return 0;
    }
    for (const auto& [id, text] : kFormats) {
        if (code == text && id != 14 && id != 22) {
            return id;
        }
    }
    return -1;
}

StylePtr with(CellStyle style, Extra extra) {
    static std::set<Extra> all;
    style.extra = nullptr;
    extra.was = intern(style);
    style.extra = &*all.insert(std::move(extra)).first;
    return intern(style);
}

namespace {

// <color rgb="FF1F4E79"/> in the element of a font or a filling
std::string color_in(const std::string& xml, const char* tag) {
    if (xml.empty()) {
        return "";
    }
    std::string out;
    dom::parse(xml).visit([&](const dom::Node& node) {
        if (node.local() == tag && out.empty()) {
            const std::string rgb = node.get("rgb");
            out = rgb.size() == 8 ? rgb.substr(2) : rgb;
        }
        return true;
    });
    return out.size() == 6 && parts(out) ? out : "";
}

// Many cells look the same: the XML of a look is read once.
std::string exact(const std::string& xml, const char* tag) {
    thread_local std::map<std::string, std::string> known;
    const auto [place, fresh] = known.try_emplace(xml);
    if (fresh) {
        place->second = color_in(xml, tag);
    }
    return place->second;
}

}  // namespace

std::string exact_color(const CellStyle& style) {
    if (style.color.empty()) {
        return "";
    }
    const bool same = style.extra != nullptr && style.extra->was->color == style.color;
    const std::string found = same ? exact(style.extra->font, "color") : "";
    return found.empty() ? font_rgb(style.color) : found;
}

std::string exact_fill(const CellStyle& style) {
    if (style.fill.empty()) {
        return "";
    }
    const bool same = style.extra != nullptr && style.extra->was->fill == style.fill;
    const std::string found = same ? exact(style.extra->fill, "fgColor") : "";
    return found.empty() ? fill_rgb(style.fill) : found;
}

StylePtr style(const Raw& raw) {
    CellStyle s;
    const std::string low = str::lower(raw.fmt);
    s.fmt = low == "general" ? "" : raw.fmt;
    s.bold = raw.bold;
    s.italic = raw.italic;
    s.underline = raw.underline != 0;
    s.align = raw.horizontal == 1                          ? "left"
              : raw.horizontal == 2 || raw.horizontal == 6 ? "center"
              : raw.horizontal == 3                        ? "right"
                                                           : "";
    s.color = hue(raw.color, false);
    s.fill = hue(raw.fill, true);
    s.wrap = raw.wrap;
    s.border = std::any_of(raw.lines.begin(), raw.lines.end(), [](const auto& l) { return l.first > 0; });
    const bool usual_font = raw.font_name.starts_with("Arial") || raw.font_name == "Calibri";
    if (s == CellStyle{} && usual_font && raw.size >= 10 && raw.size <= 11 && !raw.strike && raw.locked &&
        raw.turn == 0) {
        return plain();
    }
    Extra e;
    e.font = "<font>" + std::string(raw.bold ? "<b/>" : "") + (raw.italic ? "<i/>" : "") +
             (raw.strike ? "<strike/>" : "") +
             (raw.underline != 0 ? std::string("<u val=\"") + underline_name(raw.underline) + "\"/>" : "") +
             (raw.script == 1   ? "<vertAlign val=\"superscript\"/>"
              : raw.script == 2 ? "<vertAlign val=\"subscript\"/>"
                                : "") +
             "<sz val=\"" + str::shortest(std::clamp(raw.size, 1.0, 409.0)) + "\"/>" +
             color_xml("color", raw.color) +
             "<name val=" + dom::attr(raw.font_name.empty() ? "Calibri" : raw.font_name) + "/></font>";
    if (!raw.fill.empty()) {
        e.fill = "<fill><patternFill patternType=\"solid\">" + color_xml("fgColor", raw.fill) +
                 "</patternFill></fill>";
    }
    if (s.border) {
        e.border = "<border>";
        for (size_t i = 0; i < 4; ++i) {
            const char* side = std::array{"left", "right", "top", "bottom"}[i];
            const auto& [kind, color] = raw.lines[i];
            e.border += kind <= 0 ? std::string("<") + side + "/>"
                                  : std::string("<") + side + " style=\"" + kLines[std::min(kind, 13)] +
                                        "\">" + color_xml("color", color) + "</" + side + ">";
        }
        e.border += "<diagonal/></border>";
    }
    static constexpr const char* kAcross[] = {"",     "left",    "center",           "right",
                                              "fill", "justify", "centerContinuous", "distributed"};
    static constexpr const char* kDown[] = {"top", "center", "", "justify", "distributed"};
    std::string a;
    if (raw.horizontal > 0 && raw.horizontal < 8) {
        a += std::string(" horizontal=\"") + kAcross[raw.horizontal] + "\"";
    }
    if (raw.vertical >= 0 && raw.vertical < 5 && raw.vertical != 2) {
        a += std::string(" vertical=\"") + kDown[raw.vertical] + "\"";
    }
    if (raw.turn > 0 && (raw.turn <= 180 || raw.turn == 255)) {
        a += " textRotation=\"" + std::to_string(raw.turn) + "\"";
    }
    a += raw.wrap ? " wrapText=\"1\"" : "";
    a += raw.indent > 0 ? " indent=\"" + std::to_string(raw.indent) + "\"" : "";
    a += raw.shrink ? " shrinkToFit=\"1\"" : "";
    e.alignment = a.empty() ? "" : "<alignment" + a + "/>";
    if (!raw.locked || raw.hidden) {
        e.protection = std::string("<protection") + (raw.locked ? "" : " locked=\"0\"") +
                       (raw.hidden ? " hidden=\"1\"" : "") + "/>";
    }
    return with(s, std::move(e));
}

// ==================================================================== a new styles.xml
Table::Table(const std::string& usual_font) {
    fonts_.place(usual_font.empty()
                     ? "<font><sz val=\"11\"/><name val=\"Calibri\"/><family val=\"2\"/></font>"
                     : usual_font);
    fills_.place("<fill><patternFill patternType=\"none\"/></fill>");
    fills_.place("<fill><patternFill patternType=\"gray125\"/></fill>");
    borders_.place("<border><left/><right/><top/><bottom/><diagonal/></border>");
    xfs_.place("<xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\" xfId=\"0\"/>");
    known_[plain()] = 0;
}

int Table::List::place(const std::string& one) {
    const auto [found, added] = places.emplace(one, static_cast<int>(all.size()));
    if (added) {
        all.push_back(one);
    }
    return found->second;
}

int Table::number(StylePtr style) {
    if (const auto found = known_.find(style); found != known_.end()) {
        return found->second;
    }
    const CellStyle& s = *style;
    static const Extra kNone{"", "", "", "", "", plain()};
    const Extra& e = s.extra != nullptr ? *s.extra : kNone;
    const CellStyle& was = *e.was;

    std::string font = e.font.empty() ? fonts_.all[0] : e.font;
    if (s.bold != was.bold || s.italic != was.italic || s.underline != was.underline ||
        s.color != was.color) {
        dom::Node f = dom::parse(font);
        const auto turn = [&](const char* tag, bool on) {
            std::erase_if(f.kids, [&](const dom::Node& k) { return k.local() == tag; });
            if (on) {
                f.kids.insert(f.kids.begin(), dom::Node{tag, "", {}, {}});
            }
        };
        if (s.color != was.color) {
            std::erase_if(f.kids, [](const dom::Node& k) { return k.local() == "color"; });
            if (!s.color.empty()) {  // it has its place, before the name
                const auto before = std::find_if(f.kids.begin(), f.kids.end(), [](const dom::Node& k) {
                    return k.local() == "name" || k.local() == "family" || k.local() == "charset" ||
                           k.local() == "scheme";
                });
                f.kids.insert(before, dom::Node{"color", "", {{"rgb", "FF" + font_rgb(s.color)}}, {}});
            }
        }
        if (s.underline != was.underline) {
            turn("u", s.underline);
        }
        if (s.italic != was.italic) {
            turn("i", s.italic);
        }
        if (s.bold != was.bold) {
            turn("b", s.bold);
        }
        font = dom::write(f);
    }
    std::string fill = e.fill;
    if (s.fill != was.fill) {
        fill = s.fill.empty() ? ""
                              : "<fill><patternFill patternType=\"solid\">" +
                                    color_xml("fgColor", fill_rgb(s.fill)) + "</patternFill></fill>";
    }
    std::string border = e.border;
    if (s.border != was.border) {
        border.clear();
        if (s.border) {
            for (const char* side : {"left", "right", "top", "bottom"}) {
                border +=
                    std::string("<") + side + " style=\"thin\"><color rgb=\"FFA0A0A0\"/></" + side + ">";
            }
            border = "<border>" + border + "<diagonal/></border>";
        }
    }
    std::string alignment = e.alignment;
    if (s.align != was.align || s.wrap != was.wrap) {
        dom::Node a = alignment.empty() ? dom::Node{"alignment", "", {}, {}} : dom::parse(alignment);
        const auto put = [&](const char* name, const std::string& value) {
            std::erase_if(a.attributes, [&](const auto& x) { return x.first == name; });
            if (!value.empty()) {
                a.set(name, value);
            }
        };
        if (s.align != was.align) {
            put("horizontal", s.align);
        }
        if (s.wrap != was.wrap) {
            put("wrapText", s.wrap ? "1" : "");
        }
        alignment = a.attributes.empty() ? "" : dom::write(a);
    }
    int format = number_format(s.fmt);
    if (format < 0) {
        format = formats_.emplace(s.fmt, 164 + static_cast<int>(formats_.size())).first->second;
    }
    const int font_id = fonts_.place(font), fill_id = fill.empty() ? 0 : fills_.place(fill),
              border_id = border.empty() ? 0 : borders_.place(border);
    std::string xf = str::format("<xf numFmtId=\"%d\" fontId=\"%d\" fillId=\"%d\" borderId=\"%d\" xfId=\"0\"",
                                 format, font_id, fill_id, border_id);
    xf += format != 0 ? " applyNumberFormat=\"1\"" : "";
    xf += font_id != 0 ? " applyFont=\"1\"" : "";
    xf += fill_id != 0 ? " applyFill=\"1\"" : "";
    xf += border_id != 0 ? " applyBorder=\"1\"" : "";
    xf += !alignment.empty() ? " applyAlignment=\"1\"" : "";
    xf += !e.protection.empty() ? " applyProtection=\"1\"" : "";
    xf += alignment.empty() && e.protection.empty() ? "/>" : ">" + alignment + e.protection + "</xf>";
    return known_[style] = xfs_.place(xf);
}

Bytes Table::xml() const {
    Bytes out =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<styleSheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">";
    if (!formats_.empty()) {
        std::map<int, std::string> by_id;
        for (const auto& [code, id] : formats_) {
            by_id[id] = code;
        }
        out += "<numFmts count=\"" + std::to_string(by_id.size()) + "\">";
        for (const auto& [id, code] : by_id) {
            out += "<numFmt numFmtId=\"" + std::to_string(id) + "\" formatCode=" + dom::attr(code) + "/>";
        }
        out += "</numFmts>";
    }
    const auto list = [&](const char* tag, const std::vector<std::string>& all) {
        out += std::string("<") + tag + " count=\"" + std::to_string(all.size()) + "\">";
        for (const std::string& one : all) {
            out += one;
        }
        out += std::string("</") + tag + ">";
    };
    list("fonts", fonts_.all);
    list("fills", fills_.all);
    list("borders", borders_.all);
    out +=
        "<cellStyleXfs count=\"1\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" "
        "borderId=\"0\"/></cellStyleXfs>";
    list("cellXfs", xfs_.all);
    return out +
           "<cellStyles count=\"1\"><cellStyle name=\"Normal\" xfId=\"0\" "
           "builtinId=\"0\"/></cellStyles></styleSheet>";
}

std::string say(const std::set<Lost>& lost) {
    std::vector<std::string> out;
    for (const Lost l : lost) {
        switch (l) {
            case Lost::macros:
                out.push_back(_s("macros"));
                break;
            case Lost::pivot:
                out.push_back(_s("pivot tables"));
                break;
            case Lost::pictures:
                out.push_back(_s("pictures"));
                break;
            case Lost::slicers:
                out.push_back(_s("slicers"));
                break;
            case Lost::links:
                out.push_back(_s("links to other files"));
                break;
            case Lost::forms:
                out.push_back(_s("buttons and forms"));
                break;
            case Lost::conditional:
                out.push_back(_s("conditional formatting"));
                break;
            case Lost::charts:
                out.push_back(_s("some charts"));
                break;
            case Lost::arrays:
                out.push_back(_s("formulas for several cells at once"));
                break;
            case Lost::formulas:
                out.push_back(_s("some formulas"));
                break;
            case Lost::tables:
                out.push_back(_s("table styles"));
                break;
            case Lost::validation:
                out.push_back(_s("lists of allowed values"));
                break;
        }
    }
    return str::join(out, ", ");
}

}  // namespace dornix::looks
