// The first screen: programs, recent files, today.
#pragma once

#include "app.h"

namespace dornix {

class Home final : public App {
  public:
    explicit Home(Office& office);
    const char* name() const override { return "home"; }
    std::vector<Opened> documents() const override { return {}; }
    bool open_file(const std::filesystem::path&) override { return false; }

  protected:
    std::string title() const override { return "Dornix Office"; }
    std::vector<MenuRows> menus() const override;
    TextView menu_letters() const override { return U" fpvh"; }
    std::vector<FunctionKey> function_keys() const override;
    bool is_checked(const std::string& command) const override;
    bool is_available(const std::string& command) const override;
    std::optional<Screen::Place> draw_body(const Ui::Box& box) override;
    Text status_left(int width) const override;
    bool on_key(const Event& event) override;
    void on_mouse(const Mouse& mouse) override;
    void settings_changed() override;

  private:
    struct Item {
        std::string name;  // of the program or the command
        std::string title, about, what, key;
        bool is_program;
    };
    enum Pane : size_t { kPrograms, kRecent, kToday };
    struct Zone {
        int row, begin, end;
        Pane pane;
        size_t index;
    };
    void draw_box(const Ui::Box& box, const std::string& title, bool focused);
    int draw_tiles(const Ui::Box& box);  // returns the height
    void draw_list(const Ui::Box& box);
    void draw_today(const Ui::Box& box);
    void draw_recent(const Ui::Box& box);
    std::string open_mark(const std::string& name) const;
    void go();
    void open_windows();
    void choose_option(const std::string& title, const std::vector<std::string>& labels, size_t now,
                       const std::function<void(size_t)>& set);

    std::vector<Item> items_;
    Pane pane_ = kPrograms;
    std::array<size_t, 2> chosen_{};
    Index top_ = 0;
    std::vector<std::filesystem::path> recent_;
    std::vector<Zone> zones_;
    bool tiles_ = false;
};

}  // namespace dornix
