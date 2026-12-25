// Web pages (HTML, MHT). Many programs write them under the names .doc and .xls.
#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "bytes.h"

namespace dornix::webpage {

// The source of a page or of a web archive. Throws FormatError if there is no page in the archive.
std::string source(ByteView data);

using Attributes = std::map<std::string, std::string, std::less<>>;  // names in small letters
std::string get(const Attributes& all, std::string_view name);
Attributes style(std::string_view css);  // "color: red; margin: 0"

struct Handler {
    std::function<void(const std::string& tag, const Attributes& attributes)> start;
    std::function<void(const std::string& tag)> end;
    std::function<void(const std::string& text)> text;
    std::function<void(const std::string& inside)> comment = nullptr;
};
void parse(const std::string& page, const Handler& handler);

// The tables of a page, for the spreadsheet
struct Cell {
    std::string text;
    Attributes attributes, look;
    bool heading = false;
};
struct Table {
    std::string name;
    std::vector<std::vector<Cell>> rows;
};
struct Tables {
    std::string title;                // of the page
    std::vector<std::string> sheets;  // names of a workbook that Excel has saved as a page
    std::vector<Table> tables;
};
Tables tables(ByteView data);

}  // namespace dornix::webpage
