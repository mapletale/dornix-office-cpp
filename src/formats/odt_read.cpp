// Reads ODT and FODT, and SXW of OpenOffice 1.x that odf_part() has turned into it.
#include <algorithm>
#include <map>
#include <set>

#include "builder.h"
#include "documents.h"
#include "dom.h"
#include "file_doc.h"
#include "odf_text.h"
#include "open_up.h"
#include "str.h"

namespace dornix::documents {
namespace {

using dom::Node;
using markup::Align;
using markup::Block;
using markup::Marks;
using markup::Span;
using markup::Spans;

constexpr int kMostParents = 12;  // of styles; damaged files have circles
constexpr double kLetter = 0.21;  // the usual width of a letter, in cm
constexpr double kFarRight = 3.3;
constexpr int kFarthest = 60, kMostSpaces = 1000, kMostCells = 100;

}  // namespace

double odf_length(const std::string& s) {
    static constexpr std::pair<const char*, double> kUnits[] = {
        {"cm", 1}, {"mm", 0.1}, {"inch", 2.54}, {"in", 2.54}, {"pt", 2.54 / 72}};
    for (const auto& [unit, size] : kUnits) {
        if (s.ends_with(unit)) {
            return str::to_double(s.substr(0, s.size() - std::string_view(unit).size())) * size;
        }
    }
    return 0;
}

class OdfReader {
  public:
    explicit OdfReader(const Package& package) {
        root_ = formats::odf_part(package, "content.xml");
        text_ = root_.at("office:body/office:text");
        read_styles(root_);
        if (package.contains("styles.xml")) {
            read_styles(formats::odf_part(package, "styles.xml"));
        }
        if (package.contains("meta.xml")) {
            const Node meta = formats::odf_part(package, "meta.xml");
            const Node* title = meta.first("dc:title");
            out_.title = title == nullptr ? "" : title->all_text();
        }
    }

    const Node& root() const { return root_; }

    Blocks part(const Node& el) {
        out_.blocks.clear();
        walk(el, {});
        markup::tidy_depths(out_.blocks);
        return std::move(out_.blocks);
    }

    Document run() {
        if (text_ == nullptr) {
            throw FormatError(_s("The file is damaged or is not a document"));
        }
        std::set<std::string> lost;
        text_->visit([&](const Node& el) {
            if (el.is("draw:frame") || el.is("draw:image")) {
                lost.insert(_s("pictures"));
            } else if (el.is("office:annotation")) {
                lost.insert(_s("comments"));
            } else if (el.is("text:tracked-changes")) {
                lost.insert(_s("marks of changes"));
            }
            return true;
        });
        walk(*text_, {});
        std::vector<Spans> notes;
        for (size_t i = 0; i < notes_.size(); ++i) {  // a note can have notes
            notes.push_back(notes_[i] == nullptr ? Spans() : paragraphs(*notes_[i], nullptr));
        }
        markup::add_notes(out_.blocks, notes);
        markup::tidy_depths(out_.blocks);
        out_.lost.assign(lost.begin(), lost.end());
        return std::move(out_);
    }

  private:
    struct Style {
        std::string shown, parent, align;
        Marks marks;
        bool new_page = false;
        double left = 0;
    };
    struct Look {
        std::set<std::string> names;  // of the style and of its ancestors
        Align align = Align::left;
        bool new_page = false;
        double left = 0;
    };
    struct List {
        int depth = -1;  // -1: not in a list
        std::string style;
        bool is_first = false;  // the first paragraph of an item has the point
        std::optional<int> number;
    };

    void read_styles(const Node& part) {
        part.visit([&](const Node& s) {
            if (s.is("text:list-style")) {
                auto& levels = lists_[s.get("style:name")];
                for (const Node& level : s.kids) {
                    if (level.find("text:level") != nullptr) {
                        levels[level.number("text:level", 1) - 1] =
                            level.is("text:list-level-style-number") &&
                            level.get("style:num-format", "1")[0] != 0;
                    }
                }
                return false;
            }
            if (!s.is("style:style")) {
                return true;
            }
            const Node *letters = s.child("style:text-properties"),
                       *look = s.child("style:paragraph-properties");
            Style style;
            if (letters != nullptr) {
                const std::string weight = letters->get("fo:font-weight"),
                                  font = letters->get("fo:font-family");
                style.marks.bold = weight == "bold" || (str::is_digits(weight) && str::to_int(weight) >= 600);
                style.marks.italic = letters->get("fo:font-style") == "italic";
                style.marks.underline = letters->get("style:text-underline-style", "none") != "none";
                style.marks.strike = letters->get("style:text-line-through-style", "none") != "none";
                style.marks.code =
                    is_fixed_font(str::trim(font.empty() ? letters->get("style:font-name") : font, "'\""));
            }
            const std::string name = s.get("style:name"), family = s.get("style:family");
            if (family == "text") {
                looks_[name] = style.marks;
            } else if (family == "paragraph") {
                style.shown = str::lower(s.get("style:display-name", name.c_str()));
                style.parent = s.get("style:parent-style-name");
                if (look != nullptr) {
                    style.align = look->get("fo:text-align");
                    style.new_page = look->get("fo:break-before") == "page";
                    style.left = odf_length(look->get("fo:margin-left"));
                }
                paragraphs_[name] = style;
            }
            return false;
        });
    }

    Look look_of(const Node& p) const {
        Look out;
        std::string name = p.get("text:style-name"), align;
        int n = 0;
        for (; n < kMostParents && paragraphs_.contains(name); ++n) {
            const Style& s = paragraphs_.at(name);
            out.names.insert(s.shown);
            align = align.empty() ? s.align : align;
            out.left = out.left != 0 ? out.left : s.left;
            out.new_page = out.new_page || (s.new_page && n == 0);
            name = s.parent;
        }
        out.names.insert(str::lower(str::replace(name, "_20_", " ")));
        out.align = align == "center"                    ? Align::center
                    : align == "end" || align == "right" ? Align::right
                                                         : Align::left;
        return out;
    }

    // ---------------------------------------------------------------- letters
    // Spaces and line ends of the file are one space.
    static std::string flat(const std::string& text) {
        std::string out;
        for (const char c : text) {
            const bool space = c == ' ' || c == '\t' || c == '\r' || c == '\n';
            if (!space || out.empty() || out.back() != ' ') {
                out += space ? ' ' : c;
            }
        }
        return out;
    }

    void read_runs(const Node& el, const Marks& marks, const std::string& link, Spans& out) {
        for (const Node& k : el.kids) {
            const auto add = [&](std::string t) { out.push_back({std::move(t), marks, link}); };
            const std::string_view tag = k.local();
            if (k.name.empty()) {
                add(flat(k.text));
            } else if (tag == "s") {
                add(std::string(static_cast<size_t>(std::clamp(k.number("text:c", 1), 0, kMostSpaces)), ' '));
            } else if (tag == "tab" || tag == "tab-stop") {
                add("\t");
            } else if (tag == "line-break") {
                add("\n");
            } else if (tag == "span") {
                const auto style = looks_.find(k.get("text:style-name"));
                Marks more = style == looks_.end() ? Marks() : style->second;
                more.underline = more.underline && link.empty();
                read_runs(k, marks | more, link, out);
            } else if (tag == "a") {
                Marks inside = marks;
                inside.underline = false;
                read_runs(k, inside, k.get("xlink:href"), out);
            } else if (tag == "note") {
                notes_.push_back(k.child("text:note-body"));
                add("[" + std::to_string(notes_.size()) + "]");
            } else if (tag == "frame") {
                add_boxes(k);
            } else if (tag != "annotation" && tag != "tracked-changes" && tag != "soft-page-break") {
                read_runs(k, marks, link, out);
            }
        }
    }

    void add_boxes(const Node& frame) {
        for (const Node& k : frame.kids) {
            if (k.is("draw:text-box")) {
                boxes_.push_back(&k);
            }
        }
    }

    Spans spans_of(const Node& p, bool in_heading = false) {
        Spans out;
        const auto style = paragraphs_.find(p.get("text:style-name"));
        read_runs(p, style == paragraphs_.end() || in_heading ? Marks() : style->second.marks, "", out);
        if (in_heading) {
            for (Span& s : out) {
                s.marks.bold = false;
            }
        }
        return markup::join(out);
    }

    // All paragraphs inside, on lines of their own
    Spans paragraphs(const Node& el, std::vector<Align>* columns, size_t column = 0) {
        Spans out;
        el.visit([&](const Node& p) {
            if (!p.is("text:p") && !p.is("text:h")) {
                return true;
            }
            const Spans more = spans_of(p);
            if (!out.empty() && !more.empty()) {
                out.push_back({"\n", {}, ""});
            }
            out.insert(out.end(), more.begin(), more.end());
            if (columns != nullptr && column >= columns->size()) {
                columns->push_back(look_of(p).align);
            }
            return false;
        });
        return out;
    }

    // ---------------------------------------------------------------- blocks
    // Texts in frames come after the paragraph where the frame is fixed.
    void frames() {
        while (!boxes_.empty()) {
            const Node* box = boxes_.front();
            boxes_.erase(boxes_.begin());
            walk(*box, {});
        }
    }

    void walk(const Node& el, List list) {
        for (const Node& k : el.kids) {
            frames();
            const std::string_view tag = k.local();
            if (tag == "h") {
                const Spans spans = spans_of(k, true);
                if (!markup::is_blank(spans)) {
                    out_.blocks.push_back(
                        Block::of_heading(std::clamp(k.number("text:outline-level", 1), 1, 6), spans));
                }
            } else if (tag == "p") {
                paragraph(k, list);
            } else if (tag == "list") {
                read_list(k, list);
            } else if (tag == "table") {
                table(k);
            } else if (tag == "section" || tag == "table-of-content" || tag == "index-body" ||
                       tag == "list-item" || tag == "numbered-paragraph") {
                walk(k, {list.depth, list.style, false, std::nullopt});
            } else if (tag == "frame") {
                add_boxes(k);
            }
        }
        frames();
    }

    void paragraph(const Node& p, List& list) {
        Blocks& blocks = out_.blocks;
        const Look look = look_of(p);
        if (look.new_page) {
            blocks.push_back(Block::of_kind(Block::page));
        }
        const Spans spans = spans_of(p);
        if (look.names.contains("horizontal line")) {
            blocks.push_back(Block::of_kind(Block::rule));
        } else if (look.names.contains("preformatted text")) {
            const std::vector<std::string> lines = str::split(markup::plain(spans), '\n');
            if (!blocks.empty() && blocks.back().kind == Block::code) {
                blocks.back().lines.insert(blocks.back().lines.end(), lines.begin(), lines.end());
            } else {
                blocks.push_back(Block::of_code(lines));
            }
        } else if (markup::is_blank(spans)) {
            return;
        } else if (list.depth >= 0) {
            blocks.push_back(Block::of_item(list.depth, list.is_first ? list.number : std::nullopt, spans));
            list.is_first = false;
        } else if (look.names.contains("quotations")) {
            blocks.push_back(Block::of_quote(spans));
        } else if (look.names.contains("title")) {
            blocks.push_back(Block::of_heading(1, spans));
        } else {
            const int indent = look.align == Align::left && look.left >= kFarRight
                                   ? std::min(kFarthest, static_cast<int>(look.left / kLetter + 0.5))
                                   : 0;
            blocks.push_back(Block::of_text(spans, look.align, indent));
        }
    }

    void read_list(const Node& el, const List& outer) {
        const std::string style = el.get("text:style-name", outer.style.c_str());
        const auto levels = lists_.find(style);
        const int depth = outer.depth + 1;
        const bool is_ordered =
            levels != lists_.end() && levels->second.contains(depth) && levels->second.at(depth);
        int number = 0;
        for (const Node& item : el.kids) {
            if (item.is("text:list-item") || item.is("text:list-header")) {
                number = item.number("text:start-value", number + 1);
                walk(item, {depth, style, true, is_ordered ? std::optional(number) : std::nullopt});
            }
        }
    }

    void table(const Node& el) {
        std::vector<std::vector<Spans>> rows;
        std::vector<Align> columns;
        el.visit([&](const Node& line) {
            if (!line.is("table:table-row")) {
                return true;
            }
            std::vector<Spans> row;
            for (const Node& cell : line.kids) {
                if (cell.is("table:table-cell") || cell.is("table:covered-table-cell")) {
                    const Spans inside = paragraphs(cell, &columns, row.size());
                    row.insert(row.end(),
                               static_cast<size_t>(std::clamp(cell.number("table:number-columns-repeated", 1),
                                                              1, kMostCells)),
                               inside);
                }
            }
            if (!row.empty()) {
                rows.push_back(std::move(row));
            }
            return false;
        });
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

    Node root_;
    const Node* text_ = nullptr;
    std::map<std::string, Marks> looks_;
    std::map<std::string, Style> paragraphs_;
    std::map<std::string, std::map<int, bool>> lists_;  // by levels: are there numbers?
    std::vector<const Node*> notes_, boxes_;            // in the order of the text
    Document out_;
};

Document read_odt(const Package& package) {
    return OdfReader(package).run();
}

OdfText::OdfText(const Package& package) : reader_(std::make_unique<OdfReader>(package)) {}
OdfText::~OdfText() = default;

const Node& OdfText::root() const {
    return reader_->root();
}

Blocks OdfText::blocks(const Node& el) {
    return reader_->part(el);
}

}  // namespace dornix::documents
