#include "menu_bar.h"

#include <algorithm>
#include <ctime>

#include "i18n.h"
#include "paths.h"
#include "unicode.h"

namespace dornix {
namespace {

int columns(TextView text) {
    return static_cast<int>(textutil::display_width(text));
}

}  // namespace

Text key_label(TextView key) {
    Text out;
    while (key.size() > 2 && key[1] == U'-') {
        out += key[0] == U'C' ? U"Ctrl+" : key[0] == U'M' ? U"Alt+" : U"Shift+";
        key.remove_prefix(2);
    }
    if (key.size() == 1) {
        return out + unicode::to_upper(key[0]);
    }
    return out + (key == U"Up"      ? Text(U"↑")
                  : key == U"Down"  ? Text(U"↓")
                  : key == U"Left"  ? Text(U"←")
                  : key == U"Right" ? Text(U"→")
                                    : Text(key));
}

void MenuBar::build(const std::vector<MenuRows>& menus, TextView letters,
                    const std::function<bool(const std::string&)>& is_available) {
    letters_ = letters;
    menus_.clear();
    for (const MenuRows& rows : menus) {
        Menu menu{say(rows.title), {}};
        for (const MenuRow& row : rows.rows) {
            if (row.label != nullptr && is_available(row.command)) {
                menu.items.push_back({say(row.label), row.key, row.command});
            } else if (row.label == nullptr && !menu.items.empty() && !menu.items.back().is_line()) {
                menu.items.emplace_back();
            }
        }
        if (menu.items.back().is_line()) {
            menu.items.pop_back();
        }
        menus_.push_back(std::move(menu));
    }
}

int MenuBar::for_letter(char32_t letter) const {
    // The highlighted letter in the current language first, then the English one
    for (size_t i = 0; i < menus_.size(); ++i) {
        if (is_hot_key(letter, HotLabel(menus_[i].title).letter())) {
            return static_cast<int>(i);
        }
    }
    const size_t at = letters_.find(letter);
    return at == TextView::npos || letter == U' ' ? -1 : static_cast<int>(at);
}

int MenuBar::at(int col) const {
    const auto it = std::find_if(zones_.begin(), zones_.end(),
                                 [&](const Zone& z) { return z.begin <= col && col < z.end; });
    return it == zones_.end() ? -1 : static_cast<int>(it->index);
}

void MenuBar::draw(Ui& ui, const Text& title, const Text& short_title) {
    Screen& screen = ui.screen();
    const int cols = screen.size().cols;
    screen.fill(0, 0, cols, ui.style(Role::menu));
    int total = 0;
    for (const Menu& menu : menus_) {
        total += columns(HotLabel(menu.title).text);
    }
    const int count = static_cast<int>(menus_.size());
    const Text clock = paths::format_time(paths::local_time(std::time(nullptr)), "%H:%M");
    const int clock_width = columns(clock);
    // Less space between the titles on a narrow screen; the clock only if there is room
    const int space = total + 2 * count + 1 <= cols - clock_width - 2 ? 2 : 1;
    int col = space == 1 ? 0 : 1;
    zones_.clear();
    for (size_t i = 0; i < menus_.size(); ++i) {
        const HotLabel label(menus_[i].title);
        const int width = columns(label.text) + space;
        if (col + width > cols) {
            break;
        }
        ui.put_label(0, col + 1, label, ui.style(Role::menu), ui.style(Role::menu_hot));
        zones_.push_back({col, col + width, i});
        col += width;
    }
    if (total + space * count + 1 <= cols - clock_width - 2) {
        screen.put(0, cols - clock_width - 1, clock, ui.style(Role::menu));
        for (const Text& name : {title, short_title}) {
            if (cols - col > clock_width + columns(name) + 4) {
                screen.put(0, cols - clock_width - columns(name) - 3, name, ui.style(Role::menu_dis));
                break;
            }
        }
    }
}

std::string MenuBar::run(Ui& ui, int which, const Look& look) {
    Screen& screen = ui.screen();
    const Bindings& bindings = look.bindings;
    auto menu_index = static_cast<size_t>(which);
    int selected = 0;
    int top = 0;
    while (true) {
        const Menu& menu = menus_[menu_index];
        std::vector<Item> items = menu.items;
        const auto [screen_rows, screen_cols] = screen.size();
        if (static_cast<int>(items.size()) + 3 > screen_rows) {
            std::erase_if(items, [](const Item& item) { return item.is_line(); });
        }
        const int count = static_cast<int>(items.size());
        const auto is_line = [&](int i) { return items[static_cast<size_t>(i)].is_line(); };
        selected = std::min(selected, count - 1);
        while (is_line(selected)) {
            selected = (selected + 1) % count;
        }
        look.draw();
        const Style& plain = ui.style(Role::menu);
        const Style& chosen = ui.style(Role::menu_sel);
        const auto zone =
            std::find_if(zones_.begin(), zones_.end(), [&](const Zone& z) { return z.index == menu_index; });
        const auto [begin, end] = zone != zones_.end()
                                      ? std::pair(zone->begin, zone->end)
                                      : std::pair(std::max(0, screen_cols - 12), screen_cols);
        screen.fill(0, begin, end - begin, chosen);
        ui.put_label(0, begin + 1, HotLabel(menu.title), chosen, ui.style(Role::menu_sel_hot));

        std::vector<Text> keys;
        int label_width = 0;
        int key_width = 0;
        for (const Item& item : items) {
            std::string key = item.key;
            const auto bound = bindings.find(key);
            if (!item.is_line() && (bound == bindings.end() || bound->second != item.command)) {
                const auto any = std::find_if(bindings.begin(), bindings.end(), [&](const auto& binding) {
                    return binding.second == item.command;
                });
                key = any == bindings.end() ? "" : any->first;
            }
            keys.push_back(key_label(unicode::from_utf8(key)));
            label_width = std::max(label_width, columns(HotLabel(item.label).text) + 4);
            key_width = std::max(key_width, columns(keys.back()));
        }
        const int width = std::min(label_width + key_width + 4, screen_cols);
        const int visible = std::max(1, std::min(count, screen_rows - 3));
        top = std::clamp(top, std::max(0, selected - visible + 1), selected);
        top = std::min(top, count - visible);  // the window may have become taller
        const Ui::Box box{1, std::min(begin, std::max(0, screen_cols - width - 2)), visible + 2, width};
        ui.draw_frame(box, {}, {Role::menu, Role::menu, Role::menu});
        if (top > 0) {
            screen.put(box.row, box.col + width - 3, U"↑", ui.style(Role::menu_hot));
        }
        if (top + visible < count) {
            screen.put(box.row + box.height - 1, box.col + width - 3, U"↓", ui.style(Role::menu_hot));
        }
        for (int i = top; i < top + visible; ++i) {
            const Item& item = items[static_cast<size_t>(i)];
            const int row = box.row + 1 + i - top;
            if (item.is_line()) {
                ui.draw_separator(row, box, Role::menu);
                continue;
            }
            const Style& style = i == selected ? chosen : plain;
            const Style& hot = ui.style(i == selected ? Role::menu_sel_hot : Role::menu_hot);
            screen.fill(row, box.col + 1, width - 2, style);
            if (look.is_checked(item.command)) {
                screen.put(row, box.col + 1, U"√", hot);
            }
            ui.put_label(row, box.col + 3, HotLabel(item.label), style, hot);
            const Text& key = keys[static_cast<size_t>(i)];
            screen.put(row, box.col + width - 2 - columns(key), key, style);
        }
        ui.show();

        const Event event = ui.read();
        const std::string& key = event.key;
        const auto menu_count = menus_.size();
        if (key == "Esc" || key == "F10") {
            return {};
        }
        if (key == "Left" || key == "Right") {
            menu_index = (menu_index + (key == "Left" ? menu_count - 1 : 1)) % menu_count;
            selected = top = 0;
        } else if (key == "Up") {
            do {
                selected = (selected + count - 1) % count;
            } while (is_line(selected));
        } else if (key == "Down") {
            selected = (selected + 1) % count;
        } else if (key == "Home" || key == "PgUp") {
            selected = 0;
        } else if (key == "End" || key == "PgDn") {
            selected = count - 1;
        } else if (key == "Enter") {
            return items[static_cast<size_t>(selected)].command;
        } else if (event.kind == Event::Kind::mouse) {
            const Mouse& mouse = event.mouse;
            const bool pressed = mouse.action == Mouse::Action::press && mouse.button == 1;
            const bool released = mouse.action == Mouse::Action::release;
            if (!pressed && !released) {
                continue;
            }
            if (mouse.row == 0) {
                for (const Zone& z : zones_) {
                    if (pressed && z.begin <= mouse.col && mouse.col < z.end) {
                        if (z.index == menu_index) {
                            return {};
                        }
                        menu_index = z.index;
                        selected = 0;
                        break;
                    }
                }
                continue;
            }
            const Ui::Box inside{box.row + 1, box.col, visible, width};
            if (!inside.contains(mouse.row, mouse.col)) {
                if (pressed) {
                    return {};
                }
                continue;
            }
            const int i = mouse.row - inside.row + top;
            if (!is_line(i)) {
                if (released) {
                    return items[static_cast<size_t>(i)].command;
                }
                selected = i;
            }
        } else if (const Text name = unicode::from_utf8(key); name.size() == 3 && name.starts_with(U"M-")) {
            if (const int other = for_letter(name[2]); other >= 0) {
                menu_index = static_cast<size_t>(other);
                selected = 0;
            }
        } else if (event.character != 0) {
            for (const Item& item : items) {
                if (!item.is_line() && is_hot_key(event.character, HotLabel(item.label).letter())) {
                    return item.command;
                }
            }
        }
    }
}

void KeyBar::draw(Ui& ui, int row, const std::vector<FunctionKey>& keys) {
    Screen& screen = ui.screen();
    const int cols = screen.size().cols;
    const int count = static_cast<int>(keys.size());
    const int slot = cols / count;
    zones_.clear();
    screen.fill(row, 0, cols, ui.style(Role::fkey_num));
    for (int i = 0; i < count; ++i) {
        const auto& [number, label, command] = keys[static_cast<size_t>(i)];
        const int col = i * slot;
        const int width = i + 1 < count ? slot : cols - col;
        const int digits = screen.put(row, col, unicode::from_utf8(number), ui.style(Role::fkey_num));
        screen.fill(row, col + digits, width - digits - (i + 1 < count ? 1 : 0), ui.style(Role::fkey_label));
        screen.put(row, col + digits, say(label), ui.style(Role::fkey_label), width - digits - 1);
        zones_.push_back({col, col + width, command});
    }
}

const char* KeyBar::at(int col) const {
    const auto it = std::find_if(zones_.begin(), zones_.end(),
                                 [&](const Zone& z) { return z.begin <= col && col < z.end; });
    return it == zones_.end() ? nullptr : it->command;
}

const MenuRows& office_menu() {
    static const MenuRows menu{"≡",
                               {{N_("&Home screen"), "M-q", "home"},
                                {N_("&Next program"), "C-F6", "next_app"},
                                {N_("&Calculator..."), "M-=", "calc"},
                                {},
                                {N_("E&xit Dornix Office"), "", "exit_office"}}};
    return menu;
}

}  // namespace dornix
