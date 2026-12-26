// Reads PPTX: texts, lists, tables, pictures, notes; charts as tables of their numbers.
#include <algorithm>
#include <map>
#include <set>

#include "builder.h"
#include "deck.h"
#include "dom.h"
#include "package.h"
#include "picture.h"
#include "str.h"

namespace dornix {
namespace {

using dom::Node;
using markup::Align;
using markup::Block;
using markup::Blocks;
using markup::Span;
using markup::Spans;

constexpr size_t kBiggestPicture = 50 << 20;
constexpr int kMostPoints = 1000;  // of a chart
constexpr double kUsualWidth = 12192000, kNear = 900000;

using Relations = std::map<std::string, Package::Relation>;

std::string target(const Relations& relations, const std::string& id) {
    const auto found = relations.find(id);
    return found == relations.end() ? "" : found->second.target;
}

Align align_of(const Node* about) {
    const std::string how = about == nullptr ? "" : about->get("algn");
    return how == "ctr" ? Align::center : how == "r" ? Align::right : Align::left;
}

class Reader {
  public:
    explicit Reader(const Package& package) : package_(package), main_(package.main_part()) {
        const auto top = package.xml(main_);
        if (!top) {
            throw FormatError(_s("The file is damaged or is not a presentation"));
        }
        const Relations relations = package.relations(main_);
        if (const auto app = package.xml("docProps/app.xml")) {
            const Node* name = app->first("Application");
            for (const Node& k : app->kids) {
                name = k.local() == "Application" ? &k : name;
            }
            out.is_own = name != nullptr && name->all_text() == "Dornix Office";
        }
        for (const auto& [id, r] : relations) {
            if (const auto theme = r.type == "theme" && out.is_own ? package.xml(r.target) : std::nullopt) {
                out.theme = str::replace(theme->get("name"), "Dornix ", "");
            }
        }
        if (const Node* size = top->child("p:sldSz")) {
            width_ = std::max(1, size->number("cx", static_cast<int>(kUsualWidth)));
        }
        const Node* list = top->child("p:sldIdLst");
        for (const Node* id : list == nullptr ? std::vector<const Node*>() : list->all("p:sldId")) {
            slide(target(relations, id->get("r:id")));
        }
    }

    Presentation out;

  private:
    // ---------------------------------------------------------------- texts
    static Spans spans_of(const Node& p, const Relations& relations) {
        Spans all;
        for (const Node& r : p.kids) {
            if (r.is("a:br")) {
                all.push_back({"\n", {}, ""});
            } else if (r.is("a:r") || r.is("a:fld")) {
                const Node* text = r.child("a:t");
                if (text == nullptr) {
                    continue;
                }
                Span span{str::replace(text->all_text(), "\x0b", "\n"), {}, ""};
                if (const Node* look = r.child("a:rPr")) {
                    const Node* font = look->child("a:latin");
                    const Node* link = look->child("a:hlinkClick");
                    span.link = link == nullptr ? "" : target(relations, link->get("r:id"));
                    const bool is_outside = str::contains(span.link, ":");  // not another slide
                    span.link = is_outside ? span.link : "";
                    span.marks = {.bold = look->flag("b", false),
                                  .code = font != nullptr && documents::is_fixed_font(font->get("typeface")),
                                  .italic = look->flag("i", false),
                                  .strike = look->get("strike", "noStrike") != "noStrike",
                                  .underline = look->get("u", "none") != "none" && span.link.empty()};
                }
                all.push_back(std::move(span));
            } else if (r.local() == "m" || r.is("mc:AlternateContent")) {  // a formula
                std::string text;
                r.visit([&](const Node& n) {
                    text += n.is("m:t") ? n.all_text() : "";
                    return !n.is("mc:Fallback");
                });
                all.push_back({text, {}, ""});
            }
        }
        return markup::join(all);
    }

    // Headings and quotations as write_pptx() makes them
    static std::optional<Block> own_block(const Node& p, const Node* about, Spans spans) {
        if (about == nullptr || about->child("a:buNone") == nullptr) {
            return std::nullopt;
        }
        const Node* color = p.at("a:r/a:rPr/a:solidFill/a:schemeClr");
        const bool heading = color != nullptr && color->get("val") == "accent1",
                   quote = about->number("marL") > 0;
        for (Span& s : spans) {
            s.marks.bold = s.marks.bold && !heading;
            s.marks.italic = s.marks.italic && !quote;
        }
        spans = markup::join(spans);
        return heading ? std::optional(Block::of_heading(3, spans))
               : quote ? std::optional(Block::of_quote(spans))
                       : std::nullopt;
    }

    // points: is a paragraph an item of a list if nothing else is said?
    Blocks blocks_of(const Node& body, const Relations& relations, bool points) const {
        Blocks blocks;
        std::map<int, int> count;
        const Node* style = body.child("a:lstStyle");
        for (const Node* p : body.all("a:p")) {
            const Spans spans = spans_of(*p, relations);
            if (markup::is_blank(spans)) {
                count.clear();
                continue;
            }
            const Node* about = p->child("a:pPr");
            if (auto own = out.is_own ? own_block(*p, about, spans) : std::nullopt) {
                blocks.push_back(std::move(*own));
                count.clear();
                continue;
            }
            const int depth = about == nullptr ? 0 : std::clamp(about->number("lvl"), 0, 8);
            const Node* number = nullptr;
            bool item = points;
            for (const Node* from :
                 {style == nullptr ? nullptr : style->child("a:lvl" + std::to_string(depth + 1) + "pPr"),
                  about}) {
                if (from == nullptr) {
                    continue;
                }
                if (from->child("a:buNone") != nullptr) {
                    item = false;
                    number = nullptr;
                } else if (from->child("a:buChar") != nullptr || from->child("a:buBlip") != nullptr) {
                    item = true;
                    number = nullptr;
                } else if (from->child("a:buAutoNum") != nullptr) {
                    item = true;
                    number = from->child("a:buAutoNum");
                }
            }
            if (!item) {
                blocks.push_back(Block::of_text(spans, align_of(about)));
                count.clear();
                continue;
            }
            std::optional<int> value;
            if (number != nullptr) {
                const int start = std::clamp(number->number("startAt", 1), 1, 9999);
                const auto last = count.find(depth);
                value = last != count.end() && start <= last->second + 1 ? last->second + 1 : start;
                count[depth] = *value;
            }
            std::erase_if(count, [&](const auto& entry) { return entry.first > depth; });
            blocks.push_back(Block::of_item(depth, value, spans));
        }
        find_code(blocks);
        markup::tidy_depths(blocks);
        return blocks;
    }

    // ---------------------------------------------------------------- a slide
    struct State {
        std::string part;
        Relations relations;
        std::map<std::string, Placed> places;  // where the layout puts what the slide does not place itself
        Slide slide;
        bool has_title = false;
        std::vector<Placed> found;
    };

    static std::optional<Placed> offset(const Node& el) {
        const Node* off = el.first("a:off");
        if (off == nullptr) {
            return std::nullopt;
        }
        return Placed{str::to_double(off->get("x", "0")), str::to_double(off->get("y", "0")), ""};
    }

    static Placed place(const State& s, const Node& el, const Node* holder) {
        if (const auto own = offset(el)) {
            return *own;
        }
        const auto usual = holder == nullptr ? s.places.end() : s.places.find(holder->get("idx", "0"));
        return usual == s.places.end() ? Placed() : usual->second;
    }

    void slide(const std::string& part) {
        const auto root = part.empty() ? std::nullopt : package_.xml(part);
        if (!root) {
            return;
        }
        State s{.part = part,
                .relations = package_.relations(part),
                .places = {},
                .slide = {},
                .has_title = false,
                .found = {}};
        bool two_columns = false;
        for (const auto& [id, r] : s.relations) {
            const auto layout = r.type == "slideLayout" ? package_.xml(r.target) : std::nullopt;
            if (!layout) {
                continue;
            }
            two_columns = layout->get("type") == "twoObj";
            layout->visit([&](const Node& el) {
                const Node* holder = el.is("p:sp") ? el.first("p:ph") : nullptr;
                if (const auto at = holder == nullptr ? std::nullopt : offset(el)) {
                    s.places[holder->get("idx", "0")] = *at;
                }
                return !el.is("p:sp");
            });
        }
        if (const Node* tree = root->at("p:cSld/p:spTree")) {
            walk(s, *tree);
        }
        if (s.slide.title.empty() && !out.is_own) {
            s.slide.title = title_from(s.found);
        }
        s.slide.body = arrange(s.found, {.width = width_,
                                         .near = kNear * width_ / kUsualWidth,
                                         .cover = s.slide.cover,
                                         .two_columns = two_columns,
                                         .in_order = out.is_own});
        for (const auto& [id, r] : s.relations) {
            if (const auto notes = r.type == "notesSlide" ? package_.xml(r.target) : std::nullopt) {
                s.slide.notes = notes_of(*notes);
            }
        }
        s.slide.hidden = !root->flag("show", true);
        out.slides.push_back(std::move(s.slide));
    }

    static std::string notes_of(const Node& root) {
        std::string text;
        root.visit([&](const Node& el) {
            if (!el.is("p:sp")) {
                return true;
            }
            const Node *holder = el.first("p:ph"), *body = el.child("p:txBody");
            if (holder != nullptr && holder->get("type") == "body" && body != nullptr) {
                std::vector<std::string> lines;
                for (const Node* p : body->all("a:p")) {
                    lines.push_back(markup::plain(spans_of(*p, {})));
                }
                text = str::trim(str::join(lines, "\n"), "\n");
            }
            return false;
        });
        return text;
    }

    void walk(State& s, const Node& tree) {
        for (const Node& el : tree.kids) {
            if (el.is("p:grpSp")) {
                walk(s, el);
            } else if (el.is("mc:AlternateContent")) {  // a new kind of thing and how old programs should
                                                        // show it
                if (!el.kids.empty()) {
                    walk(s, el.kids.back());
                }
            } else if (el.is("p:sp") || el.is("p:cxnSp")) {
                shape(s, el);
            } else if (el.is("p:graphicFrame")) {
                frame(s, el);
            } else if (el.is("p:pic")) {
                picture(s, el);
            }
        }
    }

    void shape(State& s, const Node& el) {
        const Node* body = el.child("p:txBody");
        if (body == nullptr) {
            return;
        }
        const Node* holder = el.at("p:nvSpPr/p:nvPr/p:ph");
        const std::string kind = holder == nullptr ? "" : holder->get("type", "obj");
        if (kind == "dt" || kind == "ftr" || kind == "sldNum" || kind == "hdr") {
            return;
        }
        if ((kind == "title" || kind == "ctrTitle") && !s.has_title) {
            Spans spans;
            for (const Node* p : body->all("a:p")) {
                if (!spans.empty()) {
                    spans.push_back({" ", {}, ""});
                }
                const Spans more = spans_of(*p, s.relations);
                spans.insert(spans.end(), more.begin(), more.end());
            }
            s.slide.title = title_text(spans);
            s.slide.cover = kind == "ctrTitle";
            s.has_title = !s.slide.title.empty();
            return;
        }
        Blocks blocks = blocks_of(*body, s.relations, kind == "body" || kind == "obj");
        for (Block& b : blocks) {  // in boxes of a drawing the middle is usual and says nothing
            b.align = b.align == Align::center && !out.is_own ? Align::left : b.align;
            b.align = kind == "subTitle" ? Align::left : b.align;
        }
        add(s, place(s, el, holder), slide_text(blocks));
    }

    static void add(State& s, Placed at, std::string text) {
        if (!text.empty()) {
            at.text = std::move(text);
            s.found.push_back(std::move(at));
        }
    }

    void frame(State& s, const Node& el) {
        const Node* off = el.at("p:xfrm/a:off");
        const Placed at = off == nullptr
                              ? Placed()
                              : Placed{str::to_double(off->get("x")), str::to_double(off->get("y")), ""};
        const Node* table = el.first("a:tbl");
        if (table == nullptr) {
            add(s, at, drawn(s, el));
            return;
        }
        std::vector<std::vector<Spans>> rows;
        std::vector<Align> columns;
        for (const Node* tr : table->all("a:tr")) {
            std::vector<Spans> row;
            for (const Node* tc : tr->all("a:tc")) {
                Spans cell;
                tc->visit([&](const Node& p) {
                    if (!p.is("a:p")) {
                        return true;
                    }
                    if (!cell.empty()) {
                        cell.push_back({"\n", {}, ""});
                    }
                    const Spans more = spans_of(p, s.relations);
                    cell.insert(cell.end(), more.begin(), more.end());
                    if (row.size() >= columns.size()) {
                        columns.push_back(align_of(p.child("a:pPr")));
                    }
                    return false;
                });
                for (Span& t : cell) {
                    t.marks.bold = t.marks.bold && !rows.empty();
                }
                markup::trim(cell);
                row.push_back(std::move(cell));
            }
            rows.push_back(std::move(row));
        }
        if (!rows.empty()) {
            add(s, at, markup::show({Block::of_table(std::move(rows), std::move(columns))}));
        }
    }

    void picture(State& s, const Node& el) {
        const Node* blip = el.first("a:blip");
        const std::string name = blip == nullptr ? "" : target(s.relations, blip->get("r:embed"));
        auto data = name.empty() ? std::nullopt : package_.read(name);
        if (!data || data->size() > kBiggestPicture || !pictures::size_of(*data)) {
            return;
        }
        const Node* about = el.at("p:nvPicPr/p:cNvPr");
        std::string shown = out.is_own && about != nullptr ? about->get("name") : "";
        const auto known = out.media.find(shown);
        if (!str::contains(shown, ".") || (known != out.media.end() && known->second != *data)) {
            shown = name.substr(name.rfind('/') + 1);
        }
        out.media[shown] = std::move(*data);
        std::string alt = about == nullptr ? "" : about->get("descr");
        std::replace_if(
            alt.begin(), alt.end(),
            [](char c) { return c == '[' || c == ']' || c == '(' || c == ')' || c == '\n'; }, ' ');
        add(s, place(s, el, nullptr), "![" + str::trim(alt) + "](" + shown + ")");
    }

    // ---------------------------------------------------------------- charts and SmartArt
    std::string drawn(const State& s, const Node& el) const {
        std::string text;
        el.visit([&](const Node& n) {
            if (n.local() == "chart" && n.find("r:id") != nullptr) {
                const auto root = package_.xml(target(s.relations, n.get("r:id")));
                text = root ? chart(*root) : "";
            } else if (n.local() == "relIds") {
                const auto root = package_.xml(target(s.relations, n.get("r:dm")));
                text = root ? diagram(*root) : "";
            }
            return text.empty();
        });
        return text;
    }

    static std::string diagram(const Node& root) {
        Blocks items;
        root.visit([&](const Node& point) {
            if (point.local() != "pt") {
                return true;
            }
            const std::string kind = point.get("type", "node");
            std::vector<std::string> texts;
            point.visit([&](const Node& p) {
                if (p.is("a:p")) {
                    std::string line;
                    p.visit([&](const Node& t) {
                        line += t.is("a:t") ? t.all_text() : "";
                        return true;
                    });
                    texts.push_back(line);
                    return false;
                }
                return true;
            });
            const std::string text = str::trim(str::join(texts, " "));
            if ((kind == "node" || kind == "asst") && !text.empty()) {
                items.push_back(Block::of_item(0, std::nullopt, {{text, {}, ""}}));
            }
            return false;
        });
        return markup::show(items);
    }

    static std::map<int, std::string> points(const Node* el) {
        std::map<int, std::string> values;
        if (el == nullptr) {
            return values;
        }
        el->visit([&](const Node& point) {
            if (!point.is("c:pt")) {
                return true;
            }
            const std::string index = point.get("idx");
            const Node* v = point.child("c:v");
            if (str::is_digits(index) && str::to_int(index) < kMostPoints) {
                std::string text = v == nullptr ? "" : v->all_text();
                const size_t dot = text.find('.');
                const bool is_long =
                    text.find_first_of("eE") != text.npos || (dot != text.npos && text.size() - dot > 6);
                if (const auto number = is_long ? str::number(text) : std::nullopt) {
                    text = str::format("%.6g", *number);
                }
                values.emplace(static_cast<int>(str::to_int(index)), text);
            }
            return false;
        });
        return values;
    }

    static std::string chart(const Node& root) {
        struct Series {
            std::string name;
            std::map<int, std::string> labels, values;
        };
        std::vector<Series> all;
        int count = 0;
        root.visit([&](const Node& el) {
            if (!el.is("c:ser")) {
                return true;
            }
            const auto either = [&](const char* a, const char* b) {
                return el.child(a) != nullptr ? el.child(a) : el.child(b);
            };
            auto name = points(el.child("c:tx"));
            all.push_back({name.empty() ? "" : name.begin()->second, points(either("c:cat", "c:xVal")),
                           points(either("c:val", "c:yVal"))});
            count =
                all.back().values.empty() ? count : std::max(count, all.back().values.rbegin()->first + 1);
            return false;
        });
        Blocks blocks;
        std::string title;
        if (const Node* el = root.at("c:chart/c:title")) {
            el->visit([&](const Node& t) {
                title += t.is("a:t") ? t.all_text() : "";
                return true;
            });
        }
        if (title = str::trim(title); !title.empty()) {
            blocks.push_back(Block::of_text({{title, {.bold = true}, ""}}));
        }
        if (count > 0) {
            const auto cell = [](const std::string& text) {
                return text.empty() ? Spans() : Spans{{text, {}, ""}};
            };
            const auto get = [](const std::map<int, std::string>& from, int i) {
                return from.contains(i) ? from.at(i) : "";
            };
            const auto named =
                std::find_if(all.begin(), all.end(), [](const Series& one) { return !one.labels.empty(); });
            std::vector<std::vector<Spans>> rows{{Spans()}};
            std::vector<Align> columns{Align::left};
            for (const Series& one : all) {
                rows[0].push_back(cell(one.name));
                columns.push_back(Align::right);
            }
            for (int i = 0; i < count; ++i) {
                const std::string label = named == all.end() ? "" : get(named->labels, i);
                rows.push_back({cell(label.empty() ? std::to_string(i + 1) : label)});
                for (const Series& one : all) {
                    rows.back().push_back(cell(get(one.values, i)));
                }
            }
            blocks.push_back(Block::of_table(std::move(rows), std::move(columns)));
        }
        return blocks.empty() ? "" : markup::show(blocks);
    }

    const Package& package_;
    std::string main_;
    double width_ = kUsualWidth;
};

}  // namespace

Presentation read_pptx(const Package& package) {
    return std::move(Reader(package).out);
}

}  // namespace dornix
