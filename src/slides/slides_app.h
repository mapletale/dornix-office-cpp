// Slides: presentations with a full-screen show.
#pragma once

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <vector>

#include "app.h"
#include "deck.h"
#include "forms.h"
#include "slide_view.h"

namespace dornix {

class SlidesApp final : public App {
  public:
    explicit SlidesApp(Office& office);
    const char* name() const override { return "slides"; }

  protected:
    std::string title() const override { return _s("Slides"); }
    DocPtr make_doc() const override { return std::make_shared<Deck>(); }
    FileKinds kinds() const override { return {{".pptx", "PowerPoint"}, {".md", "Markdown"}}; }
    std::vector<MenuRows> menus() const override;
    TextView menu_letters() const override { return U" fesiovwh"; }
    std::vector<FunctionKey> function_keys() const override;
    bool is_checked(const std::string& command) const override;
    std::optional<Screen::Place> draw_body(const Ui::Box& box) override;
    std::vector<Part> status_parts() const override;
    bool on_key(const Event& event) override;
    void on_mouse(const Mouse& mouse) override;
    void on_calculated(const Text& answer) override;
    std::string as_text() override { return to_markdown(deck().slides) + "\n"; }
    void opened(FileDoc&) override { pane_ = list; }
    void reloaded(FileDoc& old, FileDoc& fresh) override;
    void doc_changed() override;

  private:
    enum Pane { list, heading, body, notes };
    static constexpr int kPanes = 4;
    struct CopiedSlide {
        Slide slide;
        Pictures media;
    };

    Deck& deck() const { return static_cast<Deck&>(doc()); }
    TextArea& area(Pane pane) { return areas_[static_cast<size_t>(pane)]; }
    TextArea& area() { return area(pane_); }
    static const std::string& field(const Slide& slide, Pane pane);

    void take_slide();                                   // into the fields, if they hold something else
    void keep_fields(const std::string& kind = "edit");  // the fields into the slide
    void go(int slide);

    // ------------------------------------------------------------ drawing
    int list_width(int width) const { return std::clamp(width / 4, 16, 34); }
    void draw_list(const Ui::Box& box);
    std::optional<Style> line_style(Index line);

    // ------------------------------------------------------------ keys
    bool list_key(const Event& event);
    void new_line();

    // ------------------------------------------------------------ commands
    void add_commands();
    void move(int step);
    void split();
    void choose_theme();
    TextArea& text_area();  // where text can be formatted
    void mark(const Text& sign, const Text& end);
    void each_line(const std::function<Text(const Text& line, int number)>& change);
    void make_list(bool numbered);
    void insert_block(const Text& text);
    void insert_picture();
    void insert_table();
    void insert_link();
    void copy();
    void cut();
    void paste();
    void find_next();
    void import();
    void export_deck();
    void show_from(size_t first);  // slides_show.cpp

    Pane pane_ = heading;
    std::array<TextArea, kPanes> areas_;
    const Deck* shown_ = nullptr;  // whose slide the fields hold
    size_t shown_at_ = 0;
    bool preview_ = true;
    size_t list_top_ = 0;
    std::array<Ui::Box, kPanes> zones_{};
    Text last_find_;
    SlideView view_;
};

}  // namespace dornix
