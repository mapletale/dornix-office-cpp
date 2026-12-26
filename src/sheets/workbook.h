// The workbook: sheets, cells, styles and everything that changes them.
#pragma once

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "file_doc.h"
#include "formula.h"
#include "value.h"

namespace dornix {

struct Extra;
struct CellStyle {
    std::string fmt;  // the number format; empty: general
    bool bold = false;
    bool italic = false;
    bool underline = false;
    std::string align;  // "left", "center", "right" or empty: by the value
    std::string color;  // a name from kColors, or empty
    std::string fill;
    bool wrap = false;
    bool border = false;
    const Extra* extra = nullptr;  // of a file, see looks.h; the same look is one object
    bool operator==(const CellStyle&) const = default;
};
// Equal styles are one object, so they are compared as pointers and are never deleted.
using StylePtr = const CellStyle*;
StylePtr plain();
StylePtr intern(const CellStyle& style);
template <typename Change>
StylePtr restyled(StylePtr style, const Change& change) {
    CellStyle s = *style;
    change(s);
    return intern(s);
}

extern const std::vector<std::string> kColors;  // red, green ...

struct Series {  // texts; references are written "=Sheet!$A$1:$A$5"
    std::string name, cats, vals;
    bool operator==(const Series&) const = default;
};
struct Chart {
    std::string kind;  // column, bar, line, area, pie
    std::string title;
    std::vector<Series> series;
    bool operator==(const Chart&) const = default;
};
extern const std::vector<std::string> kChartKinds;

struct Cell {
    Value v;  // a formula is a text "=..."
    StylePtr style = plain();
    bool text = false;  // the value begins with "=" but is not a formula
    bool is_formula() const { return !text && v.is_text() && v.text().size() > 1 && v.text()[0] == '='; }
    bool operator==(const Cell&) const = default;
};

struct PlaceHash {
    size_t operator()(const Place& p) const {
        return static_cast<size_t>(static_cast<uint64_t>(p.r) * 0x9E3779B97F4A7C15ull ^
                                   static_cast<uint64_t>(p.c) * 0xC2B2AE3D27D4EB4Full);
    }
};
using Cells = std::unordered_map<Place, Cell, PlaceHash>;

constexpr int kDefaultWidth = 10;

struct AutoFilter {
    Area2 area;
    std::vector<std::pair<int, Value>> conditions;  // (column, condition)
    bool operator==(const AutoFilter&) const = default;
};

struct Sheet {
    explicit Sheet(std::string n) : name(std::move(n)) {}
    std::string name;
    Cells cells;
    std::map<int, int> widths;
    std::map<int, StylePtr> col_styles;
    std::set<int> hidden_rows;  // by hand and by the filter
    std::set<int> hidden_cols;
    std::pair<int, int> freeze{0, 0};  // so many rows and columns stay on the screen
    std::vector<Area2> merges;
    std::map<Place, std::string> notes;
    std::vector<Chart> charts;
    std::optional<AutoFilter> filter;
    // Formula and value where we cannot calculate, from the file
    std::unordered_map<Place, std::pair<std::string, Value>, PlaceHash> known;
    std::map<std::string, std::string> keep;  // print settings and the like from a loaded file
    // where the user is
    int r = 0, c = 0;
    std::optional<Place> anchor;  // the other corner of the selection
    int top = 0, left = 0;

    std::pair<int, int> size() const;  // rows and columns that have something
    void forget_size() { size_.reset(); }
    int width(int col) const;
    StylePtr style(int row, int col) const;
    const Cell* cell(int row, int col) const {
        const auto found = cells.find({row, col});
        return found == cells.end() ? nullptr : &found->second;
    }
    Area2 selection() const;
    const Area2* merged(int row, int col) const;

  private:
    mutable std::optional<std::pair<int, int>> size_;
};
using SheetPtr = std::shared_ptr<Sheet>;

class Engine;

// What Ctrl+C remembers for programs of the office
struct Block {
    SheetPtr sheet;
    Area2 area;
    std::vector<std::vector<Cell>> cells;
    Rows values;
    std::vector<Place> from;
};

struct CsvLook {  // how the opened CSV file was written
    char separator = ',';
    std::string encoding = "utf-8";
    std::string line_end = "\n";
    bool comma = false;  // decimal
};

class Workbook final : public FileDoc {
  public:
    Workbook();
    ~Workbook() override;

    std::vector<SheetPtr> sheets;
    int active = 0;
    std::map<std::string, std::string> names;   // name in small letters: "=Sheet1!$A$1:$B$5"
    std::map<std::string, std::string> labels;  // and as it was typed
    std::optional<CsvLook> csv;
    bool local_functions = true;         // =СУММ(...) in the Russian interface; the office sets it
    std::map<std::string, Bytes> parts;  // of the file it came from that are written back as they are

    std::string usual_ext() const override { return ".xlsx"; }
    void load(ByteView data, const std::string& ext) override;
    Bytes dump(const std::string& ext) override;
    std::string losses(const std::string& ext) const override;
    bool is_empty() const override;
    Spot spot() const override;
    void go(const Spot& spot) override;
    void changed() override;

    Sheet& sheet() const { return *sheets[static_cast<size_t>(active)]; }
    SheetPtr find(const std::string& name) const;
    Engine& engine() const { return *engine_; }

    // ---------------------------------------------------------------- values
    Value value(const Sheet& s, int r, int c) const;
    Value value(int r, int c) const { return value(sheet(), r, c); }
    struct Look {
        std::string text;
        std::string color;
        Value value;
    };
    Look shown(const Sheet& s, int r, int c, int width = 0) const;
    std::string source(const Sheet& s, int r, int c) const;   // for editing
    std::string read_formula(const std::string& text) const;  // in the stored form; throws FormulaError
    std::string show_formula(const std::string& text) const;  // as the person sees it
    const Names& local_names() const;                         // of functions
    bool comma() const;                                       // decimal
    Cell typed(const std::string& text, StylePtr style, const Sheet& s) const;  // throws FormulaError

    // ---------------------------------------------------------------- changes, all inside of an Edit
    void set(Sheet& s, int r, int c, std::optional<Cell> cell);
    void type_in(Sheet& s, int r, int c, const std::string& text);
    void clear_range(Sheet& s, const Area2& a, bool values = true, bool styles = false);
    std::vector<Place> filled(const Sheet& s, const Area2& a) const;  // cells that exist, line by line
    Area2 used(const Sheet& s, const Area2& a) const;                 // cut to the part that has cells
    void restyle(Sheet& s, const Area2& a, const std::function<void(CellStyle&)>& change);
    void set_width(Sheet& s, int c, int width);
    void fit_width(Sheet& s, int c);
    // n rows or columns before "at"; n < 0 deletes them. Throws FormatError if there is no room.
    void insert(Sheet& s, bool rows, int at, int n);
    Block copy_block(const SheetPtr& s, const Area2& a) const;
    enum class Paste { all, values, styles, turn };
    Area2 paste_block(Sheet& s, int r, int c, const Block& block, const std::optional<Area2>& area,
                      Paste what);
    Area2 move(const SheetPtr& s, const Area2& a, const SheetPtr& target, int r, int c);
    Area2 paste_text(Sheet& s, int r, int c, const std::string& text);
    void fill(Sheet& s, const Area2& a, bool down = true, bool copy = false);

    // ---------------------------------------------------------------- tables
    Area2 region(const Sheet& s, int r, int c) const;  // the filled block around a cell
    Area2 table_at(const Sheet& s) const;
    bool has_heads(const Sheet& s, const Area2& a) const;
    void sort(Sheet& s, const Area2& a, const std::vector<std::pair<int, bool>>& keys, bool heads);
    int unique(Sheet& s, const Area2& a, bool heads);
    void set_filter(Sheet& s, const std::optional<AutoFilter>& filter);

    // ---------------------------------------------------------------- sheets and names
    std::string free_name(const std::string& base = "") const;
    static std::string bad_name(const std::string& name);  // why, or empty
    SheetPtr add_sheet(const std::string& name = "", int at = -1);
    SheetPtr copy_sheet(const SheetPtr& s);
    void delete_sheet(const SheetPtr& s);
    void rename(const SheetPtr& s, const std::string& name);
    void move_sheet(const SheetPtr& s, int step);
    void set_name(const std::string& label, const std::optional<std::string>& target);
    static std::string bad_label(const std::string& label);

    // ---------------------------------------------------------------- charts and texts
    Chart make_chart(const Sheet& s, const Area2& a, const std::string& kind, const std::string& title = "",
                     std::optional<bool> by_rows = std::nullopt) const;
    struct ChartData {
        std::vector<std::string> cats;
        std::vector<std::pair<std::string, std::vector<std::optional<double>>>> series;
    };
    ChartData chart_data(const Sheet& s, const Chart& chart) const;
    std::vector<std::vector<std::string>> rows_text(const Sheet& s,
                                                    std::optional<Area2> a = std::nullopt) const;
    std::vector<bool> aligned(const Sheet& s, const Area2& a) const;
    struct Target {
        SheetPtr sheet;
        Area2 area;
    };
    std::optional<Target> area_of(const Sheet& home, const std::string& ref) const;

  private:
    void rewrite_all(const std::function<std::string(const std::string&, const std::string&)>& change);
    std::string likely_format(const Node& node, const Sheet& s) const;
    SheetPtr pointer(const Sheet& s) const;

    std::unique_ptr<Engine> engine_;
};

// A table drawn with frames, for the text editor and the printer
std::string framed(std::vector<std::vector<std::string>> rows, const std::vector<bool>& right = {},
                   bool heads = true);

}  // namespace dornix
