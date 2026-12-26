#include "letters.h"

#include <algorithm>
#include <set>

#include "cards.h"
#include "contacts.h"
#include "forms.h"
#include "i18n.h"
#include "office.h"
#include "paths.h"
#include "str.h"
#include "workbook.h"

namespace dornix::letters {
namespace {

// Calls found(begin, end, name) for every {{name}}.
template <typename Found>
void each_field(const std::string& text, const Found& found) {
    size_t at = 0;
    while ((at = text.find("{{", at)) != std::string::npos) {
        const size_t begin = at + 2;
        const size_t end = text.find_first_of("{}\n", begin);
        if (end == std::string::npos) {
            return;
        }
        const std::string name = str::trim(text.substr(begin, end - begin));
        if (!name.empty() && text.compare(end, 2, "}}") == 0) {
            found(at, end + 2, name);
            at = end + 2;
        } else {
            ++at;
        }
    }
}

}  // namespace

std::vector<std::string> fields(const std::string& text) {
    std::vector<std::string> out;
    each_field(text, [&](size_t, size_t, const std::string& name) {
        if (std::find(out.begin(), out.end(), name) == out.end()) {
            out.push_back(name);
        }
    });
    return out;
}

std::string fill(const std::string& text, const Record& record) {
    const auto value = [&](const std::string& name) -> std::string {
        const std::string wanted = str::lower(name);
        for (const auto& [field, content] : record) {
            if (str::lower(field) == wanted) {
                return content;
            }
        }
        return wanted == str::lower(_s("Today")) ? dates::show(dates::today()) : "";
    };
    std::vector<std::string> out;
    for (const std::string& line : str::split(text, "\n")) {
        std::string made;
        size_t done = 0;
        each_field(line, [&](size_t begin, size_t end, const std::string& name) {
            made += line.substr(done, begin - done) + value(name);
            done = end;
        });
        const bool has_fields = done > 0;
        made += line.substr(done);
        if (!has_fields || !str::trim(made, " ,.;:-").empty()) {
            out.push_back(made);
        }
    }
    return str::join(out, "\n");
}

std::optional<Source> contacts(Office& office, bool by_group) {
    const auto book = std::dynamic_pointer_cast<const Book>(
        peek(office, "contacts", Contacts::kAbout, [] { return std::make_shared<Book>(); }));
    if (!book || book->people.empty()) {
        throw FormatError(_s("The address book is empty."));
    }
    Source out{_s("My contacts"), {}};
    std::optional<std::string> group;
    if (by_group) {
        std::set<std::string> known;
        for (const auto& [number, person] : book->people) {
            const auto its = person->groups();
            known.insert(its.begin(), its.end());
        }
        std::vector<std::string> groups(known.begin(), known.end());
        std::stable_sort(groups.begin(), groups.end(), [](const std::string& a, const std::string& b) {
            return str::lower(a) < str::lower(b);
        });
        if (groups.empty()) {
            throw FormatError(_s("There are no groups in the address book."));
        }
        const auto i = choose_one(office.ui, _s("Group"), groups);
        if (!i) {
            return std::nullopt;
        }
        out.name = groups[*i];
        group = groups[*i];
    }
    for (const Book::Entry& entry : book->sorted()) {
        const auto its = entry.person->groups();
        if (!group || std::find(its.begin(), its.end(), *group) != its.end()) {
            out.records.push_back(entry.person->fields());
        }
    }
    return out;
}

Source table(const std::filesystem::path& file, const FileDoc::Unlock& unlock) {
    Source out{narrow(paths::base_name(file)), {}};
    const std::string ext = ext_of(file);
    std::vector<std::vector<std::string>> rows;
    if (ext == ".vcf" || ext == ".vcard") {
        Book book;
        book.open(file, unlock);
        for (const Book::Entry& entry : book.sorted()) {
            out.records.push_back(entry.person->fields());
        }
        return out;
    }
    if (ext == ".dxdb" || ext == ".dbf") {
        Cards cards;
        cards.open(file, unlock);
        rows = cards.table();
    } else {
        Workbook book;
        book.open(file, unlock);
        if (!book.sheet().cells.empty()) {
            rows = book.rows_text(book.sheet());
        }
    }
    std::erase_if(rows, [](const std::vector<std::string>& row) {
        return std::all_of(row.begin(), row.end(),
                           [](const std::string& text) { return str::trim(text).empty(); });
    });
    std::vector<std::string> heads;
    for (size_t r = 0; r < rows.size(); ++r) {
        if (r == 0) {
            for (const std::string& text : rows[0]) {
                const std::string head = str::trim(text);
                heads.push_back(head.empty() ? str::say("Column %d", heads.size() + 1) : head);
            }
            continue;
        }
        Record record;
        for (size_t c = 0; c < heads.size(); ++c) {
            record.emplace_back(heads[c], c < rows[r].size() ? rows[r][c] : "");
        }
        out.records.push_back(std::move(record));
    }
    return out;
}

}  // namespace dornix::letters
