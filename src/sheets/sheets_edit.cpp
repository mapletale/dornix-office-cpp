// Typing into cells, moving, the mouse.
#include <algorithm>

#include "numfmt.h"
#include "sheets_app.h"
#include "unicode.h"

namespace dornix {
namespace {

bool is_name_letter(char32_t ch) {
    return unicode::is_letter(ch) || unicode::is_digit(ch) || ch == U'.' || ch == U'_';
}

bool is_one_of(const std::string& key, std::initializer_list<const char*> keys) {
    return std::any_of(keys.begin(), keys.end(), [&](const char* k) { return key == k; });
}

bool is_arrow(const std::string& base) {
    return is_one_of(base, {"Left", "Right", "Up", "Down", "Home", "End", "PgUp", "PgDn"});
}

}  // namespace

// ================================================================ editing a cell
void SheetsApp::start_edit(std::optional<Text> text) {
    Sheet& s = sheet();
    if (const Area2* merged = s.merged(s.r, s.c)) {
        s.r = merged->r1;
        s.c = merged->c1;
    }
    s.anchor.reset();
    const bool quick = text.has_value();
    LineEdit line(quick ? std::move(*text) : wide(book().source(s, s.r, s.c)));
    line.keep_text();
    edit_ = Editing{std::move(line), sheet_ptr(), {s.r, s.c}, quick, std::nullopt};
}

void SheetsApp::show_edited() {
    const auto& sheets = book().sheets;
    const auto at = std::find(sheets.begin(), sheets.end(), edit_->sheet);
    if (at != sheets.end()) {
        book().active = static_cast<int>(at - sheets.begin());
    }
    Sheet& s = *edit_->sheet;
    s.r = edit_->at.r;
    s.c = edit_->at.c;
    s.anchor.reset();
}

bool SheetsApp::finish() {
    const std::string text = narrow(edit_->line.text());
    const auto [r, c] = edit_->at;
    const SheetPtr s = edit_->sheet;
    Cell cell;
    try {
        cell = book().typed(text, s->style(r, c), *s);
    } catch (const FormulaError& error) {
        const Index all = std::ssize(edit_->line.text());
        edit_->line.go_to(error.position == 0
                              ? all
                              : std::ssize(wide(std::string_view(text).substr(0, error.position + 1))));
        fail(_s("The formula has a mistake here, Esc - leave it"));
        return false;
    }
    show_edited();
    edit_.reset();
    if (text != book().source(*s, r, c)) {
        const Workbook::Edit step(book());
        book().set(*s, r, c, cell);
        grow_width(*s, r, c);
    }
    if (book().value(*s, r, c) == Value(Err::circ)) {
        fail(_s("The formula depends on itself"));
    }
    return true;
}

// A number that does not fit gets a wider column, as in Excel.
void SheetsApp::grow_width(Sheet& s, int r, int c) {
    const Cell* cell = s.cell(r, c);
    if (cell == nullptr || cell->style->fmt.empty() || s.merged(r, c) != nullptr ||
        !book().value(s, r, c).is_number()) {
        return;
    }
    const int size = str::width(book().shown(s, r, c).text);
    if (const int room = s.width(c) - 1; size > room && room > 0) {
        book().set_width(s, c, std::min(size + 1, 40));
    }
}

// Is the cursor where a reference can stand?
bool SheetsApp::may_point() const {
    const Text& text = edit_->line.text();
    if (!text.starts_with(U'=') || edit_->line.position() != std::ssize(text)) {
        return false;
    }
    const size_t last = text.find_last_not_of(U' ');
    return edit_->point || TextView(U"=(+-*/^&<>,;:\\").find(text[last]) != TextView::npos;
}

// Put the reference to the chosen cells into the text.
void SheetsApp::set_point() {
    const Sheet& s = sheet();
    std::string ref = range_name(s.selection());
    if (&s != edit_->sheet.get()) {
        ref = quote_sheet(s.name) + "!" + ref;
    }
    edit_->line.set(edit_->line.text().substr(0, static_cast<size_t>(*edit_->point)) + wide(ref));
}

void SheetsApp::edit_key(const Event& event) {
    LineEdit& line = edit_->line;
    if (event.kind == Event::Kind::paste) {
        edit_->point.reset();
        Event paste = event;
        std::replace(paste.text.begin(), paste.text.end(), U'\n', U' ');
        while (paste.text.ends_with(U' ')) {
            paste.text.pop_back();
        }
        line.handle(paste);
        return;
    }
    const std::string& key = event.key;
    const KeyParts parts(key);
    if (is_arrow(parts.base) && may_point()) {
        if (parts.ctrl && is_one_of(parts.base, {"PgUp", "PgDn"})) {
            next_sheet(parts.base == "PgDn" ? 1 : -1);
        } else if (is_one_of(parts.base, {"Home", "End"}) && !edit_->point) {
            line.handle(event);
            return;
        } else {
            if (!edit_->point) {
                Sheet& s = sheet();
                if (&s == edit_->sheet.get()) {
                    s.r = edit_->at.r;
                    s.c = edit_->at.c;
                }
                s.anchor.reset();
                edit_->point = std::ssize(line.text());
            }
            move(parts);
        }
        if (!edit_->point) {
            edit_->point = std::ssize(line.text());
        }
        set_point();
        return;
    }
    edit_->point.reset();
    if (key == "Esc") {
        show_edited();
        edit_.reset();
    } else if (key == "Tab" && !fitting().empty()) {
        complete();
    } else if (is_one_of(key, {"Enter", "S-Enter", "Tab", "S-Tab"})) {
        if (finish()) {
            after_enter(key);
        }
    } else if (key == "F4") {
        const std::string before = narrow(line.text().substr(0, static_cast<size_t>(line.position())));
        const auto [text, at] = cycle_dollars(narrow(line.text()), before.size());
        line.set(wide(text));
        line.go_to(std::ssize(wide(std::string_view(text).substr(0, at))));
    } else if (is_one_of(key, {"C-Space", "M-/", "M-Right"})) {
        complete();
    } else if (key == "S-F3") {
        choose_function();
    } else if (key == "C-t") {
        Event time;
        time.kind = Event::Kind::paste;
        time.text = wide(dates::show(dates::now().time));
        line.handle(time);
    } else if (is_one_of(parts.base, {"Up", "Down", "PgUp", "PgDn"}) ||
               (edit_->quick && is_one_of(parts.base, {"Left", "Right"}))) {
        if (finish()) {
            sheet().anchor.reset();
            move(KeyParts(parts.base));
        }
    } else if (event.character == 0 &&
               is_one_of(key, {"F2", "C-s", "F10", "F6", "M-q", "F11", "C-F6", "M-x", "C-q"})) {
        if (finish()) {  // commands work on the finished cell
            dispatch(event);
        }
    } else {
        line.handle(event);
    }
}

void SheetsApp::after_enter(const std::string& key) {
    Sheet& s = sheet();
    if (key == "Tab") {
        tab_col_ = tab_col_ ? tab_col_ : s.c;
        step(0, 1);
    } else if (key == "S-Tab") {
        step(0, -1);
    } else {
        if (tab_col_) {
            s.c = *tab_col_;
            tab_col_.reset();
        }
        step(key == "S-Enter" ? -1 : 1, 0);
    }
}

// ================================================================ functions
// The name being typed before the cursor
SheetsApp::Word SheetsApp::word() const {
    const Text& text = edit_->line.text();
    const Index end = edit_->line.position();
    Index begin = end;
    while (begin > 0 && is_name_letter(text[static_cast<size_t>(begin - 1)])) {
        --begin;
    }
    return {begin, narrow(text.substr(static_cast<size_t>(begin), static_cast<size_t>(end - begin)))};
}

std::map<std::string, const Func*> SheetsApp::function_list() const {
    const Names& local = book().local_names();
    std::map<std::string, const Func*> out;
    for (const auto& [name, function] : functions()) {
        if (!function.group.empty()) {
            const auto known = local.find(name);
            out[known == local.end() ? name : known->second] = &function;
        }
    }
    return out;
}

// Names of functions that begin with what is typed before the cursor in a formula
std::vector<std::string> SheetsApp::fitting() const {
    const Text& text = edit_->line.text();
    const auto at = static_cast<size_t>(edit_->line.position());
    const std::string typed = str::upper(word().text);
    if (!text.starts_with(U'=') || typed.empty() || (typed[0] >= '0' && typed[0] <= '9') ||
        parse_cell(typed) || (at < text.size() && text[at] == U'(') ||
        std::count(text.begin(), text.begin() + static_cast<Index>(at), U'"') % 2 != 0 ||
        book().names.contains(str::lower(typed))) {
        return {};
    }
    std::vector<std::string> out;
    for (const auto& [name, function] : function_list()) {
        if (name.starts_with(typed)) {
            out.push_back(name);
        }
    }
    return out;
}

// Help while a formula is typed: names that fit or arguments of the function
std::string SheetsApp::hint() const {
    const Text& text = edit_->line.text();
    if (!text.starts_with(U'=')) {
        return _s("Enter - ready   Esc - leave it");
    }
    if (std::vector<std::string> fit = fitting(); !fit.empty()) {
        fit.resize(std::min<size_t>(fit.size(), 12));
        return _s("Tab: ") + str::join(fit, "  ");
    }
    // the function whose bracket is open at the cursor
    int depth = 0;
    int commas = 0;
    const Index at = edit_->line.position();
    const bool quoted = std::count(text.begin(), text.begin() + at, U'"') % 2 != 0;
    for (Index i = at - 1; i > 0 && !quoted; --i) {
        const char32_t ch = text[static_cast<size_t>(i)];
        if (ch == U')') {
            ++depth;
        } else if (ch == U'(') {
            if (depth-- > 0) {
                continue;
            }
            Index begin = i;
            while (begin > 0 && is_name_letter(text[static_cast<size_t>(begin - 1)])) {
                --begin;
            }
            const std::string name =
                str::upper(narrow(text.substr(static_cast<size_t>(begin), static_cast<size_t>(i - begin))));
            const auto english = english_function_names().find(name);
            if (const Func* found =
                    function(english == english_function_names().end() ? name : english->second)) {
                return signature(name, *found, commas);
            }
            break;
        } else if ((ch == U',' || ch == U';') && depth == 0) {
            ++commas;
        }
    }
    return _s("Arrows - choose a cell   F4 - $   Shift+F3 - functions");
}

// SUM(number; ...), the current argument with a mark
std::string SheetsApp::signature(const std::string& name, const Func& f, int at) const {
    std::vector<std::string> out;
    for (const std::string& part : f.args.empty() ? std::vector<std::string>() : str::split(f.args, ',')) {
        const std::string whole = str::trim(part);
        const std::string core = str::trim(whole, "[]");
        std::string shown = core == "..." ? core : _s(str::replace(core, "_", " ").c_str());
        shown = whole.starts_with('[') ? "[" + shown + "]" : shown;
        out.push_back((std::ssize(out) == at ? "►" : "") + shown);
    }
    return name + "(" + str::join(out, book().comma() ? "; " : ", ") + ")";
}

void SheetsApp::complete() {
    const auto [begin, typed] = word();
    const auto all = function_list();
    std::vector<std::string> fit, shown;
    for (const auto& [name, function] : all) {
        if (name.starts_with(str::upper(typed))) {
            fit.push_back(name);
            shown.push_back(signature(name, *function));
        }
    }
    if (fit.empty()) {
        return;
    }
    const auto i =
        fit.size() == 1 ? std::optional<size_t>(0) : choose_one(ui(), _s("Functions"), shown, 0, true);
    if (i) {
        insert_function(begin, fit[*i]);
    }
}

void SheetsApp::insert_function(Index begin, const std::string& name) {
    LineEdit& line = edit_->line;
    const Text before = line.text().substr(0, static_cast<size_t>(begin)) + wide(name);
    const Text tail = line.text().substr(static_cast<size_t>(line.position()));
    line.set(before + (tail.starts_with(U'(') ? U"" : U"(") + tail);
    line.go_to(std::ssize(before) + 1);
}

void SheetsApp::choose_function() {
    const std::map<std::string, std::string> names{
        {"math", _s("Mathematics")}, {"stat", _s("Statistics")},    {"logic", _s("Logic")},
        {"text", _s("Text")},        {"date", _s("Date and time")}, {"lookup", _s("Lookup")},
        {"money", _s("Finance")},    {"info", _s("Information")}};
    const std::vector<std::string>& groups = function_groups();
    std::vector<std::string> items;
    for (const std::string& group : groups) {
        items.push_back(names.at(group));
    }
    items.push_back(_s("All"));
    const auto chosen = choose_one(ui(), _s("Functions"), items, groups.size());
    if (!chosen) {
        return;
    }
    std::vector<std::string> some, shown;
    for (const auto& [name, function] : function_list()) {
        if (*chosen == groups.size() || function->group == groups[*chosen]) {
            some.push_back(name);
            shown.push_back(signature(name, *function) +
                            (name == function->name ? "" : "   " + function->name));
        }
    }
    const auto i = choose_one(ui(), _s("Functions"), shown, 0, true);
    if (!i) {
        return;
    }
    if (!edit_) {
        start_edit(U"=");
    }
    insert_function(edit_->line.position(), some[*i]);
}

// ================================================================ keys
bool SheetsApp::on_key(const Event& event) {
    if (edit_) {
        edit_key(event);
        return true;
    }
    if (event.kind == Event::Kind::paste) {
        paste_text(narrow(event.text));
        return true;
    }
    Sheet& s = sheet();
    const std::string& key = event.key;
    const KeyParts parts(key);
    if (is_arrow(parts.base) && !parts.alt && !bindings_.contains(key)) {
        tab_col_.reset();
        move(parts);
        return true;
    }
    if (is_one_of(key, {"Enter", "Tab", "S-Tab"})) {
        const Area2 area = s.selection();
        if (area.single()) {
            after_enter(key);
        } else {  // the first move inside of the selection leaves it
            s.anchor.reset();
            s.r = key == "Enter" ? std::min(area.r1 + 1, area.r2) : area.r1;
            s.c = key == "Enter" ? area.c1 : std::min(area.c1 + 1, area.c2);
        }
        return true;
    }
    if (key == "Esc") {
        s.anchor.reset();
        moving_.reset();
        return true;
    }
    if (event.character >= U' ' && !parts.ctrl && !parts.alt) {
        start_edit(Text(1, event.character));
        return true;
    }
    return false;
}

std::optional<Place> SheetsApp::visible(int r, int c, int dr, int dc) const {
    const Sheet& s = sheet();
    while (r >= 0 && r < kMaxRows && dr != 0 && s.hidden_rows.contains(r)) {
        r += dr;
    }
    while (c >= 0 && c < kMaxCols && dc != 0 && s.width(c) == 0) {
        c += dc;
    }
    return r >= 0 && r < kMaxRows && c >= 0 && c < kMaxCols ? std::optional(Place{r, c}) : std::nullopt;
}

void SheetsApp::step(int dr, int dc) {
    Sheet& s = sheet();
    int r = s.r;
    int c = s.c;
    const Area2* merged = s.anchor ? nullptr : s.merged(r, c);
    if (merged != nullptr) {
        r = dr > 0 ? merged->r2 : dr < 0 ? merged->r1 : r;
        c = dc > 0 ? merged->c2 : dc < 0 ? merged->c1 : c;
    }
    if (const auto next = visible(r + dr, c + dc, dr, dc)) {
        s.r = next->r;
        s.c = next->c;
        merged = s.anchor ? nullptr : s.merged(s.r, s.c);
        if (merged != nullptr) {
            s.r = dr != 0 ? merged->r1 : s.r;
            s.c = dc != 0 ? merged->c1 : s.c;
        }
    }
}

void SheetsApp::move(const KeyParts& key) {
    Sheet& s = sheet();
    if (!key.shift) {
        s.anchor.reset();
    } else if (!s.anchor) {
        s.anchor = Place{s.r, s.c};
    }
    const std::string& base = key.base;
    if (is_one_of(base, {"Left", "Right", "Up", "Down"})) {
        const int dr = base == "Up" ? -1 : base == "Down" ? 1 : 0;
        const int dc = base == "Left" ? -1 : base == "Right" ? 1 : 0;
        if (key.ctrl) {
            const Place to = edge(dr, dc);
            s.r = to.r;
            s.c = to.c;
        } else {
            step(dr, dc);
        }
    } else if (base == "Home") {
        s.r = key.ctrl ? s.freeze.first : s.r;
        s.c = key.ctrl ? s.freeze.second : 0;
    } else if (base == "End" && key.ctrl) {
        const auto [height, width] = s.size();
        s.r = std::max(height - 1, 0);
        s.c = std::max(width - 1, 0);
    } else if (base == "End") {
        int last = 0;
        for (const auto& [at, cell] : s.cells) {
            last = at.r == s.r && !cell.v.empty() ? std::max(last, at.c) : last;
        }
        s.c = last;
    } else {
        const int by = std::max(1, page_ - s.freeze.first - 1) * (base == "PgDn" ? 1 : -1);
        const int r = std::clamp(s.r + by, 0, kMaxRows - 1);
        s.top = std::clamp(s.top + by, s.freeze.first, kMaxRows - 1);
        const auto next = visible(r, s.c, 1, 0);
        s.r = next ? next->r : r;
    }
}

// Ctrl+arrow: to the end of the filled block or to the next one
Place SheetsApp::edge(int dr, int dc) const {
    const Sheet& s = sheet();
    const auto [height, width] = s.size();
    const auto full = [&](int r, int c) {
        const Cell* cell = s.cell(r, c);
        return cell != nullptr && !cell->v.empty();
    };
    int r = s.r;
    int c = s.c;
    const bool inside = full(r, c) && full(r + dr, c + dc);
    while (true) {
        const int nr = r + dr;
        const int nc = c + dc;
        if (nr < 0 || nr >= kMaxRows || nc < 0 || nc >= kMaxCols || (inside && !full(nr, nc))) {
            return {r, c};
        }
        r = nr;
        c = nc;
        if (!inside && full(r, c)) {
            return {r, c};
        }
        if (dr > 0 && r >= height) {
            return {kMaxRows - 1, c};
        }
        if (dc > 0 && c >= width) {
            return {r, kMaxCols - 1};
        }
    }
}

// ================================================================ mouse
std::pair<std::optional<int>, std::optional<int>> SheetsApp::cell_at(int row, int col) const {
    std::pair<std::optional<int>, std::optional<int>> out;
    const int i = row - body_.row - 2;
    if (i >= 0 && i < std::ssize(shown_rows_)) {
        out.first = shown_rows_[static_cast<size_t>(i)];
    }
    for (const Column& column : shown_cols_) {
        if (column.x <= col && col < column.x + column.width) {
            out.second = column.c;
        }
    }
    return out;
}

void SheetsApp::on_mouse(const Mouse& mouse) {
    if (!has_doc()) {
        return;
    }
    Sheet& s = sheet();
    if (mouse.action == Mouse::Action::wheel_up || mouse.action == Mouse::Action::wheel_down) {
        if (edit_) {
            return;
        }
        const int by = mouse.action == Mouse::Action::wheel_down ? 3 : -3;
        s.top = std::clamp(s.top + by, s.freeze.first, kMaxRows - 1);
        // the cursor goes along, otherwise the screen would jump back
        s.r = std::clamp(s.r, s.top <= s.freeze.first ? 0 : s.top,
                         std::max(s.top, s.top + page_ - s.freeze.first - 1));
        s.r = std::min(s.r, kMaxRows - 1);
        s.anchor.reset();
    } else if (mouse.action == Mouse::Action::release) {
        dragging_ = false;
    } else if (mouse.action == Mouse::Action::drag) {
        const auto [r, c] = cell_at(mouse.row, mouse.col);
        if (dragging_ && r && c && (*r != s.r || *c != s.c)) {
            s.anchor = s.anchor ? s.anchor : Place{s.r, s.c};
            s.r = *r;
            s.c = *c;
            if (edit_ && edit_->point) {
                set_point();
            }
        }
    } else if (mouse.button == 1) {
        press(mouse);
    }
}

void SheetsApp::press(const Mouse& mouse) {
    if (mouse.row == body_.row + body_.height - 1) {
        for (const Tab& tab : sheet_tabs_) {
            if (mouse.col < tab.begin || mouse.col >= tab.end) {
                continue;
            }
            if (edit_ && !may_point() && !finish()) {
                return;
            }
            if (tab.sheet) {
                book().active = *tab.sheet;
            } else if (!edit_) {
                execute("add_sheet");
            }
            return;
        }
        return;
    }
    if (mouse.row == body_.row && mouse.col > 9 && !edit_) {
        start_edit();
        return;
    }
    const auto [r, c] = cell_at(mouse.row, mouse.col);
    if (edit_) {
        if (r && c && may_point()) {
            if (!edit_->point) {
                edit_->point = std::ssize(edit_->line.text());
            }
            Sheet& s = sheet();
            s.r = *r;
            s.c = *c;
            s.anchor.reset();
            dragging_ = true;
            set_point();
            return;
        }
        if (!finish()) {
            return;
        }
    }
    Sheet& s = sheet();
    if (mouse.row == body_.row + 1) {
        if (mouse.col < shown_cols_.front().x) {
            execute("select_all");
        } else if (c) {
            s.r = 0;
            s.c = *c;
            s.anchor = Place{kMaxRows - 1, *c};
        }
        return;
    }
    if (!r) {
        return;
    }
    if (mouse.col < shown_cols_.front().x) {
        s.r = *r;
        s.c = 0;
        s.anchor = Place{*r, kMaxCols - 1};
        return;
    }
    if (!c) {
        return;
    }
    if (!mouse.shift && ui().is_double_click(*r, *c)) {
        s.r = *r;
        s.c = *c;
        start_edit();
        return;
    }
    s.anchor = mouse.shift ? (s.anchor ? s.anchor : Place{s.r, s.c}) : std::nullopt;
    s.r = *r;
    s.c = *c;
    dragging_ = true;
    tab_col_.reset();
}

// ================================================================ the rest of the state
void SheetsApp::doc_changed() {
    edit_.reset();
    tab_col_.reset();
    dragging_ = false;
}

void SheetsApp::on_leave() {
    if (edit_ && !finish()) {
        edit_.reset();
    }
}

void SheetsApp::reloaded(FileDoc& before, FileDoc& after) {
    const auto& old = static_cast<Workbook&>(before);
    auto& fresh = static_cast<Workbook&>(after);
    fresh.active = std::min(old.active, static_cast<int>(fresh.sheets.size()) - 1);
    for (const SheetPtr& s : fresh.sheets) {
        if (const SheetPtr was = old.find(s->name)) {
            s->r = was->r;
            s->c = was->c;
            s->top = was->top;
            s->left = was->left;
        }
    }
    doc_changed();
}

}  // namespace dornix
