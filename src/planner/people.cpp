#include "people.h"

#include <algorithm>
#include <set>

#include "agenda.h"
#include "str.h"

namespace dornix {
namespace {

using vobject::Component;
using vobject::Line;
using vobject::Node;

constexpr const char* kKinds[] = {"cell", "work", "home", "fax", "pager", "main"};

std::string joined(std::initializer_list<std::string> parts, std::string_view between = " ") {
    std::vector<std::string> out;
    std::copy_if(parts.begin(), parts.end(), std::back_inserter(out),
                 [](const std::string& s) { return !s.empty(); });
    return str::join(out, between);
}

std::string kind_of(const Line& line) {
    const auto* types = line.param("TYPE");
    for (const char* kind : kKinds) {
        if (types != nullptr && std::any_of(types->begin(), types->end(),
                                            [&](const std::string& t) { return str::lower(t) == kind; })) {
            return kind;
        }
    }
    return "";
}

std::vector<std::string> split_into(const std::string& value, size_t count) {
    std::vector<std::string> out = vobject::split(value, ';');
    out.resize(count);
    return out;
}

// "John Smith" or a longer name; drops the full name if it says nothing new.
void sort_out_name(Person& p) {
    if (p.last.empty() && p.first.empty() && !p.name.empty()) {
        const std::vector<std::string> parts = str::words(p.name);
        if (parts.size() == 2) {
            p.first = parts[0];
            p.last = parts[1];
        } else if (p.name != p.org) {
            p.first = p.name;
        }
    }
    if (p.name == joined({p.first, p.middle, p.last}) || p.name == p.org) {
        p.name.clear();
    }
}

Person read_person(const Component& card) {
    Person p;
    for (const Node& node : card.content) {
        const Line* line = node.line();
        if (line == nullptr) {
            p.extra.push_back(node);
            continue;
        }
        const std::string& name = line->name;
        const std::string& value = line->value;
        const std::string plain = vobject::unescape(value);
        if (name == "N") {
            std::vector<std::string> parts = split_into(value, 5);
            for (std::string& part : parts) {
                part = str::trim(str::replace(part, "\n", " "));
            }
            p.last = parts[0];
            p.first = parts[1];
            p.middle = parts[2];
            p.prefix = parts[3];
            p.suffix = parts[4];
        } else if (name == "FN") {
            p.name = str::trim(plain);
        } else if (name == "ORG") {
            std::vector<std::string> parts = vobject::split(value, ';');
            std::erase(parts, "");
            p.org = str::join(parts, ", ");
        } else if (name == "TITLE") {
            p.job = plain;
        } else if (name == "TEL") {
            p.phones.push_back({kind_of(*line), plain.starts_with("tel:") ? plain.substr(4) : plain});
        } else if (name == "EMAIL") {
            p.emails.push_back({kind_of(*line), plain});
        } else if (name == "ADR") {
            const std::vector<std::string> a = split_into(value, 7);
            const Person::Another found{kind_of(*line),
                                        {joined({a[0], a[2], a[1]}, "\n"), a[3], a[4], a[5], a[6]}};
            if (p.address.empty()) {
                p.address = found.address;
            } else {
                p.more_addresses.push_back(found);
            }
        } else if (name == "URL") {
            p.url = p.url.empty() ? plain : p.url;
        } else if (name == "BDAY") {
            const std::string digits = only_digits(value.substr(0, value.find('T')));
            const bool no_year = value.starts_with("--");
            const auto when = When::parse(no_year ? "2000" + digits : digits);
            p.birthday = when ? std::optional(when->date) : std::nullopt;
            p.no_year = no_year || line->param("X-APPLE-OMIT-YEAR") != nullptr;
            if (!when) {
                p.extra.push_back(node);
            }
        } else if (name == "NOTE") {
            p.notes = plain;
        } else if (name == "CATEGORIES") {
            p.group = str::join(vobject::split(value, ','), ", ");
        } else if (name == "UID") {
            p.uid = value;
        } else if (name != "VERSION" && name != "PRODID" && name != "REV") {
            p.extra.push_back(node);
        }
    }
    sort_out_name(p);
    return p;
}

Component write_person(const Person& p) {
    using vobject::escape;
    Component out{"VCARD",
                  {Line{"VERSION", "3.0"}, Line{"UID", p.uid},
                   Line{"FN", escape(p.full().empty() ? p.shown() : p.full())}}};
    const auto all = [](std::initializer_list<std::string> parts) {
        std::vector<std::string> escaped;
        for (const std::string& part : parts) {
            escaped.push_back(escape(part));
        }
        return str::join(escaped, ";");
    };
    const auto put = [&](const char* name, const std::string& value, const std::string& kind = {}) {
        if (!value.empty()) {
            Line line{name, value};
            if (!kind.empty()) {
                line.params = {{"TYPE", {str::upper(kind)}}};
            }
            out.content.emplace_back(std::move(line));
        }
    };
    put("N", all({p.last, p.first, p.middle, p.prefix, p.suffix}));
    put("ORG", escape(p.org));
    put("TITLE", escape(p.job));
    put("URL", escape(p.url));
    put("NOTE", escape(p.notes));
    for (const auto& [kind, value] : p.phones) {
        put("TEL", escape(value), kind);
    }
    for (const auto& [kind, value] : p.emails) {
        put("EMAIL", escape(value), kind);
    }
    std::vector<Person::Another> addresses = p.more_addresses;
    if (!p.address.empty()) {
        addresses.insert(addresses.begin(), {"", p.address});
    }
    for (const auto& [kind, a] : addresses) {
        put("ADR", ";;" + all({a.street, a.city, a.region, a.code, a.country}), kind);
    }
    if (p.birthday) {
        put("BDAY", p.no_year ? str::format("--%02d%02d", p.birthday->month, p.birthday->day)
                              : dates::iso(*p.birthday));
    }
    std::vector<std::string> groups;
    for (const std::string& group : p.groups()) {
        groups.push_back(escape(group));
    }
    put("CATEGORIES", str::join(groups, ","));
    out.content.insert(out.content.end(), p.extra.begin(), p.extra.end());
    return out;
}

struct CardFile {
    std::vector<Person> people;
    std::vector<Node> extra;
};

CardFile read_cards(ByteView data) {
    CardFile out;
    for (Node& node : vobject::read(data)) {
        if (const Component* card = node.component("VCARD")) {
            out.people.push_back(read_person(*card));
        } else {
            out.extra.push_back(std::move(node));
        }
    }
    if (out.people.empty() && !str::is_blank(data)) {
        throw FormatError("BEGIN:VCARD?");
    }
    return out;
}

// ================================================================ tables
// Headings in tables of other programs
constexpr struct {
    const char* field;
    const char* heads;
} kHeads[] = {
    {"first", "first name|given name|имя|prénom|prenom"},
    {"last", "last name|family name|surname|фамилия|nom de famille|nom"},
    {"middle", "middle name|additional name|отчество|deuxième prénom"},
    {"name", "name|full name|display name|фио|полное имя|имя и фамилия|контакт|nom complet"},
    {"org",
     "organization|organisation|company|organization name|organization 1 - "
     "name|организация|компания|фирма|société"},
    {"job", "title|job title|position|organization title|organization 1 - title|должность|fonction|poste"},
    {"phone",
     "phone|mobile|phone 1|phone 2|mobile phone|home phone|business phone|telephone|phone 1 - value|phone 2 "
     "- value|"
     "phone 3 - value|телефон|телефон 2|мобильный|мобильный телефон|рабочий телефон|домашний "
     "телефон|téléphone|téléphone 2|portable"},
    {"email",
     "email|email 2|e-mail|e-mail 2|mail|e-mail address|e-mail 1 - value|e-mail 2 - value|email "
     "address|почта|"
     "эл. почта|эл. почта 2|электронная почта|courriel|courriel 2"},
    {"street",
     "street|address|home street|business street|address 1 - street|address 1 - "
     "formatted|улица|адрес|rue|adresse"},
    {"city", "city|home city|business city|address 1 - city|город|ville"},
    {"region", "region|state|home state|address 1 - region|область|регион|région"},
    {"code",
     "postal code|zip|zip code|home postal code|address 1 - postal code|индекс|почтовый индекс|code postal"},
    {"country", "country|home country|home country/region|address 1 - country|страна|pays"},
    {"url", "website|web page|url|site|website 1 - value|сайт|site web"},
    {"birthday", "birthday|date of birth|день рождения|дата рождения|anniversaire|date de naissance"},
    {"group", "group|category|categories|labels|группа|категория|groupe|catégorie"},
    {"notes", "notes|note|comment|заметки|примечание|комментарий|remarques"},
};

std::string field_of_head(const std::string& head) {
    const std::string name = str::lower(str::trim(head));
    for (const auto& [field, heads] : kHeads) {
        for (const std::string& known : str::split(heads, '|')) {
            if (known == name) {
                return field;
            }
        }
    }
    return "";
}

}  // namespace

// ================================================================ a person
std::vector<std::string> Person::Address::lines() const {
    std::string line = joined({code, city});
    if (!region.empty() && region != city) {
        line = joined({line, region}, ", ");
    }
    std::vector<std::string> out = str::split(street, '\n');
    out.push_back(line);
    out.push_back(country);
    std::erase(out, "");
    return out;
}

std::string Person::shown() const {
    const std::string parts = joined({last, first, middle});
    return !parts.empty()    ? parts
           : !name.empty()   ? name
           : !org.empty()    ? org
           : !emails.empty() ? emails[0].value
           : !phones.empty() ? phones[0].value
                             : _s("Without a name");
}

std::string Person::full() const {
    if (!name.empty()) {
        return name;
    }
    const std::string parts = joined({prefix, first, middle, last});
    return parts.empty() ? org : parts;
}

std::string Person::birthday_text() const {
    if (!birthday) {
        return "";
    }
    const std::string text = dates::show(*birthday);  // the year is the last
    return no_year ? text.substr(0, text.size() - 5) : text;
}

std::vector<std::string> Person::groups() const {
    std::vector<std::string> out;
    for (const std::string& part : str::split(group, ',')) {
        if (std::string name = str::trim(part); !name.empty()) {
            out.push_back(std::move(name));
        }
    }
    return out;
}

std::string Person::search_text() const {
    std::vector<std::string> out{shown(), full(), org, job, group, notes, str::join(address.lines(), " ")};
    for (const Contact& phone : phones) {
        out.push_back(phone.value);
        out.push_back(only_digits(phone.value));
    }
    for (const Contact& email : emails) {
        out.push_back(email.value);
    }
    return str::lower(str::join(out, "\n"));
}

std::vector<std::pair<std::string, std::string>> Person::fields() const {
    const auto nth = [](const std::vector<Contact>& all, size_t i) {
        return i < all.size() ? all[i].value : "";
    };
    return {{_s("Name"), full()},
            {_s("First name"), first},
            {_s("Middle name"), middle},
            {_s("Last name"), last},
            {_s("Organization"), org},
            {_s("Position"), job},
            {_s("Phone"), nth(phones, 0)},
            {_s("Phone 2"), nth(phones, 1)},
            {_s("Email"), nth(emails, 0)},
            {_s("Email 2"), nth(emails, 1)},
            {_s("Street"), str::replace(address.street, "\n", ", ")},
            {_s("City"), address.city},
            {_s("Region"), address.region},
            {_s("Postal code"), address.code},
            {_s("Country"), address.country},
            {_s("Website"), url},
            {_s("Birthday"), birthday_text()},
            {_s("Group"), group},
            {_s("Notes"), notes}};
}

// ================================================================ people
std::string only_digits(const std::string& phone) {
    std::string out;
    std::copy_if(phone.begin(), phone.end(), std::back_inserter(out),
                 [](char c) { return c >= '0' && c <= '9'; });
    return out;
}

std::vector<std::pair<std::string, std::string>> phone_kinds() {
    return {{"cell", _s("mobile")},
            {"work", _s("work")},
            {"home", _s("home")},
            {"fax", _s("fax")},
            {"", _s("other")}};
}

std::vector<Person> read_people(ByteView data) {
    return read_cards(data).people;
}

std::vector<Person> people_of_table(const std::vector<std::vector<std::string>>& rows) {
    std::vector<Person> out;
    if (rows.empty()) {
        return out;
    }
    std::vector<std::string> heads;
    for (const std::string& head : rows[0]) {
        heads.push_back(field_of_head(head));
    }
    for (size_t r = 1; r < rows.size(); ++r) {
        std::map<std::string, std::string> found;
        Person p;
        for (size_t i = 0; i < std::min(heads.size(), rows[r].size()); ++i) {
            const std::string cell = str::trim(rows[r][i]);
            if (heads[i].empty() || cell.empty()) {
                continue;
            }
            if (heads[i] == "phone" || heads[i] == "email") {
                for (const std::string& part : str::split(cell, ":::")) {  // Google puts several into one
                    (heads[i] == "phone" ? p.phones : p.emails).push_back({"", str::trim(part)});
                }
            } else {
                found.try_emplace(heads[i], cell);
            }
        }
        if (found.empty() && p.phones.empty() && p.emails.empty()) {
            continue;
        }
        p.first = found["first"];
        p.last = found["last"];
        p.middle = found["middle"];
        p.name = found["name"];
        p.org = found["org"];
        p.job = found["job"];
        p.address = {found["street"], found["city"], found["region"], found["code"], found["country"]};
        p.url = found["url"];
        p.group = found["group"];
        p.notes = found["notes"];
        p.birthday = dates::parse_date(found["birthday"]);
        sort_out_name(p);
        out.push_back(std::move(p));
    }
    return out;
}

Person join_people(const Person& a, const Person& b) {
    Person out = a;
    for (std::string Person::* field :
         {&Person::last, &Person::first, &Person::middle, &Person::prefix, &Person::suffix, &Person::name,
          &Person::org, &Person::job, &Person::url, &Person::group}) {
        if ((out.*field).empty()) {
            out.*field = b.*field;
        }
    }
    if (!out.birthday) {
        out.birthday = b.birthday;
        out.no_year = b.no_year;
    }
    const auto add = [](std::vector<Person::Contact>& to, const std::vector<Person::Contact>& from,
                        auto key) {
        std::set<std::string> have;
        for (const Person::Contact& c : to) {
            have.insert(key(c.value));
        }
        std::copy_if(from.begin(), from.end(), std::back_inserter(to),
                     [&](const Person::Contact& c) { return !have.contains(key(c.value)); });
    };
    add(out.phones, b.phones, [](const std::string& v) {
        const std::string digits = only_digits(v);
        return digits.substr(digits.size() - std::min<size_t>(10, digits.size()));
    });
    add(out.emails, b.emails, [](const std::string& v) { return str::lower(v); });
    if (b.notes != a.notes) {
        out.notes = joined({a.notes, b.notes}, "\n");
    }
    if (out.address.empty()) {
        out.address = b.address;
    } else if (!b.address.empty() && b.address != out.address) {
        out.more_addresses.push_back({"", b.address});
    }
    out.more_addresses.insert(out.more_addresses.end(), b.more_addresses.begin(), b.more_addresses.end());
    out.extra.insert(out.extra.end(), b.extra.begin(), b.extra.end());
    return out;
}

std::string envelope_labels(const std::vector<PersonPtr>& people, int columns, int width, int height) {
    std::string out;
    const auto step = static_cast<size_t>(columns);
    const auto rows = static_cast<size_t>(height);
    for (size_t i = 0; i < people.size(); i += step) {
        std::vector<std::string> lines(rows);
        for (size_t k = i; k < std::min(i + step, people.size()); ++k) {
            std::vector<std::string> label = str::wrap(people[k]->full(), width - 2);
            for (const std::string& line : people[k]->address.lines()) {
                const std::vector<std::string> wrapped = str::wrap(line, width - 2);
                label.insert(label.end(), wrapped.begin(), wrapped.end());
            }
            label.resize(rows);
            for (size_t r = 0; r < rows; ++r) {
                lines[r] += str::pad(label[r], width);
            }
        }
        for (const std::string& line : lines) {
            out += str::trim_end(line) + "\n";
        }
    }
    return out;
}

// ================================================================ the document
void Book::load(ByteView data, const std::string& /*ext*/) {
    CardFile found = read_cards(data);
    people.clear();
    for (Person& p : found.people) {
        if (p.uid.empty()) {
            p.uid = new_uid();
        }
        people.emplace_hint(people.end(), static_cast<int>(people.size()) + 1,
                            std::make_shared<const Person>(std::move(p)));
    }
    extra_ = std::move(found.extra);
    last_ = static_cast<int>(people.size());
    sorted_.reset();
}

Bytes Book::dump(const std::string& /*ext*/) {
    std::vector<Component> out;
    for (const auto& [number, person] : people) {
        out.push_back(write_person(*person));
    }
    for (const Node& node : extra_) {
        if (const Component* component = node.component()) {
            out.push_back(*component);
        }
    }
    return vobject::write(out);
}

int Book::add(Person person) {
    if (person.uid.empty()) {
        person.uid = new_uid();
    }
    set(++last_, std::move(person));
    return last_;
}

const std::vector<Book::Entry>& Book::sorted() const {
    if (!sorted_) {
        std::vector<std::pair<std::string, Entry>> all;
        for (const auto& [number, person] : people) {
            all.push_back({str::replace(str::lower(person->shown()), "ё", "е"),
                           {number, person, person->search_text()}});
        }
        std::stable_sort(all.begin(), all.end(),
                         [](const auto& a, const auto& b) { return a.first < b.first; });
        std::vector<Entry>& out = sorted_.emplace();
        for (auto& [key, entry] : all) {
            out.push_back(std::move(entry));
        }
    }
    return *sorted_;
}

}  // namespace dornix
