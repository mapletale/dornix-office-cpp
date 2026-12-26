// Goal seek and pivot tables.
#pragma once

#include <optional>
#include <string>

#include "workbook.h"

namespace dornix {

// The value of the cell that makes the formula equal to the goal; nothing if it was not found.
std::optional<double> seek(Workbook& book, Sheet& sheet, const Place& formula, const Place& cell,
                           double goal);

struct PivotQuestion {
    int rows;  // columns of the table
    std::optional<int> cols;
    int values;
    std::string function;  // SUM, COUNTA, AVERAGE, MIN, MAX
};
// Rows of the pivot table, with names and totals
Rows pivot(const Workbook& book, const Sheet& sheet, const Area2& area, const PivotQuestion& question);

}  // namespace dornix
