// Reads DOCX, and Word 2003 XML that open_up() has turned into it.
#include <algorithm>
#include <cstdlib>
#include <map>
#include <set>

#include "builder.h"
#include "documents.h"
#include "dom.h"
#include "file_doc.h"
#include "str.h"
#include "unicode.h"

namespace dornix::documents {
namespace {

using dom::Node;
using markup::Align;
using markup::Block;
using markup::Marks;
using markup::Span;
using markup::Spans;

constexpr int kMostParents = 12;  // of styles; damaged files have circles
constexpr int kLetter = 120;      // the usual width of a letter, in 1/20 of a point
constexpr int kFarRight = 16, kFarthest = 60;

bool is_on(const Node* look, const char* tag) {
    const Node* el = look == nullptr ? nullptr : look->child(tag);
    const std::string value = el == nullptr ? "0" : el->get("w:val", "1");
    return value != "0" && value != "false" && value != "none" && value != "off";
}

const Node* child_of(const Node* el, const char* tag) {
    return el == nullptr ? nullptr : el->child(tag);
}

bool is_one_of(const Node& el, std::initializer_list<const char*> names) {
    return std::any_of(names.begin(), names.end(), [&](const char* n) { return el.is(n); });
}

class Reader {
  public:
    explicit Reader(const Package& package) : package_(package), main_(package.main_part()) {
        auto root = package_.xml(main_);
        if (!root) {
            throw FormatError(_s("The file is damaged or is not a document"));
        }
        root_ = std::move(*root);
        relations_ = package_.relations(main_);
        read_styles();
        read_numbering();
    }

    Document run() {
        find_lost();
        for (const Node* body : root_.all("w:body")) {
            walk_body(*body);
        }
        read_notes();
        markup::tidy_depths(out_.blocks);
        if (const auto core = package_.xml("docProps/core.xml")) {
            const Node* title = core->first("dc:title");
            out_.title = title == nullptr ? "" : title->all_text();
        }
        out_.lost.assign(lost_.begin(), lost_.end());
        return std::move(out_);
    }

  private:
    struct Style {
        std::string name, based;
        int level = 0;
        const Node *numbers = nullptr, *letters = nullptr, *paragraph = nullptr;
    };
    struct Level {
        std::string format = "decimal";
        int start = 1;
    };

    // "styles": by the relations of the document, or by its usual name
    std::optional<Node> part(const std::string& type) const {
        for (const auto& [id, r] : relations_) {
            if (r.type == type && !r.outside && package_.contains(r.target)) {
                return package_.xml(r.target);
            }
        }
        const std::string folder = folder_of(main_);
        return package_.xml((folder.empty() ? "" : folder + "/") + type + ".xml");
    }

    void read_styles() {
        if (auto got = part("styles")) {
            styles_part_ = std::move(*got);
        }
        styles_part_.visit([&](const Node& s) {
            if (!s.is("w:style")) {
                return true;
            }
            Style style;
            style.name = s.child("w:name") != nullptr ? str::lower(s.child("w:name")->get("w:val")) : "";
            style.based = s.child("w:basedOn") != nullptr ? s.child("w:basedOn")->get("w:val") : "";
            style.paragraph = s.child("w:pPr");
            style.letters = s.child("w:rPr");
            style.numbers = child_of(style.paragraph, "w:numPr");
            const Node* level = child_of(style.paragraph, "w:outlineLvl");
            style.level = level != nullptr && level->number("w:val", 9) < 9 ? level->number("w:val") + 1 : 0;
            styles_[s.get("w:styleId")] = style;
            return false;
        });
    }

    void read_numbering() {
        const auto root = part("numbering");
        if (!root) {
            return;
        }
        std::map<std::string, std::map<int, Level>> kinds;
        for (const Node* a : root->all("w:abstractNum")) {
            auto& levels = kinds[a->get("w:abstractNumId")];
            for (const Node* l : a->all("w:lvl")) {
                const Node *format = l->child("w:numFmt"), *start = l->child("w:start");
                levels[l->number("w:ilvl")] = {format != nullptr ? format->get("w:val") : "decimal",
                                               start != nullptr ? start->number("w:val", 1) : 1};
            }
        }
        for (const Node* n : root->all("w:num")) {
            const Node* a = n->child("w:abstractNumId");
            formats_[n->get("w:numId")] = kinds[a != nullptr ? a->get("w:val") : ""];
        }
    }

    void find_lost() {
        root_.visit([&](const Node& el) {
            if (is_one_of(el, {"w:drawing", "w:pict", "w:object"})) {
                lost_.insert(_s("pictures"));
            } else if (el.is("w:commentReference")) {
                lost_.insert(_s("comments"));
            } else if (el.is("w:ins") || el.is("w:del")) {
                lost_.insert(_s("marks of changes"));
            } else if (el.is("w:rPr") && (el.child("w:color") != nullptr || el.child("w:sz") != nullptr ||
                                          el.child("w:highlight") != nullptr)) {
                lost_.insert(_s("fonts and colors"));
            }
            return true;
        });
        for (const std::string& name : package_.names()) {
            const std::string low = str::lower(name);
            if ((low.starts_with("word/header") || low.starts_with("word/footer")) && low.ends_with(".xml")) {
                const auto root = package_.xml(name);
                if (root && !str::is_blank(root->all_text())) {
                    lost_.insert(_s("headers and footers"));
                }
            }
        }
    }

    // ---------------------------------------------------------------- how a paragraph looks
    static std::string style_id(const Node* look) {
        const Node* style = child_of(look, "w:pStyle");
        return style == nullptr ? "" : style->get("w:val");
    }

    struct Sort {
        int level = 0;
        std::string name;
        const Node* numbers = nullptr;
    };
    Sort sort_of(const Node* look) const {
        Sort out;
        std::string id = style_id(look);
        for (int i = 0; i < kMostParents && styles_.contains(id); ++i) {
            const Style& s = styles_.at(id);
            out.name = out.name.empty() ? s.name : out.name;
            const bool by_name =
                s.name.size() == 9 && s.name.starts_with("heading ") && s.name[8] > '0' && s.name[8] <= '9';
            out.level = out.level > 0       ? out.level
                        : s.level > 0       ? s.level
                        : by_name           ? s.name[8] - '0'
                        : s.name == "title" ? 1
                                            : 0;
            out.numbers = out.numbers == nullptr ? s.numbers : out.numbers;
            id = s.based;
        }
        const Node* own = child_of(look, "w:numPr");
        out.numbers = own != nullptr ? own : out.numbers;
        return out;
    }

    // Its own or that of its style
    const Node* look_of(const Node* look, const char* tag) const {
        const Node* found = child_of(look, tag);
        std::string id = style_id(look);
        for (int i = 0; found == nullptr && i < kMostParents && styles_.contains(id); ++i) {
            found = child_of(styles_.at(id).paragraph, tag);
            id = styles_.at(id).based;
        }
        return found;
    }

    Align side(const Node* look) const {
        const Node* jc = look_of(look, "w:jc");
        const std::string value = jc == nullptr ? "" : jc->get("w:val");
        return value == "center"                    ? Align::center
               : value == "right" || value == "end" ? Align::right
                                                    : Align::left;
    }

    // ---------------------------------------------------------------- letters
    std::string content_of(const Node& run) {
        std::string t;
        for (const Node& el : run.kids) {
            if (el.is("w:t")) {
                t += el.all_text();
            } else if (el.is("w:tab")) {
                t += '\t';
            } else if (el.is("w:br") || el.is("w:cr")) {
                t += el.get("w:type") == "page" ? '\f' : '\n';
            } else if (el.is("w:noBreakHyphen")) {
                t += '-';
            } else if (el.is("w:sym")) {
                const long code = std::strtol(el.get("w:char", "0").c_str(), nullptr, 16);
                if (code > 32 && code < 0xD800) {
                    unicode::append_utf8(t, static_cast<char32_t>(code));
                } else {
                    t += "•";
                }
            } else if (el.is("w:ruby")) {  // the reading is above the letters, here it follows them
                const auto inside = [&](const char* tag) {
                    std::string out;
                    el.visit([&](const Node& n) {
                        if (n.is(tag)) {
                            n.visit([&](const Node& k) {
                                out += k.is("w:t") ? k.all_text() : "";
                                return true;
                            });
                            return false;
                        }
                        return true;
                    });
                    return out;
                };
                const std::string reading = inside("w:rt");
                t += inside("w:rubyBase") + (reading.empty() ? "" : "(" + reading + ")");
            } else if (el.is("w:footnoteReference") || el.is("w:endnoteReference")) {
                notes_.push_back(&el);
                t += "[" + std::to_string(notes_.size()) + "]";
            } else if (is_one_of(el, {"w:drawing", "w:pict", "w:object", "mc:AlternateContent"})) {
                const Node* choice = el.child("mc:Choice");
                (choice == nullptr ? el : *choice).visit([&](const Node& n) {
                    if (n.is("w:txbxContent")) {
                        boxes_.push_back(&n);
                        return false;
                    }
                    return true;
                });
            }
        }
        return t;
    }

    void read_run(const Node& run, const std::string& link, bool in_heading, Spans& out) {
        const Node* look = run.child("w:rPr");
        if (is_on(look, "w:vanish")) {
            return;
        }
        Marks marks;
        marks.bold = is_on(look, "w:b");
        marks.italic = is_on(look, "w:i");
        marks.strike = is_on(look, "w:strike");
        marks.underline = is_on(look, "w:u") && link.empty();
        const Node* named = child_of(look, "w:rStyle");
        if (const auto style = styles_.find(named == nullptr ? "" : named->get("w:val"));
            style != styles_.end()) {
            marks.bold = marks.bold || is_on(style->second.letters, "w:b");
            marks.italic = marks.italic || is_on(style->second.letters, "w:i");
        }
        const Node* font = child_of(look, "w:rFonts");
        marks.code = font != nullptr && is_fixed_font(font->get("w:ascii"));
        marks.bold = marks.bold && !in_heading;
        out.push_back({content_of(run), marks, link});
    }

    void read_runs(const Node& el, const std::string& link, bool in_heading, Spans& out) {
        for (const Node& k : el.kids) {
            if (k.is("w:r")) {
                read_run(k, link, in_heading, out);
            } else if (k.is("w:hyperlink")) {
                const auto found = relations_.find(k.get("r:id"));
                read_runs(k, found != relations_.end() && found->second.outside ? found->second.target : link,
                          in_heading, out);
            } else if (is_one_of(k, {"w:ins", "w:smartTag", "w:sdt", "w:sdtContent", "w:fldSimple",
                                     "w:customXml", "w:moveTo", "w:bdo", "w:dir"})) {
                read_runs(k, link, in_heading, out);
            } else if (k.is("m:oMath") || k.is("m:oMathPara")) {
                k.visit([&](const Node& n) {
                    if (n.is("m:t")) {
                        out.push_back({n.all_text(), {}, ""});
                    }
                    return true;
                });
            }
        }
    }

    Spans spans_of(const Node& paragraph, bool in_heading = false) {
        Spans out;
        read_runs(paragraph, "", in_heading, out);
        return markup::join(out);
    }

    // ---------------------------------------------------------------- blocks
    // Texts in frames come after the paragraph where the frame is fixed.
    void frames() {
        while (!boxes_.empty()) {
            const Node* box = boxes_.front();
            boxes_.erase(boxes_.begin());
            walk_body(*box);
        }
    }

    void walk_body(const Node& el) {
        for (const Node& k : el.kids) {
            if (k.is("w:p")) {
                paragraph(k);
                frames();
            } else if (k.is("w:tbl")) {
                table(k);
                frames();
            } else if (is_one_of(k, {"w:sdt", "w:sdtContent", "w:customXml", "w:ins"})) {
                walk_body(k);
            }
        }
    }

    // Rows or cells, also those inside of content controls
    static void parts(const Node& el, const char* tag, std::vector<const Node*>& out) {
        for (const Node& k : el.kids) {
            if (k.is(tag)) {
                out.push_back(&k);
            } else if (is_one_of(k, {"w:sdt", "w:sdtContent", "w:customXml", "w:ins"})) {
                parts(k, tag, out);
            }
        }
    }

    void table(const Node& el) {
        std::vector<std::vector<Spans>> rows;
        std::vector<Align> columns;
        std::vector<const Node*> lines;
        parts(el, "w:tr", lines);
        for (const Node* line : lines) {
            std::vector<Spans> row;
            std::vector<const Node*> cells;
            parts(*line, "w:tc", cells);
            for (const Node* cell : cells) {
                Spans inside;
                cell->visit([&](const Node& p) {
                    if (!p.is("w:p")) {
                        return true;
                    }
                    const Spans more = spans_of(p);
                    if (!more.empty() && !inside.empty()) {
                        inside.push_back({"\n", {}, ""});
                    }
                    inside.insert(inside.end(), more.begin(), more.end());
                    const Align turn = side(p.child("w:pPr"));
                    if (row.size() >= columns.size()) {
                        columns.push_back(turn);
                    } else if (turn != Align::left && rows.size() == 1) {
                        columns[row.size()] = turn;
                    }
                    return false;
                });
                row.push_back(std::move(inside));
                if (const Node* span = cell->at("w:tcPr/w:gridSpan")) {
                    row.resize(row.size() +
                               static_cast<size_t>(std::clamp(span->number("w:val", 1) - 1, 0, 50)));
                }
            }
            if (!row.empty()) {
                rows.push_back(std::move(row));
            }
        }
        if (rows.empty()) {
            return;
        }
        for (Spans& cell : rows[0]) {
            for (Span& s : cell) {
                s.marks.bold = false;
            }
        }
        out_.blocks.push_back(Block::of_table(std::move(rows), std::move(columns)));
    }

    void add_page() { out_.blocks.push_back(Block::of_kind(Block::page)); }

    // An item of a list, if the numbers say so
    bool item(const Node* numbers, const Spans& spans) {
        const Node *id = child_of(numbers, "w:numId"), *level = child_of(numbers, "w:ilvl");
        const auto format = formats_.find(id == nullptr ? "" : id->get("w:val"));
        if (format == formats_.end() || format->second.empty()) {
            return false;
        }
        const int depth = level == nullptr ? 0 : std::max(0, level->number("w:val"));
        const auto found = format->second.find(depth);
        const Level how = found == format->second.end() ? Level{"bullet", 1} : found->second;
        std::optional<int> number;
        if (how.format != "bullet" && how.format != "none") {
            std::map<int, int>& counters = counters_[format->first];
            number = ++counters.try_emplace(depth, how.start - 1).first->second;
            counters.erase(counters.upper_bound(depth), counters.end());
        }
        out_.blocks.push_back(Block::of_item(depth, number, spans));
        return true;
    }

    void paragraph(const Node& p) {
        Blocks& blocks = out_.blocks;
        const Node* look = p.child("w:pPr");
        const Sort sort = sort_of(look);
        Spans spans = spans_of(p, sort.level > 0);
        const std::string text = markup::plain(spans);
        const size_t page = text.find('\f');
        const Node* new_page = look_of(look, "w:pageBreakBefore");
        if (new_page != nullptr && new_page->flag("w:val", true) && !blocks.empty() &&
            blocks.back().kind != Block::page && page == text.npos) {
            add_page();
        }
        if (page != text.npos) {
            const bool at_the_beginning = str::is_blank(text.substr(0, page));
            for (Span& s : spans) {
                s.text = str::replace(s.text, "\f", at_the_beginning ? "" : "\n");
            }
            if (at_the_beginning) {
                add_page();
                if (str::is_blank(text.substr(page + 1))) {
                    return;
                }
            }
        }
        if (str::is_blank(text)) {
            if (child_of(look, "w:pBdr") != nullptr) {
                blocks.push_back(Block::of_kind(Block::rule));
            }
            return;
        }
        if (sort.name == "code" || sort.name.starts_with("html preformatted")) {
            const std::vector<std::string> lines = str::split(markup::plain(spans), '\n');
            if (!blocks.empty() && blocks.back().kind == Block::code) {
                blocks.back().lines.insert(blocks.back().lines.end(), lines.begin(), lines.end());
            } else {
                blocks.push_back(Block::of_code(lines));
            }
            return;
        }
        if (sort.level > 0) {
            blocks.push_back(Block::of_heading(std::min(sort.level, 6), spans));
        } else if (item(sort.numbers, spans)) {
            return;
        } else if (sort.name.starts_with("list bullet") || sort.name.starts_with("list number")) {
            blocks.push_back(Block::of_item(0, std::nullopt, spans));
        } else if (str::contains(sort.name, "quote")) {
            blocks.push_back(Block::of_quote(spans));
        } else {
            const Align align = side(look);
            const Node* ind = child_of(look, "w:ind");
            const int left =
                ind == nullptr ? 0
                               : ind->number(ind->find("w:left") != nullptr ? "w:left" : "w:start") / kLetter;
            blocks.push_back(Block::of_text(
                spans, align, align == Align::left && left >= kFarRight ? std::min(left, kFarthest) : 0));
        }
    }

    void read_notes() {
        if (notes_.empty()) {
            return;
        }
        const auto feet = part("footnotes"), ends = part("endnotes");
        std::vector<Spans> all;
        for (size_t i = 0; i < notes_.size() && i < 100000; ++i) {  // a note can have notes
            const Node* ref = notes_[i];
            const Node* found = ref->kids.empty() ? nullptr : ref;  // Word 2003 XML has them in the text
            const auto& where = ref->is("w:footnoteReference") ? feet : ends;
            for (size_t k = 0; where && k < where->kids.size(); ++k) {
                if (!where->kids[k].name.empty() && where->kids[k].get("w:id") == ref->get("w:id")) {
                    found = &where->kids[k];
                }
            }
            Spans spans;
            if (found != nullptr) {
                found->visit([&](const Node& p) {
                    if (!p.is("w:p")) {
                        return true;
                    }
                    const Spans more = spans_of(p);
                    if (!spans.empty() && !more.empty()) {
                        spans.push_back({"\n", {}, ""});
                    }
                    spans.insert(spans.end(), more.begin(), more.end());
                    return false;
                });
            }
            all.push_back(std::move(spans));
        }
        markup::add_notes(out_.blocks, all);
    }

    const Package& package_;
    std::string main_;
    Node root_, styles_part_;
    std::map<std::string, Package::Relation> relations_;
    std::map<std::string, Style> styles_;
    std::map<std::string, std::map<int, Level>> formats_;  // of lists, by their number
    std::map<std::string, std::map<int, int>> counters_;
    std::vector<const Node*> notes_, boxes_;  // in the order of the text
    std::set<std::string> lost_;
    Document out_;
};

}  // namespace

Document read_docx(const Package& package) {
    return Reader(package).run();
}

}  // namespace dornix::documents
