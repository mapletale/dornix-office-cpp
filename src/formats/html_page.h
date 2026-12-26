// Pages for a browser and for the printer; tables for other programs.
#pragma once

#include <string>
#include <vector>

#include "bytes.h"

namespace dornix {

std::string html_page(const std::string& title, const std::string& body);  // body: HTML
// The first row has the headings.
Bytes html_of(const std::string& title, const std::vector<std::vector<std::string>>& rows);
Bytes csv_of(
    const std::vector<std::vector<std::string>>& rows);  // as a spreadsheet of this language wants it

}  // namespace dornix
