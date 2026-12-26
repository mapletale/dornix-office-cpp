// Answers the questions of the scripts in tests/compare, one line for each line of the input.
//
//   language <code>            type <sheet> <cell> <text>     value <sheet> <cell>
//   eval <formula>             show <format> <number>         input <text>
//   locked <file>              unlock <file> <password> <new file>
//   book <file> <text file>    convert <file> <new file>
//   document <file> <text file>           rewrite <file> <new file>: a text through its blocks
//   markup <text file> <text file>        Markdown to blocks and back
//   repeat <start> <end> <rule> <from> <to>: starts of an event
//   shift <formula> <dr> <dc>  local <formula>                english <formula>
//
// The parts of a line are separated by tabs; \n, \t and \\ in them are written as in C.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <string>

#include "agenda.h"
#include "deck.h"
#include "documents.h"
#include "engine.h"
#include "file_store.h"
#include "i18n.h"
#include "numfmt.h"
#include "picture.h"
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

std::string one_line(const std::string& s) {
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
        return "text " + one_line(v.text());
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

// Everything in a workbook, one thing on a line
std::string describe(Workbook& book) {
    std::string out;
    for (const SheetPtr& s : book.sheets) {
        out += "sheet\t" + one_line(s->name) + "\n";
        std::vector<Place> places;
        for (const auto& [p, cell] : s->cells) {
            places.push_back(p);
        }
        std::sort(places.begin(), places.end());
        for (const Place& p : places) {
            const Cell& cell = s->cells.at(p);
            const CellStyle& look = *cell.style;
            out += "cell\t" + cell_name(p.r, p.c) + "\t" + show(cell.v) + "\t" + one_line(look.fmt) + "\t" +
                   (look.bold ? "b" : "") + (look.italic ? "i" : "") + (look.underline ? "u" : "") +
                   (look.wrap ? "w" : "") + (look.border ? "o" : "") + "\t" + look.align + "\t" + look.color +
                   "\t" + look.fill + "\n";
            if (const auto known = s->known.find(p); known != s->known.end()) {
                out += "known\t" + cell_name(p.r, p.c) + "\t" + show(known->second.second) + "\n";
            }
        }
        for (const auto& [c, w] : s->widths) {
            out += "width\t" + std::to_string(c) + "\t" + std::to_string(w) + "\n";
        }
        for (const int r : s->hidden_rows) {
            out += "row\t" + std::to_string(r) + "\n";
        }
        for (const int c : s->hidden_cols) {
            out += "col\t" + std::to_string(c) + "\n";
        }
        auto merges = s->merges;
        std::sort(merges.begin(), merges.end());
        for (const Area2& a : merges) {
            out += "merge\t" + range_name(a) + "\n";
        }
        out += "freeze\t" + std::to_string(s->freeze.first) + "\t" + std::to_string(s->freeze.second) + "\n";
        for (const auto& [p, note] : s->notes) {
            out += "note\t" + cell_name(p.r, p.c) + "\t" + one_line(note) + "\n";
        }
        for (const Chart& c : s->charts) {
            out += "chart\t" + c.kind + "\t" + one_line(c.title);
            for (const Series& q : c.series) {
                out += "\t" + one_line(q.name) + "|" + q.cats + "|" + q.vals;
            }
            out += "\n";
        }
        if (s->filter) {
            out += "filter\t" + range_name(s->filter->area);
            for (const auto& [c, v] : s->filter->conditions) {
                out += "\t" + std::to_string(c) + " " + show(v);
            }
            out += "\n";
        }
    }
    for (const auto& [name, target] : book.names) {
        out += "name\t" + one_line(name) + "\t" + one_line(target) + "\n";
    }
    return out + "active\t" + std::to_string(book.active) + "\nlossy\t" + one_line(book.lossy) + "\n";
}

void load(Workbook& book, const std::string& name) {
    book.file = std::filesystem::path(name);
    book.load(files::read(book.file).data, ext_of(book.file));
}

std::string answer(Workbook& book, const std::vector<std::string>& q) {
    const std::string& what = q.at(0);
    if (what == "repeat") {
        Item item;
        item.start = When::parse(q.at(1));
        item.end = When::parse(q.at(2));
        item.rule = q.at(3);
        std::string out;
        for (const When& when : occurrences(item, When::parse(q.at(4))->date, When::parse(q.at(5))->date)) {
            out += when.text() + " ";
        }
        return out;
    }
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
        return one_line(out.text) + "\t" + out.color;
    }
    if (what == "input") {
        const auto in = numfmt::parse_input(q.at(1));
        return show(in.value) + "\t" + in.format;
    }
    if (what == "book") {  // file, where to write what is in it
        Workbook other;
        load(other, q.at(1));
        files::store(q.at(2), describe(other));
        return "ok";
    }
    if (what == "document") {  // file, where to write its text
        const std::filesystem::path file(q.at(1));
        const auto got = documents::read(files::read(file).data, ext_of(file));
        files::store(q.at(2), "title " + one_line(got.title) + "\nlost " + str::join(got.lost, ", ") + "\n" +
                                  markup::show(got.blocks));
        return "ok";
    }
    if (what == "rewrite") {
        const std::filesystem::path file(q.at(1)), other(q.at(2));
        const auto got = documents::read(files::read(file).data, ext_of(file));
        const std::string ext = ext_of(other);
        files::store(other, ext == ".docx"   ? documents::to_docx(got.blocks, got.title)
                            : ext == ".odt"  ? documents::to_odt(got.blocks, got.title)
                            : ext == ".rtf"  ? documents::to_rtf(got.blocks, got.title)
                            : ext == ".html" ? markup::to_html(got.blocks, got.title)
                                             : markup::show(got.blocks));
        return "ok";
    }
    if (what == "slides") {  // file, new file; Markdown says everything
        const std::filesystem::path file(q.at(1)), other(q.at(2));
        Deck deck;
        deck.load(files::read(file).data, ext_of(file));
        std::string text = to_markdown(deck.slides) + "\ntheme " + deck.theme + "\nmedia";
        for (const auto& [name, data] : deck.media) {
            text += " " + name;
        }
        files::store(other, ext_of(other) == ".txt" ? text : deck.dump(ext_of(other)));
        return "ok";
    }
    if (what == "dots") {  // a picture, a PPM file
        const auto image = pictures::read(files::read(q.at(1)).data);
        if (!image) {
            return "no picture";
        }
        Bytes out = str::format("P6 %d %d 255\n", image->width, image->height);
        for (const pictures::Dot& dot : image->dots) {
            out += dot.opaque ? Bytes{static_cast<char>(dot.red), static_cast<char>(dot.green),
                                      static_cast<char>(dot.blue)}
                              : Bytes(3, '\xFF');
        }
        files::store(q.at(2), out);
        return "ok";
    }
    if (what == "markup") {
        files::store(q.at(2), markup::show(markup::parse(files::read(q.at(1)).data)));
        return "ok";
    }
    if (what == "convert") {  // file, new file
        Workbook other;
        load(other, q.at(1));
        files::store(q.at(2), other.dump(ext_of(q.at(2))));
        return "ok";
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
        return one_line(book.show_formula(q.at(1)));
    }
    if (what == "english") {
        return one_line(book.read_formula(q.at(1)));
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
            std::cout << "exception " << one_line(e.what()) << "\n";
        }
        std::cout.flush();
    }
}
