// Reads ODP, and SXI of OpenOffice 1.x that odf_part() has turned into it.
#include <algorithm>

#include "deck.h"
#include "odf_text.h"
#include "open_up.h"
#include "picture.h"
#include "str.h"

namespace dornix {
namespace {

using dom::Node;
using markup::Block;
using markup::Blocks;
using markup::Spans;

constexpr double kUsualWidth = 28;  // cm

class Reader {
  public:
    explicit Reader(const Package& package) : package_(package), text_(package) {
        const Node* body = text_.root().at("office:body/office:presentation");
        if (body == nullptr) {
            throw FormatError(_s("The file is damaged or is not a presentation"));
        }
        if (package.contains("styles.xml")) {
            const Node styles = formats::odf_part(package, "styles.xml");
            styles.visit([&](const Node& el) {
                const double wide = odf(el, "fo:page-width"), high = odf(el, "fo:page-height");
                width_ = wide > high ? wide : width_;
                return true;
            });
        }
        read_hidden();
        for (const Node* page : body->all("draw:page")) {
            slide(*page);
        }
    }

    Presentation out;

  private:
    static double odf(const Node& el, const char* attribute) {
        return documents::odf_length(el.get(attribute));
    }

    void read_hidden() {
        text_.root().visit([&](const Node& el) {
            const Node* look = el.is("style:style") ? el.child("style:drawing-page-properties") : nullptr;
            if (look != nullptr && look->get("presentation:visibility") == "hidden") {
                hidden_.push_back(el.get("style:name"));
            }
            return !el.is("office:body");
        });
    }

    Spans one_text(const Node& el) {
        Spans spans;
        for (const Block& b : text_.blocks(el)) {
            if (!spans.empty()) {
                spans.push_back({" ", {}, ""});
            }
            spans.insert(spans.end(), b.spans.begin(), b.spans.end());
        }
        return spans;
    }

    void slide(const Node& page) {
        Slide s;
        std::vector<Placed> found;
        for (const Node& el : page.kids) {
            if (el.is("presentation:notes")) {
                std::vector<std::string> lines;
                for (const Node& frame : el.kids) {
                    if (const Node* box = frame.child("draw:text-box")) {
                        for (const Block& b : text_.blocks(*box)) {
                            lines.push_back((b.kind == Block::item
                                                 ? std::string(static_cast<size_t>(b.level) * 3, ' ') + "- "
                                                 : "") +
                                            markup::plain(b.spans));
                        }
                    }
                }
                s.notes = str::join(lines, "\n");
                continue;
            }
            const std::string kind = el.get("presentation:class");
            const Node* box = el.child("draw:text-box");
            if (kind == "title" && box != nullptr && s.title.empty()) {
                s.title = title_text(one_text(*box));
                continue;
            }
            s.cover = s.cover || kind == "subtitle";
            if (kind != "date-time" && kind != "footer" && kind != "page-number" && kind != "header") {
                part(el, found, kind == "subtitle");
            }
        }
        if (s.title.empty()) {
            s.title = title_from(found);
        }
        s.hidden = std::find(hidden_.begin(), hidden_.end(), page.get("draw:style-name")) != hidden_.end();
        s.body = arrange(found, {.width = width_, .near = width_ / 13, .cover = s.cover});
        out.slides.push_back(std::move(s));
    }

    void part(const Node& el, std::vector<Placed>& found, bool plain) {
        const auto add = [&](const std::string& text) {
            if (!text.empty()) {
                found.push_back({odf(el, "svg:x"), odf(el, "svg:y"), text});
            }
        };
        if (el.is("draw:g")) {
            for (const Node& k : el.kids) {
                part(k, found, plain);
            }
        } else if (el.child("table:table") != nullptr) {
            add(markup::show(text_.blocks(el)));
        } else if (el.child("draw:image") != nullptr) {
            for (const Node* image : el.all("draw:image")) {
                std::string name = image->get("xlink:href");
                name = name.starts_with("./")  ? name.substr(2)
                       : name.starts_with("#") ? name.substr(1)
                                               : name;
                auto data = package_.read(name);
                if (!data || !pictures::size_of(*data)) {
                    continue;  // there may be another one, for those who cannot show the first
                }
                const std::string shown = name.substr(name.rfind('/') + 1);
                out.media[shown] = std::move(*data);
                add("![](" + shown + ")");
                break;
            }
        } else {
            const Node* box = el.child("draw:text-box");
            Blocks blocks = text_.blocks(box != nullptr ? *box : el);  // shapes hold their text themselves
            for (Block& b : blocks) {
                b.align = plain || b.align == markup::Align::center ? markup::Align::left : b.align;
                b.indent = 0;
            }
            find_code(blocks);
            add(slide_text(blocks));
        }
    }

    const Package& package_;
    documents::OdfText text_;
    double width_ = kUsualWidth;
    std::vector<std::string> hidden_;
};

}  // namespace

Presentation read_odp(const Package& package) {
    return std::move(Reader(package).out);
}

}  // namespace dornix
