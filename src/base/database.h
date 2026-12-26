// Database: a list and a card of every record, filters, reports.
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "app.h"
#include "cards.h"

namespace dornix {

struct Sample {  // a ready database; the first one is empty
    std::string name;
    std::vector<CardField> fields;
};
std::vector<Sample> samples();

class Database final : public App {
  public:
    explicit Database(Office& office);
    const char* name() const override { return "base"; }
    void begin() override;

  protected:
    std::string title() const override { return _s("Database"); }
    DocPtr make_doc() const override { return std::make_shared<Cards>(); }
    FileKinds kinds() const override { return {{".dxdb", "Dornix Office"}}; }
    std::vector<MenuRows> menus() const override;
    TextView menu_letters() const override { return U" ferdpvwh"; }
    std::vector<FunctionKey> function_keys() const override;
    bool is_checked(const std::string& command) const override;
    std::optional<Screen::Place> draw_body(const Ui::Box& box) override;
    std::vector<Part> status_parts() const override;
    Text status_left(int width) const override;
    bool on_key(const Event& event) override;
    void on_mouse(const Mouse& mouse) override;
    void on_calculated(const Text& answer) override;
    std::string as_text() override;
    void doc_changed() override;
    void reloaded(FileDoc& old, FileDoc& fresh) override;
    void on_leave() override;
    bool may_switch() override { return !edit_ || finish(); }

  private:
    Cards& cards() const { return static_cast<Cards&>(doc()); }
    const std::vector<int>& rows() const { return cards().shown(); }
    std::optional<int> number() const;  // of the current record; nothing in an empty list
    const CardField& field() const { return cards().fields[c_]; }
    std::vector<size_t> visible() const;  // fields of the list
    std::vector<size_t> reachable() const;
    std::string mark_of(const std::string& name) const;
    int width_of(size_t field) const;
    void home();

    // ------------------------------------------------------------ drawing
    std::optional<Screen::Place> draw_list(const Ui::Box& box);
    std::optional<Screen::Place> draw_card(const Ui::Box& box);
    void draw_heads(const Ui::Box& box);

    // ------------------------------------------------------------ typing
    void start_edit(std::optional<Text> text = std::nullopt);
    bool finish();  // false: the value does not fit the field
    void edit_key(const Event& event);
    void choose_value(const CardValue& now);
    void store_choice(std::string text);
    void store(const CardValue& v);
    void stay(int number);  // where the record is after a change
    bool is_filled(int number) const;
    void after(const std::string& key);  // Enter, Tab and S-Tab
    void press(const Mouse& mouse);

    // ------------------------------------------------------------ commands
    void add_commands();
    void new_database();
    void add_record();
    void paste(const std::string& text);
    void find(bool next);
    void ask_filter();
    void filter_by_value();
    void show_all();
    void ask_order();
    void set_query(const CardQuery& query);
    void keep_query();
    void choose_query();
    void fill();
    std::optional<CardField> field_form(const std::string& title, const CardField& field,
                                        std::optional<size_t> own);
    void edit_field();
    void delete_field();
    void move_field();
    void change_field(const std::function<void(CardField&)>& change);
    void list_fields();
    void show_totals();
    std::optional<CardReport> report_form(const std::string& title, const CardReport& about);
    void new_report();
    void choose_report();
    void show_report(const std::string& name);
    std::string report_text(const std::string& name) const;
    void import_table();
    void export_table();
    void tell_added(size_t count, int bad);
    std::vector<std::pair<std::string, std::string>> field_items(const std::string& none) const;

    size_t c_ = 0;  // the field
    Index r_ = 0;   // the place among the shown records
    Index top_ = 0;
    size_t left_ = 0;
    bool card_ = false;  // one record on the screen instead of the list
    struct Editing {
        LineEdit line;
        bool has_history;
    };
    std::optional<Editing> edit_;
    std::string last_find_;
    int page_ = 10;
    // what is on the screen, for the mouse
    struct Column {
        size_t field;
        int x, width;
    };
    std::vector<Column> cols_;
    struct Zone {
        int row;
        Index record;
        std::optional<size_t> field;
    };
    std::vector<Zone> zones_;
};

}  // namespace dornix
