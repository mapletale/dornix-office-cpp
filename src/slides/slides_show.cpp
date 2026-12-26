// The show: one slide on the whole screen.
#include <algorithm>
#include <chrono>
#include <cstdlib>

#include "paths.h"
#include "slides_app.h"

namespace dornix {
namespace {

using Clock = std::chrono::steady_clock;

const char* keys_of_show() {
    return N_(
        "Right, Space, PgDn, click   next\nLeft, Backspace, PgUp       previous\n"
        "Home, End                   first, last\nnumber and Enter            go to the slide\n"
        "S or Tab                    notes for the speaker\nT                           clock and time of "
        "the show\n"
        "B                           black screen\nEsc                         end");
}

// The letters of commands also in the Russian layout
bool is_one_of(const std::string& key, std::initializer_list<const char*> all) {
    return std::any_of(all.begin(), all.end(), [&](const char* one) { return key == one; });
}

}  // namespace

void SlidesApp::show_from(size_t first) {
    const Deck& d = deck();
    std::vector<size_t> order;
    size_t pos = 0;
    for (size_t i = 0; i < d.slides.size(); ++i) {
        if (!d.slides[i].hidden || i == first) {
            pos = i <= first ? order.size() : pos;
            order.push_back(i);
        }
    }
    enum class Blank { no, black, end } blank = Blank::no;
    int top = 0, left = 0;
    bool with_notes = false, with_clock = false;
    std::string number;
    const auto start = Clock::now();
    const Style black = rgb_style(palette(), 0x888888, 0x000000);

    const auto draw = [&] {
        Screen& screen = ui().screen();
        const auto [rows, cols] = screen.size();
        left = 0;
        if (blank != Blank::no) {
            for (int i = 0; i < rows; ++i) {
                screen.fill(i, 0, cols, black);
            }
            if (blank == Blank::end) {
                const std::string text = _s("End of the show. Esc - back");
                put(ui(), rows / 2, std::max(0, (cols - str::width(text)) / 2), text, black);
            }
            return;
        }
        const Slide& s = d.slides[order[pos]];
        const int note_rows = with_notes ? std::max(3, rows / 4) : 0, bar = rows - 1 - note_rows;
        left = view_.draw(d, s, {0, 0, bar, cols}, false, top);
        const DeckTheme& theme = deck_theme(d.theme);
        std::string info = number.empty() ? "" : number + " ";
        if (with_clock) {
            const auto seconds =
                std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - start).count();
            info +=
                narrow(paths::format_time(paths::local_time(std::time(nullptr)), "%H:%M")) +
                str::format("  %d:%02d  ", static_cast<int>(seconds / 60), static_cast<int>(seconds % 60));
        }
        info += (left > 0 ? "▼ " : "") + std::to_string(pos + 1) + "/" + std::to_string(order.size()) + " ";
        const int info_width = str::width(info),
                  done = cols * static_cast<int>(pos + 1) / static_cast<int>(order.size());
        screen.fill(bar, 0, cols, rgb_style(palette(), theme.text, theme.background));
        put(ui(), bar, 0, str::repeat("▂", std::clamp(cols - info_width - 1, 0, done)),
            rgb_style(palette(), theme.accent, theme.background));
        put(ui(), bar, std::max(0, cols - info_width), info,
            rgb_style(palette(), blend(theme.text, theme.background, 60), theme.background));
        if (with_notes) {
            std::vector<std::string> lines;
            for (const std::string& line :
                 str::split(s.notes.empty() ? _s("No notes for this slide") : s.notes, '\n')) {
                const auto parts = str::wrap(line, std::max(1, cols - 2));
                lines.insert(lines.end(), parts.begin(), parts.end());
            }
            for (int i = 0; i < note_rows; ++i) {
                screen.fill(bar + 1 + i, 0, cols, style(Role::dialog));
                if (i < std::ssize(lines)) {
                    put(ui(), bar + 1 + i, 1, lines[static_cast<size_t>(i)], style(Role::dialog), cols - 2);
                }
            }
        }
    };
    const auto turn = [&](int step) {  // false: the show is over
        if (blank == Blank::end && step > 0) {
            return false;
        }
        if (blank != Blank::no) {
            blank = Blank::no;
            return true;
        }
        const int page = std::max(1, ui().screen().size().rows / 2);
        if (step > 0 && left > 0) {
            top += page;
        } else if (step > 0 && pos + 1 == order.size()) {
            blank = Blank::end;
        } else if (step > 0) {
            ++pos;
            top = 0;
        } else if (top > 0) {
            top = std::max(0, top - page);
        } else if (pos > 0) {
            --pos;
        }
        return true;
    };

    ui().set_background(draw);
    for (bool on = true; on;) {
        draw();
        ui().show();
        const auto event = ui().read(std::chrono::milliseconds(with_clock ? 1000 : 60000));
        if (!event) {
            continue;
        }
        if (event->kind == Event::Kind::mouse) {
            using Action = Mouse::Action;
            const Mouse& mouse = event->mouse;
            const bool back =
                mouse.action == Action::wheel_up || (mouse.action == Action::press && mouse.button == 3);
            if (back || mouse.action == Action::wheel_down || mouse.action == Action::press) {
                on = turn(back ? -1 : 1);
            }
            continue;
        }
        if (event->kind != Event::Kind::key) {
            continue;
        }
        const std::string& key = event->key;
        if (is_one_of(key, {"Esc", "q", "Q", "й", "Й", "F10", "C-c"})) {
            break;
        }
        if (key.size() == 1 && key[0] >= '0' && key[0] <= '9') {
            number = (number + key).substr(number.size() >= 4 ? 1 : 0);
            continue;
        }
        if (key == "Enter" && !number.empty()) {  // the nearest one, hidden slides are not shown
            const auto wanted = str::to_int(number) - 1;
            const auto far = [&](size_t i) { return std::abs(static_cast<long long>(i) - wanted); };
            pos = static_cast<size_t>(std::min_element(order.begin(), order.end(),
                                                       [&](size_t a, size_t b) { return far(a) < far(b); }) -
                                      order.begin());
            top = 0;
            blank = Blank::no;
        } else if (is_one_of(key, {"Right", " ", "PgDn", "Down", "Enter", "n", "N", "т", "Т"})) {
            on = turn(1);
        } else if (is_one_of(key, {"Left", "PgUp", "Up", "Backspace", "p", "P", "з", "З"})) {
            on = turn(-1);
        } else if (key == "Home" || key == "End") {
            pos = key == "Home" ? 0 : order.size() - 1;
            top = 0;
            blank = Blank::no;
        } else if (is_one_of(key, {"b", "B", "и", "И", "."})) {
            blank = blank == Blank::no ? Blank::black : Blank::no;
        } else if (is_one_of(key, {"t", "T", "е", "Е"})) {
            with_clock = !with_clock;
        } else if (is_one_of(key, {"s", "S", "ы", "Ы", "Tab"})) {
            with_notes = !with_notes;
        } else if (is_one_of(key, {"F1", "?", "h"})) {
            ui().view_text(say("Keys of the show"), say(keys_of_show()));
        }
        number.clear();
    }
    ui().set_background(nullptr);
    deck().at = order[pos];
}

}  // namespace dornix
