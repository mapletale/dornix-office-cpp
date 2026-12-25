#include "cards.h"

#include <algorithm>
#include <cmath>
#include <set>

#include "engine.h"
#include "html_page.h"
#include "json.h"
#include "numfmt.h"
#include "paths.h"
#include "str.h"
#include "textutil.h"

namespace dornix {
namespace {

constexpr const char* kFormat = "dornix-database";

bool knows(const Names2& names, const std::string& id) {
    return std::any_of(names.begin(), names.end(), [&](const auto& name) { return name.first == id; });
}

// Calls change(name) for every [name] outside of quotes and puts the answer in its place.
std::string with_names(const std::string& formula, const std::function<std::string(const std::string&)>& change) {
    std::string out;
    bool quoted = false;
    for (size_t i = 0; i < formula.size(); ++i) {
        const size_t end = formula[i] == '[' && !quoted ? formula.find(']', i) : std::string::npos;
        if (end != std::string::npos) {
            out += change(formula.substr(i + 1, end - i - 1));
            i = end;
            continue;
        }
        quoted = quoted != (formula[i] == '"');
        out += formula[i];
    }
    return out;
}

// Names stand aside while the formula is translated: "_f0_" is the first of them.
struct Hidden {
    std::string formula;
    std::vector<std::string> names;
    std::string restore(std::string text) const {
        for (size_t i = 0; i < names.size(); ++i) {
            text = str::replace(text, "_f" + std::to_string(i) + "_", "[" + names[i] + "]");
        }
        return text;
    }
};
Hidden hide_names(const std::string& formula, const std::function<std::string(const std::string&)>& check) {
    Hidden out;
    out.formula = with_names(formula, [&](const std::string& name) {
        out.names.push_back(check(name));
        return "_f" + std::to_string(out.names.size() - 1) + "_";
    });
    return out;
}

const Names& local_names() {
    return local_function_names(language());
}

bool has_comma() {
    return numfmt::decimal_mark() == ',';
}

}  // namespace

// ================================================================ fields
Names2 field_types() {
    return {{"text", _s("text")}, {"memo", _s("long text")},   {"number", _s("number")},         {"money", _s("money")},
            {"date", _s("date")}, {"bool", _s("yes or no")}, {"choice", _s("one of a list")}, {"formula", _s("calculated")}};
}

Names2 card_operations() {
    return {{"has", _s("contains")}, {"=", "="},   {"<>", "≠"}, {"<", "<"}, {"<=", "≤"}, {">", ">"}, {">=", "≥"},
            {"empty", _s("is empty")}, {"full", _s("is not empty")}};
}

Names2 card_totals() {
    return {{"", _s("no")},          {"sum", _s("sum")},      {"avg", _s("average")},
            {"count", _s("how many")}, {"min", _s("smallest")}, {"max", _s("largest")}};
}

bool is_yes(const std::string& text) {
    static const std::set<std::string> words{"1", "yes", "y", "true", "x", "+", "да", "д", "истина", "oui", "o", "vrai", "✓", "v"};
    const std::string word = str::lower(str::trim(text));
    return words.contains(word) || word == str::lower(_s("yes"));
}

std::string clean_field_name(const std::string& text) {
    std::string out;
    for (const char ch : text) {
        const bool bad = std::string_view("[]{}\n\r\t").find(ch) != std::string_view::npos;
        if (!bad || !out.ends_with(' ')) {
            out += bad ? ' ' : ch;
        }
    }
    return str::trim(str::part(str::trim(out), 0, 60));
}

std::string CardField::number_format() const {
    if (type == "money") {
        return numfmt::currency_code("", digits.value_or(2));
    }
    return digits ? "#,##0" + (*digits > 0 ? "." + std::string(static_cast<size_t>(*digits), '0') : "") : "";
}

std::string CardField::show(const CardValue& v) const {
    if (const auto* error = v.error()) {
        return code(*error);
    }
    if (const auto* yes = v.boolean()) {
        return *yes ? _s("yes") : "";
    }
    if (const auto* day = v.date()) {
        return dates::show(*day);
    }
    if (const auto* number = v.number()) {
        return numfmt::show(*number, number_format()).text;
    }
    return v.text() != nullptr ? *v.text() : "";
}

std::string CardField::edit_text(const CardValue& v) const {
    return v.number() != nullptr ? numfmt::precise(*v.number()) : show(v);
}

CardValue CardField::read(const std::string& text) const {
    const std::string bare = str::trim(text);
    if (bare.empty()) {
        return {};
    }
    if (type == "number" || type == "money") {
        const Value v = numfmt::parse_input(bare).value;
        if (!v.is_number()) {
            throw Misfit(str::say("This is not a number: %s", bare));
        }
        return v.number();
    }
    if (type == "date") {
        const auto day = dates::parse_date(bare);
        if (!day) {
            throw Misfit(str::say("This is not a date: %s", bare));
        }
        return *day;
    }
    if (type == "bool") {
        return is_yes(bare);
    }
    return type == "memo" ? str::trim_end(text) : bare;
}

CardValue convert(const CardField& from, const CardField& to, const CardValue& v) {
    if (v.empty() || from.is_formula() || to.is_formula()) {
        return {};
    }
    if (to.type == "text" || to.type == "memo" || to.type == "choice") {
        const std::string text = from.edit_text(v);
        return text.empty() ? CardValue() : CardValue(text);
    }
    if (to.type == "bool") {
        return v.boolean() != nullptr ? v : CardValue(is_yes(from.edit_text(v)));
    }
    if ((to.type == "number" || to.type == "money") && v.number() != nullptr) {
        return v;
    }
    try {
        return to.read(from.edit_text(v));
    } catch (const Misfit&) {
        return {};
    }
}

// ================================================================ files
struct Cards::Calculator {  // a hidden workbook, a record is a row in it
    std::vector<CardField> fields;
    Workbook book;
    std::unordered_map<int, Record> taken;
};

Cards::Cards() : fields{{.name = _s("Name")}} {}
Cards::~Cards() = default;

void Cards::load(ByteView data, const std::string& ext) {
    if (ext == ".dbf") {
        DbfTable table = read_dbf(data);
        take_rows(table.names, std::move(table.rows), table.types);
    } else if (ext == ".dxdb" || ext == ".json" || ext.empty()) {
        load_json(data);
    } else {
        load_table(data, ext);
    }
}

namespace {

std::string text_of(const Json* json) {
    return json != nullptr && json->string() != nullptr ? narrow(*json->string()) : "";
}

bool flag_of(const Json* json) {
    return json != nullptr && json->boolean() != nullptr && *json->boolean();
}

const Json::Array& list_of(const Json* json) {
    static const Json::Array none;
    return json != nullptr && json->array() != nullptr ? *json->array() : none;
}

CardField field_of(const Json& json) {
    CardField out;
    const Json* name = json.find(U"name");
    if (name == nullptr || name->string() == nullptr) {
        throw Json::Error("name");
    }
    out.name = narrow(*name->string());
    if (json.find(U"type") != nullptr) {
        out.type = text_of(json.find(U"type"));
    }
    if (!knows(field_types(), out.type)) {
        throw Json::Error("type");
    }
    for (const Json& choice : list_of(json.find(U"choices"))) {
        out.choices.push_back(text_of(&choice));
    }
    out.formula = text_of(json.find(U"formula"));
    if (const Json* digits = json.find(U"digits"); digits != nullptr && digits->integer()) {
        out.digits = static_cast<int>(std::clamp<int64_t>(*digits->integer(), 0, 10));
    }
    if (const Json* width = json.find(U"width"); width != nullptr && width->integer()) {
        out.width = static_cast<int>(std::clamp<int64_t>(*width->integer(), 0, 200));
    }
    out.hidden = flag_of(json.find(U"hidden"));
    out.usual = text_of(json.find(U"default"));
    return out;
}

Json json_of(const CardField& f) {
    Json::Object out{{U"name", wide(f.name)}, {U"type", wide(f.type)}};
    if (!f.choices.empty()) {
        Json::Array choices;
        for (const std::string& choice : f.choices) {
            choices.emplace_back(wide(choice));
        }
        out.emplace_back(U"choices", std::move(choices));
    }
    if (!f.formula.empty()) {
        out.emplace_back(U"formula", wide(f.formula));
    }
    if (f.digits) {
        out.emplace_back(U"digits", *f.digits);
    }
    if (f.width != 0) {
        out.emplace_back(U"width", f.width);
    }
    if (f.hidden) {
        out.emplace_back(U"hidden", true);
    }
    if (!f.usual.empty()) {
        out.emplace_back(U"default", wide(f.usual));
    }
    return out;
}

CardValue value_of(const CardField& f, const Json& json) {
    if (f.is_formula()) {
        return {};
    }
    if (f.type == "number" || f.type == "money") {
        const auto number = json.number();
        return number ? CardValue(*number) : CardValue();
    }
    if (f.type == "bool") {
        return json.boolean() != nullptr ? CardValue(*json.boolean()) : CardValue();
    }
    if (json.string() == nullptr) {
        const auto number = json.number();  // written by hand
        return number && f.type != "date" ? CardValue(numfmt::precise(*number)) : CardValue();
    }
    const std::string text = narrow(*json.string());
    if (f.type != "date") {
        return text.empty() ? CardValue() : CardValue(text);
    }
    const auto parts = str::split(text, '-');
    dates::Date day{0, 0, 0};
    if (parts.size() == 3) {
        day = {static_cast<int>(str::to_int(parts[0])), static_cast<int>(str::to_int(parts[1])), static_cast<int>(str::to_int(parts[2]))};
    }
    return dates::is_valid(day) ? CardValue(day) : CardValue();
}

Json json_of(const CardValue& v) {
    return v.number() != nullptr    ? Json(*v.number())
           : v.boolean() != nullptr ? Json(*v.boolean())
           : v.date() != nullptr    ? Json(wide(dates::iso(*v.date())))
           : v.text() != nullptr    ? Json(wide(*v.text()))
                                    : Json();
}

std::vector<CardTest> tests_of(const Json* json, const std::set<std::string>& names) {
    std::vector<CardTest> out;
    for (const Json& test : list_of(json)) {
        const Json::Array& parts = list_of(&test);
        if (parts.size() == 3 && names.contains(text_of(&parts[0])) && knows(card_operations(), text_of(&parts[1]))) {
            out.push_back({text_of(&parts[0]), text_of(&parts[1]), text_of(&parts[2])});
        }
    }
    return out;
}

std::vector<CardOrder> order_of(const Json* json, const std::set<std::string>& names) {
    std::vector<CardOrder> out;
    for (const Json& order : list_of(json)) {
        const Json::Array& parts = list_of(&order);
        if (parts.size() == 2 && names.contains(text_of(&parts[0]))) {
            out.push_back({text_of(&parts[0]), flag_of(&parts[1])});
        }
    }
    return out;
}

Json json_of(const std::vector<CardTest>& tests) {
    Json::Array out;
    for (const CardTest& test : tests) {
        out.push_back(Json::Array{wide(test.field), wide(test.operation), wide(test.text)});
    }
    return out;
}

Json json_of(const std::vector<CardOrder>& all) {
    Json::Array out;
    for (const CardOrder& order : all) {
        out.push_back(Json::Array{wide(order.field), order.descending});
    }
    return out;
}

CardReport report_of(const Json& json) {
    CardReport out;
    out.title = text_of(json.find(U"title"));
    for (const Json& field : list_of(json.find(U"fields"))) {
        out.fields.push_back(text_of(&field));
    }
    out.group = text_of(json.find(U"group"));
    if (const Json* details = json.find(U"details")) {
        out.details = flag_of(details);
    }
    if (const Json* totals = json.find(U"totals"); totals != nullptr && totals->object() != nullptr) {
        for (const auto& [name, how] : *totals->object()) {
            if (knows(card_totals(), text_of(&how))) {
                out.totals[narrow(name)] = text_of(&how);
            }
        }
    }
    return out;
}

Json json_of(const CardReport& report) {
    Json::Array fields;
    for (const std::string& field : report.fields) {
        fields.emplace_back(wide(field));
    }
    Json::Object totals;
    for (const auto& [name, how] : report.totals) {
        totals.emplace_back(wide(name), wide(how));
    }
    return Json::Object{{U"title", wide(report.title)},
                        {U"group", wide(report.group)},
                        {U"details", report.details},
                        {U"fields", std::move(fields)},
                        {U"totals", std::move(totals)}};
}

}  // namespace

void Cards::load_json(ByteView data) {
    Json top;
    std::vector<CardField> found;
    std::map<int, Record> rows;
    try {
        top = Json::parse(data.starts_with("\xEF\xBB\xBF") ? data.substr(3) : data);
        if (text_of(top.find(U"format")) != kFormat) {
            throw Json::Error("format");
        }
        if (const Json* version = top.find(U"version"); version != nullptr && version->integer().value_or(1) > 1) {
            throw FormatError(_s("The file was made by a newer version of Dornix Office"));
        }
        if (const Json* all = top.find(U"fields"); all != nullptr && all->array() == nullptr) {
            throw Json::Error("fields");
        }
        for (const Json& field : list_of(top.find(U"fields"))) {
            found.push_back(field_of(field));
        }
        for (const Json& record : list_of(top.find(U"records"))) {
            const Json::Array& values = list_of(&record);
            Values row(found.size());
            for (size_t i = 0; i < std::min(values.size(), found.size()); ++i) {
                row[i] = value_of(found[i], values[i]);
            }
            rows.emplace_hint(rows.end(), static_cast<int>(rows.size()) + 1, std::make_shared<const Values>(std::move(row)));
        }
    } catch (const Json::Error&) {
        throw FormatError(_s("This is not a database of Dornix Office, or it is damaged"));
    }
    if (found.empty()) {
        found = fields;
        rows.clear();
    }
    fields = std::move(found);
    records = std::move(rows);
    last_ = static_cast<int>(records.size());
    std::set<std::string> names;
    for (const CardField& f : fields) {
        names.insert(f.name);
    }
    query = {tests_of(top.find(U"filter"), names), flag_of(top.find(U"any")), order_of(top.find(U"sort"), names)};
    if (const Json* all = top.find(U"queries"); all != nullptr && all->object() != nullptr) {
        for (const auto& [name, json] : *all->object()) {
            const Json::Array& parts = list_of(&json);
            if (parts.size() == 3) {
                queries[narrow(name)] = {tests_of(&parts[0], names), flag_of(&parts[1]), order_of(&parts[2], names)};
            }
        }
    }
    if (const Json* all = top.find(U"reports"); all != nullptr && all->object() != nullptr) {
        for (const auto& [name, json] : *all->object()) {
            reports[narrow(name)] = report_of(json);
        }
    }
    changed();
}

Bytes Cards::dump(const std::string& ext) {
    if (ext == ".csv") {
        return csv_of(table());
    }
    if (ext == ".html") {
        return html_of(name(), table());
    }
    if (ext != ".dxdb") {
        return workbook()->dump(ext);
    }
    Json::Array all;
    for (const CardField& f : fields) {
        all.push_back(json_of(f));
    }
    Json::Object top{{U"format", wide(kFormat)}, {U"version", 1}, {U"fields", std::move(all)}};
    if (!query.tests.empty()) {
        top.emplace_back(U"filter", json_of(query.tests));
    }
    if (query.any) {
        top.emplace_back(U"any", true);
    }
    if (!query.order.empty()) {
        top.emplace_back(U"sort", json_of(query.order));
    }
    if (!queries.empty()) {
        Json::Object kept;
        for (const auto& [name, q] : queries) {
            kept.emplace_back(wide(name), Json::Array{json_of(q.tests), q.any, json_of(q.order)});
        }
        top.emplace_back(U"queries", std::move(kept));
    }
    if (!reports.empty()) {
        Json::Object kept;
        for (const auto& [name, report] : reports) {
            kept.emplace_back(wide(name), json_of(report));
        }
        top.emplace_back(U"reports", std::move(kept));
    }
    // One record in a line: such files can be compared and kept in version control.
    Bytes out = str::trim_end(Json(std::move(top)).dump(Json::Layout::lines), " \n}") + ",\n \"records\": [\n";
    const char* between = "";
    for (const auto& [number, record] : records) {
        Json::Array row;
        for (const CardValue& v : *record) {
            row.push_back(json_of(v));
        }
        out += between + ("  " + Json(std::move(row)).dump(Json::Layout::one_line));
        between = ",\n";
    }
    return out + "\n ]\n}\n";
}

// The first sheet of a workbook; the types of the fields are guessed.
void Cards::load_table(ByteView data, const std::string& ext) {
    Workbook book;
    book.file = file;
    book.load(data, ext);
    const auto full = std::find_if(book.sheets.begin(), book.sheets.end(), [](const SheetPtr& s) { return !s->cells.empty(); });
    const Sheet& s = full == book.sheets.end() ? *book.sheets[0] : **full;
    const auto [height, width] = s.size();
    if (height == 0) {
        return;
    }
    const bool heads = book.has_heads(s, {0, 0, height - 1, width - 1});
    std::vector<std::string> names;
    for (int c = 0; c < width; ++c) {
        names.push_back(heads ? str::trim(book.shown(s, 0, c).text) : "");
    }
    std::vector<Values> rows;
    for (int r = heads ? 1 : 0; r < height; ++r) {
        Values row;
        for (int c = 0; c < width; ++c) {
            const Value v = book.value(s, r, c);
            if (v.is_number() && numfmt::is_date_code(s.style(r, c)->fmt)) {
                const auto day = numfmt::from_serial(v.number());
                row.push_back(day && v.number() >= 1 && v.number() == std::floor(v.number()) ? CardValue(day->date)
                                                                                                 : CardValue(book.shown(s, r, c).text));
            } else {
                row.push_back(v.is_number()  ? CardValue(v.number())
                              : v.is_bool()  ? CardValue(v.boolean())
                              : v.is_text()  ? CardValue(v.text())
                              : v.is_error() ? CardValue(std::string(code(v.error())))
                                             : CardValue());
            }
        }
        if (std::any_of(row.begin(), row.end(), [](const CardValue& v) { return !v.empty(); })) {
            rows.push_back(std::move(row));
        }
    }
    take_rows(names, std::move(rows));
}

void Cards::take_rows(const std::vector<std::string>& names, std::vector<Values> rows, const std::vector<std::string>& types) {
    std::vector<CardField> all;
    std::set<std::string> seen;
    for (size_t c = 0; c < names.size(); ++c) {
        std::string name = clean_field_name(names[c]);
        name = name.empty() ? str::say("Field %d", c + 1) : name;
        const std::string base = name;
        for (int n = 2; !seen.insert(str::lower(name)).second; ++n) {
            name = base + " " + std::to_string(n);
        }
        CardField f{.name = name};
        if (!types.empty()) {
            f.type = types[c];
            all.push_back(f);
            continue;
        }
        std::vector<const CardValue*> values;
        for (const Values& row : rows) {
            if (c < row.size() && !row[c].empty()) {
                values.push_back(&row[c]);
            }
        }
        const auto every = [&](const auto& test) { return !values.empty() && std::all_of(values.begin(), values.end(), test); };
        if (every([](const CardValue* v) { return v->number() != nullptr; })) {
            f.type = "number";
        } else if (every([](const CardValue* v) { return v->date() != nullptr; })) {
            f.type = "date";
        } else if (every([](const CardValue* v) { return v->boolean() != nullptr; })) {
            f.type = "bool";
        } else {
            std::set<std::string> different;
            bool is_long = false;
            for (const CardValue* v : values) {
                const std::string text = f.edit_text(*v);
                is_long = is_long || str::contains(text, "\n") || str::length(text) > 80;
                if (different.size() <= 8) {
                    different.insert(text);
                }
            }
            if (is_long) {
                f.type = "memo";
            } else if (values.size() >= 12 && different.size() <= std::min<size_t>(8, values.size() / 4)) {
                f.type = "choice";
                f.choices.assign(different.begin(), different.end());
                std::sort(f.choices.begin(), f.choices.end(),
                          [](const std::string& a, const std::string& b) { return str::lower(a) < str::lower(b); });
            }
        }
        all.push_back(f);
    }
    fields = std::move(all);
    records.clear();
    for (Values& row : rows) {
        row.resize(fields.size());
        for (size_t c = 0; c < fields.size(); ++c) {
            const bool is_text = fields[c].type == "text" || fields[c].type == "memo" || fields[c].type == "choice";
            if (row[c].empty()) {
                row[c] = {};
            } else if (is_text && row[c].text() == nullptr) {
                row[c] = fields[c].edit_text(row[c]);
            }
        }
        records.emplace_hint(records.end(), static_cast<int>(records.size()) + 1, std::make_shared<const Values>(std::move(row)));
    }
    last_ = static_cast<int>(records.size());
    changed();
}

// ================================================================ values
std::optional<size_t> Cards::index(const std::string& name) const {
    const auto found = std::find_if(fields.begin(), fields.end(), [&](const CardField& f) { return str::same(f.name, name); });
    return found == fields.end() ? std::nullopt : std::optional(static_cast<size_t>(found - fields.begin()));
}

CardValue Cards::value(int number, size_t field) const {
    const Record& record = records.at(number);
    if (!fields[field].is_formula()) {
        return (*record)[field];
    }
    if (!calculator_ || calculator_->fields != fields) {
        calculator_ = std::make_unique<Calculator>();
        calculator_->fields = fields;
    }
    Workbook& book = calculator_->book;
    Sheet& s = *book.sheets[0];
    Record& taken = calculator_->taken[number];
    if (taken != record) {
        for (size_t c = 0; c < fields.size(); ++c) {
            const Place at{number, static_cast<int>(c)};
            const CardValue& v = (*record)[c];
            Cell cell;
            if (fields[c].is_formula()) {
                const std::string formula = with_names(fields[c].formula, [&](const std::string& name) {
                    const auto i = index(name);
                    return i ? cell_name(number, static_cast<int>(*i)) : std::string("#REF!");
                });
                cell.v = formula.empty() ? Value() : Value("=" + formula);
            } else if (v.date() != nullptr) {
                cell.v = numfmt::to_serial(*v.date());
            } else if (v.number() != nullptr) {
                cell.v = *v.number();
            } else if (v.boolean() != nullptr) {
                cell.v = *v.boolean();
            } else if (v.text() != nullptr) {
                cell.v = *v.text();
                cell.text = true;
            }
            if (cell.v.empty()) {
                s.cells.erase(at);
            } else {
                s.cells[at] = cell;
            }
        }
        taken = record;
        s.forget_size();
        book.changed();
    }
    const Value v = book.value(s, number, static_cast<int>(field));
    return v.is_number()                     ? CardValue(v.number())
           : v.is_bool()                     ? CardValue(v.boolean())
           : v.is_error()                    ? CardValue(v.error())
           : v.is_text() && !v.text().empty() ? CardValue(v.text())
                                              : CardValue();
}

std::string Cards::read_formula(const std::string& typed) const {
    std::string text = str::trim(typed);
    text = text.starts_with('=') ? text.substr(1) : text;
    const Hidden hidden = hide_names(text, [&](const std::string& name) {
        const auto i = index(str::trim(name));
        if (!i) {
            throw FormulaError(str::say("There is no field \"%s\"", name));
        }
        return fields[*i].name;
    });
    const std::string formula = delocalize("=" + hidden.formula, english_function_names(), has_comma());
    parse(formula);
    return hidden.restore(formula.substr(1));
}

std::string Cards::show_formula(const CardField& field) const {
    const Hidden hidden = hide_names(field.formula, [](const std::string& name) { return name; });
    return hidden.restore(localize("=" + hidden.formula, local_names(), has_comma()).substr(1));
}

// ================================================================ choosing and sorting
struct Cards::Key {
    int kind = -1;  // -1: empty, 0: a number, 1: a text, 2: an error
    double number = 0;
    // "House 9" before "House 10". A number is its digits after their count.
    std::vector<std::pair<bool, std::string>> parts = {};
    bool empty() const { return kind < 0; }
    auto operator<=>(const Key&) const = default;
};

Cards::Key Cards::key(const CardValue& v) {
    if (v.empty()) {
        return {};
    }
    if (v.number() != nullptr) {
        return {0, *v.number()};
    }
    if (v.boolean() != nullptr) {
        return {0, *v.boolean() ? 1.0 : 0.0};
    }
    if (v.date() != nullptr) {
        return {0, static_cast<double>(dates::to_days(*v.date()))};
    }
    if (v.error() != nullptr) {
        return {2, 0, {{false, code(*v.error())}}};
    }
    Key out{1};
    const std::string text = str::replace(str::lower(*v.text()), "ё", "е");
    for (size_t i = 0; i < text.size();) {
        const auto is_digit = [&](size_t at) { return text[at] >= '0' && text[at] <= '9'; };
        const bool digits = is_digit(i);
        size_t end = i;
        while (end < text.size() && is_digit(end) == digits) {
            ++end;
        }
        std::string part = text.substr(i, end - i);
        if (digits) {
            part.erase(0, std::min(part.find_first_not_of('0'), part.size() - 1));
            part = str::format("%06zu", part.size()) + part;
        }
        out.parts.emplace_back(digits, part);
        i = end;
    }
    return out;
}

const std::vector<int>& Cards::shown() const {
    if (shown_) {
        return *shown_;
    }
    std::vector<std::function<bool(int)>> tests;
    for (const CardTest& test : query.tests) {
        if (auto fits = tester(test)) {
            tests.push_back(std::move(fits));
        }
    }
    std::vector<int> rows;
    for (const auto& [number, record] : records) {
        const auto fits = [n = number](const auto& test) { return test(n); };
        if (tests.empty() || (query.any ? std::any_of(tests.begin(), tests.end(), fits) : std::all_of(tests.begin(), tests.end(), fits))) {
            rows.push_back(number);
        }
    }
    for (auto order = query.order.rbegin(); order != query.order.rend(); ++order) {
        const auto i = index(order->field);
        if (!i) {
            continue;
        }
        std::unordered_map<int, Key> keys;
        for (const int n : rows) {
            keys.emplace(n, key(value(n, *i)));
        }
        std::stable_sort(rows.begin(), rows.end(), [&](int a, int b) {
            const Key& ka = keys.at(a);
            const Key& kb = keys.at(b);
            if (ka.empty() || kb.empty()) {
                return !ka.empty() && kb.empty();  // empty ones always last
            }
            return order->descending ? kb < ka : ka < kb;
        });
    }
    shown_ = std::move(rows);
    return *shown_;
}

std::function<bool(int)> Cards::tester(const CardTest& test) const {
    const auto found = index(test.field);
    if (!found) {
        return nullptr;
    }
    const size_t i = *found;
    const CardField& f = fields[i];
    const std::string& op = test.operation;
    if (op == "empty" || op == "full") {
        return [this, i, empty = op == "empty"](int n) { return value(n, i).is_no() == empty; };
    }
    if (op == "has") {
        return [this, i, text = test.text](int n) { return str::contains_same(this->text(n, i), text); };
    }
    CardValue wanted = test.text;
    if (f.type == "date") {
        const auto day = dates::parse_date(test.text);
        wanted = day ? CardValue(*day) : CardValue();
    } else if (f.type == "bool") {
        wanted = is_yes(test.text);
    } else if (f.is_numeric()) {
        const Value v = numfmt::parse_input(test.text).value;
        wanted = v.is_number() ? CardValue(v.number()) : v.is_bool() ? CardValue(v.boolean()) : CardValue(str::trim(test.text));
    }
    return [this, i, op, want = key(wanted), is_bool = f.type == "bool"](int n) {
        const CardValue v = value(n, i);
        const Key k = key(is_bool ? CardValue(!v.is_no()) : v);
        if (op == "=") {
            return k == want;
        }
        if (op == "<>") {
            return k != want;
        }
        if (k.empty() || want.empty()) {
            return false;
        }
        return op == "<" ? k < want : op == "<=" ? k <= want : op == ">" ? k > want : k >= want;
    };
}

// ================================================================ changes
int Cards::add(std::optional<Values> values) {
    last_ = std::max(last_, records.empty() ? 0 : records.rbegin()->first) + 1;
    put(records, last_, std::make_shared<const Values>(values ? std::move(*values) : blank()));
    return last_;
}

Cards::Values Cards::blank() const {
    Values out;
    for (const CardField& f : fields) {
        const std::string usual = str::lower(str::trim(f.usual));
        CardValue v;
        if (f.type == "date" && (usual == "=" || usual == "today" || usual == str::lower(_s("today")))) {
            v = dates::today();
        } else if (!f.is_formula()) {
            try {
                v = f.read(f.usual);
            } catch (const Misfit&) {  // NOLINT: the kind of the field was changed later
            }
        }
        out.push_back(std::move(v));
    }
    return out;
}

void Cards::set(int number, size_t field, CardValue v) {
    const Record& now = records.at(number);
    if ((*now)[field] != v) {
        auto next = std::make_shared<Values>(*now);
        (*next)[field] = std::move(v);
        put(records, number, Record(std::move(next)));
    }
}

void Cards::change_records(const std::function<void(Values&)>& change) {
    std::vector<int> numbers;
    for (const auto& [number, record] : records) {
        numbers.push_back(number);
    }
    for (const int number : numbers) {
        auto next = std::make_shared<Values>(*records.at(number));
        change(*next);
        put(records, number, Record(std::move(next)));
    }
}

void Cards::set_field(size_t i, const CardField& field) {
    const CardField old = fields[i];
    std::vector<CardField> all = fields;
    all[i] = field;
    if (field.name != old.name) {
        for (CardField& f : all) {
            f.formula = with_names(f.formula, [&](const std::string& name) {
                return "[" + (str::same(name, old.name) ? field.name : name) + "]";
            });
        }
    }
    assign(fields, std::move(all));
    if (field.type != old.type) {
        change_records([&](Values& row) { row[i] = convert(old, field, row[i]); });
    }
    if (field.name == old.name) {
        return;
    }
    const auto renamed = [&](CardQuery q) {
        for (CardTest& test : q.tests) {
            test.field = test.field == old.name ? field.name : test.field;
        }
        for (CardOrder& order : q.order) {
            order.field = order.field == old.name ? field.name : order.field;
        }
        return q;
    };
    assign(query, renamed(query));
    auto kept = queries;
    for (auto& [name, q] : kept) {
        q = renamed(q);
    }
    assign(queries, std::move(kept));
    auto known = reports;
    for (auto& [name, report] : known) {
        std::replace(report.fields.begin(), report.fields.end(), old.name, field.name);
        report.group = report.group == old.name ? field.name : report.group;
        if (auto total = report.totals.extract(old.name)) {
            total.key() = field.name;
            report.totals.insert(std::move(total));
        }
    }
    assign(reports, std::move(known));
}

int Cards::misfits(size_t i, const CardField& field) const {
    return static_cast<int>(std::count_if(records.begin(), records.end(), [&](const auto& record) {
        const CardValue& v = (*record.second)[i];
        return !v.empty() && convert(fields[i], field, v).empty();
    }));
}

void Cards::add_field(size_t at, const CardField& field) {
    std::vector<CardField> all = fields;
    all.insert(all.begin() + static_cast<Index>(at), field);
    assign(fields, std::move(all));
    change_records([&](Values& row) { row.insert(row.begin() + static_cast<Index>(at), CardValue()); });
}

void Cards::delete_field(size_t i) {
    const std::string name = fields[i].name;
    std::vector<CardField> all = fields;
    all.erase(all.begin() + static_cast<Index>(i));
    assign(fields, std::move(all));
    change_records([&](Values& row) { row.erase(row.begin() + static_cast<Index>(i)); });
    CardQuery next = query;
    std::erase_if(next.tests, [&](const CardTest& test) { return test.field == name; });
    std::erase_if(next.order, [&](const CardOrder& order) { return order.field == name; });
    assign(query, std::move(next));
}

void Cards::move_field(size_t from, size_t to) {
    const auto move = [&](auto& list) {
        auto item = std::move(list[from]);
        list.erase(list.begin() + static_cast<Index>(from));
        list.insert(list.begin() + static_cast<Index>(to), std::move(item));
    };
    std::vector<CardField> all = fields;
    move(all);
    assign(fields, std::move(all));
    change_records([&](Values& row) { move(row); });
}

// ================================================================ tables and reports
Cards::Table Cards::table_of(const std::vector<size_t>& cols) const {
    Table out(1);
    for (const size_t i : cols) {
        out[0].push_back(fields[i].name);
    }
    for (const int n : shown()) {
        out.emplace_back();
        for (const size_t i : cols) {
            out.back().push_back(text(n, i));
        }
    }
    return out;
}

Cards::Table Cards::table() const {
    std::vector<size_t> cols;
    for (size_t i = 0; i < fields.size(); ++i) {
        cols.push_back(i);
    }
    return table_of(cols);
}

Cards::Table Cards::list_table() const {
    std::vector<size_t> cols;
    for (size_t i = 0; i < fields.size(); ++i) {
        if (!fields[i].hidden) {
            cols.push_back(i);
        }
    }
    return table_of(cols);
}

std::shared_ptr<Workbook> Cards::workbook() const {
    auto book = std::make_shared<Workbook>();
    Sheet& s = *book->sheets[0];
    CellStyle bold;
    bold.bold = true;
    for (size_t i = 0; i < fields.size(); ++i) {
        const CardField& f = fields[i];
        const int c = static_cast<int>(i);
        int width = std::max(10, str::width(f.name) + 2);
        CellStyle look;
        look.fmt = f.type == "date" ? dates::date_code() : f.number_format();
        s.cells[{0, c}] = Cell{Value(f.name), intern(bold), true};
        int r = 1;
        for (const int n : shown()) {
            const CardValue v = value(n, i);
            if (r <= 200) {
                width = std::max(width, str::width(f.show(v)) + 1);
            }
            const Value cell = v.number() != nullptr    ? Value(*v.number())
                               : v.boolean() != nullptr ? Value(*v.boolean())
                               : v.date() != nullptr    ? Value(numfmt::to_serial(*v.date()))
                               : v.error() != nullptr   ? Value(*v.error())
                               : v.text() != nullptr    ? Value(*v.text())
                                                        : Value();
            if (!cell.empty()) {
                s.cells[{r, c}] = Cell{cell, intern(look), cell.is_text()};
            }
            ++r;
        }
        s.widths[c] = std::min(40, width);
    }
    s.freeze = {1, 0};
    s.forget_size();
    book->changed();
    return book;
}

std::string Cards::total(const std::string& how, const std::vector<int>& numbers, size_t field) const {
    const CardField& f = fields[field];
    std::vector<double> all;
    std::optional<dates::Date> first, last;
    int filled = 0;
    for (const int n : numbers) {
        const CardValue v = value(n, field);
        filled += v.is_no() ? 0 : 1;
        if (v.number() != nullptr) {
            all.push_back(*v.number());
        } else if (const auto* day = v.date()) {
            first = first ? std::min(*first, *day) : *day;
            last = last ? std::max(*last, *day) : *day;
        }
    }
    if (how == "count") {
        return std::to_string(filled);
    }
    if (all.empty()) {
        return first && (how == "min" || how == "max") ? f.show(how == "min" ? *first : *last) : "";
    }
    double v = 0;
    if (how == "min" || how == "max") {
        v = how == "min" ? *std::min_element(all.begin(), all.end()) : *std::max_element(all.begin(), all.end());
    } else {
        for (const double x : all) {
            v += x;
        }
        v = how == "avg" ? v / static_cast<double>(all.size()) : v;
    }
    v = str::to_double(str::format("%.12g", v));
    return f.show(how == "avg" && !f.digits && f.type != "money" ? numfmt::round_to(v, 2) : v);
}

std::vector<Cards::Line> Cards::report(const CardReport& about) const {
    std::vector<size_t> cols;
    for (const std::string& name : about.fields) {
        if (const auto i = index(name)) {
            cols.push_back(*i);
        }
    }
    const auto group = about.group.empty() ? std::nullopt : index(about.group);
    std::vector<Line> out{{Line::title, {about.title}}, {Line::head, {}}};
    for (const size_t i : cols) {
        out[1].texts.push_back(fields[i].name);
    }
    const auto add_rows = [&](const std::vector<int>& numbers) {
        for (const int n : numbers) {
            out.push_back({Line::row, {}});
            for (const size_t i : cols) {
                out.back().texts.push_back(text(n, i));
            }
        }
    };
    const auto add_total = [&](const std::vector<int>& numbers, const std::string& label) {
        std::vector<std::string> cells;
        for (const size_t i : cols) {
            const auto how = about.totals.find(fields[i].name);
            cells.push_back(how == about.totals.end() || how->second.empty() ? "" : total(how->second, numbers, i));
        }
        const auto free = std::find(cells.begin(), cells.end(), "");
        if (free == cells.end()) {
            out.push_back({Line::group, {label}});
        } else {
            *free = label;
        }
        out.push_back({Line::total, std::move(cells)});
    };
    const std::vector<int>& rows = shown();
    if (!group) {
        add_rows(rows);
    } else {
        struct Group {
            Key key;
            std::string text;
            std::vector<int> numbers;
        };
        std::vector<Group> groups;
        std::map<std::string, size_t> places;
        for (const int n : rows) {
            const std::string name = text(n, *group);
            const auto [place, fresh] = places.try_emplace(name, groups.size());
            if (fresh) {
                groups.push_back({key(value(n, *group)), name, {}});
            }
            groups[place->second].numbers.push_back(n);
        }
        std::stable_sort(groups.begin(), groups.end(), [](const Group& a, const Group& b) {
            return a.key.empty() != b.key.empty() ? b.key.empty() : a.key < b.key;
        });
        for (const Group& g : groups) {
            const std::string name = g.text.empty() ? _s("(empty)") : g.text;
            if (about.details) {
                out.push_back({Line::group, {fields[*group].name + ": " + name}});
                add_rows(g.numbers);
                if (!about.totals.empty()) {
                    add_total(g.numbers, str::say("Total: %d", g.numbers.size()));
                }
                out.push_back({Line::gap, {}});
            } else {
                add_total(g.numbers, name + " (" + std::to_string(g.numbers.size()) + ")");
            }
        }
    }
    add_total(rows, str::say("In all: %d", rows.size()));
    return out;
}

// ================================================================ export
Bytes csv_of(const Cards::Table& rows) {
    const char separator = has_comma() ? ';' : ',';
    Bytes out = "\xEF\xBB\xBF";
    for (const auto& row : rows) {
        for (size_t i = 0; i < row.size(); ++i) {
            const std::string& cell = row[i];
            const bool quote = cell.find_first_of(std::string("\"\r\n") + separator) != std::string::npos;
            out += (i > 0 ? std::string(1, separator) : "") + (quote ? "\"" + str::replace(cell, "\"", "\"\"") + "\"" : cell);
        }
        out += "\r\n";
    }
    return out;
}

Bytes html_of(const std::string& title, const Cards::Table& rows) {
    std::string body = "<h1>" + str::escape(title) + "</h1>\n<table>";
    const char* tag = "th";
    for (const auto& row : rows) {
        body += "\n<tr>";
        for (const std::string& cell : row) {
            body += std::string("<") + tag + ">" + str::replace(str::escape(cell), "\n", "<br>") + "</" + tag + ">";
        }
        body += "</tr>";
        tag = "td";
    }
    return html_page(title, body + "\n</table>");
}

}  // namespace dornix
