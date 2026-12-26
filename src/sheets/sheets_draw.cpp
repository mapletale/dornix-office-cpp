// The window of the spreadsheet.
#include <algorithm>

#include "numfmt.h"
#include "sheets_app.h"
#include "unicode.h"

namespace dornix {
namespace {

constexpr int kGutter = 6;  // numbers of rows

std::string one_line(std::string text) {
    std::replace_if(
        text.begin(), text.end(), [](char ch) { return ch == '\n' || ch == '\t' || ch == '\r'; }, ' ');
    return text;
}

std::string centered(const std::string& text, int width) {
    const std::string cut = str::clip(text, width);
    const int left = (width - str::width(cut)) / 2;
    return str::pad(std::string(static_cast<size_t>(std::max(0, left)), ' ') + cut, width);
}

std::string aligned(const std::string& text, int width, const std::string& side) {
    return side == "center" ? centered(text, width) : str::pad(text, width, side == "right");
}

}  // namespace

// ================================================================ geometry
std::vector<SheetsApp::Column> SheetsApp::columns(int width) const {
    const Sheet& s = sheet();
    std::vector<Column> out;
    int x = kGutter;
    for (int c = 0; c < s.freeze.second; ++c) {
        if (const int w = s.width(c); w > 0 && x < width * 3 / 4) {
            out.push_back({c, x, w});
            x += w;
        }
    }
    for (int c = std::max(s.left, s.freeze.second); x < width && c < kMaxCols; ++c) {
        if (const int w = s.width(c); w > 0) {
            out.push_back({c, x, w});
            x += w;
        }
    }
    return out;
}

int SheetsApp::frozen_rows(int count) const {
    const Sheet& s = sheet();
    int shown = 0;
    for (int r = 0; r < s.freeze.first && shown < std::max(0, count - 3); ++r) {
        shown += s.hidden_rows.contains(r) ? 0 : 1;
    }
    return shown;
}

std::vector<int> SheetsApp::rows(int count) const {
    const Sheet& s = sheet();
    std::vector<int> out;
    const auto frozen = static_cast<size_t>(frozen_rows(count));
    for (int r = 0; out.size() < frozen; ++r) {
        if (!s.hidden_rows.contains(r)) {
            out.push_back(r);
        }
    }
    for (int r = std::max(s.top, s.freeze.first); std::ssize(out) < count && r < kMaxRows; ++r) {
        if (!s.hidden_rows.contains(r)) {
            out.push_back(r);
        }
    }
    return out;
}

// Bring the cursor on the screen
void SheetsApp::scroll(int count, int width) {
    Sheet& s = sheet();
    if (s.r >= s.freeze.first) {
        s.top = std::max(s.top, s.freeze.first);
        if (s.r < s.top) {
            s.top = s.r;
        } else {
            const int room = count - frozen_rows(count);
            int r = s.r;
            for (int k = 1; r > s.top && k < room;) {  // how far back the screen reaches from the cursor
                --r;
                k += s.hidden_rows.contains(r) ? 0 : 1;
            }
            s.top = std::max(s.top, r);
        }
    }
    if (s.c >= s.freeze.second) {
        s.left = std::max(s.left, s.freeze.second);
        s.left = std::min(s.left, s.c);
        if (s.c - s.left > width) {
            s.left = s.c - width;  // a column takes one place at least; hidden ones only make it scroll more
        }
        for (; s.left < s.c; ++s.left) {
            const auto cols = columns(width);
            const auto at =
                std::find_if(cols.begin(), cols.end(), [&](const Column& col) { return col.c == s.c; });
            if (at != cols.end() && at->x + at->width <= width) {
                break;
            }
        }
    }
}

// ================================================================ drawing
std::optional<Screen::Place> SheetsApp::draw_body(const Ui::Box& box) {
    Sheet& s = sheet();
    Screen& screen = ui().screen();
    const int width = box.width;
    const int count = std::max(1, box.height - 3);
    book().local_functions = office_.options.local_functions;
    page_ = count;
    scroll(count, width);
    shown_cols_ = columns(width);
    shown_rows_ = rows(count);
    const auto cursor = draw_bar(box.row, width);
    const Area2 area = s.selection();
    // names of columns
    const int heads = box.row + 1;
    screen.fill(heads, 0, width, style(Role::tabs));
    for (const Column& col : shown_cols_) {
        const bool chosen = col.c >= area.c1 && col.c <= area.c2;
        put(ui(), heads, col.x, centered(col_name(col.c), col.width - 1),
            style(chosen ? Role::tab_active : Role::tabs));
        if (grid_) {
            screen.put(heads, col.x + col.width - 1, U"│", style(Role::tabs));
        }
        if (s.filter && std::any_of(s.filter->conditions.begin(), s.filter->conditions.end(),
                                    [&](const auto& condition) { return condition.first == col.c; })) {
            screen.put(heads, col.x + std::max(0, col.width - 2), U"▼", style(Role::tab_mod));
        }
    }
    for (int i = 0; i < count; ++i) {
        const int row = heads + 1 + i;
        if (i >= std::ssize(shown_rows_)) {
            screen.fill(row, 0, width, style(Role::text));
            continue;
        }
        const int r = shown_rows_[static_cast<size_t>(i)];
        const bool chosen = r >= area.r1 && r <= area.r2;
        put(ui(), row, 0, str::pad(std::to_string(r + 1), kGutter - 1, true) + " ",
            style(chosen ? Role::linenum_cur : Role::linenum));
        draw_row(row, r, shown_cols_, width);
        // the last row that stays in place
        const int next = i + 1 < std::ssize(shown_rows_) ? shown_rows_[static_cast<size_t>(i) + 1] : r;
        if (r < s.freeze.first && next >= s.freeze.first) {
            screen.restyle(row, 0, kGutter - 1, style(Role::status_hi));
        }
    }
    draw_sheet_tabs(box.row + box.height - 1, width);
    return cursor;
}

// The line with the name and the content of the cell
std::optional<Screen::Place> SheetsApp::draw_bar(int row, int width) {
    Screen& screen = ui().screen();
    screen.fill(row, 0, width, style(Role::input));
    if (edit_) {
        put(ui(), row, 0, str::pad(" " + cell_name(edit_->at.r, edit_->at.c), 9), style(Role::status_acc));
        return edit_->line.draw(screen, row, 10, width - 11, style(Role::input_focus), true);
    }
    const Sheet& s = sheet();
    std::string name = cell_name(s.r, s.c);
    const std::string target = "=" + quote_sheet(s.name) + "!" + range_name(s.selection());
    for (const auto& [key, place] : book().names) {
        if (str::replace(place, "$", "") == target) {
            name = book().labels.at(key);
        }
    }
    put(ui(), row, 0, str::pad(" " + name, 9), style(Role::status_hi));
    put(ui(), row, 10, str::replace(book().source(s, s.r, s.c), "\n", "¶"), style(Role::input), width - 11);
    return std::nullopt;
}

Style SheetsApp::look(const CellStyle& cell, bool filled, const std::string& color, Role base) const {
    const std::string& letters = color.empty() ? cell.color : color;
    const std::string fill = filled ? cell.fill : "";
    Style out = mix(palette(), hue_named(letters), hue_named(fill), base);
    if (cell.bold) {
        if (letters.empty() && cell.fill.empty()) {
            out = palette().syntax(Syntax::tag, base == Role::curline);
        }
        out.bold = out.bold || office_.config.bold || palette().depth() == ColorDepth::mono;
    }
    out.underline = out.underline || cell.underline || cell.italic;
    return out;
}

// The last column of the screen that belongs to a cell is the line between it and the next one.
// A selected cell is shown exactly between two such lines.
void SheetsApp::draw_row(int row, int r, const std::vector<Column>& cols, int width) {
    const Sheet& s = sheet();
    Screen& screen = ui().screen();
    const Area2 area = s.selection();
    const Role base = r == s.r ? Role::curline : Role::text;
    screen.fill(row, kGutter, width - kGutter, style(base));
    const Style gray = mix(palette(), Hue::gray, Hue::none, base);
    const auto index_of = [&](int c) -> std::optional<size_t> {
        const auto found = std::lower_bound(cols.begin(), cols.end(), c,
                                            [](const Column& col, int at) { return col.c < at; });
        return found != cols.end() && found->c == c ? std::optional(static_cast<size_t>(found - cols.begin()))
                                                    : std::nullopt;
    };
    struct Box {
        int c, last, x, width;
        const Area2* merged;
        Place home;  // the cell with the content
        const Cell* cell;
        StylePtr style;
    };
    std::vector<Box> boxes;
    for (size_t i = 0; i < cols.size(); ++i) {
        const auto& [c, x, w] = cols[i];
        const Area2* merged = s.merged(r, c);
        Box box{c, c, x, w, merged, {r, c}, nullptr, nullptr};
        if (merged != nullptr) {
            if (c > merged->c1 && index_of(c - 1)) {
                continue;  // covered by the cell to the left
            }
            box.home = {merged->r1, merged->c1};
            box.width = 0;
            for (size_t k = i; k < cols.size() && cols[k].c <= merged->c2; ++k) {
                box.last = cols[k].c;
                box.width += cols[k].width;
            }
        }
        box.cell = s.cell(box.home.r, box.home.c);
        box.style = box.cell != nullptr ? box.cell->style : s.style(box.home.r, box.home.c);
        boxes.push_back(box);
    }
    struct Shown {  // drawn after the background: a long text runs over empty cells
        int x;
        Text text;
        Style style;
    };
    std::vector<Shown> texts;
    // Where a text does not have its own look: over the neighbours with their own background
    std::vector<std::optional<Style>> ground(static_cast<size_t>(width) + 1);
    const auto set_ground = [&](int from, int to, const Style& look) {
        for (int x = from; x < std::min(to, width); ++x) {
            ground[static_cast<size_t>(x)] = look;
        }
    };
    const auto is_edited = [&](const Place& at) {
        return edit_ && edit_->sheet.get() == &s && edit_->at == at;
    };
    const auto is_empty = [&](const Cell* cell) { return cell == nullptr || cell->v.empty(); };
    for (size_t i = 0; i < boxes.size(); ++i) {
        const Box& box = boxes[i];
        const bool selected = area.contains(r, box.c);
        const bool at_cursor =
            r == s.r && (box.c == s.c || (box.merged != nullptr && s.merged(s.r, s.c) == box.merged));
        std::string text, color;
        Value value;
        const int room = box.width - 1;
        if (box.home.r == r && is_edited(box.home)) {
            text = narrow(edit_->line.text());
        } else if (box.home.r == r && !is_empty(box.cell)) {
            if (formulas_ && box.cell->is_formula()) {
                text = book().source(s, box.home.r, box.home.c);
            } else {
                Workbook::Look shown = book().shown(s, box.home.r, box.home.c, room);
                text = std::move(shown.text);
                color = std::move(shown.color);
                value = std::move(shown.value);
            }
        }
        text = one_line(std::move(text));
        const Style plain = look(*box.style, true, color, base);
        const Style cell = at_cursor ? style(Role::list_sel) : selected ? style(Role::sel) : plain;
        screen.fill(row, box.x, std::min(room, width - box.x), cell);
        // the line: of the block when both sides are in it, of the filling when both have the same one
        const std::string& fill = box.style->fill;
        Style line = gray;
        Text mark = grid_ ? U"│" : U" ";
        if (selected && box.last < area.c2) {
            line = style(Role::sel);
            mark = U" ";
        } else if (!fill.empty() && i + 1 < boxes.size() && boxes[i + 1].style->fill == fill) {
            line = mix(palette(), Hue::none, hue_named(fill), base);
            mark = U" ";
        }
        if (at_cursor || selected || !fill.empty()) {
            set_ground(box.x, box.x + room, cell);
        }
        if (line != gray) {
            set_ground(box.x + room, box.x + box.width, line);
        }
        if (box.home.r == r && s.notes.contains(box.home)) {
            screen.put(row, box.x + room, U"■", mix(palette(), Hue::red, Hue::none, base));
        } else {
            screen.put(row, box.x + room, mark, line);
        }
        if (text.empty()) {
            continue;
        }
        const bool number = value.is_number();
        const std::string side = !box.style->align.empty()             ? box.style->align
                                 : number                              ? "right"
                                 : value.is_bool() || value.is_error() ? "center"
                                                                       : "left";
        const int size = str::width(text);
        if (size > room && number) {
            text = std::string(static_cast<size_t>(std::max(0, room)), '#');
        } else if (size > room && side == "left" && box.merged == nullptr) {
            int space = box.width;
            for (int c = box.c + 1; size >= space; ++c) {
                const auto next = index_of(c);
                if (!next || s.merged(r, c) != nullptr || !is_empty(s.cell(r, c)) || is_edited({r, c})) {
                    break;
                }
                space += cols[*next].width;
            }
            text = str::clip(text, space - 1);
        } else {
            text = aligned(text, room, side);
        }
        texts.push_back({box.x, wide(text), fill.empty() ? plain : look(*box.style, false, color, base)});
    }
    for (const Shown& shown : texts) {
        int x = shown.x;
        int start = x;
        Text run;
        Style now = shown.style;
        const auto look_at = [&](int col) -> const Style& {
            return col < width && ground[static_cast<size_t>(col)] ? *ground[static_cast<size_t>(col)]
                                                                   : shown.style;
        };
        const auto add = [&](char32_t ch, const Style& wanted) {
            if (wanted != now) {
                screen.put(row, start, run, now);
                run.clear();
                start = x;
                now = wanted;
            }
            run += ch;
            x += unicode::width(ch);
        };
        for (const char32_t ch : shown.text) {
            if (unicode::width(ch) == 2 && look_at(x) != look_at(x + 1)) {
                add(U' ', look_at(x));  // the edge of a selected cell would cut the character in halves
                add(U' ', look_at(x));
            } else {
                add(ch, unicode::width(ch) == 0 ? now : look_at(x));
            }
        }
        screen.put(row, start, run, now);
    }
}

void SheetsApp::draw_sheet_tabs(int row, int width) {
    Screen& screen = ui().screen();
    screen.fill(row, 0, width, style(Role::tabs));
    sheet_tabs_.clear();
    const auto active = static_cast<size_t>(book().active);
    std::vector<std::string> labels;
    for (const SheetPtr& s : book().sheets) {
        labels.push_back(" " + s->name + (s->charts.empty() ? "" : "*") + " ");
    }
    size_t start = 0;
    int size = 0;
    for (size_t i = 0; i <= active; ++i) {
        size += str::width(labels[i]) + 1;
    }
    while (size > width - 6 && start < active) {
        size -= str::width(labels[start++]) + 1;
    }
    int x = 1;
    for (size_t i = start; i < labels.size() && x < width - 4; ++i) {
        const int used =
            put(ui(), row, x, labels[i], style(i == active ? Role::tab_active : Role::tabs), width - 4 - x);
        sheet_tabs_.push_back({x, x + used, static_cast<int>(i)});
        x += used;
        screen.put(row, x++, U"│", style(Role::tabs));
    }
    put(ui(), row, x, " + ", style(Role::tab_mod));
    sheet_tabs_.push_back({x, x + 3, std::nullopt});
    if (!sheet().charts.empty()) {
        const std::string text = str::say("* charts: %d (Insert - Charts)", sheet().charts.size());
        if (x + 5 + str::width(text) < width) {
            put(ui(), row, width - str::width(text) - 1, text, style(Role::tabs));
        }
    }
}

// ================================================================ the status line
Text SheetsApp::status_left(int width) const {
    if (!has_doc()) {
        return {};
    }
    if (edit_) {
        return wide(hint());
    }
    const auto note = sheet().notes.find({sheet().r, sheet().c});
    if (note != sheet().notes.end()) {
        return U"■ " + wide(one_line(note->second));
    }
    return App::status_left(width);
}

std::vector<App::Part> SheetsApp::status_parts() const {
    if (edit_ || !has_doc()) {
        return {};
    }
    const Sheet& s = sheet();
    const Area2 area = s.selection();
    std::vector<Part> out;
    if (!area.single()) {
        double sum = 0, rest = 0;  // the sum with what was lost by rounding
        long numbers = 0, filled = 0;
        for (const Place& at : book().filled(s, area)) {
            if (s.hidden_rows.contains(at.r) || s.hidden_cols.contains(at.c)) {
                continue;
            }
            if (numbers > 200000) {
                break;
            }
            const Value v = book().value(at.r, at.c);
            filled += v.empty() ? 0 : 1;
            if (v.is_number()) {
                const double add = v.number() - rest;
                const double next = sum + add;
                rest = (next - sum) - add;
                sum = next;
                ++numbers;
            }
        }
        if (numbers > 0) {
            std::string format = s.style(area.r1, area.c1)->fmt;
            format = numfmt::is_date_code(format) ? "" : format;
            const auto show = [&](double v) {
                return numfmt::show(str::to_double(str::format("%.15g", v)), format).text;
            };
            out.push_back({wide(" " + _s("Sum") + " " + show(sum) + " "), Role::status_hi});
            out.push_back(
                {wide(" " + _s("Avg") + " " + show(sum / static_cast<double>(numbers)) + " "), Role::status});
        }
        out.push_back({wide(" " + _s("Count") + " " + std::to_string(filled) + " "), Role::status});
        out.push_back({wide(" " + range_name(area) + " "), Role::status_hi});
    } else if (s.filter && !s.filter->conditions.empty()) {
        const Area2& all = s.filter->area;
        int shown = 0;
        for (int r = all.r1 + 1; r <= all.r2; ++r) {
            shown += s.hidden_rows.contains(r) ? 0 : 1;
        }
        out.push_back({say(" SHOWN: %d of %d ", shown, all.r2 - all.r1), Role::status_acc});
    }
    return out;
}

}  // namespace dornix
