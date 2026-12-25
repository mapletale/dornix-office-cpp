// Calendar: month, week, day, list of what is ahead, tasks.
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "agenda.h"
#include "personal.h"

namespace dornix {

class Calendar final : public PersonalApp {
  public:
    static constexpr About kAbout{&Options::calendar, "calendar.ics", N_("My calendar")};

    explicit Calendar(Office& office);
    const char* name() const override { return "calendar"; }

  protected:
    std::string title() const override { return _s("Calendar"); }
    DocPtr make_doc() const override { return std::make_shared<Agenda>(); }
    FileKinds kinds() const override { return {{".ics", "iCalendar"}}; }
    std::vector<MenuRows> menus() const override;
    TextView menu_letters() const override { return U" fesvwh"; }
    std::vector<FunctionKey> function_keys() const override;
    bool is_checked(const std::string& command) const override;
    std::optional<Screen::Place> draw_body(const Ui::Box& box) override;
    std::vector<Part> status_parts() const override;
    bool on_key(const Event& event) override;
    void on_mouse(const Mouse& mouse) override;
    std::string as_text() override;

  private:
    using Date = dates::Date;
    enum class View { month, week, day, list, tasks };
    struct Row {  // that the selection walks over
        Date day;
        int number;
        ItemPtr item;
        std::optional<When> start;
    };
    struct Zone {
        enum What { view, date, of_day, row } what;
        int line, begin, end;
        Date day;
        size_t index;
    };
    struct TextLine {  // of the list: a heading, a record or an empty line
        std::string text;
        std::optional<size_t> row;
        Style style;
    };

    Agenda& agenda() const { return static_cast<Agenda&>(doc()); }
    Agenda::Days found(const Date& lo, const Date& hi, bool tasks) const;
    std::vector<Row> records(const Date& day) const;
    std::vector<Row> rows() const;
    std::optional<Row> current() const;
    bool walks() const;  // the arrows go over records, not over days
    std::vector<Date> week() const;

    void draw_tabs(int row, int width);
    void draw_month_view(const Ui::Box& box);
    void draw_panel(const Ui::Box& box);
    void draw_week_view(const Ui::Box& box);
    void draw_day_view(const Ui::Box& box);
    void draw_list_view(const Ui::Box& box);
    void draw_tasks_view(const Ui::Box& box);
    void draw_lines(const std::vector<TextLine>& lines, const Ui::Box& box);
    void draw_empty(const Ui::Box& box, const std::string& text);
    Style day_style(const Date& day, Role base = Role::text) const;
    Style item_style(const Item& item, Role base = Role::text) const;

    void set_view(View view);
    void choose_view(char32_t digit);
    void go(const Date& day);
    void select(int number);
    void click(const Mouse& mouse);
    void hit(size_t index, bool may_open);
    void quick(const std::string& text);
    void ask_quick(const Text& typed);

    void add_commands();
    void add_item(Item item);
    std::optional<Item> event_form(const std::string& title, const Item& item);
    std::optional<Item> task_form(const std::string& title, const Item& item);
    std::vector<Text> categories() const;
    enum class Which { none, one, next, all };
    Which ask_which(const std::string& title, const Item& item);
    bool may_change(const Item& item);
    bool step_inside();  // from the days to the records of the chosen one
    void cut(int number, const Item& item, const When& start);
    void new_event();
    void new_task();
    void edit();
    void erase();
    void duplicate();
    void mark_done();
    void clean();
    void find();
    void import();
    std::vector<std::vector<std::string>> table() const;

    Date day_ = dates::today();
    View view_ = View::month;
    size_t chosen_ = 0;    // record of the day or of the list
    bool inside_ = false;  // month and week: the arrows walk over the records of the day
    Index top_ = 0;
    std::vector<Zone> zones_;
    std::string last_find_;
};

}  // namespace dornix
