// Writes PPTX: PowerPoint 2007 and everything after it.
#include <algorithm>
#include <cmath>
#include <map>

#include "deck.h"
#include "dom.h"
#include "picture.h"
#include "str.h"
#include "zip.h"

namespace dornix {
namespace {

using dom::attr;
using dom::x;
using markup::Align;
using markup::Block;
using markup::Blocks;
using markup::Marks;
using markup::Span;
using markup::Spans;
using str::format;

constexpr const char* kHeader = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n";
constexpr const char* kSpaces =
    R"(xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main" )"
    R"(xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships" )"
    R"(xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main")";
constexpr const char* kRelation = "http://schemas.openxmlformats.org/officeDocument/2006/relationships/";
constexpr const char* kCourier = R"(<a:latin typeface="Courier New"/><a:cs typeface="Courier New"/>)";
constexpr const char* kNoPoint = R"(<a:pPr marL="0" indent="0"><a:buNone/></a:pPr>)";
constexpr int kWidth = 12192000, kHeight = 6858000;  // of a slide, 12700 are one point
constexpr int kPoint = 127;                          // sizes of letters are in 1/100 of a point

struct Box {
    int x, y, width, height;
};
constexpr Box kTitle{700000, 380000, kWidth - 1400000, 950000};
constexpr Box kBody{700000, 1500000, kWidth - 1400000, 4800000};
constexpr Box kCoverTitle{1000000, 1700000, kWidth - 2000000, 1700000};
constexpr Box kCoverBody{1000000, 3600000, kWidth - 2000000, 2300000};
constexpr int kColumnGap = 400000, kGap = 120000;

std::string place(const Box& b, const char* tag = "a") {
    return format(R"(<%s:xfrm><a:off x="%d" y="%d"/><a:ext cx="%d" cy="%d"/></%s:xfrm>)", tag, b.x, b.y,
                  b.width, b.height, tag);
}

const char* algn(Align align) {
    return align == Align::center ? " algn=\"ctr\"" : align == Align::right ? " algn=\"r\"" : "";
}

struct Relation {
    std::string id, type, target;
};
std::string relations(const std::vector<Relation>& all) {
    std::string out =
        std::string(kHeader) +
        R"(<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">)";
    for (const Relation& r : all) {
        out += "<Relationship Id=\"" + r.id + "\" Type=\"" + (str::contains(r.type, "://") ? "" : kRelation) +
               r.type + "\" Target=" + attr(r.target) +
               (r.type == "hyperlink" ? " TargetMode=\"External\"" : "") + "/>";
    }
    return out + "</Relationships>";
}

std::string shape(int id, const std::string& name, const Box& box, const std::string& body,
                  const std::string& holder, const char* anchor = "t") {
    const bool free = holder.empty();
    return format(R"(<p:sp><p:nvSpPr><p:cNvPr id="%d" name=)", id) + attr(name) + "/><p:cNvSpPr" +
           (free ? " txBox=\"1\">" : "><a:spLocks noGrp=\"1\"/>") + "</p:cNvSpPr><p:nvPr>" + holder +
           "</p:nvPr></p:nvSpPr><p:spPr>" + place(box) +
           (free ? "<a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom>" : "") +
           "</p:spPr><p:txBody><a:bodyPr wrap=\"square\" anchor=\"" + anchor +
           "\"><a:normAutofit/></a:bodyPr><a:lstStyle/>" + (body.empty() ? "<a:p/>" : body) +
           "</p:txBody></p:sp>";
}

// ==================================================================== a slide
struct Media {
    std::vector<std::pair<std::string, std::string>> files;  // name in the archive, content
    std::map<std::string, size_t> known;                     // name in the presentation: number
};

class SlideWriter {
  public:
    SlideWriter(const Deck& deck, const Slide& slide, Media& media) : deck_(deck), media_(media) {
        const Spans title = markup::parse_inline(slide.title);
        const int width = str::width(slide.title);
        if (slide.cover) {
            shapes_ += shape(id_++, "Title 1", kCoverTitle,
                             paragraph(title, "<a:pPr algn=\"ctr\"/>", {width < 45 ? 4800 : 3600}),
                             "<p:ph type=\"ctrTitle\"/>", "b");
        } else {
            shapes_ += shape(id_++, "Title 1", kTitle, paragraph(title, "", {width < 50 ? 3600 : 2800}),
                             "<p:ph type=\"title\"/>", "ctr");
        }
        const std::vector<std::string> columns = slide.columns();
        Box box = slide.cover ? kCoverBody : kBody;
        if (columns.size() > 1) {
            box.width = (box.width - kColumnGap) / 2;
        }
        for (size_t i = 0; i < columns.size(); ++i) {
            const std::string holder = slide.cover ? "<p:ph type=\"subTitle\" idx=\"1\"/>"
                                                   : format(R"(<p:ph %sidx="%zu"/>)",
                                                            columns.size() > 1 ? "sz=\"half\" " : "", i + 1);
            column(columns[i], box, holder, slide.cover);
            box.x += box.width + kColumnGap;
        }
        xml = std::string(kHeader) + "<p:sld " + kSpaces + (slide.hidden ? " show=\"0\"" : "") +
              "><p:cSld><p:spTree>" + tree() + shapes_ +
              "</p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sld>";
    }

    static std::string tree() {
        return R"(<p:nvGrpSpPr><p:cNvPr id="1" name=""/><p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr><p:grpSpPr><a:xfrm><a:off x="0" y="0"/>)"
               R"(<a:ext cx="0" cy="0"/><a:chOff x="0" y="0"/><a:chExt cx="0" cy="0"/></a:xfrm></p:grpSpPr>)";
    }

    std::string xml;
    std::vector<Relation> relations;

  private:
    struct Look {
        int size = 0;
        const char* color = "";
        bool bold = false;
    };

    std::string run(const Span& span, const Look& look) {
        const Marks& m = span.marks;
        const bool russian =
            span.text.find("\xD0") != std::string::npos || span.text.find("\xD1") != std::string::npos;
        std::string about = russian ? " lang=\"ru-RU\"" : " lang=\"en-US\"";
        about += look.size > 0 ? format(" sz=\"%d\"", look.size) : "";
        about += m.bold || look.bold ? " b=\"1\"" : "";
        about += m.italic ? " i=\"1\"" : "";
        about += m.underline ? " u=\"sng\"" : "";
        about += m.strike ? " strike=\"sngStrike\"" : "";
        std::string inside = *look.color != 0 ? "<a:solidFill><a:schemeClr val=\"" + std::string(look.color) +
                                                    "\"/></a:solidFill>"
                                              : "";
        inside += m.code ? kCourier : "";
        for (const char* scheme : {"http:", "https:", "mailto:", "ftp:"}) {
            if (span.link.starts_with(scheme)) {
                inside += "<a:hlinkClick r:id=\"" + link(span.link) + "\"/>";
            }
        }
        const std::string look_of = "<a:rPr" + about + (inside.empty() ? "/>" : ">" + inside + "</a:rPr>");
        std::string out;
        bool first = true;
        for (const std::string& line : str::split(span.text, '\n')) {
            out += first ? "" : "<a:br>" + look_of + "</a:br>";
            out += line.empty()
                       ? ""
                       : "<a:r>" + look_of + "<a:t>" + x(str::replace(line, "\t", "    ")) + "</a:t></a:r>";
            first = false;
        }
        return out;
    }

    std::string link(const std::string& address) {
        for (const Relation& r : relations) {
            if (r.type == "hyperlink" && r.target == address) {
                return r.id;
            }
        }
        relations.push_back({"rIdL" + std::to_string(relations.size() + 1), "hyperlink", address});
        return relations.back().id;
    }

    std::string paragraph(const Spans& spans, const std::string& about, const Look& look) {
        std::string out = "<a:p>" + about;
        for (const Span& span : spans) {
            out += run(span, look);
        }
        return out + "</a:p>";
    }

    std::string paragraphs(const Blocks& blocks, int size) {
        std::string out;
        for (const Block& b : blocks) {
            const int step = size * 150;
            switch (b.kind) {
                case Block::item: {
                    static constexpr const char* kPoints[] = {"•", "–", "▪"};
                    const int depth = std::min(b.level, 7);
                    std::string point = std::string("<a:buFont typeface=\"Arial\"/><a:buChar char=\"") +
                                        kPoints[depth % 3] + "\"/>";
                    if (b.number) {
                        point = "<a:buFont typeface=\"+mj-lt\"/><a:buAutoNum type=\"arabicPeriod\"" +
                                (*b.number > 1 ? format(" startAt=\"%d\"", *b.number) : "") + "/>";
                    }
                    out += paragraph(b.spans,
                                     format(R"(<a:pPr lvl="%d" marL="%d" indent="-%d">)", depth,
                                            step * (depth + 1), step) +
                                         point + "</a:pPr>",
                                     {std::max(1200, size - 200 * depth)});
                    break;
                }
                case Block::heading:
                    out += paragraph(b.spans, kNoPoint, {size + 200, "accent1", true});
                    break;
                case Block::quote: {
                    Spans spans = b.spans;
                    for (Span& s : spans) {
                        s.marks.italic = true;
                    }
                    out += paragraph(
                        spans, format(R"(<a:pPr marL="%d" indent="0"><a:buNone/></a:pPr>)", step), {size});
                    break;
                }
                default:
                    out += paragraph(b.spans,
                                     std::string("<a:pPr marL=\"0\" indent=\"0\"") + algn(b.align) +
                                         "><a:buNone/></a:pPr>",
                                     {size});
            }
        }
        return out;
    }

    // How many lines the text takes if a line holds so many letters
    static double lines(const Blocks& blocks, int letters) {
        double out = 0;
        for (const Block& b : blocks) {
            const int room = std::max(8, letters - (b.kind == Block::item ? 4 + 3 * b.level : 0));
            for (const std::string& line : str::split(markup::plain(b.spans), '\n')) {
                out += std::max(1, (str::width(line) + room - 1) / room);
            }
            out += 0.35;
        }
        return out;
    }

    // The biggest letters with which the text fits
    static int fit(const Blocks& blocks, int width, int height) {
        for (const int size : {2800, 2400, 2000, 1800, 1600, 1400, 1200}) {
            if (lines(blocks, static_cast<int>(width / (size * kPoint * 0.52))) * size * kPoint * 1.2 <=
                height) {
                return size;
            }
        }
        return 1000;
    }

    void column(const std::string& text, Box box, std::string holder, bool cover) {
        std::vector<Chunk> parts = chunks(text);
        std::vector<double> weights;
        double total = 0;
        for (const Chunk& part : parts) {
            const double weight =
                part.kind == Chunk::text    ? std::max(1.0, lines(part.blocks, box.width / 125000))
                : part.kind == Chunk::code  ? static_cast<double>(part.blocks[0].lines.size()) * 0.7 + 1
                : part.kind == Chunk::table ? static_cast<double>(part.blocks[0].rows.size()) * 1.4
                                            : 7;
            weights.push_back(weight);
            total += weight;
        }
        const double room = box.height - kGap * (static_cast<double>(parts.size()) - 1);
        for (size_t i = 0; i < parts.size(); ++i) {
            Chunk& part = parts[i];
            box.height = std::max(kGap, static_cast<int>(room * weights[i] / total));
            if (part.kind == Chunk::text) {
                int size = fit(part.blocks, box.width - 200000, box.height - 100000);
                if (cover) {
                    size = std::min(size, 2400);
                    for (Block& b : part.blocks) {
                        b.align =
                            b.kind == Block::paragraph && b.align == Align::left ? Align::center : b.align;
                    }
                }
                shapes_ +=
                    shape(id_, "Content " + std::to_string(id_), box, paragraphs(part.blocks, size), holder);
                holder.clear();
            } else if (part.kind == Chunk::code) {
                shapes_ +=
                    shape(id_, "Code " + std::to_string(id_), box, code(part.blocks[0].lines, box), "");
            } else if (part.kind == Chunk::table) {
                shapes_ += table(part.blocks[0], box);
            } else {
                shapes_ += picture(part, box);
            }
            ++id_;
            box.y += box.height + kGap;
        }
    }

    std::string code(const std::vector<std::string>& all, const Box& box) {
        int widest = 1;
        for (const std::string& line : all) {
            widest = std::max(widest, str::width(line));
        }
        int size = 1800;
        while (size > 800 && (static_cast<double>(all.size()) * size * kPoint * 1.25 > box.height ||
                              widest * size * kPoint * 0.62 > box.width)) {
            size -= 100;
        }
        std::string out;
        for (const std::string& line : all) {
            out += paragraph({{line.empty() ? " " : line, {.code = true}, ""}}, kNoPoint, {size});
        }
        return out;
    }

    std::string table(const Block& b, const Box& box) {
        std::vector<int> widths(b.columns.size(), 4);
        int total = 0;
        for (size_t c = 0; c < widths.size(); ++c) {
            for (const auto& row : b.rows) {
                widths[c] = std::clamp(str::width(markup::plain(row[c])), widths[c], 40);
            }
            total += widths[c];
        }
        const int rows = static_cast<int>(b.rows.size());
        int size = 1800;
        while (size > 900 && rows * size * kPoint * 1.9 > box.height) {
            size -= 100;
        }
        const int height = std::min(box.height / rows, static_cast<int>(size * kPoint * 2.1));
        Box all = box;
        all.height = height * rows;
        std::string out =
            format(
                R"(<p:graphicFrame><p:nvGraphicFramePr><p:cNvPr id="%d" name="Table %d"/><p:cNvGraphicFramePr>)",
                id_, id_) +
            R"(<a:graphicFrameLocks noGrp="1"/></p:cNvGraphicFramePr><p:nvPr/></p:nvGraphicFramePr>)" +
            place(all, "p") +
            R"(<a:graphic><a:graphicData uri="http://schemas.openxmlformats.org/drawingml/2006/table"><a:tbl><a:tblPr firstRow="1"/><a:tblGrid>)";
        for (const int width : widths) {
            out += format("<a:gridCol w=\"%d\"/>",
                          static_cast<int>(static_cast<int64_t>(box.width) * width / total));
        }
        out += "</a:tblGrid>";
        std::string lines;
        for (const std::string side : {"lnL", "lnR", "lnT", "lnB"}) {
            lines +=
                "<a:" + side +
                R"( w="9525"><a:solidFill><a:schemeClr val="tx1"><a:alpha val="35000"/></a:schemeClr></a:solidFill></a:)" +
                side + ">";
        }
        for (size_t r = 0; r < b.rows.size(); ++r) {
            out += format("<a:tr h=\"%d\">", height);
            for (size_t c = 0; c < b.rows[r].size(); ++c) {
                const bool head = r == 0;
                out += "<a:tc><a:txBody><a:bodyPr/><a:lstStyle/>" +
                       paragraph(b.rows[r][c],
                                 std::string("<a:pPr marL=\"0\" indent=\"0\"") + algn(b.columns[c]) +
                                     "><a:buNone/></a:pPr>",
                                 {size, head ? "bg1" : "tx1", head}) +
                       "</a:txBody><a:tcPr anchor=\"ctr\">" + lines +
                       (head ? "<a:solidFill><a:schemeClr val=\"accent1\"/></a:solidFill>" : "<a:noFill/>") +
                       "</a:tcPr></a:tc>";
            }
            out += "</a:tr>";
        }
        return out + "</a:tbl></a:graphicData></a:graphic></p:graphicFrame>";
    }

    std::string picture(const Chunk& part, const Box& box) {
        const Bytes data = deck_.picture(part.name);
        const auto size = pictures::size_of(data);
        if (!size) {
            return shape(id_, "Picture " + std::to_string(id_), box,
                         paragraph({{"[" + (part.alt.empty() ? part.name : part.alt) + "]", {}, ""}},
                                   "<a:pPr algn=\"ctr\"/>", {1800}),
                         "", "ctr");
        }
        if (!media_.known.contains(part.name)) {
            media_.known[part.name] = media_.files.size();
            media_.files.emplace_back("image" + std::to_string(media_.files.size() + 1) + "." + size->type,
                                      data);
        }
        const size_t number = media_.known[part.name];
        const std::string id = "rIdP" + std::to_string(number + 1),
                          target = "../media/" + media_.files[number].first;
        if (std::none_of(relations.begin(), relations.end(), [&](const Relation& r) { return r.id == id; })) {
            relations.push_back({id, "image", target});
        }
        const double scale = std::min(static_cast<double>(box.width) / size->width,
                                      static_cast<double>(box.height) / size->height);
        Box where{0, 0, static_cast<int>(size->width * scale), static_cast<int>(size->height * scale)};
        where.x = box.x + (box.width - where.width) / 2;
        where.y = box.y + (box.height - where.height) / 2;
        return format(R"(<p:pic><p:nvPicPr><p:cNvPr id="%d" name=)", id_) +
               attr(part.name.substr(part.name.find_last_of("/\\") + 1)) + " descr=" + attr(part.alt) +
               R"(/><p:cNvPicPr><a:picLocks noChangeAspect="1"/></p:cNvPicPr><p:nvPr/></p:nvPicPr><p:blipFill><a:blip r:embed=")" +
               id + R"("/><a:stretch><a:fillRect/></a:stretch></p:blipFill><p:spPr>)" + place(where) +
               R"(<a:prstGeom prst="rect"><a:avLst/></a:prstGeom></p:spPr></p:pic>)";
    }

    const Deck& deck_;
    Media& media_;
    int id_ = 2;
    std::string shapes_;
};

// ==================================================================== what all slides share
std::string theme_xml(const DeckTheme& theme) {
    const auto color = [](const char* name, uint32_t rgb) {
        return format(R"(<a:%s><a:srgbClr val="%06X"/></a:%s>)", name, rgb, name);
    };
    const std::string solid = "<a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill>";
    const std::string line = "<a:ln w=\"9525\">" + solid + "</a:ln>";
    std::string fonts;
    for (const std::string font : {"majorFont", "minorFont"}) {
        fonts += "<a:" + font +
                 R"(><a:latin typeface="Calibri"/><a:ea typeface=""/><a:cs typeface=""/></a:)" + font + ">";
    }
    const std::string name = theme.name;
    return std::string(kHeader) +
           R"(<a:theme xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main" name="Dornix )" +
           name + R"("><a:themeElements><a:clrScheme name=")" + name + "\">" + color("dk1", theme.text) +
           color("lt1", theme.background) + color("dk2", theme.title) + color("lt2", theme.background) +
           color("accent1", theme.accent) + color("accent2", theme.title) + color("accent3", 0x4CA66B) +
           color("accent4", 0xD9822B) + color("accent5", 0x8B5FBF) + color("accent6", 0x777777) +
           color("hlink", theme.accent) + color("folHlink", theme.accent) +
           "</a:clrScheme><a:fontScheme name=\"Dornix\">" + fonts +
           "</a:fontScheme><a:fmtScheme name=\"Dornix\"><a:fillStyleLst>" + str::repeat(solid, 3) +
           "</a:fillStyleLst><a:lnStyleLst>" + str::repeat(line, 3) + "</a:lnStyleLst><a:effectStyleLst>" +
           str::repeat("<a:effectStyle><a:effectLst/></a:effectStyle>", 3) +
           "</a:effectStyleLst><a:bgFillStyleLst>" + str::repeat(solid, 3) +
           "</a:bgFillStyleLst></a:fmtScheme></a:themeElements></a:theme>";
}

constexpr const char* kColorMap =
    R"(<p:clrMap bg1="lt1" tx1="dk1" bg2="lt2" tx2="dk2" accent1="accent1" accent2="accent2" accent3="accent3" accent4="accent4" )"
    R"(accent5="accent5" accent6="accent6" hlink="hlink" folHlink="folHlink"/>)";

std::string background(const char* color) {
    return std::string("<p:bg><p:bgPr><a:solidFill>") + color +
           "</a:solidFill><a:effectLst/></p:bgPr></p:bg>";
}

std::string levels(bool points) {
    std::string out;
    for (int i = 1; i < 10; ++i) {
        out +=
            format(R"(<a:lvl%dpPr marL="%d" indent="%d" algn="l"><a:spcBef><a:spcPts val="600"/></a:spcBef>)",
                   i, points ? 285750 * i : 0, points ? -285750 : 0) +
            (points ? R"(<a:buFont typeface="Arial"/><a:buChar char="•"/>)" : "<a:buNone/>") +
            format(
                R"(<a:defRPr sz="%d"><a:solidFill><a:schemeClr val="tx1"/></a:solidFill><a:latin typeface="+mn-lt"/></a:defRPr></a:lvl%dpPr>)",
                std::max(1400, 2800 - 400 * (i - 1)), i);
    }
    return out;
}

std::string master() {
    const auto sample = [](const std::string& text) {
        return R"(<a:p><a:r><a:rPr lang="en-US"/><a:t>)" + text + "</a:t></a:r></a:p>";
    };
    std::string layouts;
    for (unsigned i = 0; i < 3; ++i) {
        layouts += format(R"(<p:sldLayoutId id="%u" r:id="rId%u"/>)", 2147483649U + i, i + 1);
    }
    return std::string(kHeader) + "<p:sldMaster " + kSpaces + "><p:cSld>" +
           background("<a:schemeClr val=\"bg1\"/>") + "<p:spTree>" + SlideWriter::tree() +
           shape(2, "Title", kTitle, sample("Title"), "<p:ph type=\"title\"/>", "ctr") +
           shape(3, "Text", kBody, sample("Text"), "<p:ph type=\"body\" idx=\"1\"/>") +
           "</p:spTree></p:cSld>" + kColorMap + "<p:sldLayoutIdLst>" + layouts +
           R"(</p:sldLayoutIdLst><p:txStyles><p:titleStyle><a:lvl1pPr algn="l"><a:buNone/><a:defRPr sz="3600" b="1"><a:solidFill>)"
           R"(<a:schemeClr val="tx2"/></a:solidFill><a:latin typeface="+mj-lt"/></a:defRPr></a:lvl1pPr></p:titleStyle><p:bodyStyle>)" +
           levels(true) + "</p:bodyStyle><p:otherStyle>" + levels(false) +
           "</p:otherStyle></p:txStyles></p:sldMaster>";
}

std::string layout(const std::string& kind, const std::string& name) {
    std::string shapes;
    if (kind == "title") {
        shapes = shape(2, "Title", kCoverTitle, "", "<p:ph type=\"ctrTitle\"/>", "b") +
                 shape(3, "Subtitle", kCoverBody, "", "<p:ph type=\"subTitle\" idx=\"1\"/>");
    } else {
        shapes = shape(2, "Title", kTitle, "", "<p:ph type=\"title\"/>", "ctr");
        Box box = kBody;
        if (kind == "obj") {
            shapes += shape(3, "Content", box, "", "<p:ph idx=\"1\"/>");
        } else {
            box.width = (box.width - kColumnGap) / 2;
            shapes += shape(3, "Content 1", box, "", "<p:ph sz=\"half\" idx=\"1\"/>");
            box.x += box.width + kColumnGap;
            shapes += shape(4, "Content 2", box, "", "<p:ph sz=\"half\" idx=\"2\"/>");
        }
    }
    return std::string(kHeader) + "<p:sldLayout " + kSpaces + " type=\"" + kind +
           "\" preserve=\"1\"><p:cSld name=\"" + name + "\"><p:spTree>" + SlideWriter::tree() + shapes +
           "</p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sldLayout>";
}

std::string notes_xml(const std::string& notes) {
    std::string text;
    for (const std::string& line : str::split(notes, '\n')) {
        text += line.empty() ? "<a:p/>"
                             : "<a:p><a:r><a:rPr lang=\"en-US\"/><a:t>" + x(line) + "</a:t></a:r></a:p>";
    }
    return std::string(kHeader) + "<p:notes " + kSpaces + "><p:cSld><p:spTree>" + SlideWriter::tree() +
           R"(<p:sp><p:nvSpPr><p:cNvPr id="3" name="Notes"/><p:cNvSpPr><a:spLocks noGrp="1"/></p:cNvSpPr><p:nvPr><p:ph type="body" idx="1"/>)"
           "</p:nvPr></p:nvSpPr><p:spPr/><p:txBody><a:bodyPr/><a:lstStyle/>" +
           text +
           "</p:txBody></p:sp></p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:notes>";
}

}  // namespace

Bytes write_pptx(const Deck& deck) {
    std::vector<zip::File> parts;
    std::string types;
    const auto add = [&](const std::string& name, std::string content, const std::string& type = "") {
        parts.push_back({name, std::move(content)});
        if (!type.empty()) {
            const bool is_full = str::contains(type, "/");
            types +=
                "<Override PartName=\"/" + name + "\" ContentType=\"" +
                (is_full ? type
                         : "application/vnd.openxmlformats-officedocument.presentationml." + type + "+xml") +
                "\"/>";
        }
    };
    const std::string theme_type = "application/vnd.openxmlformats-officedocument.theme+xml";
    add("ppt/theme/theme1.xml", theme_xml(deck_theme(deck.theme)), theme_type);
    add("ppt/slideMasters/slideMaster1.xml", master(), "slideMaster");
    std::vector<Relation> of_master;
    static constexpr std::pair<const char*, const char*> kLayouts[] = {
        {"title", "Title Slide"}, {"obj", "Title and Content"}, {"twoObj", "Two Content"}};
    int i = 0;
    for (const auto& [kind, name] : kLayouts) {
        const std::string file = "slideLayout" + std::to_string(++i) + ".xml";
        of_master.push_back({"rId" + std::to_string(i), "slideLayout", "../slideLayouts/" + file});
        add("ppt/slideLayouts/" + file, layout(kind, name), "slideLayout");
        add("ppt/slideLayouts/_rels/" + file + ".rels",
            relations({{"rId1", "slideMaster", "../slideMasters/slideMaster1.xml"}}));
    }
    of_master.push_back({"rId4", "theme", "../theme/theme1.xml"});
    add("ppt/slideMasters/_rels/slideMaster1.xml.rels", relations(of_master));

    const bool has_notes = std::any_of(deck.slides.begin(), deck.slides.end(),
                                       [](const Slide& s) { return !str::is_blank(s.notes); });
    if (has_notes) {
        add("ppt/notesMasters/notesMaster1.xml",
            std::string(kHeader) + "<p:notesMaster " + kSpaces + "><p:cSld>" +
                background("<a:srgbClr val=\"FFFFFF\"/>") + "<p:spTree>" + SlideWriter::tree() +
                shape(3, "Notes", {685800, 4400550, 5486400, 3600450}, "",
                      "<p:ph type=\"body\" idx=\"1\"/>") +
                "</p:spTree></p:cSld>" + kColorMap + "</p:notesMaster>",
            "notesMaster");
        add("ppt/notesMasters/_rels/notesMaster1.xml.rels",
            relations({{"rId1", "theme", "../theme/theme2.xml"}}));
        add("ppt/theme/theme2.xml", theme_xml(deck_theme("Light")), theme_type);
    }
    Media media;
    std::string ids;
    std::vector<Relation> of_deck;
    i = 0;
    for (const Slide& slide : deck.slides) {
        const std::string number = std::to_string(++i), file = "slide" + number + ".xml";
        SlideWriter made(deck, slide, media);
        const int kind = slide.cover ? 1 : slide.columns().size() > 1 ? 3 : 2;
        made.relations.insert(made.relations.begin(),
                              {"rId1", "slideLayout", format("../slideLayouts/slideLayout%d.xml", kind)});
        add("ppt/slides/" + file, std::move(made.xml), "slide");
        if (!str::is_blank(slide.notes)) {
            const std::string notes = "notesSlide" + number + ".xml";
            add("ppt/notesSlides/" + notes, notes_xml(slide.notes), "notesSlide");
            add("ppt/notesSlides/_rels/" + notes + ".rels",
                relations({{"rId1", "notesMaster", "../notesMasters/notesMaster1.xml"},
                           {"rId2", "slide", "../slides/" + file}}));
            made.relations.push_back({"rIdN", "notesSlide", "../notesSlides/" + notes});
        }
        add("ppt/slides/_rels/" + file + ".rels", relations(made.relations));
        ids += format(R"(<p:sldId id="%d" r:id="rId%d"/>)", 255 + i, i);
        of_deck.push_back({"rId" + number, "slide", "slides/" + file});
    }
    add("ppt/presentation.xml",
        std::string(kHeader) + "<p:presentation " + kSpaces +
            R"(><p:sldMasterIdLst><p:sldMasterId id="2147483648" r:id="rIdM"/></p:sldMasterIdLst>)" +
            (has_notes ? "<p:notesMasterIdLst><p:notesMasterId r:id=\"rIdN\"/></p:notesMasterIdLst>" : "") +
            "<p:sldIdLst>" + ids + "</p:sldIdLst>" +
            format(R"(<p:sldSz cx="%d" cy="%d"/><p:notesSz cx="6858000" cy="9144000"/></p:presentation>)",
                   kWidth, kHeight),
        "presentation.main");
    of_deck.push_back({"rIdM", "slideMaster", "slideMasters/slideMaster1.xml"});
    of_deck.push_back({"rIdT", "theme", "theme/theme1.xml"});
    if (has_notes) {
        of_deck.push_back({"rIdN", "notesMaster", "notesMasters/notesMaster1.xml"});
    }
    add("ppt/_rels/presentation.xml.rels", relations(of_deck));
    add("_rels/.rels",
        relations(
            {{"rId1", "officeDocument", "ppt/presentation.xml"},
             {"rId2", "extended-properties", "docProps/app.xml"},
             {"rId3", "http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties",
              "docProps/core.xml"}}));
    add("docProps/app.xml",
        std::string(kHeader) +
            format(
                R"(<Properties xmlns="http://schemas.openxmlformats.org/officeDocument/2006/extended-properties">)"
                "<Application>Dornix Office</Application><Slides>%d</Slides></Properties>",
                i),
        "application/vnd.openxmlformats-officedocument.extended-properties+xml");
    add("docProps/core.xml",
        std::string(kHeader) +
            R"(<cp:coreProperties xmlns:cp="http://schemas.openxmlformats.org/package/2006/metadata/core-properties" )"
            R"(xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:title>)" +
            x(deck.heading()) + "</dc:title></cp:coreProperties>",
        "application/vnd.openxmlformats-package.core-properties+xml");
    for (const auto& [name, data] : media.files) {
        parts.push_back({"ppt/media/" + name, data, true});
    }
    std::string usual;
    for (const std::string type : {"png", "jpeg", "gif"}) {
        usual += "<Default Extension=\"" + type + "\" ContentType=\"image/" + type + "\"/>";
    }
    parts.insert(
        parts.begin(),
        {"[Content_Types].xml",
         std::string(kHeader) +
             R"(<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">)"
             R"(<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>)"
             R"(<Default Extension="xml" ContentType="application/xml"/>)" +
             usual + types + "</Types>"});
    return zip::pack(parts);
}

}  // namespace dornix
