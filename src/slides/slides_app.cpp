// The window of the program: the list of slides, the fields of one of them and how it looks.
#include "slides_app.h"

#include <algorithm>
#include <cmath>

#include "exporting.h"
#include "paths.h"
#include "unicode.h"

namespace dornix {
namespace {

Text one_line(Text text) {
    std::replace(text.begin(), text.end(), U'\n', U' ');
    return text;
}

bool is_letter(const Event& event) {
    return event.kind == Event::Kind::key && event.character != 0 && wide(event.key).size() == 1;
}

size_t indent_of(const Text& line) {
    return std::min(line.find_first_not_of(U" \t"), line.size());
}

// The mark of a list with the spaces before it, in characters
size_t mark_of(const Text& line) {
    const std::string bytes = narrow(line);
    return wide(bytes.substr(0, markup::item_mark(bytes))).size();
}

}  // namespace

SlidesApp::SlidesApp(Office& office) : App(office), view_(office.ui) {
    for (const auto& [key, name] :
         std::initializer_list<std::pair<const char*, const char*>>{{"F4", "cover"},
                                                                    {"F5", "show"},
                                                                    {"S-F5", "show_start"},
                                                                    {"F8", "delete"},
                                                                    {"F9", "new_slide"},
                                                                    {"C-d", "duplicate"},
                                                                    {"C-b", "bold"},
                                                                    {"C-PgUp", "prev_slide"},
                                                                    {"C-PgDn", "next_slide"},
                                                                    {"M-PgUp", "prev_slide"},
                                                                    {"M-PgDn", "next_slide"},
                                                                    {"M-Right", "indent"},
                                                                    {"M-Left", "outdent"},
                                                                    {"S-F9", "colors"},
                                                                    {"C-g", "goto"},
                                                                    {"C-u", "underline"},
                                                                    {"C-t", "italic"},
                                                                    {"S-F4", "to_text"}}) {
        bind(key, name);
    }
    add_commands();
    ready();
}

std::vector<FunctionKey> SlidesApp::function_keys() const {
    return {{"1", N_("Help"), "help"},    {"2", N_("Save"), "save"},     {"3", N_("Open"), "open"},
            {"4", N_("Layout"), "cover"}, {"5", N_("Show"), "show"},     {"6", N_("Window"), "next_doc"},
            {"7", N_("Search"), "find"},  {"8", N_("Delete"), "delete"}, {"9", N_("Slide"), "new_slide"},
            {"10", N_("Menu"), "menu"}};
}

std::vector<MenuRows> SlidesApp::menus() const {
    MenuRows view{N_("&View"),
                  {{N_("&Show from this slide"), "F5", "show"},
                   {N_("Show from the &beginning"), "S-F5", "show_start"},
                   {N_("&Preview beside the text"), "", "preview"},
                   {}}};
    const std::vector<MenuRow> usual = view_rows();
    view.rows.insert(view.rows.end(), usual.begin(), usual.end());
    return {file_menu({{N_("Add slides from &Markdown..."), "", "import"},
                       {N_("&Export to HTML, PDF, Markdown..."), "", "export"},
                       {N_("Open in the &text editor"), "S-F4", "to_text"}}),
            {N_("&Edit"),
             {{N_("&Undo"), "C-z", "undo"},
              {N_("&Redo"), "C-y", "redo"},
              {},
              {N_("Cu&t"), "C-x", "cut"},
              {N_("&Copy"), "C-c", "copy"},
              {N_("&Paste"), "C-v", "paste"},
              {},
              {N_("&Find text..."), "F7", "find"},
              {N_("Find &next"), "S-F7", "find_next"},
              {N_("&Go to slide..."), "C-g", "goto"}}},
            {N_("S&lide"),
             {{N_("&New slide"), "F9", "new_slide"},
              {N_("&Duplicate"), "C-d", "duplicate"},
              {N_("De&lete"), "F8", "delete"},
              {},
              {N_("Move &up"), "M-Up", "slide_up"},
              {N_("Move d&own"), "M-Down", "slide_down"},
              {},
              {N_("&Title slide"), "F4", "cover"},
              {N_("&Hide in the show"), "", "hide"},
              {N_("&Split a long slide"), "", "split"}}},
            {N_("I&nsert"),
             {{N_("&Picture..."), "", "picture"},
              {N_("&Table..."), "", "table"},
              {N_("Two &columns"), "", "columns"},
              {N_("&Link..."), "", "link"},
              {N_("Code &block"), "", "code"}}},
            {N_("F&ormat"),
             {{N_("&Bold"), "C-b", "bold"},
              {N_("&Italic"), "C-t", "italic"},
              {N_("&Underline"), "C-u", "underline"},
              {N_("&Strikeout"), "", "strike"},
              {},
              {N_("&List"), "", "list"},
              {N_("&Numbered list"), "", "numbers"},
              {N_("&Deeper"), "M-Right", "indent"},
              {N_("Less dee&p"), "M-Left", "outdent"},
              {},
              {N_("&Colors of the slides..."), "S-F9", "colors"}}},
            view,
            window_menu(),
            help_menu()};
}

bool SlidesApp::is_checked(const std::string& command) const {
    return has_doc() && ((command == "cover" && deck().slide().cover) ||
                         (command == "hide" && deck().slide().hidden) || (command == "preview" && preview_));
}

// ==================================================================== fields and the document
const std::string& SlidesApp::field(const Slide& slide, Pane pane) {
    return pane == heading ? slide.title : pane == body ? slide.body : slide.notes;
}

void SlidesApp::take_slide() {
    const Deck& d = deck();
    const bool fresh = shown_ != &d || shown_at_ != d.at;
    for (const Pane pane : {heading, body, notes}) {
        TextArea& a = area(pane);
        const Text text = wide(field(d.slide(), pane));
        if (fresh) {
            a = TextArea(text);
            a.go_to({0, pane == heading ? std::ssize(text) : 0});
        } else if (a.text() != text) {
            const Position at = a.cursor();
            a.set(text);
            a.go_to(at);
        }
    }
    shown_ = &d;
    shown_at_ = d.at;
}

void SlidesApp::keep_fields(const std::string& kind) {
    Deck& d = deck();
    Slide now = d.slide();
    now.title = narrow(one_line(area(heading).text()));
    now.body = narrow(area(body).text());
    now.notes = narrow(area(notes).text());
    if (now != d.slide()) {
        const Deck::Edit edit(d, kind);
        d.change(now);
    }
}

void SlidesApp::go(int slide) {
    deck().at = static_cast<size_t>(std::clamp(slide, 0, static_cast<int>(deck().slides.size()) - 1));
}

void SlidesApp::doc_changed() {
    shown_ = nullptr;
}

void SlidesApp::reloaded(FileDoc& old, FileDoc& fresh) {
    auto& now = static_cast<Deck&>(fresh);
    now.at = std::min(static_cast<Deck&>(old).at, now.slides.size() - 1);
    shown_ = nullptr;
    view_.forget_pictures();
}

// ==================================================================== drawing
std::optional<Screen::Place> SlidesApp::draw_body(const Ui::Box& box) {
    take_slide();
    Screen& screen = ui().screen();
    const Deck& d = deck();
    const int lw = list_width(box.width), x = box.col + lw + 1, w = box.width - lw - 1,
              end = box.row + box.height;
    draw_list({box.row, box.col, box.height, lw});
    for (int y = box.row; y < end; ++y) {
        screen.fill(y, x, w, style(Role::text));
        screen.put(y, x - 1, U"│", style(Role::linenum));
    }
    const bool side = preview_ && w >= 96;
    const int note_rows = std::clamp(box.height / 5, 1, 6), fw = side ? w / 2 : w;
    std::optional<Screen::Place> cursor;
    struct Spot {
        Pane pane;
        int row, height;
        std::string name;
    };
    for (const Spot& spot : {Spot{heading, box.row, 1, _s("Heading")},
                             Spot{body, box.row + 2, box.height - note_rows - 3, _s("Text")},
                             Spot{notes, end - note_rows, note_rows, _s("Notes for the speaker")}}) {
        const bool on = pane_ == spot.pane;
        Ui::Box field{spot.row, x + 1, spot.height, fw - 2};
        if (spot.pane == heading) {
            const std::string caption = " " + spot.name + ": ";
            const int cw = put(ui(), spot.row, x, caption, style(on ? Role::tab_mod : Role::tabs));
            field.col = x + cw;
            field.width = fw - cw - 1;
            put(ui(), spot.row + 1, x, str::repeat("─", fw), style(Role::linenum));
        } else if (spot.pane == notes) {
            put(ui(), spot.row - 1, x, str::repeat("─", fw), style(Role::linenum));
            put(ui(), spot.row - 1, x + 2, " " + spot.name + " ",
                style(on ? Role::tab_mod : Role::linenum_cur));
        }
        zones_[static_cast<size_t>(spot.pane)] = field;
        if (field.height < 1 || field.width < 1) {
            continue;
        }
        Style letters = spot.pane == heading ? mix(palette(), Hue::cyan) : style(Role::text);
        letters.bold = letters.bold || spot.pane == heading;
        const auto at =
            area(spot.pane).draw(ui(), field, letters, on,
                                 spot.pane == body ? [this](Index line) { return line_style(line); }
                                                   : std::function<std::optional<Style>(Index)>());
        cursor = at ? at : cursor;
    }
    if (d.is_empty() && pane_ != body) {
        int y = box.row + 3;
        for (const std::string& hint : str::split(_s("Type the title, Enter goes on to the text.\nF9 - next "
                                                     "slide, F5 - show, Tab - next field."),
                                                  '\n')) {
            if (y < end - note_rows - 1) {
                put(ui(), y++, x + 1, hint, mix(palette(), Hue::gray), fw - 2);
            }
        }
    }
    if (side) {
        const int px = x + fw, pw = w - fw;
        for (int y = box.row; y < end; ++y) {
            screen.put(y, px, U"│", style(Role::linenum));
        }
        const int ph = std::min(box.height, std::max(8, (pw - 1) * 9 / 32));
        view_.draw(d, d.slide(), {box.row + (box.height - ph) / 2, px + 1, ph, pw - 1}, true);
    }
    return cursor;
}

std::optional<Style> SlidesApp::line_style(Index line) {
    const std::vector<Text>& lines = area(body).lines();
    const auto is_fence = [](const Text& s) { return s.compare(indent_of(s), 3, U"```") == 0; };
    const auto fences = std::count_if(lines.begin(), lines.begin() + line + 1, is_fence);
    const std::string s = str::trim(narrow(lines[static_cast<size_t>(line)]));
    if (fences % 2 != 0 || is_fence(lines[static_cast<size_t>(line)])) {
        return mix(palette(), Hue::green);
    }
    if (s.starts_with("#")) {
        return mix(palette(), Hue::cyan);
    }
    return s == kColumns || s.starts_with("![") ? std::optional(mix(palette(), Hue::yellow)) : std::nullopt;
}

void SlidesApp::draw_list(const Ui::Box& box) {
    const Deck& d = deck();
    const auto height = static_cast<size_t>(box.height);
    list_top_ = std::min(list_top_, d.slides.size() - std::min(d.slides.size(), height));
    list_top_ = d.at < list_top_ ? d.at : d.at >= list_top_ + height ? d.at - height + 1 : list_top_;
    for (int i = 0; i < box.height; ++i) {
        const size_t n = list_top_ + static_cast<size_t>(i);
        const bool on = n == d.at;
        const Style& look = style(on && pane_ == list ? Role::list_sel : on ? Role::tab_active : Role::tabs);
        ui().screen().fill(box.row + i, box.col, box.width, look);
        if (n >= d.slides.size()) {
            continue;
        }
        const Slide& s = d.slides[n];
        std::string name = markup::plain(markup::parse_inline(s.title));
        if (name.empty()) {
            name = str::trim_start(str::split(str::trim(s.body), '\n')[0], "#-*> ");
        }
        name = name.empty() ? _s("(no title)") : name;
        put(ui(), box.row + i, box.col,
            str::format("%3zu", n + 1) +
                (s.hidden  ? "×"
                 : s.cover ? "■"
                           : " ") +
                name,
            look, box.width);
    }
    if (d.slides.size() > height) {
        ui().draw_scrollbar(box.row, box.col + box.width - 1, box.height, static_cast<Index>(list_top_),
                            std::ssize(d.slides));
    }
}

std::vector<App::Part> SlidesApp::status_parts() const {
    const Deck& d = deck();
    return {{U" " + say("Slide %d of %d", d.at + 1, d.slides.size()) + U" ", Role::status_hi},
            {U" " + say(deck_theme(d.theme).shown) + U" ", Role::status}};
}

// ==================================================================== keys
bool SlidesApp::on_key(const Event& event) {
    take_slide();
    const std::string key = event.kind == Event::Kind::key ? event.key : "";
    if (key == "Tab" || key == "S-Tab") {
        pane_ = static_cast<Pane>((pane_ + (key == "Tab" ? 1 : kPanes - 1)) % kPanes);
        return true;
    }
    if (pane_ == list) {
        return list_key(event);
    }
    TextArea& a = area();
    if (key == "Esc") {
        if (a.selection()) {
            a.clear_selection();
        } else {
            pane_ = list;
        }
        return true;
    }
    if (pane_ == heading) {
        if (key == "Enter" || key == "Down") {
            pane_ = body;
            return true;
        }
        if (key == "Up" || key == "PgUp" || key == "PgDn") {
            go(static_cast<int>(deck().at) + (key == "PgDn" ? 1 : -1));
            return true;
        }
        if (event.kind == Event::Kind::paste) {
            a.insert(one_line(wide(str::trim(narrow(event.text)))));
            keep_fields();
            return true;
        }
    } else if (key == "Up" && a.on_first_row()) {
        pane_ = pane_ == body ? heading : body;
        return true;
    } else if (key == "Down" && pane_ == body && a.on_last_row()) {
        pane_ = notes;
        return true;
    } else if (key == "Enter" && pane_ == body && !a.selection()) {
        new_line();
        return true;
    }
    static const std::set<std::string> kOwn{
        "Left",   "Right",   "Up",        "Down", "Home",  "End", "PgUp", "PgDn", "C-Home", "C-End",
        "C-Left", "C-Right", "Backspace", "Del",  "Enter", "C-a", "C-k",  "M-Up", "M-Down"};
    std::string base = key;
    if (const size_t shift = key.find("S-"); shift != key.npos && key.size() > 2) {
        base.erase(shift, 2);
    }
    if (event.kind != Event::Kind::paste && !is_letter(event) && !kOwn.contains(base)) {
        return false;
    }
    a.handle(event);
    keep_fields(is_letter(event) ? "type" + std::to_string(pane_) : "edit");
    return true;
}

// Enter in a list begins the next item; in an empty item it ends the list.
void SlidesApp::new_line() {
    TextArea& a = area();
    const Position at = a.cursor();
    const Text line = a.lines()[static_cast<size_t>(at.row)];
    const size_t mark = mark_of(line);
    const auto fences = std::count_if(a.lines().begin(), a.lines().begin() + at.row,
                                      [](const Text& s) { return s.compare(indent_of(s), 3, U"```") == 0; });
    if (mark == 0 || fences % 2 != 0 || at.col < static_cast<Index>(mark)) {
        a.insert(U"\n");
    } else if (str::is_blank(narrow(line.substr(mark)))) {
        a.select({at.row, 0}, {at.row, std::ssize(line)});
        a.insert(U"\n");  // an empty line, or the text would belong to the item above
    } else {
        Text head = line.substr(0, mark);
        const size_t begin = indent_of(head), end = head.find_first_of(U".)", begin);
        if (const std::string number = narrow(head.substr(begin, end == head.npos ? 0 : end - begin));
            str::is_digits(number)) {
            head.replace(begin, end - begin, wide(std::to_string(str::to_int(number) + 1)));
        }
        a.insert(U"\n" + head);
    }
    keep_fields();
}

bool SlidesApp::list_key(const Event& event) {
    const int last = static_cast<int>(deck().slides.size()) - 1, page = std::max(1, body_.height);
    const std::map<std::string, int> steps{{"Up", -1},     {"Down", 1},     {"PgUp", -page},
                                           {"PgDn", page}, {"Home", -last}, {"End", last}};
    if (const auto step = steps.find(event.key); event.kind == Event::Kind::key && step != steps.end()) {
        go(static_cast<int>(deck().at) + step->second);
    } else if (event.key == "Enter" || event.key == "Right") {
        pane_ = heading;
    } else if (event.key == "M-Up" || event.key == "M-Down") {
        move(event.key == "M-Up" ? -1 : 1);
    } else if (event.key == "Del") {
        execute("delete");
    } else if (event.key == "Ins") {
        execute("new_slide");
    } else if (is_letter(event)) {
        pane_ = heading;
        return on_key(event);
    } else {
        return false;
    }
    return true;
}

void SlidesApp::on_mouse(const Mouse& mouse) {
    if (mouse.action == Mouse::Action::wheel_up || mouse.action == Mouse::Action::wheel_down) {
        go(static_cast<int>(deck().at) + (mouse.action == Mouse::Action::wheel_down ? 1 : -1));
        return;
    }
    if (mouse.action != Mouse::Action::press || mouse.button != 1) {
        return;
    }
    if (mouse.col < body_.col + list_width(body_.width)) {
        const size_t n = list_top_ + static_cast<size_t>(mouse.row - body_.row);
        if (n < deck().slides.size()) {
            deck().at = n;
            pane_ = ui().is_double_click(mouse.row, 0) ? heading : list;
        }
        return;
    }
    for (const Pane pane : {heading, body, notes}) {
        if (const Ui::Box& zone = zones_[static_cast<size_t>(pane)]; zone.contains(mouse.row, mouse.col)) {
            pane_ = pane;
            area(pane).click(mouse.row - zone.row, mouse.col - zone.col);
        }
    }
}

}  // namespace dornix
