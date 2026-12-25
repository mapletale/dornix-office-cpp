// Answers the questions of the scripts in tests/compare, one line for each line of the input.
//
//   language <code>            type <sheet> <cell> <text>     value <sheet> <cell>
//   eval <formula>             show <format> <number>         input <text>
//   locked <file>              unlock <file> <password> <new file>
//   shift <formula> <dr> <dc>  local <formula>                english <formula>
//
// The parts of a line are separated by tabs; \n, \t and \\ in them are written as in C.
#include <cstdio>
#include <iostream>
#include <string>

#include "engine.h"
#include "file_store.h"
#include "i18n.h"
#include "numfmt.h"
#include "protection.h"
#include "str.h"
#include "workbook.h"

using namespace dornix;

namespace {

std::string plain_text(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            ++i;
            out += s[i] == 'n' ? '\n' : s[i] == 't' ? '\t' : s[i];
        } else {
            out += s[i];
        }
    }
    return out;
}

std::string quoted(const std::string& s) {
    return str::replace(str::replace(str::replace(s, "\\", "\\\\"), "\n", "\\n"), "\t", "\\t");
}

std::string show(const Value& v) {
    if (v.empty()) {
        return "none";
    }
    if (v.is_number()) {
        return "number " + str::format("%.17g", v.number());
    }
    if (v.is_bool()) {
        return v.boolean() ? "bool 1" : "bool 0";
    }
    if (v.is_error()) {
        return std::string("error ") + code(v.error());
    }
    if (v.is_text()) {
        return "text " + quoted(v.text());
    }
    std::string out = "array";
    for (const auto& row : v.array()->rows()) {
        out += "|";
        for (const Value& x : row) {
            out += "\t" + show(x);
        }
    }
    return out;
}

SheetPtr sheet_of(Workbook& book, const std::string& name) {
    if (const SheetPtr s = book.find(name)) {
        return s;
    }
    if (book.is_empty() && book.sheets.size() == 1) {
        book.sheets[0]->name = name;
        return book.sheets[0];
    }
    return book.add_sheet(name, static_cast<int>(book.sheets.size()));
}

std::string answer(Workbook& book, const std::vector<std::string>& q) {
    const std::string& what = q.at(0);
    if (what == "language") {
        set_language(q.at(1));
        return "ok";
    }
    if (what == "clear") {
        const History::Edit edit(book);
        for (const SheetPtr& s : book.sheets) {
            book.assign(s->cells, {});
        }
        return "ok";
    }
    if (what == "type") {
        const History::Edit edit(book);
        const Place p = parse_cell(q.at(2)).value();
        const SheetPtr s = sheet_of(book, q.at(1));
        book.type_in(*s, p.r, p.c, q.at(3));
        return "ok";
    }
    if (what == "value") {
        const Place p = parse_cell(q.at(2)).value();
        return show(book.value(*sheet_of(book, q.at(1)), p.r, p.c));
    }
    if (what == "eval") {
        return show(book.engine().evaluate(q.at(1), book.sheet(), 100, 50));
    }
    if (what == "show") {
        const auto out = numfmt::show(str::to_double(q.at(2)), q.at(1));
        return quoted(out.text) + "\t" + out.color;
    }
    if (what == "input") {
        const auto in = numfmt::parse_input(q.at(1));
        return show(in.value) + "\t" + in.format;
    }
    if (what == "unlock") {  // file, password, where to write
        const auto plain = protection::unlock(files::read(q.at(1)).data, q.at(2));
        if (plain) {
            files::store(q.at(3), *plain);
        }
        return plain ? "ok" : "wrong password";
    }
    if (what == "locked") {
        return protection::is_locked(files::read(q.at(1)).data) ? "yes" : "no";
    }
    if (what == "shift") {
        return shift(q.at(1), static_cast<int>(str::to_int(q.at(2))), static_cast<int>(str::to_int(q.at(3))));
    }
    if (what == "local") {
        return quoted(book.show_formula(q.at(1)));
    }
    if (what == "english") {
        return quoted(book.read_formula(q.at(1)));
    }
    return "unknown";
}

}  // namespace

int main() {
    Workbook book;
    std::string line;
    while (std::getline(std::cin, line)) {
        std::vector<std::string> parts = str::split(line, '\t');
        for (std::string& p : parts) {
            p = plain_text(p);
        }
        try {
            std::cout << answer(book, parts) << "\n";
        } catch (const std::exception& e) {
            std::cout << "exception " << quoted(e.what()) << "\n";
        }
        std::cout.flush();
    }
}
