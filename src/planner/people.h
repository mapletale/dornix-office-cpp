// The address book: reading and writing vCard, people from tables, labels.
#pragma once

#include <array>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "dates.h"
#include "file_doc.h"
#include "vobject.h"

namespace dornix {

struct Person {
    struct Contact {       // a phone or an address of mail
        std::string kind;  // cell, work, home, fax, pager, main or nothing
        std::string value;
        bool operator==(const Contact&) const = default;
    };
    struct Address {
        std::string street, city, region, code, country;
        bool operator==(const Address&) const = default;
        bool empty() const { return *this == Address(); }
        std::vector<std::string> lines() const;
    };
    struct Another {
        std::string kind;
        Address address;
        bool operator==(const Another&) const = default;
    };
    std::string uid = {};
    std::string last = {}, first = {}, middle = {}, prefix = {}, suffix = {};
    std::string name = {};  // if it is not made of the parts
    std::string org = {}, job = {};
    std::vector<Contact> phones = {}, emails = {};
    Address address = {};
    std::vector<Another> more_addresses = {};
    std::string url = {};
    std::optional<dates::Date> birthday = {};
    bool no_year = false;  // of the birthday
    std::string group = {}, notes = {};
    std::vector<vobject::Node> extra = {};  // what we do not know

    std::string shown() const;  // in the list: the last name first
    std::string full() const;   // on an envelope
    std::string birthday_text() const;
    std::vector<std::string> groups() const;
    std::string search_text() const;  // in small letters
    // For letters, tables and CSV: names of fields and their texts
    std::vector<std::pair<std::string, std::string>> fields() const;
};
using PersonPtr = std::shared_ptr<const Person>;

std::string only_digits(const std::string& phone);
// Names of kinds of phones; the empty kind is "other".
std::vector<std::pair<std::string, std::string>> phone_kinds();
// Nothing if the headings say nothing.
std::vector<Person> people_of_table(const std::vector<std::vector<std::string>>& rows);
std::vector<Person> read_people(ByteView data);  // vCard; throws FormatError
// One person out of two records: what is missing in the first is taken from the second.
Person join_people(const Person& a, const Person& b);
// Addresses side by side, for sticky labels. The size is in letters and lines.
std::string envelope_labels(const std::vector<PersonPtr>& people, int columns, int width, int height);

class Book final : public FileDoc {
  public:
    std::map<int, PersonPtr> people;

    std::string usual_ext() const override { return ".vcf"; }
    void load(ByteView data, const std::string& ext) override;
    Bytes dump(const std::string& ext) override;
    bool is_empty() const override { return people.empty(); }
    void changed() override { sorted_.reset(); }

    int add(Person person);  // inside of an Edit
    void set(int number, Person person) {
        put(people, number, std::make_shared<const Person>(std::move(person)));
    }
    void erase(int number) { put(people, number, std::nullopt); }

    struct Entry {
        int number;
        PersonPtr person;
        std::string search;
    };
    const std::vector<Entry>& sorted() const;

  private:
    std::vector<vobject::Node> extra_;
    int last_ = 0;
    mutable std::optional<std::vector<Entry>> sorted_;
};

}  // namespace dornix
