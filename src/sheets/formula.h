// Formulas: reading them, moving their references.
//
// Formulas are kept as Excel writes them into files: English names, commas between arguments,
// points in numbers. What the person sees may be in another language, see localize() and delocalize().
#pragma once

#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "value.h"

namespace dornix {

constexpr int kMaxRows = 1048576;
constexpr int kMaxCols = 16384;

class FormulaError : public std::runtime_error {
  public:
    explicit FormulaError(const std::string& text, size_t pos = 0)
        : std::runtime_error(text), position(pos) {}
    size_t position;  // where the formula cannot be read, in bytes
};

struct Area2 {
    int r1 = 0, c1 = 0, r2 = 0, c2 = 0;
    auto operator<=>(const Area2&) const = default;
    bool single() const { return r1 == r2 && c1 == c2; }
    bool contains(int r, int c) const { return r >= r1 && r <= r2 && c >= c1 && c <= c2; }
    int height() const { return r2 - r1 + 1; }
    int width() const { return c2 - c1 + 1; }
};

struct Place {
    int r = 0, c = 0;
    auto operator<=>(const Place&) const = default;
};

std::string col_name(int c);
int col_index(std::string_view name);  // large for a name that is too long
std::string cell_name(int r, int c);
std::string range_name(const Area2& a);
std::optional<Place> parse_cell(std::string_view text);  // "B3" -> (2, 1)
// "A1:B5", "A1", also A:C and 1:5
std::optional<Area2> parse_range(std::string_view text);
std::string quote_sheet(const std::string& name);

enum class Tok : uint8_t { space, string, error, link, deep, ref, bad_ref, number, func, name, op, end };
struct Token {
    Tok kind;
    std::string text;
    size_t at;
    bool op(std::string_view s) const { return kind == Tok::op && text == s; }
};
// Of a formula without its "=". comma: numbers are written with a decimal comma.
std::vector<Token> tokens(std::string_view text, bool comma = false);
// "'My sheet'!$A$1:B2" -> (sheet, "$A$1:B2")
std::pair<std::optional<std::string>, std::string> split_ref(const std::string& text);

struct Node;
using NodePtr = std::shared_ptr<const Node>;
struct Node {
    enum Kind : uint8_t { val, cell, range, bin, neg, pct, name, call, join, cross, deep, link, areas } kind;
    Value value;                       // val
    std::string text;                  // the operator, the function, the name
    std::optional<std::string> sheet;  // cell, range, deep
    std::string last_sheet;            // deep
    Area2 area;                        // cell, range, deep
    std::vector<NodePtr> kids;         // null: an argument that was left out
};

// The tree of a formula, "=..." or without the sign. Throws FormulaError.
NodePtr parse(const std::string& text);

// References of a formula copied dr rows down and dc columns to the right
std::string shift(const std::string& text, int dr, int dc);
// Where the lines lo..hi are after inserting n lines at "at" (n < 0: deleting). Nothing: gone.
std::optional<std::pair<int, int>> slide(int lo, int hi, int at, int n);
// The formula, written in the sheet "home", after lines were inserted into "sheet"
std::string insert_lines(const std::string& text, const std::string& home, const std::string& sheet,
                         bool rows, int at, int n);
// The formula after the cells of the area were cut and pasted elsewhere
std::string move_block(const std::string& text, const std::string& home, const std::string& sheet,
                       const Area2& area, int dr, int dc);
// now: nothing if the sheet was deleted
std::string rename_sheet(const std::string& text, const std::string& old,
                         const std::optional<std::string>& now);
// F4 while editing: A1 -> $A$1 -> A$1 -> $A1 -> A1. The position is in bytes.
std::pair<std::string, size_t> cycle_dollars(const std::string& text, size_t pos);

using Names = std::map<std::string, std::string>;
// An English formula as the person sees it. names: English -> local
std::string localize(const std::string& text, const Names& names, bool comma);
// What a person typed, as Excel would write it into a file. names: local -> English. English names
// and separators are understood too. Throws FormulaError.
std::string delocalize(const std::string& text, const Names& names, bool comma);

}  // namespace dornix
