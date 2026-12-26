// Files with tables: written, read again, and the old formats made by hand.
#include <doctest/doctest.h>

#include "engine.h"
#include "sheetio.h"
#include "str.h"
#include "workbook.h"
#include "zip.h"

using namespace dornix;

namespace {

std::string shown(const Value& v) {
    return v.empty()      ? "-"
           : v.is_text()  ? v.text()
           : v.is_error() ? code(v.error())
           : v.is_bool()  ? (v.boolean() ? "TRUE" : "FALSE")
                          : str::shortest(v.number());
}

std::string values(const Workbook& book, size_t n = 0) {
    const Sheet& s = *book.sheets.at(n);
    std::string out;
    for (int r = 0; r < s.size().first; ++r) {
        out += r > 0 ? "\n" : "";
        for (int c = 0; c < s.size().second; ++c) {
            out += (c > 0 ? "|" : "") + shown(book.value(s, r, c));
        }
    }
    return out;
}

std::string values_of(ByteView data, const char* ext) {
    Workbook book;
    book.load(data, ext);
    return values(book);
}

}  // namespace

TEST_CASE("a workbook with everything is the same after saving") {
    for (const char* ext : {".xlsx", ".ods"}) {
        CAPTURE(ext);
        Workbook book;
        {
            const History::Edit edit(book);
            Sheet& s = *book.sheets[0];
            book.rename(book.sheets[0], "Числа & 'слова'");
            int r = 0;
            for (const char* text : {"Товар", "Яблоки", "Груши <x>", "  two  spaces", "'=not a formula"}) {
                book.type_in(s, r++, 0, text);
            }
            book.type_in(s, 1, 1, "12.5");
            book.type_in(s, 2, 1, "7.25");
            book.type_in(s, 3, 1, "=SUM(B2:B3)*2");
            book.type_in(s, 4, 1, "25.12.2026");
            book.type_in(s, 5, 1, "=IF(TRUE,\"a\"&\"b\",#N/A)");
            book.type_in(s, 6, 1, "TRUE");
            book.type_in(s, 7, 1, "=1/0");
            book.restyle(s, {0, 0, 0, 1}, [](CellStyle& look) {
                look.bold = look.border = look.wrap = true;
                look.fill = "yellow";
                look.color = "blue";
                look.align = "center";
            });
            book.restyle(s, {1, 1, 3, 1}, [](CellStyle& look) { look.fmt = "#,##0.00;[Red]-#,##0.00"; });
            book.set_width(s, 0, 22);
            book.assign(s.freeze, {1, 2});
            book.assign(s.merges, {{9, 0, 10, 2}});
            book.assign(s.notes, {{{2, 1}, "a note\nof two lines"}});
            book.assign(s.hidden_rows, {12});
            book.assign(s.hidden_cols, {5});
            book.assign(s.charts, {book.make_chart(s, {0, 0, 2, 1}, "bar", "Продажи")});
            book.add_sheet("Second");
            book.set_name("Цены", "='Числа & ''слова'''!$B$2:$B$3");
            book.type_in(*book.sheets[1], 0, 0, "=SUM(Цены)");
            book.active = 1;
        }
        Workbook again;
        again.load(book.dump(ext), ext);
        REQUIRE(again.sheets.size() == 2);
        CHECK(again.active == 1);
        CHECK(values(again) == values(book));
        CHECK(values(again, 1) == "19.75");
        const Sheet &a = *book.sheets[0], &b = *again.sheets[0];
        CHECK(a.name == b.name);
        CHECK(a.widths == b.widths);
        CHECK(a.freeze == b.freeze);
        CHECK(a.merges == b.merges);
        CHECK(a.notes == b.notes);
        CHECK(a.hidden_rows == b.hidden_rows);
        CHECK(a.hidden_cols == b.hidden_cols);
        CHECK(a.charts == b.charts);
        CHECK(again.names == book.names);
        for (const auto& [p, cell] : a.cells) {
            CAPTURE(cell_name(p.r, p.c));
            const Cell* other = b.cell(p.r, p.c);
            REQUIRE(other != nullptr);
            CHECK(other->v == cell.v);
            CHECK(other->text == cell.text);
            CellStyle look = *other->style;
            look.extra = nullptr;
            CHECK(look.fmt == cell.style->fmt);
            CHECK(look.color == cell.style->color);
            CHECK(look.fill == cell.style->fill);
            CHECK(look.align == cell.style->align);
            CHECK(intern(look) == cell.style);
        }
    }
}

TEST_CASE("CSV: separators, quotes, codes and numbers") {
    CHECK(values_of("a;b\n\"x;\"\"y\"\"\";1,5\n007;+7 921\n", ".csv") == "a|b\nx;\"y\"|1.5\n007|+7 921");
    CHECK(values_of("sep=|\r\n1|2\r\n\r\n3|\"4\n5\"\r\n", ".csv") == "1|2\n-|-\n3|4\n5");
    CHECK(values_of("\xCF\xF0\xE8\xE2\xE5\xF2\t2\n", ".tsv") == "Привет|2");
    Workbook book;
    book.load("a,b\n\"1,5\",x\n", ".csv");
    CHECK(book.dump(".csv") == "a,b\n1.5,x\n");
}

TEST_CASE("SYLK and DIF") {
    CHECK(values_of("ID;PWXL;N;E\r\nP;PGeneral\r\nP;P0.00\r\nC;Y1;X1;K\"Name;; "
                    "first\"\r\nC;X2;K2\r\nF;P1;FF2G;X3\r\nC;K6;ERC[-1]*3\r\n"
                    "C;Y2;X2;K5;ESUM(R1C2:R[-1]C[1])\r\nC;X3;KTRUE\r\nE\r\n",
                    ".slk") == "Name; first|2|6\n-|8|TRUE");
    CHECK(values_of(
              "TABLE\r\n0,1\r\n\"EXCEL\"\r\nVECTORS\r\n0,2\r\n\"\"\r\nTUPLES\r\n0,2\r\n\"\"\r\nDATA\r\n0,"
              "0\r\n\"\"\r\n-1,0\r\nBOT\r\n1,0\r\n"
              "\"a \"\"b\"\"\"\r\n0,1.5\r\nV\r\n-1,0\r\nBOT\r\n0,1\r\nTRUE\r\n0,0\r\nNA\r\n-1,0\r\nEOD\r\n",
              ".dif") == "a \"b\"|1.5\nTRUE|#N/A");
}

TEST_CASE("formulas with places like R1C1") {
    for (const auto& [r1c1, a1] : {std::pair("R[-1]C*2", "C4*2"),
                                   {"SUM(R1C1:R[2]C[-1])", "SUM($A$1:B7)"},
                                   {"\"R1C1\"&RC1", "\"R1C1\"&$A5"},
                                   {"'R1C1'!R1C1", "'R1C1'!$A$1"},
                                   {"SUM(C)+SUM(R2)", "SUM(C:C)+SUM($2:$2)"},
                                   {"ROUND(RC[1],0)", "ROUND(D5,0)"}}) {
        Workbook book;
        book.load(std::string("ID;P\nC;Y5;X3;K0;E") + r1c1 + "\nE\n", ".slk");
        CHECK(book.sheets[0]->cell(4, 2)->v == Value(std::string("=") + a1));
    }
}

TEST_CASE("XML of Excel 2003") {
    const std::string xml = R"(<?xml version="1.0"?><?mso-application progid="Excel.Sheet"?>
<Workbook xmlns="urn:schemas-microsoft-com:office:spreadsheet" xmlns:ss="urn:schemas-microsoft-com:office:spreadsheet"><Styles>
<CellStyle ss:ID="d"><NumberFormat ss:Format="Short Date"/><Font ss:Bold="1"/></CellStyle></Styles><Worksheet ss:Name="One"><Table>
<Row ss:Index="2"><Cell><Data ss:Type="Number">4</Data></Cell><Cell ss:Index="3" ss:Formula="=RC[-2]*2"><Data ss:Type="Number">8</Data></Cell></Row>
<Row><Cell ss:StyleID="d" ss:MergeAcross="1"><Data ss:Type="DateTime">2026-12-25T00:00:00.000</Data></Cell></Row></Table></Worksheet></Workbook>)";
    Workbook book;
    book.load(xml, ".xls");
    const Sheet& s = *book.sheets[0];
    CHECK(s.name == "One");
    CHECK(values(book) == "-|-|-\n4|-|8\n46381|-|-");
    CHECK(s.merges == std::vector<Area2>{{2, 0, 2, 1}});
    CHECK(s.cell(2, 0)->style->bold);
    CHECK(s.cell(2, 0)->style->fmt == "dd/mm/yyyy");
}

TEST_CASE("smart tables become places") {
    const std::map<std::string, sheetio::Table> tables = {
        {"sales", {"One", {1, 0, 4, 2}, 1, 1, {"name", "price", "a [b]"}}}};
    for (const auto& [f, want] : {std::pair("=SUM(Sales[Price])", "=SUM($B$3:$B$4)"),
                                  {"=Sales[[#This Row],[Price]]*2", "=$B4*2"},
                                  {"=SUM(Sales)", "=SUM($A$3:$C$4)"},
                                  {"=Sales[[#Totals],[Price]]", "=$B$5"},
                                  {"=Sales[[#Headers],[Name]:[Price]]", "=$A$2:$B$2"},
                                  {"=Sales[Nothing]", "=#REF!"},
                                  {"=\"Sales[Price]\"", "=\"Sales[Price]\""},
                                  {"=SUM(Sales[a '[b']])", "=SUM($C$3:$C$4)"},
                                  {"=Sales!A1", "=Sales!A1"},
                                  {"=[@Price]", "=[@Price]"},
                                  {"=Sales[@Price]", "=$B4"},
                                  {"=Sales[@[a '[b']]]", "=$C4"}}) {
        CHECK(sheetio::without_tables(f, tables, "One", 3) == want);
    }
    CHECK(sheetio::without_tables("=SUM(Sales[Price])", tables, "Two", 3) == "=SUM(One!$B$3:$B$4)");
}

TEST_CASE("OpenOffice 1.x, and an archive that was cut off") {
    const std::string table =
        R"(<!DOCTYPE office:document-content PUBLIC "-//OpenOffice.org//DTD OfficeDocument 1.0//EN" "office.dtd"><office:document-content
xmlns:office="http://openoffice.org/2000/office" xmlns:text="http://openoffice.org/2000/text" xmlns:table="http://openoffice.org/2000/table" office:class="spreadsheet">
<office:body><table:table table:name="S"><table:table-row><table:table-cell table:value-type="float" table:value="2"><text:p>2</text:p></table:table-cell>
<table:table-cell table:value-type="float" table:formula="=[.A1]*3" table:value="6"/></table:table-row></table:table></office:body></office:document-content>)";
    const Bytes whole = zip::pack({{"content.xml", table}, {"meta.xml", "<x/>"}});
    CHECK(values_of(whole, ".sxc") == "2|6");
    CHECK(values_of(ByteView(whole).substr(0, whole.find("PK\1\2")), ".sxc") == "2|6");
}

TEST_CASE("the answer of the file is shown where we cannot calculate") {
    const Bytes data = zip::pack(
        {{"xl/workbook.xml", R"(<workbook xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"
xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships"><sheets><sheet name="S" sheetId="1" r:id="rId1"/></sheets></workbook>)"},
         {"xl/_rels/workbook.xml.rels",
          R"(<Relationships><Relationship Id="rId1" Type="x/worksheet" Target="s.xml"/></Relationships>)"},
         {"xl/s.xml",
          R"(<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"><sheetData><row r="1">
<c r="A1"><f>OTHERPROGRAM(1)</f><v>41</v></c></row><row r="2"><c r="A2"><f>A1+1</f><v>0</v></c></row></sheetData></worksheet>)"}});
    CHECK(values_of(data, ".xlsx") == "41\n42");
}
