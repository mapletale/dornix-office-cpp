// Menus and commands of the spreadsheet.
#include <algorithm>
#include <cmath>

#include "analysis.h"
#include "exporting.h"
#include "numfmt.h"
#include "pattern.h"
#include "sheetio.h"
#include "sheets_app.h"

namespace dornix {
namespace {

bool overlap(const Area2& a, const Area2& b) {
    return a.r2 >= b.r1 && a.r1 <= b.r2 && a.c2 >= b.c1 && a.c1 <= b.c2;
}

}  // namespace

std::vector<std::pair<std::string, std::string>> color_names() {
    return {{"red", _s("Red")},   {"green", _s("Green")},     {"blue", _s("Blue")}, {"yellow", _s("Yellow")},
            {"cyan", _s("Cyan")}, {"magenta", _s("Magenta")}, {"gray", _s("Gray")}, {"white", _s("White")}};
}

SheetsApp::SheetsApp(Office& office) : App(office) {
    for (const auto& [key, name] : std::initializer_list<std::pair<const char*, const char*>>{
             {"F4", "edit"},           {"F5", "insert_date"},     {"F8", "delete_rows"},
             {"F9", "autosum"},        {"M-=", "autosum"},        {"S-F9", "chart"},
             {"S-F3", "function"},     {"C-g", "goto"},           {"C-b", "bold"},
             {"C-u", "underline"},     {"C-d", "fill_down"},      {"C-e", "fill_right"},
             {"C-a", "select_all"},    {"Del", "clear"},          {"Backspace", "clear"},
             {"C-PgDn", "next_sheet"}, {"C-PgUp", "prev_sheet"},  {"M-PgDn", "next_sheet"},
             {"M-PgUp", "prev_sheet"}, {"C-Space", "select_col"}, {"C-k", "delete_rows"},
             {"M-c", "copy_table"},    {"C-t", "insert_time"},    {"F12", "note"}}) {
        bind(key, name);
    }
    add_commands();
    ready();
}

FileKinds SheetsApp::kinds() const {
    return {{".xlsx", "Excel"}, {".ods", "LibreOffice, OpenOffice"}, {".csv", "CSV"}, {".tsv", "TSV"}};
}

std::vector<FunctionKey> SheetsApp::function_keys() const {
    return {{"1", N_("Help"), "help"},   {"2", N_("Save"), "save"},          {"3", N_("Open"), "open"},
            {"4", N_("Edit"), "edit"},   {"5", N_("Date"), "insert_date"},   {"6", N_("Window"), "next_doc"},
            {"7", N_("Search"), "find"}, {"8", N_("DelRow"), "delete_rows"}, {"9", N_("Sum"), "autosum"},
            {"10", N_("Menu"), "menu"}};
}

std::vector<MenuRows> SheetsApp::menus() const {
    MenuRows view{N_("&View"),
                  {{N_("Free&ze panes here"), "", "freeze"},
                   {N_("S&how formulas"), "", "toggle_formulas"},
                   {N_("&Grid lines"), "", "toggle_grid"},
                   {N_("F&unction names in my language"), "", "toggle_local"},
                   {},
                   {N_("Column &width..."), "", "col_width"},
                   {N_("Fit width to te&xt"), "", "fit"},
                   {N_("Hide &rows"), "", "hide_rows"},
                   {N_("Hide &columns"), "", "hide_cols"},
                   {N_("&Show hidden"), "", "unhide"},
                   {}}};
    const std::vector<MenuRow> common = view_rows();
    view.rows.insert(view.rows.end(), common.begin(), common.end());
    return {file_menu({{N_("Export to &HTML, PDF..."), "", "export"}}),
            {N_("&Edit"),
             {{N_("&Undo"), "C-z", "undo"},
              {N_("&Redo"), "C-y", "redo"},
              {},
              {N_("Cu&t"), "C-x", "cut"},
              {N_("&Copy"), "C-c", "copy"},
              {N_("&Paste"), "C-v", "paste"},
              {N_("Paste &special..."), "", "paste_special"},
              {N_("Copy as a framed ta&ble"), "M-c", "copy_table"},
              {},
              {N_("Edit t&he cell"), "F4", "edit"},
              {N_("C&lear"), "Del", "clear"},
              {N_("Clear for&mats"), "", "clear_formats"},
              {},
              {N_("Fill &down"), "C-d", "fill_down"},
              {N_("Fill r&ight"), "C-e", "fill_right"},
              {N_("Fill &with a series"), "", "fill_series"},
              {},
              {N_("&Find text..."), "F7", "find"},
              {N_("Find &next"), "S-F7", "find_next"},
              {N_("R&eplace..."), "C-r", "replace"},
              {N_("&Go to cell..."), "C-g", "goto"},
              {N_("Select &all"), "C-a", "select_all"}}},
            std::move(view),
            {N_("I&nsert"),
             {{N_("&Rows above"), "", "insert_rows"},
              {N_("&Columns to the left"), "", "insert_cols"},
              {},
              {N_("Delete r&ows"), "F8", "delete_rows"},
              {N_("Delete colu&mns"), "", "delete_cols"},
              {},
              {N_("&Sum"), "F9", "autosum"},
              {N_("&Function..."), "S-F3", "function"},
              {N_("C&hart..."), "S-F9", "chart"},
              {N_("Charts of this sh&eet..."), "", "charts"},
              {},
              {N_("&Date"), "F5", "insert_date"},
              {N_("&Time"), "C-t", "insert_time"},
              {N_("&Note to the cell..."), "F12", "note"},
              {},
              {N_("N&ame of a range..."), "", "name_range"},
              {N_("&List of names..."), "", "names"}}},
            {N_("F&ormat"),
             {{N_("&Number format..."), "", "number_format"},
              {N_("&More decimals"), "", "more_digits"},
              {N_("&Fewer decimals"), "", "less_digits"},
              {},
              {N_("&Bold"), "C-b", "bold"},
              {N_("&Italic"), "", "italic"},
              {N_("&Underline"), "C-u", "underline"},
              {N_("&Text color..."), "", "text_color"},
              {N_("Fill &color..."), "", "fill_color"},
              {N_("&Wrap text (in Excel)"), "", "wrap"},
              {N_("Bo&rders (in Excel)"), "", "border"},
              {},
              {N_("Align &left"), "", "align_left"},
              {N_("Align c&enter"), "", "align_center"},
              {N_("Align ri&ght"), "", "align_right"},
              {},
              {N_("&Join cells"), "", "merge"},
              {N_("&Split cells"), "", "unmerge"}}},
            {N_("&Data"),
             {{N_("&Sort..."), "", "sort"},
              {N_("&Filter by this column..."), "", "filter"},
              {N_("Show &all rows"), "", "filter_off"},
              {},
              {N_("&Pivot table..."), "", "pivot"},
              {N_("&Remove duplicates"), "", "unique"},
              {N_("Split text into &columns..."), "", "split_text"},
              {},
              {N_("&Goal seek..."), "", "goal"},
              {N_("S&tatistics of the block"), "", "stats"}}},
            window_menu({{},
                         {N_("Ne&xt sheet"), "C-PgDn", "next_sheet"},
                         {N_("Pre&vious sheet"), "C-PgUp", "prev_sheet"},
                         {N_("Lis&t of sheets..."), "", "sheet_list"},
                         {N_("&Add a sheet..."), "", "add_sheet"},
                         {N_("&Copy the sheet"), "", "copy_sheet"},
                         {N_("&Rename the sheet..."), "", "rename_sheet"},
                         {N_("&Move the sheet..."), "", "move_sheet"},
                         {N_("&Delete the sheet"), "", "delete_sheet"}}),
            help_menu()};
}

bool SheetsApp::is_checked(const std::string& name) const {
    if (!has_doc()) {
        return false;
    }
    const Sheet& s = sheet();
    const CellStyle& style = *s.style(s.r, s.c);
    const std::map<std::string, bool> now{{"toggle_formulas", formulas_},
                                          {"toggle_grid", grid_},
                                          {"toggle_local", office_.options.local_functions},
                                          {"bold", style.bold},
                                          {"italic", style.italic},
                                          {"underline", style.underline},
                                          {"wrap", style.wrap},
                                          {"border", style.border},
                                          {"align_left", style.align == "left"},
                                          {"align_center", style.align == "center"},
                                          {"align_right", style.align == "right"},
                                          {"freeze", s.freeze != std::pair(0, 0)},
                                          {"filter", s.filter && !s.filter->conditions.empty()}};
    const auto found = now.find(name);
    return found != now.end() && found->second;
}

void SheetsApp::add_commands() {
    command("edit", [this] { start_edit(); });
    command("clear", [this] {
        const Workbook::Edit edit(book());
        book().clear_range(sheet(), sheet().selection());
    });
    command("clear_formats", [this] {
        const Workbook::Edit edit(book());
        book().clear_range(sheet(), sheet().selection(), false, true);
    });
    command("select_all", [this] {
        Sheet& s = sheet();
        const auto [height, width] = s.size();
        s.r = s.c = 0;
        s.anchor = Place{std::max(height - 1, 0), std::max(width - 1, 0)};
    });
    command("select_col", [this] {
        sheet().r = 0;
        sheet().anchor = Place{kMaxRows - 1, sheet().c};
    });
    command("copy", [this] { copy(false); });
    command("cut", [this] { cut(); });
    command("paste", [this] { paste(); });
    command("paste_special", [this] { paste_special(); });
    command("copy_table", [this] {
        const Area2 area = book().table_at(sheet());
        set_clip(framed(book().rows_text(sheet(), area), book().aligned(sheet(), area),
                        book().has_heads(sheet(), area)) +
                 "\n");
        message(_s("The table with frames is copied, paste it into a text"));
    });
    command("fill_down", [this] { fill(true, true); });
    command("fill_right", [this] { fill(false, true); });
    command("fill_series", [this] { fill_series(); });
    command("find", [this] {
        if (find_form(_s("Find"), false)) {
            find_next();
        }
    });
    command("find_next", [this] {
        if (!last_.query.empty() || find_form(_s("Find"), false)) {
            find_next();
        }
    });
    command("replace", [this] { replace(); });
    command("goto", [this] {
        if (const auto text =
                ui().prompt(say("Go to"), say("Cell, range or name (B12, Sheet2!A1, total):"), {}, {}, 56)) {
            go_to(str::trim(narrow(*text)));
        }
    });
    // view
    command("freeze", [this] { freeze(); });
    command("toggle_formulas", [this] { formulas_ = !formulas_; });
    command("toggle_grid", [this] { grid_ = !grid_; });
    command("toggle_local", [this] {
        office_.options.local_functions = !office_.options.local_functions;
        office_.save_options();
    });
    command("col_width", [this] {
        Sheet& s = sheet();
        const Area2 area = s.selection();
        const int now = s.width(s.c);
        if (const auto n =
                ask_int(_s("Column width"), _s("Width in characters:"), now > 0 ? now : 10, 1, 200)) {
            const Workbook::Edit edit(book());
            for (int c = area.c1; c <= std::min(area.c2, area.c1 + 500); ++c) {
                book().set_width(s, c, *n);
            }
        }
    });
    command("fit", [this] {
        Sheet& s = sheet();
        const Area2 area = s.selection();
        const Workbook::Edit edit(book());
        for (int c = area.c1; c <= std::max(area.c1, std::min(area.c2, s.size().second)); ++c) {
            book().fit_width(s, c);
        }
    });
    command("hide_rows", [this] { hide(true); });
    command("hide_cols", [this] { hide(false); });
    command("unhide", [this] { unhide(); });
    // insert
    command("insert_rows", [this] { insert_lines(true, 1); });
    command("insert_cols", [this] { insert_lines(false, 1); });
    command("delete_rows", [this] { insert_lines(true, -1); });
    command("delete_cols", [this] { insert_lines(false, -1); });
    command("autosum", [this] { autosum(); });
    command("function", [this] { choose_function(); });
    command("chart", [this] { make_chart(); });
    command("charts", [this] { choose_chart(); });
    command("insert_date", [this] { insert_date(); });
    command("insert_time", [this] {
        const Workbook::Edit edit(book());
        book().type_in(sheet(), sheet().r, sheet().c, dates::show(dates::now().time));
    });
    command("note", [this] { edit_note(); });
    command("name_range", [this] { name_range(); });
    command("names", [this] { list_names(); });
    // format
    command("number_format", [this] { number_format(); });
    command("more_digits", [this] { change_digits(1); });
    command("less_digits", [this] { change_digits(-1); });
    command("bold", [this] { toggle(&CellStyle::bold); });
    command("italic", [this] { toggle(&CellStyle::italic); });
    command("underline", [this] { toggle(&CellStyle::underline); });
    command("wrap", [this] { toggle(&CellStyle::wrap); });
    command("border", [this] { toggle(&CellStyle::border); });
    command("text_color", [this] { choose_color(_s("Text color"), &CellStyle::color); });
    command("fill_color", [this] { choose_color(_s("Fill color"), &CellStyle::fill); });
    command("align_left", [this] { align("left"); });
    command("align_center", [this] { align("center"); });
    command("align_right", [this] { align("right"); });
    command("merge", [this] { merge(); });
    command("unmerge", [this] { unmerge(); });
    // data
    command("sort", [this] { sort(); });
    command("filter", [this] { filter(); });
    command("filter_off", [this] {
        const Workbook::Edit edit(book());
        book().set_filter(sheet(), std::nullopt);
    });
    command("unique", [this] {
        if (const auto t = table()) {
            const Workbook::Edit edit(book());
            message(str::say("Repeated rows deleted: %d", book().unique(sheet(), t->area, t->heads)));
        }
    });
    command("split_text", [this] { split_text(); });
    command("stats", [this] { statistics(); });
    command("goal", [this] { seek_goal(); });
    command("pivot", [this] { make_pivot(); });
    // sheets
    command("next_sheet", [this] { next_sheet(1); });
    command("prev_sheet", [this] { next_sheet(-1); });
    command("sheet_list", [this] {
        std::vector<std::string> names;
        for (const SheetPtr& s : book().sheets) {
            names.push_back(s->name);
        }
        if (const auto i = choose_one(ui(), _s("Sheets"), names, static_cast<size_t>(book().active))) {
            book().active = static_cast<int>(*i);
        }
    });
    command("add_sheet", [this] {
        if (const auto name = ask_sheet_name(_s("New sheet"), book().free_name())) {
            const Workbook::Edit edit(book());
            book().add_sheet(*name);
        }
    });
    command("copy_sheet", [this] {
        const Workbook::Edit edit(book());
        book().copy_sheet(sheet_ptr());
    });
    command("rename_sheet", [this] {
        const auto name = ask_sheet_name(_s("Rename the sheet"), sheet().name, &sheet());
        if (name && *name != sheet().name) {
            const Workbook::Edit edit(book());
            book().rename(sheet_ptr(), *name);
        }
    });
    command("move_sheet", [this] {
        const int count = static_cast<int>(book().sheets.size());
        if (const auto n =
                ask_int(_s("Move the sheet"), _s("New number of the sheet:"), book().active + 1, 1, count)) {
            const Workbook::Edit edit(book());
            book().move_sheet(sheet_ptr(), *n - 1 - book().active);
        }
    });
    command("delete_sheet", [this] {
        if (book().sheets.size() == 1) {
            fail(_s("The last sheet cannot be deleted"));
            return;
        }
        if (!sheet().cells.empty() &&
            !confirm(ui(), _s("Delete the sheet"), str::say("Delete the sheet \"%s\"?", sheet().name), 1)) {
            return;
        }
        const Workbook::Edit edit(book());
        book().delete_sheet(sheet_ptr());
        message(_s("The sheet is deleted, Ctrl+Z brings it back"));
    });
    command("export", [this] { export_table(); });
}

std::string SheetsApp::as_text() {
    const Sheet& s = sheet();
    const auto [height, width] = s.size();
    if (s.cells.empty() || height == 0) {
        return "";
    }
    const Area2 chosen = s.selection();
    const Area2 area = chosen.single() ? Area2{0, 0, height - 1, width - 1} : book().used(s, chosen);
    return framed(book().rows_text(s, area), book().aligned(s, area), book().has_heads(s, area));
}

// ================================================================ the clipboard
std::string SheetsApp::copy(bool quiet) {
    const SheetPtr s = sheet_ptr();
    const auto block = std::make_shared<const Block>(book().copy_block(s, s->selection()));
    std::vector<std::string> lines;
    for (const auto& row : book().rows_text(*s, block->area)) {
        lines.push_back(str::join(row, "\t"));
    }
    std::string text = str::join(lines, "\n");
    set_clip<Block>(text, block);
    moving_.reset();
    if (!quiet) {
        message(str::say("Copied: %s", range_name(s->selection())));
    }
    return text;
}

void SheetsApp::cut() {
    const std::string text = copy(true);
    moving_ = Moving{&doc(), sheet_ptr(), sheet().selection(), text};
    message(_s("Now go to the new place and press Ctrl+V"));
}

void SheetsApp::paste() {
    const Copied clip = office_.get_clip();
    const std::string text = narrow(clip.text);
    const auto& sheets = book().sheets;
    if (moving_ && moving_->book == &doc() && moving_->text == text &&
        std::find(sheets.begin(), sheets.end(), moving_->sheet) != sheets.end()) {
        const Moving what = *moving_;
        moving_.reset();
        const Area2 to = sheet().selection();
        const Workbook::Edit edit(book());
        select(book().move(what.sheet, what.area, sheet_ptr(), to.r1, to.c1));
    } else if (clip.as<Block>() != nullptr) {
        paste_cells(Workbook::Paste::all);
    } else if (text.empty()) {
        message(_s("Clipboard is empty"));
    } else {
        paste_text(text);
    }
}

void SheetsApp::paste_cells(Workbook::Paste what) {
    const auto block = office_.get_clip().as<Block>();
    const Area2 area = sheet().selection();
    const Workbook::Edit edit(book());
    select(book().paste_block(sheet(), area.r1, area.c1, *block, area, what));
}

void SheetsApp::paste_text(const std::string& text) {
    const Area2 area = sheet().selection();
    const Workbook::Edit edit(book());
    select(book().paste_text(sheet(), area.r1, area.c1, text));
}

void SheetsApp::paste_special() {
    if (office_.get_clip().as<Block>() == nullptr) {
        paste();
        return;
    }
    const auto i = choose_one(
        ui(), _s("Paste"), {_s("Values without formulas"), _s("Only the look"), _s("Rows become columns")});
    if (i) {
        constexpr Workbook::Paste kWhat[] = {Workbook::Paste::values, Workbook::Paste::styles,
                                             Workbook::Paste::turn};
        paste_cells(kWhat[*i]);
    }
}

void SheetsApp::select(const Area2& area) {
    Sheet& s = sheet();
    s.r = area.r1;
    s.c = area.c1;
    s.anchor = area.single() ? std::nullopt : std::optional(Place{area.r2, area.c2});
}

void SheetsApp::on_calculated(const Text& answer) {
    const Workbook::Edit edit(book());
    book().type_in(sheet(), sheet().r, sheet().c, narrow(answer));
}

// ================================================================ filling
void SheetsApp::fill(bool down, bool copy) {
    Sheet& s = sheet();
    Area2 area = s.selection();
    int& first = down ? area.r1 : area.c1;
    if (first == (down ? area.r2 : area.c2)) {  // nothing below is selected: take the cell above
        if (first == 0) {
            return;
        }
        --first;
    }
    if (area.r2 == kMaxRows - 1 || area.c2 == kMaxCols - 1) {
        area = book().used(s, area);
    }
    const Workbook::Edit edit(book());
    book().fill(s, area, down, copy);
}

void SheetsApp::fill_series() {
    const Sheet& s = sheet();
    const Area2 a = s.selection();
    if (a.single()) {
        fail(_s("Select the first cells and the empty ones after them"));
        return;
    }
    const std::vector<Place> top = book().filled(s, {a.r1, a.c1, a.r1, a.c2});
    const bool more = std::any_of(top.begin(), top.end(), [&](const Place& at) { return at.c > a.c1; });
    const bool down = !top.empty() && a.r2 > a.r1 && (a.c1 == a.c2 || more || a.r2 - a.r1 > a.c2 - a.c1);
    fill(down, false);
}

// ================================================================ find
bool SheetsApp::find_form(const std::string& title, bool replace) {
    Form form(ui(), title);
    form.edit("query", _s("Find:"), last_.query, office_.state.history("find"));
    if (replace) {
        form.edit("to", _s("Replace with:"), last_.to, office_.state.history("replace"));
    }
    form.check("case", _s("&Match case"), last_.match_case).check("whole", _s("&Whole cell"), last_.whole);
    if (!replace) {
        form.check("formulas", _s("Look in &formulas"), last_.formulas);
    }
    if (!form.run() || form["query"].empty()) {
        return false;
    }
    last_.query = form["query"];
    last_.match_case = form.on("case");
    last_.whole = form.on("whole");
    const bool secret =
        std::any_of(docs_.begin(), docs_.end(), [](const DocPtr& d) { return d->lock != nullptr; });
    office_.state.add_history("find", wide(last_.query), secret);
    if (replace) {
        last_.to = form["to"];
        if (!last_.to.empty()) {
            office_.state.add_history("replace", wide(last_.to), secret);
        }
    } else {
        last_.formulas = form.on("formulas");
    }
    return true;
}

std::function<bool(const std::string&)> SheetsApp::matcher() const {
    const Search last = last_;
    const std::string query = last.match_case ? last.query : str::lower(last.query);
    return [last, query](const std::string& text) {
        const std::string in = last.match_case ? text : str::lower(text);
        return last.whole ? in == query : str::contains(in, query);
    };
}

void SheetsApp::find_next() {
    const auto matches = matcher();
    const auto count = static_cast<int>(book().sheets.size());
    const Place start{sheet().r, sheet().c};
    const int first = book().active;
    for (int i = 0; i <= count; ++i) {
        Sheet& s = *book().sheets[static_cast<size_t>((first + i) % count)];
        for (const Place& at : book().filled(s, {0, 0, kMaxRows - 1, kMaxCols - 1})) {
            if ((i == 0 && at <= start) || (i == count && at > start)) {
                continue;
            }
            if (matches(last_.formulas ? book().source(s, at.r, at.c) : book().shown(s, at.r, at.c).text)) {
                book().active = (first + i) % count;
                select({at.r, at.c, at.r, at.c});
                return;
            }
        }
    }
    fail(str::say("Not found: %s", last_.query));
}

void SheetsApp::replace() {
    if (!find_form(_s("Replace"), true)) {
        return;
    }
    Sheet& s = sheet();
    const auto matches = matcher();
    const Area2 area = s.selection();
    const Pattern pattern(wide(last_.query), {.match_case = last_.match_case});
    const Text to = wide(last_.to);
    int count = 0;
    {
        const Workbook::Edit edit(book());
        for (const Place& at :
             book().filled(s, area.single() ? Area2{0, 0, kMaxRows - 1, kMaxCols - 1} : area)) {
            const std::string text = book().source(s, at.r, at.c);
            if (text.empty() || !matches(text)) {
                continue;
            }
            const Text before = wide(text);
            Text after;
            Index done = 0;
            for (const Pattern::Match& match : pattern.find_all(before)) {
                after +=
                    before.substr(static_cast<size_t>(done), static_cast<size_t>(match.begin - done)) + to;
                done = match.end;
            }
            after += before.substr(static_cast<size_t>(done));
            try {
                book().type_in(s, at.r, at.c, narrow(after));
                ++count;
            } catch (const FormulaError&) {  // NOLINT: a formula that would break stays as it is
            }
        }
    }
    if (count > 0) {
        message(str::say("Cells changed: %d", count));
    } else {
        fail(str::say("Not found: %s", last_.query));
    }
}

void SheetsApp::go_to(std::string text) {
    if (text.starts_with('=')) {
        text.erase(0, 1);
    }
    if (text.empty()) {
        return;
    }
    const auto name = book().names.find(str::lower(text));
    const auto [sheet_name, ref] = split_ref(name == book().names.end() ? text : name->second.substr(1));
    const auto area = parse_range(str::upper(ref));
    const SheetPtr s = sheet_name ? book().find(*sheet_name) : sheet_ptr();
    if (!area || s == nullptr) {
        fail(str::say("There is no such place: %s", text));
        return;
    }
    book().active =
        static_cast<int>(std::find(book().sheets.begin(), book().sheets.end(), s) - book().sheets.begin());
    select(*area);
}

// ================================================================ view
void SheetsApp::freeze() {
    Sheet& s = sheet();
    const std::pair none(0, 0);
    const std::pair here(s.r, s.c);
    if (s.freeze == none && here == none) {
        fail(_s("Go to the first cell that should move, then freeze"));
        return;
    }
    const Workbook::Edit edit(book());
    const bool on = s.freeze == none;
    book().assign(s.freeze, on ? here : none);
    message(on ? _s("Rows above and columns to the left stay in place") : _s("Not frozen any more"));
}

void SheetsApp::hide(bool rows) {
    Sheet& s = sheet();
    const Area2 area = s.selection();
    const int first = rows ? area.r1 : area.c1;
    const int last = rows ? area.r2 : area.c2;
    if (last - first >= (rows ? kMaxRows : kMaxCols) - 1) {
        return;
    }
    {
        const Workbook::Edit edit(book());
        std::set<int> hidden = rows ? s.hidden_rows : s.hidden_cols;
        for (int i = first; i <= last; ++i) {
            hidden.insert(i);
        }
        book().assign(rows ? s.hidden_rows : s.hidden_cols, std::move(hidden));
    }
    s.anchor.reset();
    step(rows ? 1 : 0, rows ? 0 : 1);
}

void SheetsApp::unhide() {
    Sheet& s = sheet();
    const Workbook::Edit edit(book());
    book().assign(s.hidden_rows, {});
    book().assign(s.hidden_cols, {});
    if (s.filter) {
        book().assign(s.filter, AutoFilter{s.filter->area, {}});
    }
}

// ================================================================ insert
void SheetsApp::insert_lines(bool rows, int sign) {
    Sheet& s = sheet();
    const Area2 area = s.selection();
    const int at = rows ? area.r1 : area.c1;
    const int n = rows ? area.height() : area.width();
    if (n >= (rows ? kMaxRows : kMaxCols)) {
        fail(_s("Select some rows or columns, not all"));
        return;
    }
    {
        const Workbook::Edit edit(book());
        book().insert(s, rows, at, sign * n);
    }
    if (sign < 0) {
        (rows ? s.r : s.c) = at;
        s.anchor.reset();
        message(str::say(rows ? N_("Rows deleted: %d") : N_("Columns deleted: %d"), n));
    }
}

void SheetsApp::autosum() {
    Sheet& s = sheet();
    const auto number = [&](int r, int c) { return book().value(r, c).is_number(); };
    const auto sum = [](const Area2& a) { return "=SUM(" + range_name(a) + ")"; };
    const Area2 chosen = s.selection();
    if (!chosen.single()) {  // sums under the selected columns
        const Area2 a = book().used(s, chosen);
        Place at{a.r1, a.c2 + 1};
        {
            const Workbook::Edit edit(book());
            if (a.r1 == a.r2) {
                if (at.c >= kMaxCols) {
                    return;
                }
                book().type_in(s, at.r, at.c, sum(a));
            } else {
                bool empty = true;
                for (int c = a.c1; c <= a.c2; ++c) {
                    empty = empty && book().value(a.r2, c).empty();
                }
                at = {empty ? a.r2 : a.r2 + 1, a.c1};
                if (at.r >= kMaxRows) {
                    return;
                }
                for (int c = a.c1; c <= a.c2; ++c) {
                    bool any = false;
                    for (int r = a.r1; r < at.r && !any; ++r) {
                        any = number(r, c);
                    }
                    if (any) {
                        book().type_in(s, at.r, c, sum({a.r1, c, at.r - 1, c}));
                    }
                }
            }
        }
        select({at.r, at.c, at.r, at.c});
        return;
    }
    const int r = s.r;
    const int c = s.c;
    int first = r;
    while (first > 0 && number(first - 1, c)) {
        --first;
    }
    std::string ref = first < r ? range_name({first, c, r - 1, c}) : "";
    if (ref.empty()) {
        first = c;
        while (first > 0 && number(r, first - 1)) {
            --first;
        }
        ref = first < c ? range_name({r, first, r, c - 1}) : "";
    }
    const Names& names = book().local_names();
    const auto local = names.find("SUM");
    start_edit(
        wide("=" + (local == names.end() ? "SUM" : local->second) + "(" + ref + (ref.empty() ? "" : ")")));
}

void SheetsApp::insert_date() {
    Sheet& s = sheet();
    const Workbook::Edit edit(book());
    StylePtr look = s.style(s.r, s.c);
    if (!numfmt::is_date_code(look->fmt)) {
        look = restyled(look, [](CellStyle& style) { style.fmt = dates::date_code(); });
    }
    book().set(s, s.r, s.c, Cell{Value(numfmt::to_serial(dates::today())), look});
    grow_width(s, s.r, s.c);
}

void SheetsApp::edit_note() {
    Sheet& s = sheet();
    const Place at{s.r, s.c};
    const auto now = s.notes.find(at);
    Form form(ui(), str::say("Note to %s", cell_name(at.r, at.c)));
    form.text("text", _s("Text:"), now == s.notes.end() ? "" : now->second, 6);
    if (form.run()) {
        const Workbook::Edit edit(book());
        const std::string text = form.trimmed("text");
        book().put(s.notes, at, text.empty() ? std::nullopt : std::optional(text));
    }
}

void SheetsApp::name_range() {
    const Sheet& s = sheet();
    const Area2 a = s.selection();
    const auto fixed = [](int r, int c) { return "$" + col_name(c) + "$" + std::to_string(r + 1); };
    const std::string target =
        "=" + quote_sheet(s.name) + "!" + fixed(a.r1, a.c1) + (a.single() ? "" : ":" + fixed(a.r2, a.c2));
    std::string text = target;
    while (true) {
        const auto answer = ui().prompt(say("Name of a range"), say("Name:"), {}, {}, 60, wide(text));
        const std::string name = answer ? str::trim(narrow(*answer)) : "";
        if (name.empty()) {
            return;
        }
        text = Workbook::bad_label(name);
        if (text.empty()) {
            const Workbook::Edit edit(book());
            book().set_name(name, target);
            message(str::say("Now %s can be used in formulas", name));
            return;
        }
    }
}

void SheetsApp::list_names() {
    Index at = 0;
    while (true) {
        std::vector<std::string> keys;
        std::vector<Text> shown;
        for (const auto& [key, target] : book().names) {
            keys.push_back(key);
            shown.push_back(wide(str::pad(book().labels.at(key), 20) + " " + target));
        }
        if (keys.empty()) {
            message(_s("There are no names yet"));
            return;
        }
        const auto choice = ui().choose_or_delete({.title = say("Names"),
                                                   .items = shown,
                                                   .selected = std::min(at, std::ssize(shown) - 1),
                                                   .hint = say("Enter - go there   Del - delete"),
                                                   .can_delete = true});
        if (!choice) {
            return;
        }
        at = choice->index;
        const std::string key = keys[static_cast<size_t>(at)];
        if (!choice->erase) {
            go_to(key);
            return;
        }
        const Workbook::Edit edit(book());
        book().set_name(key, std::nullopt);
    }
}

// ================================================================ charts
std::optional<Form> SheetsApp::chart_form(const Chart& chart, bool turn) {
    Form form(ui(), _s("Chart"), 56);
    form.choice("kind", _s("Kind:"), charts::kind_names(), chart.kind)
        .edit("title", _s("Title:"), chart.title);
    if (turn) {
        form.check("turn", _s("&Swap rows and columns"), false);
    }
    return form.run() ? std::optional(std::move(form)) : std::nullopt;
}

void SheetsApp::make_chart() {
    Sheet& s = sheet();
    const Area2 area = book().table_at(s);
    const Chart first = book().make_chart(s, area, "column");
    const auto data = book().chart_data(s, first);
    const bool has_numbers = std::any_of(data.series.begin(), data.series.end(), [](const auto& series) {
        return std::any_of(series.second.begin(), series.second.end(),
                           [](const auto& v) { return v.has_value(); });
    });
    if (!has_numbers) {
        fail(_s("Put the cursor into a table with numbers first"));
        return;
    }
    const bool can_turn = first.series.size() > 1;
    const auto form = chart_form({"column", "", {}}, can_turn);
    if (!form) {
        return;
    }
    const std::optional<bool> by_rows =
        can_turn && form->on("turn") ? std::optional(area.width() <= area.height()) : std::nullopt;
    {
        const Workbook::Edit edit(book());
        std::vector<Chart> all = s.charts;
        all.push_back(book().make_chart(s, area, (*form)["kind"], (*form)["title"], by_rows));
        book().assign(s.charts, std::move(all));
    }
    show_chart(s.charts.size() - 1);
}

void SheetsApp::choose_chart() {
    const Sheet& s = sheet();
    if (s.charts.empty()) {
        message(_s("There are no charts on this sheet, Shift+F9 makes one"));
        return;
    }
    std::map<std::string, std::string> names;
    for (const auto& [kind, name] : charts::kind_names()) {
        names[kind] = name;
    }
    std::vector<std::string> items;
    for (const Chart& chart : s.charts) {
        std::string title = chart.title;
        if (title.empty()) {
            std::vector<std::string> series;
            for (const auto& [name, values] : book().chart_data(s, chart).series) {
                series.push_back(name);
            }
            title = str::clip(str::join(series, ", "), 40);
        }
        const auto name = names.find(chart.kind);
        items.push_back(std::to_string(items.size() + 1) + ". " +
                        (name == names.end() ? chart.kind : name->second) + "  " + title);
    }
    if (items.size() == 1) {
        show_chart(0);
    } else if (const auto i = choose_one(ui(), _s("Charts"), items)) {
        show_chart(*i);
    }
}

// The chart on the whole screen
void SheetsApp::show_chart(size_t index) {
    Sheet& s = sheet();
    Screen& screen = ui().screen();
    std::string text;
    const auto draw = [&] {
        const auto [rows, cols] = screen.size();
        const Chart& chart = s.charts[index];
        screen.clear(style(Role::text));
        screen.fill(0, 0, cols, style(Role::menu));
        put(ui(), 0, 1,
            str::format("%s - %s %zu/%zu", book().name().c_str(), _s("Chart").c_str(), index + 1,
                        s.charts.size()),
            style(Role::menu), cols - 2);
        const charts::Canvas canvas = charts::draw(chart.kind, chart.title, book().chart_data(s, chart),
                                                   std::max(20, cols - 4), std::max(5, rows - 4));
        for (int row = 0; row < canvas.height(); ++row) {
            int col = 2;
            for (const auto& [part, slot] : canvas.segments(row)) {
                const Style look =
                    slot == charts::kText
                        ? style(Role::text)
                        : mix(palette(), slot == charts::kMuted
                                             ? Hue::gray
                                             : hue_named(charts::kSlots[static_cast<size_t>(slot)]));
                col += screen.put(row + 2, col, part, look);
            }
        }
        text = canvas.text();
        screen.fill(rows - 1, 0, cols, style(Role::status));
        put(ui(), rows - 1, 1,
            _s("Esc - back   Enter - kind and title   PgDn - next   Ctrl+C - copy as text   Del - delete"),
            style(Role::status), cols - 2);
    };
    struct Background {  // of the dialogs over the chart
        Ui& ui;
        ~Background() { ui.set_background(nullptr); }
    } const background{ui()};
    ui().set_background(draw);
    const auto change = [&](std::vector<Chart> all) {
        const Workbook::Edit edit(book());
        book().assign(s.charts, std::move(all));
    };
    while (!s.charts.empty()) {
        const size_t count = s.charts.size();
        index %= count;
        draw();
        ui().show();
        const Event event = ui().read();
        const std::string& key = event.key;
        if (event.kind == Event::Kind::mouse) {
            index += event.mouse.action == Mouse::Action::wheel_down ? 1
                     : event.mouse.action == Mouse::Action::wheel_up ? count - 1
                                                                     : 0;
        } else if (event.kind != Event::Kind::key) {
            continue;
        } else if (key == "Esc" || key == "F10" || key == "q" || key == "M-q") {
            return;
        } else if (key == "PgDn" || key == "Right" || key == " " || key == "Space") {
            ++index;
        } else if (key == "PgUp" || key == "Left") {
            index += count - 1;
        } else if (key == "C-c" || key == "C-Ins") {
            set_clip(text + "\n");
            message(_s("The chart is copied as text"));
            return;
        } else if (key == "Del") {
            if (confirm(ui(), _s("Chart"), _s("Delete this chart?"), 1)) {
                std::vector<Chart> all = s.charts;
                all.erase(all.begin() + static_cast<Index>(index));
                change(std::move(all));
            }
        } else if (key == "Enter" || key == "F4") {
            if (const auto form = chart_form(s.charts[index], false)) {
                std::vector<Chart> all = s.charts;
                all[index].kind = (*form)["kind"];
                all[index].title = (*form)["title"];
                change(std::move(all));
            }
        }
    }
}

// ================================================================ format
void SheetsApp::restyle(const std::function<void(CellStyle&)>& change) {
    const Workbook::Edit edit(book());
    book().restyle(sheet(), sheet().selection(), change);
}

void SheetsApp::number_format() {
    Sheet& s = sheet();
    const auto items = numfmt::presets();
    const Value here = book().value(s.r, s.c);
    const Value sample = here.is_number() ? here : Value(1234.5);
    const std::string now = s.style(s.r, s.c)->fmt;
    std::vector<std::string> rows;
    size_t at = 0;
    for (const auto& [code, name] : items) {
        at = code == now ? rows.size() : at;
        rows.push_back(str::pad(name, 30) + numfmt::show(sample, code).text);
    }
    rows.push_back(_s("Own format..."));
    const auto i = choose_one(ui(), _s("Number format"), rows, at);
    if (!i) {
        return;
    }
    std::string code;
    if (*i < items.size()) {
        code = items[*i].first;
    } else {
        const auto own =
            ui().prompt(say("Number format"), say("As in Excel, for example 0.00 or dd.mm.yy:"), wide(now));
        if (!own || own->empty()) {
            return;
        }
        code = narrow(*own);
    }
    restyle([&](CellStyle& style) { style.fmt = code; });
    const Workbook::Edit edit(book());
    std::vector<Place> filled = book().filled(s, s.selection());
    filled.resize(std::min<size_t>(filled.size(), 500));
    for (const Place& p : filled) {
        grow_width(s, p.r, p.c);
    }
}

void SheetsApp::change_digits(int step) {
    Sheet& s = sheet();
    // a digit with its fraction, which is not followed by other digits
    static const Pattern last(U"([0#])(\\.[0#]+)?(?![0#,.])", {.match_case = true, .regex = true});
    const Workbook::Edit edit(book());
    for (const Place& at : book().filled(s, s.selection())) {
        Cell cell = *s.cell(at.r, at.c);
        std::string code = cell.style->fmt;
        const Value v = book().value(at.r, at.c);
        if (numfmt::is_date_code(code) || !v.is_number()) {
            continue;
        }
        if (code.empty() || code == "General") {
            const std::string shown = numfmt::general(v.number());
            const size_t point = shown.find_last_of(".,");
            const std::string digits = point == std::string::npos ? "" : shown.substr(point + 1);
            code = str::is_digits(digits) ? "0." + std::string(digits.size(), '0') : "0";
        }
        const Text before = wide(code);
        Text after;
        Index done = 0;
        for (const Pattern::Match& match : last.find_all(before)) {
            const textutil::Range fraction =
                match.groups.size() > 2 ? match.groups[2] : textutil::Range{-1, -1};
            const Index had = fraction.begin >= 0 ? fraction.end - fraction.begin - 1 : 0;
            const Index digits = std::clamp<Index>(had + step, 0, 15);
            after += before.substr(static_cast<size_t>(done), static_cast<size_t>(match.begin + 1 - done));
            after += digits > 0 ? U"." + Text(static_cast<size_t>(digits), U'0') : Text();
            done = match.end;
        }
        after += before.substr(static_cast<size_t>(done));
        cell.style = restyled(cell.style, [&](CellStyle& style) { style.fmt = narrow(after); });
        book().set(s, at.r, at.c, cell);
    }
}

void SheetsApp::toggle(bool CellStyle::* what) {
    const Area2 area = sheet().selection();
    const bool on = !(sheet().style(area.r1, area.c1)->*what);
    restyle([&](CellStyle& style) { style.*what = on; });
}

void SheetsApp::choose_color(const std::string& title, std::string CellStyle::* what) {
    const std::string now = sheet().style(sheet().r, sheet().c)->*what;
    const auto colors = color_names();
    std::vector<std::string> items{_s("No color")};
    size_t at = 0;
    for (const auto& [name, shown] : colors) {
        at = name == now ? items.size() : at;
        items.push_back(shown);
    }
    if (const auto i = choose_one(ui(), title, items, at)) {
        restyle([&](CellStyle& style) { style.*what = *i > 0 ? colors[*i - 1].first : ""; });
    }
}

void SheetsApp::align(const std::string& side) {
    const Area2 area = sheet().selection();
    const std::string to = sheet().style(area.r1, area.c1)->align == side ? "" : side;
    restyle([&](CellStyle& style) { style.align = to; });
}

void SheetsApp::merge() {
    Sheet& s = sheet();
    const Area2 area = s.selection();
    if (area.single() || area.height() > 10000) {
        fail(_s("Select several cells first"));
        return;
    }
    std::vector<Place> rest = book().filled(s, area);
    std::erase_if(rest, [&](const Place& at) {
        return at == Place{area.r1, area.c1} || s.cell(at.r, at.c)->v.empty();
    });
    if (!rest.empty() &&
        !confirm(ui(), _s("Join cells"), _s("Only the first cell keeps its content. Continue?"), 1)) {
        return;
    }
    const Workbook::Edit edit(book());
    for (const Place& at : rest) {
        book().set(s, at.r, at.c, Cell{Value(), s.cell(at.r, at.c)->style});
    }
    std::vector<Area2> all = s.merges;
    std::erase_if(all, [&](const Area2& m) { return overlap(m, area); });
    all.push_back(area);
    book().assign(s.merges, std::move(all));
    select({area.r1, area.c1, area.r1, area.c1});
}

void SheetsApp::unmerge() {
    Sheet& s = sheet();
    const Area2 area = s.selection();
    std::vector<Area2> all = s.merges;
    std::erase_if(all, [&](const Area2& m) { return overlap(m, area); });
    const Workbook::Edit edit(book());
    book().assign(s.merges, std::move(all));
}

// ================================================================ data
// Names of the columns of a table
std::vector<std::string> SheetsApp::heads(const Area2& area, bool has_heads) const {
    std::vector<std::string> out;
    for (int c = area.c1; c <= area.c2; ++c) {
        const std::string text = has_heads ? str::trim(book().shown(sheet(), area.r1, c).text) : "";
        out.push_back(text.empty() ? str::say("Column %s", col_name(c)) : text);
    }
    return out;
}

// The table around the cursor
std::optional<SheetsApp::Table> SheetsApp::table() {
    const Area2 area = book().table_at(sheet());
    if (area.r1 == area.r2) {
        fail(_s("Put the cursor into a table first"));
        return std::nullopt;
    }
    return Table{area, book().has_heads(sheet(), area)};
}

void SheetsApp::sort() {
    const auto t = table();
    if (!t) {
        return;
    }
    Sheet& s = sheet();
    if (std::any_of(s.merges.begin(), s.merges.end(), [&](const Area2& m) { return overlap(m, t->area); })) {
        fail(_s("There are joined cells here, split them first"));
        return;
    }
    Form::Items cols;
    for (const std::string& name : heads(t->area, t->heads)) {
        cols.emplace_back(std::to_string(t->area.c1 + std::ssize(cols)), name);
    }
    Form::Items more{{"", _s("(nothing)")}};
    more.insert(more.end(), cols.begin(), cols.end());
    const int here = s.c >= t->area.c1 && s.c <= t->area.c2 ? s.c : t->area.c1;
    Form form(ui(), _s("Sort"), 56);
    form.label(str::say("Table %s", range_name(t->area)));
    form.choice("c0", _s("Sort by:"), cols, std::to_string(here)).check("d0", _s("&Descending"), false);
    form.choice("c1", _s("Then by:"), more, "").check("d1", _s("&Descending"), false);
    form.choice("c2", _s("Then by:"), more, "").check("d2", _s("&Descending"), false);
    form.check("heads", _s("The first row is &names"), t->heads).focus(1);
    if (!form.run()) {
        return;
    }
    std::vector<std::pair<int, bool>> keys;
    for (const char* n : {"0", "1", "2"}) {
        if (const auto c = str::integer(form[std::string("c") + n])) {
            keys.emplace_back(static_cast<int>(*c), form.on(std::string("d") + n));
        }
    }
    const Workbook::Edit edit(book());
    book().sort(s, t->area, keys, form.on("heads"));
    if (s.filter && !s.filter->conditions.empty()) {
        book().set_filter(s, s.filter);
    }
    message(str::say("Sorted: %d rows", t->area.height() - (form.on("heads") ? 1 : 0)));
}

void SheetsApp::filter() {
    Sheet& s = sheet();
    AutoFilter next;
    if (s.filter && s.c >= s.filter->area.c1 && s.c <= s.filter->area.c2) {
        next = *s.filter;
        next.area.r2 = std::max(next.area.r2, book().region(s, next.area.r1, next.area.c1).r2);
    } else if (const auto t = table()) {
        next.area = t->area;
    } else {
        return;
    }
    const Area2& area = next.area;
    const int c = std::clamp(s.c, area.c1, area.c2);
    std::map<std::string, int> counts;
    for (int r = area.r1 + 1; r <= area.r2; ++r) {
        ++counts[book().shown(s, r, c).text];
    }
    // numbers, then texts, then what is empty
    struct Row {
        int kind;
        double number;
        std::string folded, text;
        auto operator<=>(const Row&) const = default;
    };
    std::vector<Row> values;
    for (const auto& [text, count] : counts) {
        const auto number = numfmt::parse_number(text);
        values.push_back({text.empty() ? 2 : number ? 0 : 1, number.value_or(0), str::lower(text), text});
    }
    std::sort(values.begin(), values.end(), [](const Row& a, const Row& b) { return (a <=> b) < 0; });
    values.resize(std::min<size_t>(values.size(), 3000));
    std::string now;
    for (const auto& [col, condition] : next.conditions) {
        if (col == c) {
            now = condition.is_text() ? condition.text() : numfmt::show(condition).text;
        }
    }
    const std::string title =
        str::say("Filter: %s", counts.empty() || book().shown(s, area.r1, c).text.empty()
                                   ? col_name(c)
                                   : book().shown(s, area.r1, c).text);
    std::vector<std::string> items{
        _s("Condition: > 100, <> 5, A*...") + (now.empty() ? "" : "   [" + now + "]"),
        _s("All values of this column")};
    for (const Row& row : values) {
        items.push_back((row.text.empty() ? _s("(empty)") : row.text) + "  (" +
                        std::to_string(counts[row.text]) + ")");
    }
    const auto i = choose_one(ui(), title, items, 0, true);
    if (!i) {
        return;
    }
    std::erase_if(next.conditions, [&](const auto& condition) { return condition.first == c; });
    if (*i == 0) {
        const auto typed = ui().prompt(wide(title), say("Show rows where the value is:"), wide(now), {}, 60,
                                       say("Examples: >100   <=5   <>0   Iv*   *street*"));
        if (!typed || typed->empty()) {
            return;
        }
        next.conditions.emplace_back(c, str::trim(narrow(*typed)));
    } else if (*i > 1) {
        const std::string& text = values[*i - 2].text;
        next.conditions.emplace_back(c, text.empty() ? "=" : text);
    }
    {
        const Workbook::Edit edit(book());
        book().set_filter(s, next);
    }
    s.anchor.reset();
    s.r = s.hidden_rows.contains(s.r) ? area.r1 : s.r;
    int shown = 0;
    for (int r = area.r1 + 1; r <= area.r2; ++r) {
        shown += s.hidden_rows.contains(r) ? 0 : 1;
    }
    message(str::say("Rows shown: %d of %d", shown, area.r2 - area.r1));
}

void SheetsApp::split_text() {
    Sheet& s = sheet();
    const Area2 area = book().used(s, s.selection());
    constexpr char kSeparators[] = {',', ';', ' ', '\t', '|', '-'};
    const auto i = choose_one(ui(), _s("What separates the parts?"),
                              {_s("comma"), _s("semicolon"), _s("space"), _s("tab"), "|", "-"});
    if (!i) {
        return;
    }
    const char separator = kSeparators[*i];
    std::vector<std::vector<std::string>> rows;
    size_t width = 1;
    for (int r = area.r1; r <= area.r2; ++r) {
        const Value v = book().value(r, area.c1);
        rows.push_back(!v.is_text()       ? std::vector<std::string>()
                       : separator == ' ' ? str::words(v.text())
                                          : str::split(v.text(), separator));
        width = std::max(width, rows.back().size());
    }
    width = std::min(width, static_cast<size_t>(kMaxCols - area.c1));
    if (width > 1) {
        const auto right =
            book().filled(s, {area.r1, area.c1 + 1, area.r2, area.c1 + static_cast<int>(width) - 1});
        const bool busy = std::any_of(right.begin(), right.end(),
                                      [&](const Place& at) { return !s.cell(at.r, at.c)->v.empty(); });
        if (busy &&
            !confirm(ui(), _s("Split text"), _s("Cells to the right will be replaced. Continue?"), 1)) {
            return;
        }
    }
    const Workbook::Edit edit(book());
    for (size_t row = 0; row < rows.size(); ++row) {
        for (size_t j = 0; j < std::min(rows[row].size(), width); ++j) {
            const std::string part = str::trim(rows[row][j]);
            book().set(s, area.r1 + static_cast<int>(row), area.c1 + static_cast<int>(j),
                       part.empty() ? std::nullopt : std::optional(sheetio::csv_cell(part)));
        }
    }
}

void SheetsApp::statistics() {
    const Sheet& s = sheet();
    const std::string area = range_name(book().used(s, book().table_at(s)));
    std::vector<std::pair<std::string, std::string>> rows{{_s("Block"), area}};
    for (const auto& [name, function] :
         std::initializer_list<std::pair<const char*, const char*>>{{N_("Sum"), "SUM"},
                                                                    {N_("Average"), "AVERAGE"},
                                                                    {N_("Median"), "MEDIAN"},
                                                                    {N_("Minimum"), "MIN"},
                                                                    {N_("Maximum"), "MAX"},
                                                                    {N_("Standard deviation"), "STDEV"},
                                                                    {N_("Numbers"), "COUNT"},
                                                                    {N_("Filled cells"), "COUNTA"},
                                                                    {N_("Empty cells"), "COUNTBLANK"}}) {
        const Value v = book().engine().evaluate(std::string("=") + function + "(" + area + ")", s);
        rows.emplace_back(_s(name), v.is_error() ? "-" : numfmt::show(v).text);
    }
    int width = 0;
    for (const auto& [name, value] : rows) {
        width = std::max(width, str::width(name) + 2);
    }
    std::string text;
    for (const auto& [name, value] : rows) {
        text += (text.empty() ? "" : "\n") + str::pad(name + ":", width) + value;
    }
    ui().message(say("Statistics"), wide(text));
}

void SheetsApp::seek_goal() {
    Sheet& s = sheet();
    const auto cell_of = [&](const std::string& text) -> const Cell* {
        const auto at = parse_cell(str::upper(text));
        return at ? s.cell(at->r, at->c) : nullptr;
    };
    const Cell* here = s.cell(s.r, s.c);
    Form form(ui(), _s("Goal seek"), 56);
    form.edit("formula", _s("Cell with the formula:"),
              here != nullptr && here->is_formula() ? cell_name(s.r, s.c) : "")
        .edit("goal", _s("Should become:"))
        .edit("cell", _s("By changing the cell:"));
    form.verify([&](const Form& f) {
        const Cell* formula = cell_of(f.trimmed("formula"));
        const Cell* cell = cell_of(f.trimmed("cell"));
        return formula == nullptr || !formula->is_formula() ? _s("The first cell must have a formula")
               : !numfmt::parse_number(f["goal"])           ? _s("A number is required")
               : !parse_cell(str::upper(f.trimmed("cell"))) || (cell != nullptr && cell->v.is_text())
                   ? _s("The cell to change must be a number, not a formula")
                   : "";
    });
    if (!form.run()) {
        return;
    }
    const Place formula = *parse_cell(str::upper(form.trimmed("formula")));
    const Place cell = *parse_cell(str::upper(form.trimmed("cell")));
    const auto found = seek(book(), s, formula, cell, *numfmt::parse_number(form["goal"]));
    if (!found) {
        fail(_s("No solution was found"));
        return;
    }
    {
        const Workbook::Edit edit(book());
        book().set(s, cell.r, cell.c, Cell{Value(*found), s.style(cell.r, cell.c)});
    }
    message(cell_name(cell.r, cell.c) + " = " + numfmt::show(*found).text + ", " +
            cell_name(formula.r, formula.c) + " = " + book().shown(s, formula.r, formula.c).text);
}

void SheetsApp::make_pivot() {
    const auto t = table();
    if (!t) {
        return;
    }
    const Area2 area = t->area;
    const SheetPtr s = sheet_ptr();
    Form::Items cols;
    std::string values = std::to_string(area.c2);
    for (const std::string& name : heads(area, true)) {
        const int c = area.c1 + static_cast<int>(cols.size());
        cols.emplace_back(std::to_string(c), name);
    }
    for (int c = area.c1; c <= area.c2; ++c) {
        if (book().value(area.r1 + 1, c).is_number() &&
            !numfmt::is_date_code(s->style(area.r1 + 1, c)->fmt)) {
            values = std::to_string(c);
        }
    }
    Form::Items optional{{"", _s("(nothing)")}};
    optional.insert(optional.end(), cols.begin(), cols.end());
    Form form(ui(), _s("Pivot table"), 56);
    form.about(_s("The first row of the table has the names of the columns."))
        .choice("rows", _s("Rows:"), cols, cols[0].first)
        .choice("cols", _s("Columns:"), optional, "")
        .choice("vals", _s("Values:"), cols, values)
        .choice("func", _s("Function:"),
                {{"SUM", _s("Sum")},
                 {"COUNTA", _s("Count")},
                 {"AVERAGE", _s("Average")},
                 {"MIN", _s("Minimum")},
                 {"MAX", _s("Maximum")}},
                "SUM");
    if (!form.run()) {
        return;
    }
    PivotQuestion question{static_cast<int>(str::to_int(form["rows"])), std::nullopt,
                           static_cast<int>(str::to_int(form["vals"])), form["func"]};
    if (const auto c = str::integer(form["cols"])) {
        question.cols = static_cast<int>(*c);
    }
    const Rows rows = pivot(book(), *s, area, question);
    const std::string format =
        question.function == "COUNTA" ? "" : s->style(area.r1 + 1, question.values)->fmt;
    const Workbook::Edit edit(book());
    const std::string name = _s("Pivot");
    const SheetPtr made = book().add_sheet(book().find(name) != nullptr ? book().free_name(name) : name);
    for (size_t i = 0; i < rows.size(); ++i) {
        for (size_t j = 0; j < rows[i].size(); ++j) {
            if (rows[i][j].empty()) {
                continue;
            }
            CellStyle look;
            look.bold = i == 0 || i + 1 == rows.size();
            look.fmt = i > 0 && j > 0 ? format : "";
            const bool sign = rows[i][j].is_text() && rows[i][j].text().starts_with('=');
            book().set(*made, static_cast<int>(i), static_cast<int>(j), Cell{rows[i][j], intern(look), sign});
        }
    }
    for (int c = 0; c < std::ssize(rows[0]); ++c) {
        book().fit_width(*made, c);
    }
    book().assign(made->freeze, {1, 1});
    message(_s("The pivot table is on a new sheet"));
}

// ================================================================ sheets
void SheetsApp::next_sheet(int step) {
    const auto count = static_cast<int>(book().sheets.size());
    book().active = (book().active + step + count) % count;
}

std::optional<std::string> SheetsApp::ask_sheet_name(const std::string& title, std::string value,
                                                     const Sheet* own) {
    std::string wrong;
    while (true) {
        const auto typed =
            ui().prompt(wide(title), say("Name of the sheet:"), wide(value), {}, 60, wide(wrong));
        if (!typed) {
            return std::nullopt;
        }
        value = str::trim(narrow(*typed));
        const SheetPtr same = book().find(value);
        wrong = Workbook::bad_name(value);
        if (wrong.empty() && same != nullptr && same.get() != own) {
            wrong = _s("There is already such a sheet");
        }
        if (wrong.empty()) {
            return value;
        }
    }
}

void SheetsApp::export_table() {
    export_as(_s("Export"), {{".html", "HTML"}, {".pdf", N_("PDF, LibreOffice")}},
              [this](const std::string& ext) {
                  return ext == ".pdf" ? exporting::by_office(sheetio::dump_xlsx(book()), "xlsx", "pdf")
                                       : sheetio::dump_html(book(), book().sheets);
              });
}

}  // namespace dornix
