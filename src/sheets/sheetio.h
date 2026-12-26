// Reading and writing workbooks.
#pragma once

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "bytes.h"
#include "looks.h"
#include "package.h"
#include "workbook.h"

namespace dornix::sheetio {

void load(Workbook& book, ByteView data, const std::string& ext);  // throws FormatError
Bytes dump(const Workbook& book, const std::string& ext);          // throws FormatError

using LostSet = std::set<looks::Lost>;

// Each fills the workbook and says what is lost.
LostSet load_xlsx(Workbook& book, const Package& package);
LostSet load_xlsb(Workbook& book, const Package& package);
LostSet load_xls(Workbook& book, ByteView data);
LostSet load_ods(Workbook& book, const Package& package);
LostSet load_sylk(Workbook& book, ByteView data);
LostSet load_dif(Workbook& book, ByteView data);
LostSet load_xml2003(Workbook& book, const dom::Node& root);
LostSet load_html(Workbook& book, ByteView data);
void load_csv(Workbook& book, ByteView data, const std::string& ext);

Bytes dump_xlsx(const Workbook& book);
Bytes dump_ods(const Workbook& book);
Bytes dump_csv(const Workbook& book, const std::string& ext);
Bytes dump_html(const Workbook& book, const std::vector<SheetPtr>& sheets);
Bytes dump_pdf(const Workbook& book, const std::vector<SheetPtr>& sheets,
               Text* missing = nullptr);  // see pdf::Writer::missing()

std::vector<std::vector<std::string>> read_csv(ByteView data);
// Numbers and dates become numbers, but 007 and +7 921 stay texts: they are codes and phones.
Cell csv_cell(const std::string& text);
std::string csv_text(const Workbook& book, const Sheet& s, int r, int c, char separator);

// ---------------------------------------------------------------- common parts
// "2026-12-25T10:30:00", also without the time
std::optional<double> serial_of_iso(std::string_view text);
bool good_name(const std::string& label);
void add_name(Workbook& book, const std::string& label, const std::string& target);
std::string sheet_name_of_file(const Workbook& book);  // for formats with one sheet and no names
[[noreturn]] void not_a_workbook();
[[noreturn]] void no_sheets();
// The width of a column in characters, without the edges that Excel adds
inline constexpr double kEdge = 0.7109375;
int file_width(double width);

struct Table {  // a "smart table" of Excel
    std::string sheet;
    Area2 area;
    int head = 1, totals = 0;
    std::vector<std::string> columns;  // in small letters
};
// Sales[[#This Row],[Price]] as ordinary references
std::string without_tables(const std::string& formula, const std::map<std::string, Table>& tables,
                           const std::string& sheet, int row);

}  // namespace dornix::sheetio
