// Commands of the menu.
#include <algorithm>
#include <tuple>

#include "exporting.h"
#include "paths.h"
#include "slides_app.h"
#include "unicode.h"

namespace dornix {
namespace {

constexpr int kPreviewFrom = 130;  // columns of the window
constexpr int kMostColumns = 12, kMostRows = 40;

size_t indent_of(const Text& line) {
    return std::min(line.find_first_not_of(U' '), line.size());
}

size_t mark_of(const Text& line) {
    const std::string bytes = narrow(line);
    return wide(bytes.substr(0, markup::item_mark(bytes))).size();
}

bool in_range(const std::string& text, int most) {
    return str::is_digits(text) && text.size() < 4 && str::to_int(text) > 0 && str::to_int(text) <= most;
}

}  // namespace

void SlidesApp::add_commands() {
    command("new_slide", [this] {
        const Deck::Edit edit(deck());
        deck().insert(deck().at + 1, {Slide()});
        pane_ = heading;
    });
    command("duplicate", [this] {
        const Deck::Edit edit(deck());
        deck().insert(deck().at + 1, {deck().slide()});
    });
    command("delete", [this] {
        {
            const Deck::Edit edit(deck());
            deck().erase(deck().at);
        }
        message(_s("The slide is deleted. C-z - undo"));
    });
    command("slide_up", [this] { move(-1); });
    command("slide_down", [this] { move(1); });
    command("prev_slide", [this] { go(static_cast<int>(deck().at) - 1); });
    command("next_slide", [this] { go(static_cast<int>(deck().at) + 1); });
    command("cover", [this] {
        Slide s = deck().slide();
        s.cover = !s.cover;
        const Deck::Edit edit(deck());
        deck().change(s);
        message(s.cover ? _s("Title slide") : _s("Slide with text"));
    });
    command("hide", [this] {
        Slide s = deck().slide();
        s.hidden = !s.hidden;
        const Deck::Edit edit(deck());
        deck().change(s);
    });
    command("split", [this] { split(); });
    command("goto", [this] {
        if (const auto n = ask_int(_s("Go to slide"), _s("&Number:"), static_cast<int>(deck().at) + 1, 1,
                                   static_cast<int>(deck().slides.size()))) {
            go(*n - 1);
        }
    });
    command("preview", [this] {
        preview_ = !preview_;
        if (preview_ && ui().screen().size().cols < kPreviewFrom) {
            message(_s("The preview needs a window at least 130 columns wide"));
        }
    });
    command("colors", [this] { choose_theme(); });
    command("bold", [this] { mark(U"**", U"**"); });
    command("italic", [this] { mark(U"*", U"*"); });
    command("underline", [this] { mark(U"<u>", U"</u>"); });
    command("strike", [this] { mark(U"~~", U"~~"); });
    command("list", [this] { make_list(false); });
    command("numbers", [this] { make_list(true); });
    command("indent", [this] { each_line([](const Text& line, int) { return U"   " + line; }); });
    command("outdent", [this] {
        each_line([](const Text& line, int) { return line.substr(std::min<size_t>(3, indent_of(line))); });
    });
    command("picture", [this] { insert_picture(); });
    command("table", [this] { insert_table(); });
    command("columns", [this] {
        if (deck().slide().columns().size() > 1) {
            message(_s("This slide has two columns already"));
        } else {
            insert_block(U"|||");
        }
    });
    command("link", [this] { insert_link(); });
    command("code", [this] {
        insert_block(U"```\n\n```");
        TextArea& a = area(body);
        a.go_to({a.cursor().row - 1, 0});
    });
    command("copy", [this] { copy(); });
    command("cut", [this] { cut(); });
    command("paste", [this] { paste(); });
    command("find", [this] {
        const auto typed = ui().prompt(say("Find"), say("&Text:"), last_find_, office_.state.history("find"));
        if (typed && !typed->empty()) {
            last_find_ = *typed;
            office_.state.add_history("find", *typed, doc().lock != nullptr);
            find_next();
        }
    });
    command("find_next", [this] {
        if (last_find_.empty()) {
            execute("find");
        } else {
            find_next();
        }
    });
    command("import", [this] { import(); });
    command("export", [this] { export_deck(); });
    command("to_text",
            [this] { office_.new_text(*this, say("The presentation as Markdown"), wide(as_text())); });
    command("show", [this] { show_from(deck().at); });
    command("show_start", [this] { show_from(0); });
}

// ==================================================================== slides
void SlidesApp::move(int step) {
    const Deck::Edit edit(deck());
    deck().move(step);
}

// Half of the paragraphs go to a new slide.
void SlidesApp::split() {
    Deck& d = deck();
    Slide first = d.slide();
    const markup::Blocks blocks = markup::parse(first.body);
    if (blocks.size() < 2 || first.columns().size() > 1 || str::contains(first.body, "![")) {
        message(_s("There is nothing to split"));
        return;
    }
    size_t half = (blocks.size() + 1) / 2;
    while (half + 1 < blocks.size() && blocks[half].kind == markup::Block::item && blocks[half].level > 0) {
        ++half;
    }
    const auto middle = blocks.begin() + static_cast<std::ptrdiff_t>(half);
    Slide second = first;
    first.body = slide_text({blocks.begin(), middle});
    second.body = slide_text({middle, blocks.end()});
    second.notes.clear();
    const Deck::Edit edit(d);
    d.change(first);
    d.insert(d.at + 1, {second});
}

void SlidesApp::choose_theme() {
    std::vector<std::string> names;
    size_t now = 0;
    for (const DeckTheme& theme : deck_themes()) {
        now = deck().theme == theme.name ? names.size() : now;
        names.push_back(_s(theme.shown));
    }
    if (const auto i = choose_one(ui(), _s("Colors of the slides"), names, now)) {
        const Deck::Edit edit(deck());
        deck().assign(deck().theme, deck_themes()[*i].name);
    }
}

// ==================================================================== text
TextArea& SlidesApp::text_area() {
    take_slide();
    pane_ = pane_ == list || pane_ == notes ? body : pane_;
    return area();
}

void SlidesApp::mark(const Text& sign, const Text& end) {
    TextArea& a = text_area();
    const Text text = a.selected();
    if (text.empty()) {
        a.insert(sign + end);
        a.go_to({a.cursor().row, a.cursor().col - std::ssize(end)});
    } else if (text.find(U'\n') == text.npos) {
        const bool marked =
            text.starts_with(sign) && text.ends_with(end) && text.size() > sign.size() + end.size();
        a.insert(marked ? text.substr(sign.size(), text.size() - sign.size() - end.size())
                        : sign + text + end);
    } else {
        std::vector<Text> lines = textutil::split_lines(text);
        for (Text& line : lines) {
            const size_t head = std::max(mark_of(line), indent_of(line));  // the mark of a list stays outside
            line = head == line.size() ? line : line.substr(0, head) + sign + line.substr(head) + end;
        }
        a.insert(textutil::join(lines, U"\n"));
    }
    keep_fields();
}

void SlidesApp::each_line(const std::function<Text(const Text&, int)>& change) {
    take_slide();
    pane_ = body;
    TextArea& a = area();
    const auto chosen = a.selection();
    const Index first = chosen ? chosen->first.row : a.cursor().row,
                last = chosen ? chosen->second.row : first;
    std::vector<Text> lines = a.lines();
    int number = 0;
    for (Index r = first; r <= last; ++r) {
        Text& line = lines[static_cast<size_t>(r)];
        if (first == last || !str::is_blank(narrow(line))) {
            line = change(line, ++number);
        }
    }
    const Index end = std::ssize(lines[static_cast<size_t>(last)]);
    a.set(textutil::join(lines, U"\n"));
    if (chosen) {
        a.select({first, 0}, {last, end});
    } else {
        a.go_to({last, end});
    }
    keep_fields();
}

void SlidesApp::make_list(bool numbered) {
    each_line([&](const Text& line, int number) {
        const size_t space = indent_of(line), mark = mark_of(line);
        const Text head = numbered ? wide(std::to_string(number) + ". ") : U"- ";
        const Text text = line.substr(std::max(space, mark));
        return line.substr(0, space) +
               (mark > 0 && line.compare(space, head.size(), head) == 0 ? U"" : head) + text;
    });
}

// Lines of their own at the cursor of the body
void SlidesApp::insert_block(const Text& text) {
    take_slide();
    pane_ = body;
    TextArea& a = area();
    a.clear_selection();
    const Position at = a.cursor();
    const auto here = a.lines().begin() + at.row;
    std::vector<Text> before(a.lines().begin(), here), after(here + 1, a.lines().end());
    before.push_back(here->substr(0, static_cast<size_t>(at.col)));
    after.insert(after.begin(), here->substr(static_cast<size_t>(at.col)));
    const auto is_empty = [](const Text& line) { return str::is_blank(narrow(line)); };
    if (!std::all_of(before.begin(), before.end(), is_empty)) {
        a.insert(!is_empty(before.back())                                    ? U"\n\n"
                 : before.size() > 1 && !is_empty(before[before.size() - 2]) ? U"\n"
                                                                             : U"");
    }
    a.insert(text);
    if (!std::all_of(after.begin(), after.end(), is_empty)) {
        const Position end = a.cursor();
        a.insert(!is_empty(after[0]) ? U"\n\n" : after.size() > 1 && !is_empty(after[1]) ? U"\n" : U"");
        a.go_to(end);
    }
    keep_fields();
}

void SlidesApp::insert_picture() {
    const auto file = ui().choose_file({say("Picture: PNG, JPEG, GIF"), folder()});
    if (!file) {
        return;
    }
    const Bytes data = files::read(*file).data;
    if (!pictures::size_of(data)) {
        ui().message(say("Picture"), say("This is not a picture in PNG, JPEG or GIF."), true);
        return;
    }
    Text base = paths::to_text(file->stem()), ext = paths::to_text(file->extension());
    std::erase_if(base, [](char32_t ch) { return ch == U'(' || ch == U')' || ch == U'[' || ch == U']'; });
    std::replace(base.begin(), base.end(), U' ', U'-');
    Deck& d = deck();
    std::string name = narrow(base + ext);
    for (int n = 2; d.media.contains(name) && d.media[name] != data; ++n) {
        name = narrow(base) + "-" + std::to_string(n) + narrow(ext);
    }
    const Deck::Edit edit(d);
    d.put(d.media, name, data);
    insert_block(wide("![" + narrow(base) + "](" + name + ")"));
}

void SlidesApp::insert_table() {
    Form form(ui(), _s("Table"));
    form.edit("cols", _s("&Columns:"), "3").edit("rows", _s("&Rows:"), "4").verify([](const Form& f) {
        return in_range(f.trimmed("cols"), kMostColumns) && in_range(f.trimmed("rows"), kMostRows)
                   ? ""
                   : _s("From 1 to 12 columns and from 1 to 40 rows");
    });
    if (!form.run()) {
        return;
    }
    const auto columns = str::to_int(form.trimmed("cols"));
    const Text row = U"|" + wide(str::repeat("      |", static_cast<long>(columns)));
    Text text = row + U"\n|" + wide(str::repeat("------|", static_cast<long>(columns)));
    for (auto i = str::to_int(form.trimmed("rows")); i > 1; --i) {
        text += U"\n" + row;
    }
    insert_block(text);
}

void SlidesApp::insert_link() {
    TextArea& a = text_area();
    const Text chosen = a.selected();
    Form form(ui(), _s("Link"));
    form.edit("text", _s("&Text:"), chosen.find(U'\n') == chosen.npos ? narrow(chosen) : "")
        .edit("to", _s("&Address:"), "https://")
        .keep();
    if (const bool agreed = form.run(); agreed && !form.trimmed("to").empty()) {
        const std::string to = form.trimmed("to");
        a.insert(wide("[" + (form["text"].empty() ? to : form["text"]) + "](" + to + ")"));
        keep_fields();
    }
}

void SlidesApp::on_calculated(const Text& answer) {
    text_area().insert(answer);
    keep_fields();
}

// ==================================================================== clipboard
void SlidesApp::copy() {
    take_slide();
    if (pane_ != list && area().selection()) {
        set_clip(narrow(area().selected()));
        return;
    }
    const Slide& s = deck().slide();
    Pictures used;
    for (const auto& [name, data] : deck().media) {
        if (str::contains(s.body, name)) {
            used[name] = data;
        }
    }
    set_clip(to_markdown({s}), std::make_shared<const CopiedSlide>(s, std::move(used)));
    message(_s("The slide is copied"));
}

void SlidesApp::cut() {
    take_slide();
    if (pane_ == list) {
        copy();
        execute("delete");
    } else if (area().selection()) {
        copy();
        area().erase_selection();
        keep_fields();
    }
}

void SlidesApp::paste() {
    take_slide();
    const Copied clip = office_.get_clip();
    const auto copied = clip.as<CopiedSlide>();
    Deck& d = deck();
    if (copied) {
        const Deck::Edit edit(d);
        for (const auto& [name, data] : copied->media) {
            if (!d.media.contains(name)) {
                d.put(d.media, name, data);
            }
        }
        d.insert(d.at + 1, {copied->slide});
    } else if (clip.text.empty()) {
        return;
    } else if (pane_ == list) {
        const Deck::Edit edit(d);
        d.insert(d.at + 1, from_markdown(narrow(clip.text)));
    } else {
        Text text = clip.text;
        if (pane_ == heading) {
            std::replace(text.begin(), text.end(), U'\n', U' ');
        }
        area().insert(text);
        keep_fields();
    }
}

// ==================================================================== search
void SlidesApp::find_next() {
    take_slide();
    Deck& d = deck();
    const Text wanted = wide(str::lower(narrow(last_find_)));
    const size_t count = d.slides.size();
    const Position cursor = pane_ == list ? Position() : area().cursor();
    const std::tuple here(static_cast<int>(pane_), cursor.row, cursor.col);
    for (size_t i = 0; i <= count; ++i) {
        const size_t at = (d.at + i) % count;
        for (const Pane pane : {heading, body, notes}) {
            const std::vector<Text> lines = textutil::split_lines(wide(field(d.slides[at], pane)));
            for (Index r = 0; r < std::ssize(lines); ++r) {
                const Text line = wide(str::lower(narrow(lines[static_cast<size_t>(r)])));
                for (size_t c = line.find(wanted); c != line.npos; c = line.find(wanted, c + 1)) {
                    if (i == 0 && std::tuple(static_cast<int>(pane), r, static_cast<Index>(c)) < here) {
                        continue;
                    }
                    d.at = at;
                    pane_ = pane;
                    take_slide();
                    area().select({r, static_cast<Index>(c)}, {r, static_cast<Index>(c + wanted.size())});
                    return;
                }
            }
        }
    }
    fail(str::say("Not found: %s", last_find_));
}

// ==================================================================== files
void SlidesApp::import() {
    const auto file = ui().choose_file({say("Markdown, text or presentation"), folder()});
    Deck other;
    if (!file || !read(other, *file)) {
        return;
    }
    Slides more;
    std::copy_if(other.slides.begin(), other.slides.end(), std::back_inserter(more),
                 [](const Slide& s) { return !s.title.empty() || !s.body.empty() || !s.notes.empty(); });
    if (more.empty()) {
        fail(_s("Nothing was found in the file"));
        return;
    }
    Deck& d = deck();
    const Deck::Edit edit(d);
    for (const auto& [name, data] : other.media) {
        std::string free = name;
        for (int n = 2; d.media.contains(free) && d.media[free] != data; ++n) {
            free = std::to_string(n) + "-" + name;
        }
        if (free != name) {
            for (Slide& s : more) {
                s.body = str::replace(s.body, "](" + name + ")", "](" + free + ")");
            }
        }
        d.put(d.media, free, data);
    }
    if (d.is_empty()) {
        d.assign(d.slides, more);
        d.at = 0;
    } else {
        d.insert(d.at + 1, more);
    }
    message(say("Slides added: %d", more.size()));
}

void SlidesApp::export_deck() {
    Text missing;
    export_as(_s("Export"),
              {{".html", N_("HTML: the show in a browser")}, {".pdf", "PDF"}, {".md", "Markdown"}},
              [&](const std::string& ext) {
                  return ext == ".pdf" ? deck_to_pdf(deck(), &missing) : deck().dump(ext);
              });
    tell_missing(missing);
}

}  // namespace dornix
