// The menu at the top and the function keys at the bottom: the same in every program.
#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "ui.h"

namespace dornix {

// A menu as it is written in the code: in English, a line has no label.
struct MenuRow {
    const char* label = nullptr;
    const char* key = "";
    const char* command = "";
};
struct MenuRows {
    const char* title;
    std::vector<MenuRow> rows;
};

using Bindings = std::map<std::string, std::string>;  // key: command

class MenuBar {
  public:
    struct Item {
        Text label;  // empty: a line between items
        std::string key;
        std::string command;
        bool is_line() const { return command.empty(); }
    };
    struct Menu {
        Text title;
        std::vector<Item> items;
    };

    // Translates the menus. Commands that are not available are left out. letters: the English letter
    // of every menu, they work with Alt in any language.
    void build(const std::vector<MenuRows>& menus, TextView letters,
               const std::function<bool(const std::string&)>& is_available);
    int for_letter(char32_t letter) const;  // -1: none

    // The title of the program is shown at the right if there is room, or the short one.
    void draw(Ui& ui, const Text& title, const Text& short_title);
    int at(int col) const;  // the menu at this place of the bar, or -1

    struct Look {
        const Bindings& bindings;
        std::function<void()> draw;  // what is behind
        std::function<bool(const std::string& command)> is_checked;
    };
    // Lets the person choose. Returns a command or an empty string.
    std::string run(Ui& ui, int which, const Look& look);

  private:
    struct Zone {
        int begin, end;
        size_t index;
    };
    std::vector<Menu> menus_;
    Text letters_;
    std::vector<Zone> zones_;
};

// "Ctrl+S", "Alt+↑"
Text key_label(TextView key);

struct FunctionKey {
    const char* number;
    const char* label;
    const char* command;
};

class KeyBar {
  public:
    void draw(Ui& ui, int row, const std::vector<FunctionKey>& keys);
    const char* at(int col) const;  // the command, or null

  private:
    struct Zone {
        int begin, end;
        const char* command;
    };
    std::vector<Zone> zones_;
};

// ≡ in every program
const MenuRows& office_menu();

}  // namespace dornix
