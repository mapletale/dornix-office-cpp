// Letters from one text and a list: {{Name}} is replaced by the name from every record.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "file_doc.h"

namespace dornix {
class Office;
}

namespace dornix::letters {

using Record = std::vector<std::pair<std::string, std::string>>;  // field, text
struct Source {
    std::string name;
    std::vector<Record> records;
};

std::vector<std::string> fields(const std::string& text);  // each once
// A line that has only empty fields is left out.
std::string fill(const std::string& text, const Record& record);

// The person's own address book. Nothing if no group was chosen; throws FormatError.
std::optional<Source> contacts(Office& office, bool by_group);
// The first line of the table has the names of the fields. Throws what FileDoc::open() does.
Source table(const std::filesystem::path& file, const FileDoc::Unlock& unlock);

}  // namespace dornix::letters
