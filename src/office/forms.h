// Forms with choices, dates and long texts; a small text editor for them; a calendar to pick a day.
#pragma once

#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "dates.h"
#include "line_edit.h"
#include "str.h"
#include "ui.h"

namespace dornix {

// Drawing of UTF-8 texts. Returns the number of columns.
inline int put(Ui& ui, int row, int col, std::string_view text, const Style& style, int width = 1 << 20) {
    return ui.screen().put(row, col, wide(text), style, width);
}

std::vector<Text> wide_all(const std::vector<std::string>& texts);

// A small text editor inside a dialog or a program window
class TextArea {
  public:
    explicit TextArea(TextView text = {}) { set(text); }

    Text text() const { return textutil::join(lines_, U"\n"); }
    void set(TextView text);
    const std::vector<Text>& lines() const { return lines_; }
    Position cursor() const { return at_; }
    void to_end();
    void go_to(Position at);

    // False: the key means nothing here.
    bool handle(const Event& event);
    void click(int row, int col);  // counted from the corner of the field
    void insert(TextView text);
    void select(Position from, Position to);  // the cursor is at the second place
    void clear_selection() { anchor_.reset(); }
    std::optional<std::pair<Position, Position>> selection() const;
    Text selected() const;
    bool erase_selection();
    // Is the cursor in the first or the last row on the screen? A long line has several.
    bool on_first_row() const { return row_of_cursor(rows()) == 0; }
    bool on_last_row() const { return row_of_cursor(rows()) + 1 == rows().size(); }

    // Returns the place of the cursor. look(line number) may give another style for a line.
    std::optional<Screen::Place> draw(Ui& ui, const Ui::Box& box, const Style& style, bool focused,
                                      const std::function<std::optional<Style>(Index)>& look = nullptr);

  private:
    struct Row {
        Index line, begin, end;
    };
    std::vector<Row> rows() const;
    size_t row_of_cursor(const std::vector<Row>& rows) const;
    bool move_vertically(int step);
    bool move(const std::string& key);
    void remember(const char* kind);

    std::vector<Text> lines_{Text()};
    Position at_;
    std::optional<Position> anchor_;
    Index top_ = 0;
    int width_ = 40;
    struct Step {
        std::vector<Text> lines;
        Position at;
    };
    std::vector<Step> undo_;
    std::string kind_;
};

class Form {
  public:
    Form(Ui& ui, std::string title, int width = 60) : ui_(ui), title_(std::move(title)), width_(width) {}

    // Labels are translated already; "&" marks the letter for Alt.
    Form& edit(std::string name, std::string label, std::string_view value = {},
               std::vector<Text> history = {});
    // The text that is there is not replaced by the first letter typed.
    Form& keep();
    Form& check(std::string name, std::string label, bool on);
    using Items = std::vector<std::pair<std::string, std::string>>;  // value, label
    Form& choice(std::string name, std::string label, Items items, const std::string& value);
    Form& date(std::string name, std::string label, std::optional<dates::Date> value, bool need = false);
    Form& text(std::string name, std::string label, std::string_view value, int rows = 4);
    Form& label(std::string label, bool heading = false);

    Form& about(std::string text) { return about_ = std::move(text), *this; }  // above the fields
    Form& hint(std::string text) { return hint_ = std::move(text), *this; }
    Form& focus(size_t field) { return focus_ = field, *this; }
    // A line under the fields for the values typed so far
    Form& note(std::function<std::string(const Form&)> note) { return note_ = std::move(note), *this; }
    // What is wrong with the values, or an empty text; the form stays open then.
    Form& verify(std::function<std::string(const Form&)> verify) {
        return verify_ = std::move(verify), *this;
    }

    bool run();  // false after Esc

    std::string operator[](std::string_view name) const;  // of any field but dates and check boxes
    std::string trimmed(std::string_view name) const { return str::trim((*this)[name]); }
    bool on(std::string_view name) const;
    std::optional<dates::Date> day(std::string_view name) const;

  private:
    enum class Kind { edit, check, choice, date, text, label };
    struct Input {
        Kind kind;
        std::string name;
        std::string label;
        LineEdit line;
        TextArea area = TextArea();
        bool on = false;  // a check box; a label that is a heading; a date that is required
        Items items = {};
        size_t chosen = 0;
        int rows = 1;
    };
    const Input& input(std::string_view name) const;
    std::string wrong_date();
    void step(int direction);
    void draw();
    std::optional<Screen::Place> draw_input(Input& input, bool focused, int row, int col, int width, int part,
                                            int height);
    void choose(Input& input, const Event& event);
    void turn(Input& input, int step);
    void open_list(Input& input);
    void click(const Mouse& mouse);

    Ui& ui_;
    std::string title_;
    int width_;
    std::string about_;
    std::string hint_;
    std::vector<Input> inputs_;
    size_t focus_ = 0;
    std::function<std::string(const Form&)> note_;
    std::function<std::string(const Form&)> verify_;
    std::string wrong_;
    int top_ = 0;
    int label_width_ = 0;
    Ui::Box box_{};
    struct Zone {
        int row;
        size_t input;
        int part;
    };
    std::vector<Zone> zones_;
};

// ------------------------------------------------------------ calendars
std::string month_name(int month);
std::string weekday_name(int weekday);
std::string month_day(const dates::Date& day);  // 25 декабря, December 25
std::string weekday_short(int weekday);         // Monday is 0
int& first_weekday();                           // of the options, for the calendars in dialogs
// Weeks of the month with the days around it. first: the first day of the week, Monday is 0.
std::vector<std::vector<dates::Date>> month_weeks(int year, int month, int first);
// Up to seven rows, 20 columns.
void draw_month(Ui& ui, int row, int col, const dates::Date& chosen, int first,
                const std::set<long>& marks = {}, std::optional<Style> base = std::nullopt);
std::optional<dates::Date> month_day_at(int row, int col, int year, int month, int first);
std::optional<dates::Date> pick_date(Ui& ui, std::optional<dates::Date> day);

// ------------------------------------------------------------ lists
// Choose from a table with columns.
std::optional<size_t> choose_row(Ui& ui, const std::string& title,
                                 const std::vector<std::vector<std::string>>& rows,
                                 const std::vector<std::string>& heads, size_t selected = 0,
                                 const std::string& hint = {});
std::optional<size_t> choose_one(Ui& ui, const std::string& title, const std::vector<std::string>& items,
                                 size_t selected = 0, bool filter = false, const std::string& hint = {});
// A yes-or-no question. chosen: the button with the focus, 0 is yes.
bool confirm(Ui& ui, const std::string& title, const std::string& text, int chosen = 0);

}  // namespace dornix
