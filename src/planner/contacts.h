// Contacts: the address book.
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "agenda.h"
#include "people.h"
#include "personal.h"

namespace dornix {

class Contacts final : public PersonalApp {
  public:
    static constexpr About kAbout{&Options::contacts, "contacts.vcf", N_("My contacts")};

    explicit Contacts(Office& office);
    const char* name() const override { return "contacts"; }

  protected:
    std::string title() const override { return _s("Contacts"); }
    DocPtr make_doc() const override { return std::make_shared<Book>(); }
    FileKinds kinds() const override { return {{".vcf", "vCard"}}; }
    std::vector<MenuRows> menus() const override;
    TextView menu_letters() const override { return U" festvwh"; }
    std::vector<FunctionKey> function_keys() const override;
    std::optional<Screen::Place> draw_body(const Ui::Box& box) override;
    Text status_left(int width) const override;
    bool on_key(const Event& event) override;
    void on_mouse(const Mouse& mouse) override;
    std::string as_text() override;
    void doc_changed() override;

  private:
    Book& book() const { return static_cast<Book&>(doc()); }
    std::vector<Book::Entry> rows() const;  // what the search and the group leave
    std::optional<Book::Entry> current() const;
    std::vector<std::pair<std::string, std::string>> card(const Person& person) const;
    void draw_card(const Person& person, const Ui::Box& box);
    void move(Index step);

    void add_commands();
    std::optional<Person> form(const std::string& title, const Person& person);
    std::vector<std::string> groups() const;
    void add_person(const Person& like);
    void edit();
    void erase();
    void choose_group();
    void copy_first(const std::vector<Person::Contact>& values);
    void show_birthdays();
    void import();
    void join_doubles();
    void export_table();
    void make_labels();
    void write_letter();
    std::vector<std::vector<std::string>> table() const;

    std::optional<int> chosen_;  // number of the record
    Text query_;                 // what is typed narrows the list
    std::optional<std::string> group_;
    Index top_ = 0;
    int page_ = 10;
    struct Zone {
        int line, number;
    };
    std::vector<Zone> zones_;
};

// Birthdays from the person's own address book, for the calendar. Numbers are below zero.
const Agenda::Numbered& birthdays(Office& office);

}  // namespace dornix
