#include "office_help.h"

#include <algorithm>
#include <utility>

#include "help.h"
#include "str.h"
#include "three.h"

namespace dornix {
namespace {

#include "office_help.inc"

// Where the text of a line begins after the name of a key and two spaces, in bytes
size_t second_column(std::string_view line) {
    const size_t begin = line.find_first_not_of(' ');
    const size_t gap = begin == line.npos ? begin : line.find("  ", begin);
    const size_t text = gap == line.npos ? gap : line.find_first_not_of(' ', gap);
    return text == line.npos ? std::min(begin, line.size()) : text;
}

}  // namespace

std::string office_help(const std::string& program, int width) {
    const auto own = std::find_if(std::begin(kPrograms), std::end(kPrograms),
                                  [&](const auto& p) { return p.first == program; });
    std::string text = own == std::end(kPrograms) ? "" : std::string(own->second.now());
    text += program == "writer" ? "\n" + std::string(help_text(language())) : std::string(kCommon.now());
    std::vector<std::string> out;
    for (const std::string& line : str::split(text, '\n')) {
        const std::string head = line.substr(0, second_column(line));
        const int indent = str::width(head);
        if (str::width(line) <= width || line.starts_with("## ") || indent > width - 20) {
            out.push_back(line);
            continue;
        }
        bool first = true;
        for (const std::string& part : str::wrap(line.substr(head.size()), width - indent)) {
            out.push_back((first ? head : std::string(static_cast<size_t>(indent), ' ')) + part);
            first = false;
        }
    }
    return str::join(out, "\n");
}

}  // namespace dornix
