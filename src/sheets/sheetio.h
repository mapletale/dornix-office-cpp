// Reading and writing workbooks.
#pragma once

#include <string>
#include <vector>

#include "bytes.h"
#include "workbook.h"

namespace dornix::sheetio {

void load(Workbook& book, ByteView data, const std::string& ext);  // throws FormatError
Bytes dump(const Workbook& book, const std::string& ext);          // throws FormatError

}  // namespace dornix::sheetio
