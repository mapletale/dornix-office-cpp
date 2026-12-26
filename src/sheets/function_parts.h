// What the files with functions share: taking arguments, sums, statistics.
#pragma once

#include <cmath>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "dates.h"
#include "engine.h"

namespace dornix::fn {

constexpr double kPi = 3.14159265358979323846;

// args: how the arguments are shown; [x] is optional, "..." repeats the last one.
enum class Takes { values, refs };
class Table {
  public:
    explicit Table(std::map<std::string, Func>& all) : all_(all) {}
    void operator()(const char* names, const char* args, const char* group, Takes takes,
                    std::function<Value(const Args&)> fn);
    void lazy(const char* names, const char* args, const char* group,
              std::function<Value(Engine&, const Sheet&, const Nodes&)> fn);
    // Functions of plain numbers; what they have no answer for is #NUM!
    void simple(const char* names, const char* args, std::function<double(double)> fn,
                const char* group = "math");
    std::map<std::string, Func>& all() { return all_; }

  private:
    void add(const char* names, const char* args, const char* group, Func f);
    std::map<std::string, Func>& all_;
};
void add_math(Table& def);
void add_statistics(Table& def);
void add_logic_and_text(Table& def);
void add_dates(Table& def);
void add_lookup(Table& def);
void add_money(Table& def);
void add_distributions(Table& def);
void add_engineering(Table& def);

inline void need(bool ok, Err e = Err::num) {
    if (!ok) {
        fail(e);
    }
}

// ---------------------------------------------------------------- arguments
inline bool given(const Args& a, size_t i) {  // and not left empty
    return i < a.size() && !a[i].empty();
}
// Of functions that take values: an argument that was not written has a usual value, an empty one is 0.
inline double num(const Args& a, size_t i) {
    return to_number(a[i]);
}
inline double num(const Args& a, size_t i, double usual) {
    return i < a.size() ? to_number(a[i]) : usual;
}
double whole(double v);  // without the fraction; #NUM! if it is too large to count with
inline double int_of(const Args& a, size_t i) {
    return whole(to_number(a[i]));
}
inline double int_of(const Args& a, size_t i, double usual) {
    return i < a.size() ? int_of(a, i) : usual;
}
// Of functions that take ranges: the first cell; an empty one has the usual value.
Value one(const Value& v);
double one_num(const Args& a, size_t i, double usual);
inline double one_num(const Args& a, size_t i) {
    return one_num(a, i, 0);
}
Value arg(Engine& eng, const Sheet& s, const Nodes& n, size_t i);  // of a lazy function

// Numbers among the arguments: in cells texts and TRUE do not count, typed ones do.
std::vector<double> numbers(const Args& a, size_t from = 0, size_t to = 1000);
std::vector<double> numbers_a(const Args& a);  // for AVERAGEA and the like: a text is 0, TRUE is 1
std::vector<double> numbers_of(const Value& v);
void each(const Args& a, size_t from, const std::function<void(const Value&)>& visit);
ArrPtr table(const Value& v);                  // a single value is a table of one cell
std::vector<Value> column_of(const Value& v);  // a vector out of a row or a column; #N/A for a table
std::vector<std::vector<double>> matrix(const Value& v);
std::vector<std::pair<double, double>> pairs(const Value& a, const Value& b);

// ---------------------------------------------------------------- numbers
double exact_sum(const std::vector<double>& n);  // as if there were no rounding in between
template <typename List, typename Fn>
double sum_of(const List& list, const Fn& fn) {
    std::vector<double> n;
    n.reserve(list.size());
    for (const auto& x : list) {
        n.push_back(fn(x));
    }
    return exact_sum(n);
}
double mean(const std::vector<double>& n);
double variance(const std::vector<double>& n, bool sample);
double normal_inverse(double p);
double annuity_payment(double rate, double n, double pv, double fv, double kind);
// (interest, payment) of one period
std::pair<double, double> interest(double rate, double per, double n, double pv, double fv, double kind);

dates::DateTime moment(double v);  // throws #NUM!
inline dates::Date day_of(double v) {
    return moment(v).date;
}
double days360(double a, double b, bool european);
double year_part(double a, double b, int basis);
double edate(double d, double months, bool end_of_month);

// * and ? in a condition; ~* is a real star.
bool has_wild(const std::string& pattern);
bool wild_match(const std::string& pattern, const std::string& text);  // the whole text, in any case

}  // namespace dornix::fn
