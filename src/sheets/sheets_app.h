// Sheets: the spreadsheet program.
#pragma once

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "app.h"
#include "charts.h"
#include "engine.h"
#include "workbook.h"

namespace dornix {

class SheetsApp final : public App {
  public:
    explicit SheetsApp(Office& office);
    const char* name() const override { return "sheets"; }

  protected:
    std::string title() const override { return _s("Sheets"); }
    DocPtr make_doc() const override { return std::make_shared<Workbook>(); }
    FileKinds kinds() const override;
    std::vector<MenuRows> menus() const override;
    TextView menu_letters() const override { return U" feviodwh"; }
    std::vector<FunctionKey> function_keys() const override;
    bool is_checked(const std::string& command) const override;
    std::optional<Screen::Place> draw_body(const Ui::Box& box) override;
    std::vector<Part> status_parts() const override;
    Text status_left(int width) const override;
    bool on_key(const Event& event) override;
    void on_mouse(const Mouse& mouse) override;
    void on_calculated(const Text& answer) override;
    std::string as_text() override;
    void reloaded(FileDoc& old, FileDoc& fresh) override;
    void doc_changed() override;
    void on_leave() override;
    bool may_switch() override { return !edit_ || finish(); }

  private:
    struct Column {
        int c, x, width;
    };
    Workbook& book() const { return static_cast<Workbook&>(doc()); }
    Sheet& sheet() const { return book().sheet(); }
    SheetPtr sheet_ptr() const { return book().sheets[static_cast<size_t>(book().active)]; }

    // ------------------------------------------------------------ drawing
    std::vector<Column> columns(int width) const;
    std::vector<int> rows(int count) const;
    int frozen_rows(int count) const;  // how many of them are on the screen
    void scroll(int count, int width);
    std::optional<Screen::Place> draw_bar(int row, int width);
    void draw_row(int row, int r, const std::vector<Column>& cols, int width);
    void draw_sheet_tabs(int row, int width);
    Style look(const CellStyle& style, bool filled, const std::string& color, Role base) const;

    // ------------------------------------------------------------ editing a cell
    struct Editing {
        LineEdit line;
        SheetPtr sheet;
        Place at;
        bool quick;                  // began with typing: arrows finish it
        std::optional<Index> point;  // the start of a reference that is being chosen with arrows
    };
    void start_edit(std::optional<Text> text = std::nullopt);
    bool finish();  // false: it is not a formula that can be read
    void show_edited();
    void grow_width(Sheet& s, int r, int c);
    bool may_point() const;
    void set_point();
    void edit_key(const Event& event);
    void after_enter(const std::string& key);
    struct Word {
        Index begin;
        std::string text;
    };
    Word word() const;
    std::map<std::string, const Func*> function_list() const;  // names as they are shown
    std::vector<std::string> fitting() const;
    std::string hint() const;
    std::string signature(const std::string& name, const Func& function, int at = -1) const;
    void complete();
    void insert_function(Index begin, const std::string& name);
    void choose_function();

    // ------------------------------------------------------------ moving
    std::optional<Place> visible(int r, int c, int dr, int dc) const;
    void step(int dr, int dc);
    void move(const KeyParts& key);
    Place edge(int dr, int dc) const;
    std::pair<std::optional<int>, std::optional<int>> cell_at(int row, int col) const;
    void press(const Mouse& mouse);
    void select(const Area2& area);
    void go_to(std::string text);
    void next_sheet(int step);

    // ------------------------------------------------------------ commands
    void add_commands();
    std::string copy(bool quiet);
    void cut();
    void paste();
    void paste_cells(Workbook::Paste what);
    void paste_text(const std::string& text);
    void paste_special();
    void fill(bool down, bool copy);
    void fill_series();
    bool find_form(const std::string& title, bool replace);
    std::function<bool(const std::string&)> matcher() const;
    void find_next();
    void replace();
    void freeze();
    void hide(bool rows);
    void unhide();
    void insert_lines(bool rows, int sign);
    void autosum();
    void insert_date();
    void edit_note();
    void name_range();
    void list_names();
    void make_chart();
    void choose_chart();
    void show_chart(size_t index);
    std::optional<Form> chart_form(const Chart& chart, bool turn);
    void restyle(const std::function<void(CellStyle&)>& change);
    void number_format();
    void change_digits(int step);
    void toggle(bool CellStyle::* what);
    void choose_color(const std::string& title, std::string CellStyle::* what);
    void align(const std::string& side);
    void merge();
    void unmerge();
    struct Table {
        Area2 area;
        bool heads;
    };
    std::optional<Table> table();
    std::vector<std::string> heads(const Area2& area, bool heads) const;
    void sort();
    void filter();
    void split_text();
    void statistics();
    void seek_goal();
    void make_pivot();
    std::optional<std::string> ask_sheet_name(const std::string& title, std::string value,
                                              const Sheet* own = nullptr);
    void export_table();

    std::optional<Editing> edit_;
    std::optional<int> tab_col_;  // Enter after several Tabs goes back to this column
    struct Moving {               // cells that were cut
        const FileDoc* book;
        SheetPtr sheet;
        Area2 area;
        std::string text;
    };
    std::optional<Moving> moving_;
    struct Search {
        std::string query, to;
        bool match_case = false, whole = false, formulas = false;
    };
    Search last_;
    bool formulas_ = false;
    bool grid_ = true;
    bool dragging_ = false;
    int page_ = 20;
    // what is on the screen, for the mouse
    std::vector<Column> shown_cols_;
    std::vector<int> shown_rows_;
    struct Tab {
        int begin, end;
        std::optional<int> sheet;  // nothing: a new one
    };
    std::vector<Tab> sheet_tabs_;
};

// Colors of cells: (name, how it is called)
std::vector<std::pair<std::string, std::string>> color_names();

}  // namespace dornix
