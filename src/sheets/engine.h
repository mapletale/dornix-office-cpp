// Calculates cells when somebody looks at them and remembers the answers until the workbook changes.
#pragma once

#include <functional>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "formula.h"
#include "value.h"
#include "workbook.h"

namespace dornix {

// Thrown while calculating
struct XlError {
    Err code;
};
[[noreturn]] inline void fail(Err e) {
    throw XlError{e};
}

class Engine {
  public:
    explicit Engine(const Workbook& book) : book_(book) {}
    void clear() { cache_.clear(); }
    // Never throws XlError when it is asked from outside of a formula.
    Value value(const Sheet& s, int r, int c);
    // Calculate a formula that is not in a cell. The answer may be an error.
    Value evaluate(const std::string& formula, const Sheet& s, int r = 0, int c = 0);

    // for functions
    Value ev(const Node& node, const Sheet& s);
    // Like ev(), but a cell stays a reference, for functions such as ROW and SUM.
    Value ref(const Node& node, const Sheet& s);
    struct Key {
        const Sheet* sheet;
        int r, c;
        bool operator==(const Key&) const = default;
    };
    const Key* where() const { return where_.empty() ? nullptr : &where_.back(); }
    const Workbook& book() const { return book_; }

  private:
    struct KeyHash {
        size_t operator()(const Key& k) const {
            return PlaceHash{}({k.r, k.c}) ^ std::hash<const void*>{}(k.sheet);
        }
    };
    struct Later {  // this cell has to be calculated before
        Key key;
    };
    Value deep(const Key& key);
    Value calculate(const Key& key);
    Value single(const Node& node, const Sheet& s, int r, int c, bool inside);
    Value two(Node::Kind kind, const Value& a, const Value& b);
    Value call(const Node& node, const Sheet& s);
    const Sheet& sheet(const std::optional<std::string>& name, const Sheet& current) const;
    static Value one_of(const Value& v, int r, int c);

    const Workbook& book_;
    std::unordered_map<Key, Value, KeyHash> cache_;
    std::unordered_set<Key, KeyHash> busy_;  // to need one of these is a circle
    int depth_ = 0;
    std::vector<Key> where_;  // cells being calculated, the last one is the current
};

// Cells of a sheet. Values are taken only when they are needed.
class Range final : public Arr {
  public:
    Range(Engine& engine, const Sheet& s, const Area2& a) : engine(engine), sheet(s), area(a) {}
    Engine& engine;
    const Sheet& sheet;
    const Area2 area;

    int height() const override { return area.height(); }
    int width() const override { return area.width(); }
    Area2 used() const;  // the part that can have values
    const Rows& rows() const override;
    void each(const std::function<void(const Value&)>& visit) const override;
    Value at(int i, int j) const override { return engine.value(sheet, area.r1 + i, area.c1 + j); }

  private:
    mutable bool taken_ = false;
};
const Range* range_of(const Value& v);  // null if it is something else

// ---------------------------------------------------------------- values as + and & see them
double to_number(const Value& v);     // throws XlError
std::string to_text(const Value& v);  // throws XlError
bool to_bool(const Value& v);         // throws XlError
// Numbers before texts before TRUE and FALSE, letters in any case
struct Order {
    int kind;
    double number;
    std::string text;
    auto operator<=>(const Order&) const = default;
};
Order order(const Value& v);
int compare(const Value& a, const Value& b);  // -1, 0 or 1 as in Excel; throws XlError
double finite(double v);                      // throws XlError
// fn for every element if one of the arguments is an array
Value broadcast(const std::function<Value(const std::vector<Value>&)>& fn, const std::vector<Value>& args);

// ---------------------------------------------------------------- functions
using Args = std::vector<Value>;
using Nodes = std::vector<NodePtr>;
struct Func {
    std::string name;
    int low = 0, high = 0;
    bool refs = false;  // gets ranges as they are
    std::function<Value(const Args&)> fn;
    std::function<Value(Engine&, const Sheet&, const Nodes&)> lazy;  // calculates its arguments itself
    std::string group;  // empty: another name of a listed function
    std::string args;   // as they are shown
};
const std::map<std::string, Func>& functions();
const Func* function(const std::string& name);
const std::vector<std::string>& function_groups();
const Names& local_function_names(std::string_view language);  // English -> local
const Names& english_function_names();                         // of any language -> English
bool is_new_function(const std::string& name);                 // Excel writes "_xlfn." before it

// A test for SUMIF and the like: 5, ">3", "a*", "<>"
std::function<bool(const Value&)> criterion(const Value& condition);

// A root of f near the guess; throws XlError if there is none.
double solve(const std::function<double(double)>& f, double guess = 0.1, double low = -0.999999,
             double high = 1e6);

}  // namespace dornix
