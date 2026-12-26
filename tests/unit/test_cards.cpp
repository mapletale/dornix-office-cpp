#include <doctest/doctest.h>

#include "cards.h"
#include "helpers.h"
#include "json.h"

using namespace dornix;

namespace {

std::shared_ptr<Cards> things() {
    const auto d = std::make_shared<Cards>();
    d->fields = {{.name = "Thing"},
                 {.name = "Price", .type = "money"},
                 {.name = "Count", .type = "number"},
                 {.name = "Bought", .type = "date"},
                 {.name = "Cost", .type = "formula", .formula = "[Price]*[Count]"},
                 {.name = "Ok", .type = "bool"}};
    const Cards::Edit edit(*d);
    d->add(Cards::Values{std::string("Lamp"), 100.0, 2.0, dates::Date{2026, 1, 5}, {}, true});
    d->add(Cards::Values{std::string("Chair"), 50.5, 4.0, {}, {}, false});
    d->add(Cards::Values{std::string("Table"), 300.0, 1.0, {}, {}, {}});
    return d;
}

std::vector<std::string> column(const Cards& d, size_t field) {
    std::vector<std::string> out;
    for (const int n : d.shown()) {
        out.push_back(d.text(n, field));
    }
    return out;
}

using Texts = std::vector<std::string>;

}  // namespace

TEST_CASE("a database keeps its records and calculates") {
    const auto d = things();
    Cards n;
    n.load(d->dump(".dxdb"), ".dxdb");
    CHECK(n.fields == d->fields);
    REQUIRE(n.records.size() == 3);
    for (const auto& [number, record] : d->records) {
        CHECK(*n.records.at(number) == *record);
    }
    CHECK(n.value(1, 4) == CardValue(200.0));
    CHECK(n.value(2, 4) == CardValue(202.0));
    CHECK(*Json::parse(d->dump(".dxdb")).find(U"format")->string() == U"dornix-database");
    n.query = {{{"Cost", ">", "200"}}, false, {{"Price", true}}};
    n.changed();
    CHECK(column(n, 0) == Texts{"Table", "Chair"});
    n.query = {{{"Thing", "has", "LAM"}, {"Count", "=", "4"}}, true, {{"Thing"}}};
    n.changed();
    CHECK(column(n, 0) == Texts{"Chair", "Lamp"});

    Cards again;
    again.load(d->workbook()->dump(".xlsx"), ".xlsx");
    CHECK(again.fields[0].name == "Thing");
    CHECK(again.fields[1].name == "Price");
    CHECK(again.records.size() == 3);
}

TEST_CASE("changes of the fields can be undone and rename the formulas") {
    const auto d = things();
    {
        const Cards::Edit edit(*d);
        CardField f = d->fields[1];
        f.name = "Cost of one";
        d->set_field(1, f);
    }
    CHECK(d->fields[4].formula == "[Cost of one]*[Count]");
    CHECK(d->value(1, 4) == CardValue(200.0));
    {
        const Cards::Edit edit(*d);
        d->move_field(4, 0);
        d->delete_field(1);
    }
    CHECK(d->fields[0].name == "Cost");
    CHECK(d->value(2, 0) == CardValue(202.0));
    d->undo();
    d->undo();
    CHECK(d->fields[1].name == "Price");
    CHECK(d->value(3, 4) == CardValue(300.0));
    CHECK(d->text(1, 0) == "Lamp");
}

TEST_CASE("values are read as their field wants") {
    const CardField date{.name = "d", .type = "date"};
    CHECK(date.read("5.1.2026") == CardValue(dates::Date{2026, 1, 5}));
    CHECK_THROWS_AS((void)date.read("soon"), Misfit);
    const CardField number{.name = "n", .type = "number"};
    CHECK(number.read("12.5") == CardValue(12.5));
    CHECK(number.read("") == CardValue());
    CHECK_THROWS_AS((void)number.read("many"), Misfit);
    CHECK(clean_field_name("a[1]") != "a[1]");
}

TEST_CASE("a report has groups and totals") {
    const auto d = things();
    const auto lines = d->report({"All", {"Thing", "Cost"}, "Ok", {{"Cost", "sum"}}, true});
    REQUIRE(!lines.empty());
    CHECK(lines.front().texts == Texts{"All"});
    CHECK(lines.back().kind == Cards::Line::total);
    CHECK(lines.back().texts[1].starts_with("702"));
}

TEST_CASE("dBase files are read") {
    const auto word = [](unsigned value, int bytes) {
        Bytes out;
        for (int i = 0; i < bytes; ++i) {
            out += static_cast<char>(value >> (8 * i) & 0xFF);
        }
        return out;
    };
    const auto padded = [](Bytes text, size_t size) { return text += Bytes(size - text.size(), '\0'); };
    const auto field = [&](const char* name, char type, int width, int digits) {
        return padded(
            padded(name, 11) + type + word(0, 4) + static_cast<char>(width) + static_cast<char>(digits), 32);
    };
    const Bytes data =
        padded(Bytes("\x03\x7e\x0c\x19") + word(2, 4) + word(32 + 64 + 1, 2) + word(17, 2), 32) +
        field("NAME", 'C', 10, 0) + field("SUM", 'N', 6, 2) + "\r" + " Ann       " + " 10.50" +
        "*Gone      " + "  1.00" + "\x1a";
    Cards d;
    d.load(data, ".dbf");
    REQUIRE(d.records.size() == 1);
    CHECK(*d.records.begin()->second == Cards::Values{std::string("Ann"), 10.5});
    CHECK_THROWS_AS((void)read_dbf(data.substr(0, 40)), FormatError);
}

TEST_CASE("a damaged database is refused") {
    for (const Bytes& data : {Bytes("PK\3\4 broken"), Bytes("text"), Bytes(100, '\0'),
                              Bytes("{\"format\": \"dornix-database\", \"fields\": 1}")}) {
        CHECK_THROWS_AS(Cards().load(data, ".dxdb"), FormatError);
    }
}
