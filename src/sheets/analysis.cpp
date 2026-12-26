#include "analysis.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>

#include "engine.h"
#include "numfmt.h"
#include "str.h"

namespace dornix {
namespace {

class Restore {  // the cell as it was, whatever happens
  public:
    Restore(Workbook& book, Sheet& sheet, const Place& at) : book_(book), sheet_(sheet), at_(at) {
        if (const Cell* cell = sheet.cell(at.r, at.c)) {
            old_ = *cell;
        }
    }
    ~Restore() {
        if (old_) {
            sheet_.cells[at_] = *old_;
        } else {
            sheet_.cells.erase(at_);
        }
        sheet_.forget_size();
        book_.changed();
    }
    Restore(const Restore&) = delete;
    Restore& operator=(const Restore&) = delete;
    const std::optional<Cell>& old() const { return old_; }

  private:
    Workbook& book_;
    Sheet& sheet_;
    Place at_;
    std::optional<Cell> old_;
};

struct ByOrder {
    bool operator()(const Value& a, const Value& b) const { return order(a) < order(b); }
};

}  // namespace

std::optional<double> seek(Workbook& book, Sheet& sheet, const Place& formula, const Place& cell,
                           double goal) {
    const Restore restore(book, sheet, cell);
    const auto distance = [&](double v) -> std::optional<double> {
        sheet.cells[cell] = Cell{Value(v)};
        sheet.forget_size();
        book.changed();
        const Value result = book.value(sheet, formula.r, formula.c);
        return result.is_number() ? std::optional(result.number() - goal) : std::nullopt;
    };
    const double start = restore.old() && restore.old()->v.is_number() ? restore.old()->v.number() : 0;
    const double close = 1e-9 * std::max(1.0, std::abs(goal));
    for (const double first : {start, 1.0, -1.0, 100.0, 0.01, 10000.0}) {
        double a = first;
        double b = first * 1.01 + 0.01;
        auto ya = distance(a);
        auto yb = distance(b);
        for (int i = 0; i < 100 && ya && yb; ++i) {
            if (std::abs(*yb) <= close) {
                return str::to_double(str::format("%.12g", b));
            }
            if (*yb == *ya) {
                break;
            }
            const double next = b - *yb * (b - a) / (*yb - *ya);
            if (!std::isfinite(next)) {
                break;
            }
            a = b;
            ya = yb;
            b = next;
            yb = distance(b);
        }
    }
    return std::nullopt;
}

Rows pivot(const Workbook& book, const Sheet& sheet, const Area2& area, const PivotQuestion& question) {
    using Values = std::vector<Value>;
    std::map<Value, std::map<Value, Values, ByOrder>, ByOrder> data;
    std::map<Value, Values, ByOrder> cols;
    for (int r = area.r1 + 1; r <= area.r2; ++r) {
        if (sheet.hidden_rows.contains(r)) {
            continue;
        }
        const auto key = [&](int c) -> Value {
            const Value v = book.value(sheet, r, c);
            return numfmt::is_date_code(sheet.style(r, c)->fmt) ? Value(book.shown(sheet, r, c).text)
                   : v.empty()                                  ? Value(_s("(empty)"))
                   : v.is_error()                               ? Value(code(v.error()))
                                                                : v;
        };
        const Value value = book.value(sheet, r, question.values);
        const Value col = question.cols ? key(*question.cols) : Value();
        data[key(question.rows)][col].push_back(value);
        cols[col].push_back(value);
    }
    const Func* fn = function(question.function);
    const auto total = [&](const Values& values) -> Value {
        if (values.empty()) {
            return {};
        }
        try {
            return fn->fn({make_array({values})});
        } catch (const XlError& error) {
            return error.code;
        }
    };
    const auto text = [](const Value& v) { return v.is_text() ? v : Value(numfmt::show(v).text); };
    Rows out{{book.shown(sheet, area.r1, question.rows).text}};
    if (question.cols) {
        for (const auto& [col, values] : cols) {
            out[0].push_back(text(col));
        }
        out[0].emplace_back(_s("Total"));
    } else {
        out[0].emplace_back(book.shown(sheet, area.r1, question.values).text);
    }
    Values all;
    for (const auto& [row, by_col] : data) {
        std::vector<Value> line{row};
        Values of_row;
        for (const auto& [col, unused] : cols) {
            const auto found = by_col.find(col);
            const Values values = found == by_col.end() ? Values() : found->second;
            line.push_back(total(values));
            of_row.insert(of_row.end(), values.begin(), values.end());
        }
        if (question.cols) {
            line.push_back(total(of_row));
        }
        all.insert(all.end(), of_row.begin(), of_row.end());
        out.push_back(std::move(line));
    }
    std::vector<Value> last{Value(_s("Total"))};
    for (const auto& [col, values] : cols) {
        last.push_back(total(values));
    }
    if (question.cols) {
        last.push_back(total(all));
    }
    out.push_back(std::move(last));
    return out;
}

}  // namespace dornix
