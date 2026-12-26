// Documents with headings, lists and tables: the marks for them, export and letters from a list.
#include <algorithm>
#include <array>

#include "app.h"
#include "contacts.h"
#include "documents.h"
#include "editor.h"
#include "exporting.h"
#include "forms.h"
#include "i18n.h"
#include "paths.h"
#include "to_pdf.h"
#include "unicode.h"
#include "word_document.h"

namespace dornix {
namespace {

using std::filesystem::path;

struct LineParts {
    Index space = 0;  // before the mark
    Text mark;        // "##", "-", "3.", ">" or "->"
    Index text = 0;   // where the text begins
    Index end = 0;    // of the text: " <-" may follow
};

// The mark that a line has already
LineParts parts_of(const Text& line) {
    LineParts p;
    const Index size = std::ssize(line);
    while (p.space < size && unicode::is_space(line[p.space])) {
        ++p.space;
    }
    const auto space_at = [&](Index i) { return i < size && unicode::is_space(line[i]); };
    Index i = p.space;
    bool need_space = true;
    if (line.compare(i, 2, U"->") == 0) {
        i += 2;
        need_space = false;
    } else if (i < size && line[i] == U'#') {
        while (i < size && line[i] == U'#') {
            ++i;
        }
        i = i - p.space > 6 ? p.space : i;
    } else if (i < size && (line[i] == U'-' || line[i] == U'*' || line[i] == U'+')) {
        ++i;
    } else if (i < size && line[i] == U'>') {
        ++i;
        need_space = false;
    } else {
        while (i < size && line[i] >= U'0' && line[i] <= U'9') {
            ++i;
        }
        i = i > p.space && i < size && (line[i] == U'.' || line[i] == U')') ? i + 1 : p.space;
    }
    p.text = p.space;
    if (i > p.space && (!need_space || space_at(i))) {
        p.mark = line.substr(p.space, i - p.space);
        while (space_at(i)) {
            ++i;
        }
        p.text = i;
    }
    p.end = size;
    if (p.end - p.text >= 2 && line.compare(p.end - 2, 2, U"<-") == 0) {
        p.end -= 2;
        while (p.end > p.text && unicode::is_space(line[p.end - 1])) {
            --p.end;
        }
    }
    return p;
}

bool is_small_number(const std::string& text) {
    return str::is_digits(text) && text.size() < 3 && str::to_int(text) > 0 && str::to_int(text) <= 50;
}

}  // namespace

// ------------------------------------------------------------ marks
void Editor::cmd_markup() {
    enum class Act { around, lines, below, link, table, contents, look };
    struct Row {
        const char* title;
        Act act;
        const char32_t* before = U"";
        const char32_t* after = U"";
    };
    static constexpr std::array kRows{
        Row{N_("Bold"), Act::around, U"**", U"**"},
        Row{N_("Italic"), Act::around, U"*", U"*"},
        Row{N_("Underlined"), Act::around, U"<u>", U"</u>"},
        Row{N_("Struck out"), Act::around, U"~~", U"~~"},
        Row{N_("Heading 1"), Act::lines, U"# "},
        Row{N_("Heading 2"), Act::lines, U"## "},
        Row{N_("Heading 3"), Act::lines, U"### "},
        Row{N_("List"), Act::lines, U"- "},
        Row{N_("Numbered list"), Act::lines, U"1. "},
        Row{N_("Quotation"), Act::lines, U"> "},
        Row{N_("In the center"), Act::lines, U"-> ", U" <-"},
        Row{N_("To the right"), Act::lines, U"-> "},
        Row{N_("Link..."), Act::link},
        Row{N_("Table..."), Act::table},
        Row{N_("Line across the page"), Act::below, U"---"},
        Row{N_("New page"), Act::below, U"\\newpage"},
        Row{N_("Table of contents"), Act::contents},
        Row{N_("See how it will look (as a book)"), Act::look},
    };
    std::vector<std::string> items;
    int width = 0;
    for (const Row& row : kRows) {
        width = std::max(width, str::width(_s(row.title)));
    }
    for (const Row& row : kRows) {
        const Text sample = *row.before == 0        ? U""
                            : row.act == Act::below ? Text(row.before)
                                                    : row.before + Text(U"...") + row.after;
        items.push_back(str::trim_end(str::pad(_s(row.title), width) + "   " + narrow(sample)));
    }
    const auto chosen = choose_one(ui_, _s("Headings, lists, tables"), items, 0, true);
    if (!chosen) {
        return;
    }
    const Row& row = kRows[*chosen];
    Document& d = doc();
    switch (row.act) {
        case Act::look:
            show_book({}, path("text.md"), unicode::to_utf8(d.buffer.text()), Encoding::utf8);
            return;
        case Act::link:
            insert_link();
            break;
        case Act::table:
            insert_table();
            break;
        case Act::contents:
            insert_contents();
            break;
        case Act::lines:
            mark_lines(row.before, row.after);
            break;
        case Act::below:
            d.clear_selection();
            d.set_cursor({d.cursor().row, std::ssize(d.line())});
            d.insert_text(U"\n\n" + Text(row.before) + U"\n\n");
            break;
        case Act::around: {
            const Text text = d.has_selection() ? d.selection_text() : Text();
            const Text after = row.after;
            d.insert_text(row.before + text + after);
            if (text.empty()) {
                d.set_cursor({d.cursor().row, d.cursor().col - std::ssize(after)});
            }
            break;
        }
    }
    d.buffer.close_group();
}

void Editor::insert_link() {
    Document& d = doc();
    Form form(ui_, _s("Link"));
    form.edit("text", _s("&Text:"), d.has_selection() ? narrow(d.selection_text()) : "")
        .edit("url", _s("&Address:"), "https://")
        .keep();
    if (form.run() && !form.trimmed("url").empty()) {
        const std::string url = form.trimmed("url");
        d.insert_text(wide("[" + (form["text"].empty() ? url : form["text"]) + "](" + url + ")"));
    }
}

void Editor::insert_contents() {
    std::vector<markup::Block> heads;
    int top = 6;
    for (const markup::Block& block : markup::parse(narrow(doc().buffer.text()))) {
        if (block.kind == markup::Block::heading) {
            top = std::min(top, block.level);
            heads.push_back(block);
        }
    }
    if (heads.empty()) {
        message(say("There are no headings yet"));
        return;
    }
    std::string text;
    for (const markup::Block& head : heads) {
        text += std::string(static_cast<size_t>(head.level - top) * 3, ' ') + "- " +
                markup::plain(head.spans) + "\n";
    }
    doc().insert_text(wide(text));
}

// Put a mark before the chosen lines; the old mark of the line goes away. The same mark is taken off.
void Editor::mark_lines(const Text& before, const Text& after) {
    Document& d = doc();
    const auto [first, last] = d.selected_lines();
    const bool numbered = before == U"1. ";
    const Text bare = before.substr(0, before.size() - 1);
    d.in_one_step([&, first = first, last = last] {
        int number = 1;
        Index column = 0;
        for (Index r = first; r <= last; ++r) {
            const Text line = d.buffer.line(r);
            if (last > first && std::all_of(line.begin(), line.end(), unicode::is_space)) {
                continue;
            }
            const LineParts old = parts_of(line);
            const bool centered = old.end < std::ssize(line);
            const bool same = numbered ? !old.mark.empty() && old.mark[0] >= U'0' && old.mark[0] <= U'9'
                                       : old.mark == bare && centered == !after.empty();
            const Text mark = numbered ? wide(std::to_string(number++) + ". ") : before;
            const Text text = line.substr(old.text, old.end - old.text);
            const Text made = line.substr(0, old.space) + (same ? text : mark + text + after);
            d.buffer.replace({r, 0}, {r, std::ssize(line)}, made);
            column = std::ssize(made) - (same ? 0 : std::ssize(after));
        }
        d.clear_selection();
        d.set_cursor({last, column});
    });
}

void Editor::insert_table() {
    Form form(ui_, _s("Table"));
    form.edit("cols", _s("&Columns:"), "3").edit("rows", _s("&Rows:"), "3").verify([](const Form& f) {
        return is_small_number(f.trimmed("cols")) && is_small_number(f.trimmed("rows"))
                   ? ""
                   : _s("Not a suitable number");
    });
    if (!form.run()) {
        return;
    }
    const auto columns = str::to_int(form.trimmed("cols"));
    const auto rows = str::to_int(form.trimmed("rows"));
    Text line = U"|", rule = U"|", text;
    for (auto i = columns; i > 0; --i) {
        line += Text(12, U' ') + U'|';
        rule += Text(12, U'-') + U'|';
    }
    Document& d = doc();
    d.clear_selection();
    const bool below = !std::all_of(d.line().begin(), d.line().end(), unicode::is_space);
    const Index start = d.cursor().row + (below ? 2 : 0);
    d.set_cursor({d.cursor().row, std::ssize(d.line())});
    text = (below ? U"\n\n" : U"") + line + U"\n" + rule;
    for (auto i = rows; i > 0; --i) {
        text += U"\n" + line;
    }
    d.insert_text(text + U"\n");
    d.set_cursor({start, 2});
}

// ------------------------------------------------------------ export
void Editor::cmd_export_document() {
    const std::vector<std::pair<std::string, std::string>> kinds{{".docx", "Word (DOCX)"},
                                                                 {".odt", "LibreOffice (ODT)"},
                                                                 {".rtf", "RTF"},
                                                                 {".html", "HTML"},
                                                                 {".pdf", "PDF"}};
    std::vector<std::string> items;
    for (const auto& [ext, title] : kinds) {
        items.push_back(title);
    }
    const auto i = choose_one(ui_, _s("Export with headings and tables"), items);
    if (!i) {
        return;
    }
    const std::string ext = kinds[*i].first;
    const std::string text = narrow(doc().has_selection() ? doc().selection_text() : doc().buffer.text());
    Text missing;
    export_to(say("Export with headings and tables"), ext, [&]() -> Bytes {
        const markup::Blocks blocks = markup::parse(text);
        std::string title;
        for (const markup::Block& block : blocks) {
            if (block.kind == markup::Block::heading) {
                title = markup::plain(block.spans);
                break;
            }
        }
        if (ext == ".html") {
            return markup::to_html(blocks, title.empty() ? narrow(current().name()) : title);
        }
        if (ext == ".pdf") {
            return pdf::of_document(blocks, title, &missing);
        }
        return WordDocument::encode(wide(text), ext, title);
    });
    tell_missing(missing);
}

// ------------------------------------------------------------ letters
FileDoc::Unlock Editor::unlocker(const path& file) {
    return [this, file](const Bytes& data) -> FileDoc::Unlocked {
        if (!Passwords::is_locked(data)) {
            return {data, nullptr};
        }
        crypt::Unlocked opened = passwords_.unlock(data, paths::base_name(file));
        return {std::move(opened.plain), std::move(opened.lock)};
    };
}

// What to fill in letters from
bool Editor::choose_records() {
    const auto i = choose_one(ui_, _s("Where are the names and addresses?"),
                              {_s("My contacts"), _s("A group of my contacts..."),
                               _s("A table or a database: XLSX, ODS, CSV, DXDB, VCF...")});
    if (!i) {
        return false;
    }
    letters::Source found;
    try {
        if (*i < 2) {
            auto source = letters::contacts(office_, *i == 1);
            if (!source) {
                return false;
            }
            found = std::move(*source);
        } else {
            const auto file = ui_.choose_file({say("Open file"), folder_of_text()});
            if (!file) {
                return false;
            }
            found = letters::table(*file, unlocker(*file));
        }
    } catch (const std::exception& error) {
        ui_.message(say("Letters"), wide(error_text(error)), true);
        return false;
    }
    if (found.records.empty()) {
        ui_.message(say("Letters"), say("There are no records there."), true);
        return false;
    }
    records_ = std::move(found);
    return true;
}

void Editor::cmd_field() {
    if (!records_ && !choose_records()) {
        return;
    }
    while (true) {
        std::vector<std::string> names, items;
        const auto& records = records_->records;
        for (size_t f = 0; f < records[0].size(); ++f) {
            std::string sample;
            for (size_t r = 0; r < records.size() && sample.empty(); ++r) {
                sample = f < records[r].size() ? records[r][f].second : "";
            }
            names.push_back(records[0][f].first);
            items.push_back(names.back() + "   " + str::replace(sample, "\n", ", "));
        }
        names.push_back(_s("Today"));
        items.push_back(names.back() + "   " + dates::show(dates::today()));
        items.push_back(_s("Another list..."));
        const auto i = choose_one(ui_, str::say("Field: %s", records_->name), items, 0, true);
        if (!i) {
            return;
        }
        if (*i < names.size()) {
            doc().insert_text(wide("{{" + names[*i] + "}}"));
            return;
        }
        if (!choose_records()) {
            return;
        }
    }
}

void Editor::cmd_merge() {
    const std::string text = narrow(doc().buffer.text());
    const std::vector<std::string> used = letters::fields(text);
    if (used.empty()) {
        ui_.message(say("Letters"),
                    say("There are no fields in the text yet. Choose Tools - Field of a letter: "
                        "it puts {{Name}} where the name should be."));
        return;
    }
    if (!choose_records()) {
        return;
    }
    const auto& records = records_->records;
    std::vector<std::string> wrong;
    for (const std::string& field : used) {
        const std::string name = str::lower(field);
        if (name != str::lower(_s("Today")) &&
            std::none_of(records[0].begin(), records[0].end(),
                         [&](const auto& item) { return str::lower(item.first) == name; })) {
            wrong.push_back(field);
        }
    }
    if (!wrong.empty() && !confirm(ui_, _s("Letters"),
                                   str::say("The list \"%s\" has no such fields:\n%s\nLeave them empty?",
                                            records_->name, str::join(wrong, ", ")),
                                   1)) {
        return;
    }
    const auto how = choose_one(
        ui_, str::say("Letters: %d", records.size()),
        {_s("All in one new text, each from a new page"), _s("Every letter in a file of its own...")});
    if (!how) {
        return;
    }
    std::vector<std::string> made;
    for (const letters::Record& record : records) {
        made.push_back(letters::fill(text, record));
    }
    if (*how == 0) {
        new_text(wide(str::join(made, "\n\n" + std::string(markup::kPage) + "\n\n")), Language::markdown);
        message(say("Letters: %d", made.size()));
        return;
    }
    const auto place = ui_.prompt(say("Letters"), say("&Folder for the files:"),
                                  paths::to_text(folder_of_text() / paths::from_text(say("letters"))));
    if (!place || place->empty()) {
        return;
    }
    const auto format = choose_one(ui_, _s("Format"), {"DOCX", "ODT", "TXT"});
    if (!format) {
        return;
    }
    const std::string ext = std::array{".docx", ".odt", ".txt"}[*format];
    const path folder = paths::absolute(paths::expand_user(paths::from_text(*place)));
    size_t written = 0;
    try {
        std::filesystem::create_directories(folder);
        for (const letters::Record& record : records) {
            std::string who;
            for (const auto& [field, value] : record) {
                if (!(who = value).empty()) {
                    break;
                }
            }
            for (char& ch : who) {
                if (static_cast<unsigned char>(ch) < 32 ||
                    std::string_view("\\/:*?\"<>|").find(ch) != std::string_view::npos) {
                    ch = ' ';
                }
            }
            const Text name =
                wide(str::zfill(std::to_string(written + 1), 3) + " " + str::trim(who)).substr(0, 64);
            const path file = folder / paths::from_text(name + wide(ext));
            if (paths::find(file)) {
                throw FormatError(
                    str::say("There is a file with this name already: %s", paths::to_text(file)));
            }
            write_over(file, ext == ".txt" ? made[written] : WordDocument::encode(wide(made[written]), ext));
            ++written;
        }
    } catch (const std::exception& error) {
        ui_.message(say("Error"), wide(error_text(error)), true);
        return;
    }
    message(say("Written: %d, folder %s", written, paths::to_text(folder)));
}

}  // namespace dornix
