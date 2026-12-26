// Binary workbooks of Excel 2007 and later (.xlsb), see [MS-XLSB].
#include <algorithm>
#include <array>
#include <cmath>

#include "biff.h"
#include "binary.h"
#include "codepages.h"
#include "numfmt.h"
#include "sheetio.h"
#include "str.h"

namespace dornix::sheetio {

// of xlsx_in.cpp
std::vector<std::string> theme_colors(const Package& p, const std::string& part);
void read_drawing(const Package& p, const std::string& part, Sheet& s, LostSet& lost);

namespace {

using namespace binary;
using looks::Lost;

template <typename Action>
void each(ByteView d, const Action& action) {
    for (size_t i = 0; i < d.size();) {
        int op = u8(d, i++);
        if ((op & 0x80) != 0 && i < d.size()) {
            op = (op & 0x7F) | (u8(d, i++) & 0x7F) << 7;
        }
        size_t size = 0;
        for (unsigned shift = 0; i < d.size() && shift <= 21; shift += 7) {
            const unsigned b = u8(d, i++);
            size |= static_cast<size_t>(b & 0x7F) << shift;
            if ((b & 0x80) == 0) {
                break;
            }
        }
        action(op, part(d, i, size));
        i += size;
    }
}

std::string text_at(ByteView d, size_t& at) {
    const uint32_t n = u32(d, at);
    at += 4;
    if (n == 0xFFFFFFFF) {
        return "";
    }
    const std::string out = codepages::from_utf16(part(d, at, 2 * static_cast<size_t>(n)));
    at += 2 * static_cast<size_t>(n);
    return out;
}

struct Tokens {
    ByteView tokens, extra;
};
Tokens tokens_at(ByteView d, size_t at) {
    const size_t n = u32(d, at), end = at + 4 + n;
    return {part(d, at + 4, n), part(d, end + 4, u32(d, end))};
}

double rk(uint32_t v) {
    double x = 0;
    if ((v & 2) != 0) {
        x = static_cast<int32_t>(v) >> 2;
    } else {
        const uint64_t bits = static_cast<uint64_t>(v & 0xFFFFFFFCU) << 32;
        std::memcpy(&x, &bits, sizeof x);
    }
    return (v & 1) != 0 ? x / 100 : x;
}

class Looks {
  public:
    Looks(ByteView data, std::vector<std::string> theme) : theme_(std::move(theme)) {
        bool inside = false;
        each(data, [&](int op, ByteView d) {
            if (op == 44) {
                size_t at = 2;
                formats_[u16(d, 0)] = text_at(d, at);
            } else if (op == 43) {
                looks::Raw f;
                f.size = u16(d, 0) / 20.0;
                f.italic = (u16(d, 2) & 2) != 0;
                f.strike = (u16(d, 2) & 8) != 0;
                f.bold = u16(d, 4) >= 600;
                f.script = u16(d, 6);
                f.underline = u8(d, 8);
                f.color = color(part(d, 12, 8));
                size_t at = 21;
                f.font_name = text_at(d, at);
                fonts_.push_back(std::move(f));
            } else if (op == 45) {
                const unsigned pattern = u32(d, 0);
                fills_.push_back(pattern == 0 ? "" : color(part(d, 4, 8)));
            } else if (op == 46) {
                auto& lines = borders_.emplace_back();
                static constexpr size_t kSides[] = {2, 3, 0, 1};  // top, bottom, left, right
                for (size_t i = 0; i < 4; ++i) {
                    lines[kSides[i]] = {u8(d, 1 + 10 * i), color(part(d, 3 + 10 * i, 8))};
                }
            } else if (op == 617 || op == 618) {
                inside = op == 617;
            } else if (op == 47 && inside) {
                xfs_.push_back(d);
            }
        });
        done_.resize(xfs_.size());
    }

    StylePtr style(size_t n) {
        if (n >= xfs_.size()) {
            return plain();
        }
        return done_[n] != nullptr ? done_[n] : done_[n] = make(xfs_[n]);
    }

  private:
    std::string color(ByteView c) const {
        const int kind = u8(c, 0) >> 1;
        const size_t index = u8(c, 1);
        const double tint = s16(c, 2) / 32767.0;
        return kind == 3   ? index < theme_.size() ? looks::tinted(theme_[index], tint) : ""
               : kind == 1 ? index < 64 ? looks::usual_palette()[index] : ""
               : kind == 2 ? looks::tinted(str::format("%02X%02X%02X", u8(c, 4), u8(c, 5), u8(c, 6)), tint)
                           : "";
    }

    StylePtr make(ByteView x) const {
        const size_t font = u16(x, 4), fill = u16(x, 6), border = u16(x, 8);
        looks::Raw raw = font < fonts_.size() ? fonts_[font] : looks::Raw();
        const int fmt = u16(x, 2), flags = u16(x, 12);
        const auto own = formats_.find(fmt);
        raw.fmt = own != formats_.end() && fmt != 14 && fmt != 22 ? own->second
                                                                  : looks::number_format(fmt).value_or("");
        raw.fill = fill < fills_.size() ? fills_[fill] : "";
        if (border < borders_.size()) {
            raw.lines = borders_[border];
        }
        raw.turn = u8(x, 10);
        raw.indent = u8(x, 11);
        raw.horizontal = flags & 7;
        raw.vertical = flags >> 3 & 7;
        raw.wrap = (flags & 0x40) != 0;
        raw.shrink = (flags & 0x100) != 0;
        raw.locked = (flags & 0x1000) != 0;
        raw.hidden = (flags & 0x2000) != 0;
        return looks::style(raw);
    }

    std::vector<std::string> theme_;
    std::map<int, std::string> formats_;
    std::vector<looks::Raw> fonts_;
    std::vector<std::string> fills_;
    std::vector<std::array<std::pair<int, std::string>, 4>> borders_;
    std::vector<ByteView> xfs_;
    std::vector<StylePtr> done_;
};

struct Shared {
    Area2 area;
    Tokens formula;
    bool array;
};

void read_sheet(Sheet& s, ByteView data, const biff::Decoder& dec, const std::vector<std::string>& strings,
                Looks& styles, bool old_days, LostSet& lost) {
    int row = 0;
    std::optional<Place> last;
    std::map<Place, Shared> shared;
    std::vector<std::pair<Place, Place>> waiting;
    const auto set_formula = [&](Place p, const std::string& f, const Value& v, StylePtr look) {
        s.known[p] = {f, v};
        s.cells[p] = Cell{Value(f), look, false};
    };
    each(data, [&](int op, ByteView d) {
        if ((op >= 1 && op <= 11) || op == 62) {
            const Place p{row, static_cast<int>(std::min(u32(d, 0), static_cast<uint32_t>(kMaxCols)))};
            if (p.r >= kMaxRows || p.c >= kMaxCols) {
                return;
            }
            const StylePtr look = styles.style(u32(d, 4) & 0xFFFFFF);
            Value v;
            size_t at = 8;
            switch (op) {
                case 1:
                    break;
                case 2:
                    v = rk(u32(d, 8));
                    break;
                case 3:
                case 11:
                    v = biff::error(u8(d, 8));
                    at = 9;
                    break;
                case 4:
                case 10:
                    v = u8(d, 8) != 0;
                    at = 9;
                    break;
                case 5:
                case 9:
                    v = f64(d, 8);
                    at = 16;
                    break;
                case 6:
                case 8:
                    v = text_at(d, at);
                    break;
                case 62:
                    at = 9;
                    v = text_at(d, at);
                    break;
                default:
                    v = u32(d, 8) < strings.size() ? Value(strings[u32(d, 8)]) : Value("");
            }
            if (v.is_number() && !std::isfinite(v.number())) {
                v = 0;
            }
            if (old_days && v.is_number() && numfmt::is_date_code(look->fmt)) {
                v = v.number() + 1462;
            }
            const bool sign = v.is_text() && v.text().starts_with('=');
            if (!v.empty() || look != plain()) {
                s.cells[p] = Cell{v, look, sign};
            }
            if (op >= 8 && op <= 11) {
                last = p;
                const Tokens f = tokens_at(d, at + 2);
                if (f.tokens.starts_with('\x01')) {
                    waiting.push_back({p,
                                       {static_cast<int>(u32(f.tokens, 1)),
                                        f.extra.size() >= 4 ? static_cast<int>(u32(f.extra, 0)) : p.c}});
                    return;
                }
                try {
                    set_formula(p, dec.text(f.tokens, f.extra, p), v, look);
                } catch (const biff::Unreadable&) {
                    lost.insert(Lost::formulas);
                }
            }
        } else if (op == 0) {
            row = static_cast<int>(std::min(u32(d, 0), static_cast<uint32_t>(kMaxRows)));
            if ((u8(d, 11) & 0x10) != 0) {
                s.hidden_rows.insert(row);
            }
            if ((u8(d, 11) & 0x20) != 0) {
                s.keep["heights"] += std::to_string(row) + ":" + str::shortest(u16(d, 8) / 20.0) + " ";
            }
        } else if ((op == 426 || op == 427) && last) {
            const Area2 a{static_cast<int>(u32(d, 0)), static_cast<int>(u32(d, 8)),
                          static_cast<int>(u32(d, 4)), static_cast<int>(u32(d, 12))};
            shared[*last] = {a, tokens_at(d, op == 426 ? 17 : 16), op == 426};
        } else if (op == 60) {
            const int first = static_cast<int>(std::min(u32(d, 0), 16383U)),
                      end = static_cast<int>(std::min(u32(d, 4), 16383U));
            const StylePtr look = styles.style(u32(d, 12));
            for (int c = first; c <= (end >= 16000 ? std::min(end, first + 499) : end); ++c) {
                if ((u16(d, 16) & 1) != 0) {
                    s.hidden_cols.insert(c);
                } else if (const int w = file_width(u32(d, 8) / 256.0); w != kDefaultWidth) {
                    s.widths[c] = w;
                }
                if (look != plain()) {
                    s.col_styles[c] = look;
                }
            }
        } else if (op == 176) {
            s.merges.push_back({static_cast<int>(u32(d, 0)), static_cast<int>(u32(d, 8)),
                                static_cast<int>(u32(d, 4)), static_cast<int>(u32(d, 12))});
        } else if (op == 151 && d.size() >= 29 && (u8(d, 28) & 1) != 0) {
            s.freeze = {static_cast<int>(std::clamp(f64(d, 8), 0.0, 1000.0)),
                        static_cast<int>(std::clamp(f64(d, 0), 0.0, 1000.0))};
        } else if (op == 461 || op == 1045) {
            lost.insert(Lost::conditional);
        } else if (op == 573) {
            lost.insert(Lost::validation);
        }
    });
    for (const auto& [cell, anchor] : waiting) {
        auto got = shared.find(anchor);
        if (got == shared.end()) {
            got = std::find_if(shared.begin(), shared.end(),
                               [&, p = cell](const auto& one) { return one.second.area.contains(p.r, p.c); });
        }
        if (got == shared.end()) {
            continue;
        }
        const Shared& f = got->second;
        if (f.array && !f.area.single()) {
            lost.insert(Lost::arrays);
            continue;
        }
        const Cell* old = s.cell(cell.r, cell.c);
        const Cell now = old != nullptr ? *old : Cell();
        try {
            set_formula(cell, dec.text(f.formula.tokens, f.formula.extra, cell, !f.array), now.v, now.style);
        } catch (const biff::Unreadable&) {
            lost.insert(Lost::formulas);
        }
    }
}

void read_notes(Sheet& s, ByteView data) {
    Place at;
    each(data, [&](int op, ByteView d) {
        if (op == 635) {
            at = {static_cast<int>(u32(d, 4)), static_cast<int>(u32(d, 12))};
        } else if (op == 637) {
            size_t from = 1;
            s.notes[at] = str::replace(text_at(d, from), "\r\n", "\n");
        }
    });
}

}  // namespace

LostSet load_xlsb(Workbook& book, const Package& p) {
    const std::string main = p.contains("xl/workbook.bin") ? p.real_name("xl/workbook.bin") : p.main_part();
    const auto relations = p.relations(main);
    const Bytes workbook = p.read(main).value_or("");
    struct Tab {
        std::string name, part, type;
        unsigned state;
        int place = -1;
    };
    struct RawName {
        std::string name;
        unsigned flags;
        int tab;
        Tokens formula;
    };
    std::vector<Tab> tabs;
    std::vector<RawName> names;
    std::vector<bool> own_books;
    std::vector<std::array<int, 3>> spans;
    bool old_days = false;
    int active = 0;
    each(workbook, [&](int op, ByteView d) {
        size_t at = 0;
        if (op == 156) {
            // Betas of Excel 2007 have the name of the relation right after the number of the sheet.
            at = 8;
            const std::string id = text_at(d, at), name = text_at(d, at);
            const auto r = relations.find(id);
            if (r != relations.end()) {
                tabs.push_back({name, r->second.target, r->second.type, u32(d, 0), -1});
            }
        } else if (op == 153) {
            old_days = (u8(d, 0) & 1) != 0;
        } else if (op == 158) {
            active = static_cast<int>(u32(d, 24));
        } else if (op == 39) {
            at = 9;
            const std::string name = text_at(d, at);
            names.push_back({name, u32(d, 0), static_cast<int>(u32(d, 5)), tokens_at(d, at)});
        } else if (op == 355 || op == 357 || op == 358 || op == 667) {
            own_books.push_back(op == 357 || op == 358);
        } else if (op == 362) {
            for (size_t i = 0; i < u32(d, 0) && 4 + 12 * i + 12 <= d.size(); ++i) {
                spans.push_back(
                    {static_cast<int>(u32(d, 4 + 12 * i)), s32(d, 8 + 12 * i), s32(d, 12 + 12 * i)});
            }
        }
    });
    biff::Decoder dec(12);
    for (const Tab& t : tabs) {
        dec.sheets.push_back(t.name);
    }
    for (const auto& [n, first, last] : spans) {
        using Span = biff::Decoder::Span;
        const auto known = [&](int k) { return k >= 0 && static_cast<size_t>(k) < tabs.size(); };
        if (n < 0 || static_cast<size_t>(n) >= own_books.size() || !own_books[static_cast<size_t>(n)]) {
            dec.places.push_back({Span::other_file, "", ""});
        } else if (known(first) && known(last)) {
            dec.places.push_back(
                {Span::own, tabs[static_cast<size_t>(first)].name, tabs[static_cast<size_t>(last)].name});
        } else {
            dec.places.push_back({Span::gone, "", ""});
        }
    }
    for (RawName& n : names) {
        if ((n.flags & 0x20) != 0 && n.name.size() == 1) {
            n.name = "_xlnm." + biff::built_in_name(static_cast<unsigned char>(n.name[0]));
        }
        dec.names.push_back(n.name);
    }
    LostSet lost;
    std::vector<std::map<std::string, Package::Relation>> inside;
    for (const Tab& t : tabs) {
        inside.push_back(p.relations(t.part));
        for (const auto& [id, r] : inside.back()) {
            if (r.type != "table") {
                continue;
            }
            lost.insert(Lost::tables);
            each(p.read(r.target).value_or(""), [&](int op, ByteView d) {
                if (op == 343) {
                    dec.tables[u32(d, 20)] = {t.name,
                                              {static_cast<int>(u32(d, 0)), static_cast<int>(u32(d, 8)),
                                               static_cast<int>(u32(d, 4)), static_cast<int>(u32(d, 12))},
                                              static_cast<int>(u32(d, 24)),
                                              static_cast<int>(u32(d, 28))};
                }
            });
        }
    }
    const auto part_of = [&](const char* type, const char* usual) {
        for (const auto& [id, r] : relations) {
            if (r.type == type) {
                return r.target;
            }
        }
        return std::string(usual);
    };
    std::vector<std::string> strings;
    each(p.read(part_of("sharedStrings", "xl/sharedStrings.bin")).value_or(""), [&](int op, ByteView d) {
        if (op == 19) {
            size_t at = 1;
            strings.push_back(text_at(d, at));
        }
    });
    const Bytes styles = p.read(part_of("styles", "xl/styles.bin")).value_or("");
    Looks looks(styles, theme_colors(p, part_of("theme", "xl/theme/theme1.xml")));
    std::vector<SheetPtr> sheets;
    for (size_t i = 0; i < tabs.size(); ++i) {
        Tab& t = tabs[i];
        if (t.type != "worksheet" && !t.type.ends_with("acrosheet")) {
            lost.insert(Lost::charts);
            continue;
        }
        t.place = static_cast<int>(sheets.size());
        auto s = std::make_shared<Sheet>(t.name);
        s->keep["state"] = t.state == 0 ? "visible" : t.state == 1 ? "hidden" : "veryHidden";
        read_sheet(*s, p.read(t.part).value_or(""), dec, strings, looks, old_days, lost);
        for (const auto& [id, r] : inside[i]) {
            if (r.type == "comments") {
                read_notes(*s, p.read(r.target).value_or(""));
            } else if (r.type == "drawing") {
                read_drawing(p, r.target, *s, lost);
            }
        }
        sheets.push_back(std::move(s));
    }
    if (sheets.empty()) {
        no_sheets();
    }
    book.sheets = std::move(sheets);
    book.active = active >= 0 && static_cast<size_t>(active) < tabs.size()
                      ? std::max(0, tabs[static_cast<size_t>(active)].place)
                      : 0;
    book.names.clear();
    book.labels.clear();
    for (const RawName& n : names) {
        try {
            if (n.name == "_xlnm.Print_Area" || n.name == "_xlnm.Print_Titles") {
                if (n.tab >= 0 && static_cast<size_t>(n.tab) < tabs.size() &&
                    tabs[static_cast<size_t>(n.tab)].place >= 0) {
                    book.sheets[static_cast<size_t>(tabs[static_cast<size_t>(n.tab)].place)]->keep[n.name] =
                        dec.text(n.formula.tokens, n.formula.extra);
                }
            } else if (!n.formula.tokens.empty() && (n.flags & 0x0F) == 0 && good_name(n.name) &&
                       !n.name.starts_with("_xlnm") && !book.names.contains(str::lower(n.name))) {
                add_name(book, n.name, dec.text(n.formula.tokens, n.formula.extra));
            }
        } catch (const biff::Unreadable&) {
        }
    }
    for (const auto& [beginning, key] : {std::pair("xl/vbaProject.bin", Lost::macros),
                                         {"xl/pivotTables/", Lost::pivot},
                                         {"xl/media/", Lost::pictures}}) {
        if (p.any(beginning)) {
            lost.insert(key);
        }
    }
    return lost;
}

}  // namespace dornix::sheetio
