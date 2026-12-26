#include <algorithm>

#include "editor.h"
#include "i18n.h"
#include "unicode.h"

namespace dornix {
namespace {

std::vector<MenuRows> all_menus() {
    return {
        office_menu(),
        {N_("&File"),
         {{N_("&New"), "C-n", "new"},
          {N_("&Open..."), "F3", "open"},
          {N_("&Recent files..."), "", "recent"},
          {N_("&Journal of files..."), "", "journal"},
          {},
          {N_("Open &book..."), "", "open_book"},
          {N_("Read as boo&k"), "S-F3", "read_book"},
          {},
          {N_("&Save"), "F2", "save"},
          {N_("Save &as..."), "S-F2", "save_as"},
          {N_("Sa&ve all"), "", "save_all"},
          {N_("Encr&ypt with password..."), "", "password"},
          {},
          {N_("&Encoding for saving..."), "", "set_encoding"},
          {N_("Re&load with encoding..."), "", "reload_encoding"},
          {N_("Line en&dings (LF/CRLF)..."), "", "set_eol"},
          {},
          {N_("&Insert file..."), "", "insert_file"},
          {N_("&Write block to file..."), "", "write_block"},
          {N_("S&tatistics"), "", "stats"},
          {},
          {N_("Export (HT&ML, RTF, DOCX, PDF)..."), "", "export"},
          {N_("Export with headin&gs and tables..."), "", "export_document"},
          {N_("&Print..."), "C-p", "print"},
          {},
          {N_("&Close window"), "C-w", "close"},
          {N_("E&xit"), "M-x", "quit"}}},
        {N_("&Edit"),
         {{N_("&Undo"), "C-z", "undo"},
          {N_("&Redo"), "C-y", "redo"},
          {},
          {N_("Cu&t"), "C-x", "cut"},
          {N_("&Copy"), "C-c", "copy"},
          {N_("&Paste"), "C-v", "paste"},
          {N_("Paste from &history..."), "M-Ins", "paste_ring"},
          {N_("Select &all"), "C-a", "select_all"},
          {},
          {N_("&Delete line"), "F8", "delete_line"},
          {N_("Dup&licate line"), "C-d", "duplicate"},
          {N_("Mo&ve line up"), "M-Up", "line_up"},
          {N_("Move line do&wn"), "M-Down", "line_down"},
          {N_("Delete to &end of line"), "C-e", "delete_eol"},
          {N_("Deleted te&xt..."), "S-F8", "trash"},
          {},
          {N_("Word completio&n"), "M-/", "complete_word"},
          {N_("&Insert date and time"), "F5", "insert_datetime"},
          {},
          {N_("&Symbol table..."), "C-t", "symbols"},
          {N_("&Overwrite mode"), "Ins", "toggle_overwrite"}}},
        {N_("&Search"),
         {{N_("&Find..."), "F7", "find"},
          {N_("Find &next"), "S-F7", "find_next"},
          {N_("Find &previous"), "M-F7", "find_prev"},
          {N_("&Replace..."), "C-r", "replace"},
          {},
          {N_("&Show only lines with..."), "C-u", "filter"},
          {},
          {N_("&Go to line..."), "C-g", "goto"},
          {N_("Back to last &edit"), "S-F5", "go_back"},
          {N_("Matching &bracket"), "C-]", "match_bracket"}}},
        {N_("&Block"),
         {{N_("Select &word"), "", "select_word"},
          {N_("Select &line"), "", "select_line"},
          {N_("&Column block"), "M-c", "toggle_column"},
          {},
          {N_("Indent &right"), "Tab", "indent"},
          {N_("Indent l&eft"), "S-Tab", "unindent"},
          {},
          {N_("&UPPER CASE"), "M-u", "upper"},
          {N_("l&ower case"), "M-l", "lower"},
          {N_("&Title Case"), "", "title"},
          {N_("&Sentence case"), "", "sentence"},
          {N_("to&GGLE cASE"), "", "swapcase"},
          {},
          {N_("Sort li&nes"), "", "sort"},
          {N_("Sort re&versed"), "", "sort_rev"},
          {N_("Strip trailing s&paces"), "", "strip"},
          {},
          {N_("&Box around block"), "C-b", "draw_box"},
          {N_("Double-line bo&x"), "", "draw_box2"}}},
        {N_("F&ormat"),
         {{N_("&Format paragraph"), "F9", "format_para"},
          {N_("&Justify paragraph"), "S-F9", "format_para_justify"},
          {N_("Format &all text"), "", "format_all"},
          {},
          {N_("Align &left"), "", "align_left"},
          {N_("Align &center"), "", "align_center"},
          {N_("Align &right"), "", "align_right"},
          {N_("Justify li&nes"), "", "align_justify"},
          {},
          {N_("Right &margin..."), "", "set_margin"},
          {N_("Auto &wrap while typing"), "", "toggle_wrap"},
          {N_("Auto &indent"), "", "toggle_indent"},
          {N_("&Tab width..."), "", "set_tab"},
          {N_("&Spaces instead of Tab"), "", "toggle_expand"},
          {},
          {N_("Convert st&yled letters to plain"), "", "plain_letters"},
          {},
          {N_("Aut&oCorrect while typing"), "", "toggle_autocorrect"},
          {N_("AutoCorrect &dictionary..."), "", "autocorrect_list"},
          {},
          {N_("&Headings, lists, tables..."), "S-F4", "markup"}}},
        {N_("&View"),
         {{N_("Line &numbers"), "", "toggle_numbers"},
          {N_("Highlight &current line"), "", "toggle_curline"},
          {N_("Show &invisible characters"), "C-F8", "toggle_ws"},
          {N_("B&old fonts"), "", "toggle_bold"},
          {N_("Right margin &guide"), "", "toggle_margin"},
          {N_("R&uler"), "", "toggle_ruler"},
          {N_("&Function key bar"), "", "toggle_fkeys"},
          {},
          {N_("&Draw frames"), "F4", "draw_mode"},
          {},
          {N_("Color &theme..."), "", "theme"},
          {N_("&Mouse"), "", "toggle_mouse"},
          {N_("Cursor &shape..."), "", "cursor_shape"},
          {N_("&Backup copies (file~)"), "", "toggle_backup"},
          {N_("&Autosave copies"), "", "toggle_autosave"},
          {N_("R&estore session on start"), "", "toggle_session"},
          {},
          {N_("Word w&rap"), "M-z", "toggle_word_wrap"},
          {N_("S&yntax highlighting"), "", "toggle_syntax"},
          {N_("Synta&x language..."), "", "syntax_lang"},
          {},
          {N_("Fold or o&pen section"), "M--", "toggle_fold"},
          {N_("Fold or open e&very section"), "M-_", "fold_all"},
          {},
          {N_("&Language..."), "", "language"}}},
        {N_("&Window"),
         {{N_("&Next"), "F6", "next_doc"},
          {N_("&Previous"), "S-F6", "prev_doc"},
          {N_("&List of windows..."), "M-0", "window_list"},
          {},
          {N_("&Split screen"), "C-\\", "split"},
          {N_("&Other half"), "F12", "other_pane"},
          {},
          {N_("&Compare two texts..."), "", "compare"}}},
        {N_("&Tools"),
         {{N_("Check &spelling..."), "C-F7", "spell_check"},
          {N_("Spell check as you &type"), "", "toggle_spell"},
          {N_("Spelling &languages..."), "", "spell_languages"},
          {},
          {N_("&Record macro / stop"), "M-m", "macro_record"},
          {N_("&Play macro"), "M-p", "macro_play"},
          {N_("Play macro &N times..."), "", "macro_play_n"},
          {},
          {N_("&Find in all windows..."), "", "find_all"},
          {N_("Last search res&ults..."), "", "find_results"},
          {},
          {N_("Toggle &bookmark"), "C-F2", "toggle_bookmark"},
          {N_("Ne&xt bookmark"), "M-PgDn", "next_bookmark"},
          {N_("Pre&vious bookmark"), "M-PgUp", "prev_bookmark"},
          {N_("Bookmark l&ist..."), "", "bookmark_list"},
          {N_("Clear book&marks"), "", "clear_bookmarks"},
          {},
          {N_("&Add up numbers in block"), "", "sum_block"},
          {N_("&Calculator..."), "M-=", "calc"},
          {N_("&Hex view"), "C-F3", "hex_view"},
          {N_("Hex view of &other file..."), "", "hex_open"},
          {},
          {N_("S&witch features on and off..."), "", "features"},
          {N_("&Key bindings..."), "", "keybindings"},
          {N_("Settings fil&e..."), "", "settings_file"},
          {},
          {N_("Mail mer&ge: letters from a list..."), "", "merge"},
          {N_("Fiel&d of a letter..."), "", "field"}}},
        {N_("&Help"), {{N_("&Keys"), "F1", "help"}, {N_("&About"), "", "about"}}},
    };
}

// Alt+letter opens a menu in any language of the interface
constexpr TextView kLetters = U" fesbovwth";

}  // namespace

bool Editor::is_available(const std::string& command) const {
    return command == "filter"                                 ? config_.filter
           : command == "trash"                                ? config_.trash
           : command == "toggle_fold" || command == "fold_all" ? config_.folding
           : command == "compare"                              ? config_.compare
           : command == "journal"                              ? config_.journal
           : command == "password"                             ? config_.encryption
                                                               : true;
}

void Editor::build_menus() {
    menu_bar_.build(all_menus(), kLetters,
                    [this](const std::string& command) { return is_available(command); });
}

std::optional<bool> Editor::is_checked(const std::string& command) {
    const Document& d = doc();
    const std::map<std::string, bool> marks{
        {"toggle_numbers", config_.line_numbers},
        {"toggle_curline", config_.highlight_line},
        {"toggle_ws", config_.show_whitespace},
        {"toggle_bold", config_.bold},
        {"toggle_margin", config_.show_margin},
        {"toggle_fkeys", config_.fkey_bar},
        {"toggle_mouse", config_.mouse},
        {"toggle_backup", config_.backup},
        {"toggle_wrap", settings_->auto_wrap},
        {"toggle_indent", settings_->auto_indent},
        {"toggle_expand", settings_->expand_tabs},
        {"toggle_overwrite", d.overwrite},
        {"toggle_column", d.is_column_selection() && d.has_selection()},
        {"draw_mode", drawing_},
        {"split", panes_.size() > 1},
        {"toggle_word_wrap", config_.word_wrap},
        {"toggle_syntax", config_.syntax},
        {"toggle_spell", config_.spell_check},
        {"toggle_session", config_.restore_session},
        {"toggle_autosave", config_.autosave},
        {"macro_record", recording_.has_value()},
        {"toggle_ruler", config_.ruler},
        {"toggle_autocorrect", config_.autocorrect},
        {"filter", d.buffer.filter.has_value()},
        {"password", d.buffer.lock != nullptr},
    };
    const auto it = marks.find(command);
    return it == marks.end() ? std::nullopt : std::optional(it->second);
}

void Editor::run_menu(int which) {
    const std::string chosen =
        menu_bar_.run(ui_, which,
                      {bindings_, [this] { draw(); },
                       [this](const std::string& command) { return is_checked(command).value_or(false); }});
    if (!chosen.empty()) {
        execute(chosen);
    }
}

}  // namespace dornix
