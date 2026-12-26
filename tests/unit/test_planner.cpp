#include <doctest/doctest.h>

#include <algorithm>

#include "agenda.h"
#include "helpers.h"
#include "people.h"
#include "str.h"

using namespace dornix;
using dates::Date;
using dates::Time;

namespace {

Item event(const char* title, When start, When end) {
    Item item;
    item.title = title;
    item.start = start;
    item.end = end;
    return item;
}

size_t longest_line(const Bytes& data) {
    size_t longest = 0;
    for (const std::string& line : str::split(data, "\r\n")) {
        longest = std::max(longest, line.size());
    }
    return longest;
}

}  // namespace

TEST_CASE("a calendar is written and read") {
    Agenda a;
    const When start{{2026, 1, 31}, Time{10, 0, 0}};
    {
        const Agenda::Edit edit(a);
        Item bill = event("Pay; the, bill\\", start, start + 3600);
        bill.rule = "FREQ=MONTHLY";
        bill.alarm = 15;
        bill.place = "Дом";
        a.add(bill);
        a.add(event("Trip", When{{2026, 3, 1}}, When{{2026, 3, 4}}));
        a.add(event(str::repeat("Ж", 200).c_str(), When{{2026, 4, 1}}, When{{2026, 4, 2}}));
    }
    const Bytes data = a.dump(".ics");
    CHECK(longest_line(data) <= 75);
    Agenda b;
    b.load(data, ".ics");
    REQUIRE(b.items.size() == 3);
    const Item& one = *b.items.at(1);
    CHECK(one.title == "Pay; the, bill\\");
    CHECK(one.place == "Дом");
    CHECK(one.start == start);
    CHECK(one.alarm == 15);
    std::vector<Date> paid;
    int trip = 0;
    for (const auto& [day, entries] : b.between({2026, 1, 1}, {2026, 6, 1})) {
        for (const Agenda::Entry& e : entries) {
            if (e.item->title == "Trip") {
                ++trip;
            } else if (!e.item->rule.empty()) {
                paid.push_back(day);
            }
        }
    }
    CHECK(paid == std::vector<Date>{{2026, 1, 31}, {2026, 3, 31}, {2026, 5, 31}});
    CHECK(trip == 3);
}

TEST_CASE("time zones are taken from the file, and kept") {
    const Bytes data =
        "BEGIN:VCALENDAR\r\nBEGIN:VTIMEZONE\r\nTZID:Far\r\n"
        "BEGIN:STANDARD\r\nDTSTART:19701025T030000\r\nTZOFFSETTO:+0100\r\nRRULE:FREQ=YEARLY;BYMONTH=10;BYDAY="
        "-1SU\r\nEND:STANDARD\r\n"
        "BEGIN:DAYLIGHT\r\nDTSTART:19700329T020000\r\nTZOFFSETTO:+0200\r\nRRULE:FREQ=YEARLY;BYMONTH=3;BYDAY=-"
        "1SU\r\nEND:DAYLIGHT\r\n"
        "END:VTIMEZONE\r\n"
        "BEGIN:VEVENT\r\nUID:w\r\nDTSTART;TZID=Far:20261225T120000\r\nX-ODD;A=\"b;c\":keep "
        "me\r\nEND:VEVENT\r\n"
        "BEGIN:VEVENT\r\nUID:s\r\nDTSTART;TZID=Far:20260725T120000\r\nDURATION:PT1H30M\r\nEND:VEVENT\r\nEND:"
        "VCALENDAR\r\n";
    Agenda a;
    a.load(data, ".ics");
    REQUIRE(a.items.size() == 2);
    CHECK(dates::to_utc(a.items.at(1)->start->at()) == dates::DateTime{{2026, 12, 25}, {11, 0, 0}});
    CHECK(dates::to_utc(a.items.at(2)->start->at()) == dates::DateTime{{2026, 7, 25}, {10, 0, 0}});
    CHECK(a.items.at(2)->length() == 5400);
    const Bytes again = a.dump(".ics");
    CHECK(str::contains(again, "DTSTART;TZID=Far:20261225T120000\r\n"));
    CHECK(str::contains(again, "X-ODD;A=\"b;c\":keep me\r\n"));
    CHECK(str::contains(again, "BEGIN:VTIMEZONE\r\n"));
    CHECK_THROWS_AS(a.load("hello", ".ics"), FormatError);
}

TEST_CASE("tasks: open ones first, the overdue before the rest") {
    Agenda a;
    const auto task = [&](const char* title, std::optional<When> due, bool done, int priority) {
        Item item;
        item.task = true;
        item.title = title;
        item.start = due;
        item.done = done;
        item.priority = priority;
        a.add(item);
    };
    {
        const Agenda::Edit edit(a);
        task("done", When{{2020, 1, 1}}, true, 0);
        task("some day", std::nullopt, false, 0);
        task("important", std::nullopt, false, 1);
        task("late", When{{2021, 1, 1}}, false, 0);
    }
    Agenda b;
    b.load(a.dump(".ics"), ".ics");
    std::vector<std::string> titles;
    for (const auto& [number, item] : b.tasks()) {
        titles.push_back(item->title);
    }
    CHECK(titles == std::vector<std::string>{"late", "important", "some day", "done"});
}

TEST_CASE("an address book keeps what it does not know") {
    Book b;
    b.load(
        "BEGIN:VCARD\r\nVERSION:3.0\r\nN:Иванов;Иван;Петрович;;\r\nFN:Иван Иванов\r\nitem1.TEL;TYPE=CELL:+7 "
        "900 000-00-00\r\n"
        "EMAIL:i@example.com\r\nBDAY:1990-05-06\r\nX-ODD:keep me\r\nEND:VCARD\r\n",
        ".vcf");
    Book n;
    n.load(b.dump(".vcf"), ".vcf");
    REQUIRE(n.people.size() == 1);
    const Person& p = *n.people.begin()->second;
    CHECK(p.shown() == "Иванов Иван Петрович");
    CHECK(p.phones == std::vector<Person::Contact>{{"cell", "+7 900 000-00-00"}});
    CHECK(p.birthday == Date{1990, 5, 6});
    CHECK(str::contains(n.dump(".vcf"), "X-ODD:keep me"));
    CHECK_THROWS_AS(n.load("hello", ".vcf"), FormatError);
}

TEST_CASE("old address books: quoted-printable, no year in the birthday") {
    Book b;
    b.load(
        "BEGIN:VCARD\nVERSION:2.1\nN;CHARSET=UTF-8;ENCODING=QUOTED-PRINTABLE:=D0=9B=D0=B8;=D0=90=\n=D0=BD=D0="
        "BD=D0=B0;;;\nTEL;CELL;PREF:123\n"
        "BDAY:--0229\nEND:VCARD\n",
        ".vcf");
    const Person& p = *b.people.at(1);
    CHECK(p.last == "Ли");
    CHECK(p.first == "Анна");
    CHECK(p.phones[0].kind == "cell");
    CHECK(p.no_year);
    CHECK(str::contains(b.dump(".vcf"), "BDAY:--0229\r\n"));
}

TEST_CASE("people from a table, one from two records, labels") {
    const auto people = people_of_table({{"Name", "Phone", "Email", "Odd"},
                                         {"Ann Lee", "123 ::: 45", "a@example.com", "x"},
                                         {"", "", "", "y"}});
    REQUIRE(people.size() == 1);
    CHECK(people[0].last == "Lee");
    CHECK(people[0].phones.size() == 2);
    CHECK(people_of_table({{"Odd"}, {"x"}}).empty());
    Person other;
    other.last = "Lee";
    other.phones = {{"", "1-2-3"}, {"work", "77"}};
    other.address = {"Main st. 5", "York", "", "10", ""};
    const Person both = join_people(people[0], other);
    CHECK(both.phones.size() == 3);
    CHECK(both.address.lines() == std::vector<std::string>{"Main st. 5", "10 York"});
    const auto shared = std::make_shared<const Person>(both);
    CHECK(envelope_labels({shared, shared, shared}, 2, 14, 4) ==
          "Ann Lee       Ann Lee\nMain st. 5    Main st. 5\n10 York       10 York\n\nAnn Lee\nMain st. 5\n10 "
          "York\n\n");
}
