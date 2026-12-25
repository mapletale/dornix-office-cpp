// Conversion without a window: dornix budget.xlsx -c budget.csv
#pragma once

#include <filesystem>
#include <string>

#include "bytes.h"

namespace dornix {

// Bytes of a file with one extension as bytes of a file with another. Throws FormatError.
Bytes convert(ByteView data, std::string from, const std::string& to, const std::filesystem::path& file = {});
int convert_file(const std::filesystem::path& from, const std::filesystem::path& to);  // the exit code

}  // namespace dornix
