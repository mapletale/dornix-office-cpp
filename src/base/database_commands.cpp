// Commands of the database: records, fields, reports.
#include <algorithm>
#include <set>

#include "database.h"
#include "formula.h"
#include "paths.h"
#include "sheetio.h"

namespace dornix {
namespace {

std::vector<std::string> sorted_names(const auto& map) {
    std::vector<std::string> out;
    for (const auto& [name, value] : map) {
        out.push_back(name);
    }
    std::sort(out.begin(), out.end(),
              [](const std::string& a, const std::string& b) { return str::lower(a) < str::lower(b); });
    return out;
}

}  // namespace

void Database::add_commands() {
    command("new", [this] { new_database(); });
    command("card", [this] { card_ = !card_; });
    command("add", [this] { add_record(); });
    command("duplicate", [this] {
        if (const auto n = number()) {
            int fresh = 0;
            {
                const Cards::Edit edit(cards());
                fresh = cards().add(*cards().records.at(*n));
            }
            stay(fresh);
        }
    });
    command("delete", [this] {
        if (const auto n = number()) {
            const Cards::Edit edit(cards());
            cards().put(cards().records, *n, std::nullopt);
            message(_s("The record was deleted   Ctrl+Z - undo"));
        }
    });
    command("clear", [this] {
        if (number() && !field().is_formula()) {
            store({});
        }
    });
    command("copy", [this] {
        if (number()) {
            const std::string text = cards().text(*number(), c_);
            set_clip(text);
            message(str::say("Copied: %s", str::part(text, 0, 40)));
        }
    });
    command("cut", [this] {
        execute("copy");
        execute("clear");
    });
    command("copy_record", [this] {
        if (const auto n = number()) {
            std::vector<std::string> lines;
            for (size_t i = 0; i < cards().fields.size(); ++i) {
                if (const std::string text = cards().text(*n, i); !text.empty()) {
                    lines.push_back(cards().fields[i].name + ": " + text);
                }
            }
            set_clip(str::join(lines, "\n"));
            message(_s("Copied"));
        }
    });
    command("paste", [this] {
        if (const Text text = office_.get_clip().text; !text.empty()) {
            paste(narrow(text));
        }
    });
    command("goto", [this] {
        const int count = std::max(1, static_cast<int>(rows().size()));
        if (const auto n = ask_int(_s("Go to"), _s("&Record number:"), static_cast<int>(r_) + 1, 1, count)) {
            r_ = *n - 1;
        }
    });
    command("find", [this] {
        const auto typed =
            ui().prompt(say("Search"), say("&Find:"), wide(last_find_), office_.state.history("find"));
        if (typed && !typed->empty()) {
            last_find_ = narrow(*typed);
            office_.state.add_history("find", *typed, doc().lock != nullptr);
            find(false);
        }
    });
    command("find_next", [this] {
        if (last_find_.empty()) {
            execute("find");
        } else {
            find(true);
        }
    });
    command("filter", [this] { ask_filter(); });
    command("filter_by", [this] { filter_by_value(); });
    command("show_all", [this] { show_all(); });
    command("sort", [this] { ask_order(); });
    command("keep_query", [this] { keep_query(); });
    command("queries", [this] { choose_query(); });
    command("fill", [this] { fill(); });
    command("new_field", [this] {
        if (const auto f = field_form(_s("New field"), {}, std::nullopt)) {
            const Cards::Edit edit(cards());
            cards().add_field(++c_, *f);
        }
    });
    command("edit_field", [this] { edit_field(); });
    command("delete_field", [this] { delete_field(); });
    command("move_field", [this] { move_field(); });
    command("hide", [this] {
        if (visible().size() > 1) {
            change_field([](CardField& f) { f.hidden = true; });
            message(_s("The field is hidden in the list, the card shows it (F4)"));
        }
    });
    command("unhide", [this] {
        std::vector<CardField> all = cards().fields;
        for (CardField& f : all) {
            f.hidden = false;
        }
        const Cards::Edit edit(cards());
        cards().assign(cards().fields, std::move(all));
    });
    command("width", [this] {
        if (const auto n = ask_int(_s("Width"), _s("&Width (0 - by the content):"), field().width, 0, 120)) {
            change_field([&](CardField& f) { f.width = *n; });
        }
    });
    command("fields", [this] { list_fields(); });
    command("totals", [this] { show_totals(); });
    command("new_report", [this] { new_report(); });
    command("report", [this] { choose_report(); });
    command("import", [this] { import_table(); });
    command("export", [this] { export_table(); });
}

// ================================================================ records
void Database::add_record() {
    int n = 0;
    {
        const Cards::Edit edit(cards());
        n = cards().add();
    }
    if (std::find(rows().begin(), rows().end(), n) == rows().end()) {
        show_all();
        message(_s("The new record does not fit the filter, all records are shown"));
    }
    r_ = std::find(rows().begin(), rows().end(), n) - rows().begin();
    c_ = visible()[0];
}

// A value, or lines of a table: every line becomes a record.
void Database::paste(const std::string& pasted) {
    Cards& d = cards();
    const std::string text = str::trim_end(pasted, "\n");
    if (!str::contains(text, "\t") && (!str::contains(text, "\n") || field().type == "memo")) {
        if (field().is_formula()) {
            return;
        }
        CardValue v;
        try {
            v = field().read(text);
        } catch (const Misfit& error) {
            fail(error.what());
            return;
        }
        if (!number()) {
            add_record();
        }
        store(v);
        return;
    }
    std::vector<size_t> cols;
    for (size_t i = c_; i < d.fields.size(); ++i) {
        if (!d.fields[i].is_formula()) {
            cols.push_back(i);
        }
    }
    int bad = 0;
    const std::vector<std::string> lines = str::split(text, '\n');
    {
        const Cards::Edit edit(d);
        for (const std::string& line : lines) {
            Cards::Values record = d.blank();
            const std::vector<std::string> parts = str::split(line, '\t');
            for (size_t k = 0; k < std::min(cols.size(), parts.size()); ++k) {
                try {
                    record[cols[k]] = d.fields[cols[k]].read(parts[k]);
                } catch (const Misfit&) {
                    ++bad;
                }
            }
            d.add(std::move(record));
        }
    }
    tell_added(lines.size(), bad);
}

void Database::tell_added(size_t count, int bad) {
    message(str::say("Records added: %d", count) +
                (bad > 0 ? "  " + str::say("values that did not fit: %d", bad) : ""),
            bad > 0);
}

void Database::find(bool next) {
    const size_t count = cards().fields.size();
    const size_t total = rows().size() * count;
    const size_t start = static_cast<size_t>(r_) * count + c_ + (next ? 1 : 0);
    for (size_t k = 0; k < total; ++k) {
        const size_t at = (start + k) % total;
        if (str::contains_same(cards().text(rows()[at / count], at % count), last_find_)) {
            r_ = static_cast<Index>(at / count);
            c_ = at % count;
            card_ = card_ || field().hidden;
            return;
        }
    }
    fail(str::say("Not found: %s", last_find_));
}

// ================================================================ filter and order
Form::Items Database::field_items(const std::string& none) const {
    Form::Items out;
    if (!none.empty()) {
        out.emplace_back("", none);
    }
    for (const CardField& f : cards().fields) {
        out.emplace_back(f.name, f.name);
    }
    return out;
}

void Database::set_query(const CardQuery& query) {
    const Cards::Edit edit(cards());
    cards().assign(cards().query, query);
}

void Database::ask_filter() {
    constexpr size_t kTests = 4;
    CardQuery query = cards().query;
    std::vector<CardTest> tests =
        query.tests.empty() ? std::vector<CardTest>{{field().name, "has", ""}} : query.tests;
    tests.resize(kTests, {"", "has", ""});
    Form form(ui(), _s("Filter"), 64);
    for (size_t k = 0; k < kTests; ++k) {
        const std::string n = std::to_string(k);
        form.choice("f" + n, _s("Field:"), field_items(_s("(no condition)")), tests[k].field)
            .choice("o" + n, _s("  condition:"), card_operations(), tests[k].operation)
            .edit("v" + n, _s("  value:"), tests[k].text);
    }
    form.choice("any", _s("Records that fit:"), {{"", _s("all conditions")}, {"1", _s("at least one")}},
                query.any ? "1" : "");
    if (!form.focus(2).run()) {
        return;
    }
    query.tests.clear();
    query.any = !form["any"].empty();
    for (size_t k = 0; k < kTests; ++k) {
        const std::string n = std::to_string(k);
        const CardTest test{form["f" + n], form["o" + n], form.trimmed("v" + n)};
        const bool needs_text =
            test.operation == "has" || test.operation.starts_with('<') || test.operation.starts_with('>');
        if (!test.field.empty() && (!test.text.empty() || !needs_text || test.operation == "<>")) {
            query.tests.push_back(test);
        }
    }
    set_query(query);
    r_ = 0;
    message(str::say("Found: %d of %d", rows().size(), cards().records.size()));
}

void Database::filter_by_value() {
    const auto n = number();
    if (!n) {
        return;
    }
    const CardField& f = field();
    const CardValue v = cards().value(*n, c_);
    CardQuery query = cards().query;
    std::erase_if(query.tests, [&](const CardTest& test) { return test.field == f.name; });
    query.any = false;
    query.tests.push_back({f.name, v.empty() && f.type != "bool" ? "empty" : "=",
                           f.type == "bool" ? (v.is_no() ? "0" : _s("yes")) : f.edit_text(v)});
    set_query(query);
    stay(*n);
}

void Database::show_all() {
    const auto n = number();
    CardQuery query = cards().query;
    query.tests.clear();
    set_query(query);
    if (n) {
        stay(*n);
    }
}

void Database::ask_order() {
    constexpr size_t kLevels = 3;
    CardQuery query = cards().query;
    std::vector<CardOrder> order = query.order.empty() ? std::vector<CardOrder>{{field().name}} : query.order;
    order.resize(kLevels);
    Form form(ui(), _s("Sort"), 60);
    for (size_t k = 0; k < kLevels; ++k) {
        const std::string n = std::to_string(k);
        form.choice("f" + n, k == 0 ? _s("Sort by:") : _s("then by:"), field_items(_s("(no)")),
                    order[k].field)
            .check("d" + n, _s("from the largest to the smallest"), order[k].descending);
    }
    if (!form.run()) {
        return;
    }
    const auto n = number();
    query.order.clear();
    for (size_t k = 0; k < kLevels; ++k) {
        const std::string i = std::to_string(k);
        if (!form["f" + i].empty()) {
            query.order.push_back({form["f" + i], form.on("d" + i)});
        }
    }
    set_query(query);
    if (n) {
        stay(*n);
    }
}

void Database::keep_query() {
    const CardQuery& query = cards().query;
    if (query.tests.empty() && query.order.empty()) {
        message(_s("There is neither a filter nor an order to remember"));
        return;
    }
    const auto typed = ui().prompt(say("Remember"), say("&Name:"));
    const std::string name = typed ? str::trim(narrow(*typed)) : "";
    if (!name.empty()) {
        const Cards::Edit edit(cards());
        cards().put(cards().queries, name, query);
        message(str::say("Remembered: %s", name));
    }
}

void Database::choose_query() {
    Index at = 0;
    while (true) {
        const std::vector<std::string> names = sorted_names(cards().queries);
        if (names.empty()) {
            message(_s("Nothing is remembered yet"));
            return;
        }
        const auto choice = ui().choose_or_delete({.title = say("Remembered filters"),
                                                   .items = wide_all(names),
                                                   .selected = std::min(at, std::ssize(names) - 1),
                                                   .hint = say("Enter - use   Del - delete"),
                                                   .can_delete = true});
        if (!choice) {
            return;
        }
        at = choice->index;
        const std::string& name = names[static_cast<size_t>(at)];
        if (!choice->erase) {
            const CardQuery wanted = cards().queries.at(name);
            set_query(wanted);
            r_ = 0;
            return;
        }
        const Cards::Edit edit(cards());
        cards().put(cards().queries, name, std::nullopt);
    }
}

void Database::fill() {
    const CardField f = field();
    if (f.is_formula() || rows().empty()) {
        return;
    }
    const auto typed = ui().prompt(say("Fill"), say("&New value:"), {}, {}, 60,
                                   say("Field \"%s\", records: %d", f.name, rows().size()));
    if (!typed) {
        return;
    }
    try {
        const CardValue v = f.read(narrow(*typed));
        const std::vector<int> all = rows();
        const Cards::Edit edit(cards());
        for (const int n : all) {
            cards().set(n, c_, v);
        }
    } catch (const Misfit& error) {
        fail(error.what());
    }
}

// ================================================================ fields
std::optional<CardField> Database::field_form(const std::string& title, const CardField& f,
                                              std::optional<size_t> own) {
    const Cards& d = cards();
    Form form(ui(), title, 68);
    form.about(_s("The list is for the kind \"one of a list\"; a formula has names of fields in brackets: "
                  "[Price]*[Count]. "
                  "The usual value is put into new records; = is today."))
        .edit("name", _s("&Name:"), f.name)
        .choice("type", _s("&Kind:"), field_types(), f.type)
        .edit("choices", _s("&List, with commas:"), str::join(f.choices, ", "))
        .edit("formula", _s("&Formula:"), f.formula.empty() ? "" : d.show_formula(f))
        .edit("digits", _s("&Decimals:"), f.digits ? std::to_string(*f.digits) : "")
        .edit("usual", _s("&Usual value:"), f.usual);
    form.verify([&](const Form& typed) -> std::string {
        const std::string name = clean_field_name(typed["name"]);
        if (name.empty()) {
            return _s("The field needs a name");
        }
        if (const auto same = d.index(name); same && same != own) {
            return _s("There is a field with this name already");
        }
        if (typed["type"] == "formula") {
            if (typed.trimmed("formula").empty()) {
                return _s("Write the formula: [Price]*[Count]");
            }
            try {
                (void)d.read_formula(typed["formula"]);
            } catch (const FormulaError& error) {
                return str::say("There is a mistake in the formula: %s", error.what());
            }
        }
        const std::string digits = typed.trimmed("digits");
        return digits.empty() || (str::is_digits(digits) && str::to_int(digits, 99) <= 10)
                   ? ""
                   : _s("Not a suitable number");
    });
    if (!form.run()) {
        return std::nullopt;
    }
    CardField out = f;
    out.name = clean_field_name(form["name"]);
    out.type = form["type"];
    out.choices.clear();
    for (const std::string& part : str::split(form["choices"], ',')) {
        const std::string choice = str::trim(part);
        if (!choice.empty() &&
            std::find(out.choices.begin(), out.choices.end(), choice) == out.choices.end()) {
            out.choices.push_back(choice);
        }
    }
    out.formula = out.is_formula() ? d.read_formula(form["formula"]) : "";
    const auto digits = str::integer(form.trimmed("digits"));
    out.digits = digits ? std::optional(static_cast<int>(*digits)) : std::nullopt;
    out.usual = form.trimmed("usual");
    return out;
}

void Database::edit_field() {
    const auto f = field_form(_s("Field"), field(), c_);
    if (!f) {
        return;
    }
    const int lost = f->type != field().type ? cards().misfits(c_, *f) : 0;
    if (lost > 0 &&
        !confirm(ui(), _s("Field"),
                 str::say("%d value(s) do not fit the new kind and will be lost. Continue?", lost), 1)) {
        return;
    }
    const Cards::Edit edit(cards());
    cards().set_field(c_, *f);
}

void Database::delete_field() {
    const Cards& d = cards();
    if (d.fields.size() == 1) {
        fail(_s("The last field cannot be deleted"));
        return;
    }
    const std::string name = field().name;
    std::vector<std::string> users;
    for (const CardField& f : d.fields) {
        if (str::contains_same(f.formula, "[" + name + "]")) {
            users.push_back(f.name);
        }
    }
    const auto full = std::count_if(d.records.begin(), d.records.end(),
                                    [&](const auto& r) { return !(*r.second)[c_].empty(); });
    std::string text = str::say("Delete the field \"%s\" with %d value(s)?", name, full);
    if (!users.empty()) {
        text += "\n" + str::say("It is used by the formulas: %s", str::join(users, ", "));
    }
    if ((full > 0 || !users.empty()) && !confirm(ui(), _s("Field"), text, 1)) {
        return;
    }
    const Cards::Edit edit(cards());
    cards().delete_field(c_);
}

void Database::move_field() {
    std::vector<std::string> items{_s("To the beginning")};
    for (size_t i = 0; i < cards().fields.size(); ++i) {
        if (i != c_) {
            items.push_back(str::say("After \"%s\"", cards().fields[i].name));
        }
    }
    if (const auto to = choose_one(ui(), str::say("Move \"%s\"", field().name), items)) {
        const Cards::Edit edit(cards());
        cards().move_field(c_, *to);
        c_ = *to;
    }
}

void Database::change_field(const std::function<void(CardField&)>& change) {
    std::vector<CardField> all = cards().fields;
    change(all[c_]);
    const Cards::Edit edit(cards());
    cards().assign(cards().fields, std::move(all));
}

void Database::list_fields() {
    std::map<std::string, std::string> types;
    for (const auto& [id, name] : field_types()) {
        types[id] = name;
    }
    std::vector<std::vector<std::string>> items;
    for (const CardField& f : cards().fields) {
        items.push_back({f.name, types[f.type],
                         f.formula.empty() ? str::join(f.choices, ", ") : cards().show_formula(f)});
    }
    if (const auto i =
            choose_row(ui(), _s("Fields"), items, {_s("Name"), _s("Kind"), _s("List or formula")}, c_)) {
        c_ = *i;
        card_ = card_ || field().hidden;
    }
}

// ================================================================ reports
void Database::show_totals() {
    std::string text;
    for (const auto& [how, name] : card_totals()) {
        const std::string total = how.empty() ? "" : cards().total(how, rows(), c_);
        if (!total.empty()) {
            text += (text.empty() ? "" : "\n") + name + ": " + total;
        }
    }
    ui().message(wide(field().name), text.empty() ? say("There is nothing to count") : wide(text));
}

std::optional<CardReport> Database::report_form(const std::string& title, const CardReport& about) {
    const std::vector<CardField>& fields = cards().fields;
    Form::Items totals{{"-", _s("not in the report")}, {"", _s("without a total")}};
    const Names2 known = card_totals();
    totals.insert(totals.end(), known.begin() + 1, known.end());
    Form form(ui(), title, 66);
    form.edit("title", _s("&Title:"), about.title)
        .choice("group", _s("&Group by:"), field_items(_s("(no)")), about.group)
        .check("details", _s("&Records too, not only totals"), about.details)
        .label(_s("Fields of the report and their totals:"), true);
    for (size_t k = 0; k < fields.size(); ++k) {
        const std::string& name = fields[k].name;
        const bool is_in = std::find(about.fields.begin(), about.fields.end(), name) != about.fields.end();
        const auto total = about.totals.find(name);
        form.choice("t" + std::to_string(k), str::clip(name, 26) + ":", totals,
                    !is_in                        ? "-"
                    : total == about.totals.end() ? ""
                                                  : total->second);
    }
    form.verify(
        [](const Form& f) { return f.trimmed("title").empty() ? _s("The report needs a name") : ""; });
    if (!form.run()) {
        return std::nullopt;
    }
    CardReport out{form.trimmed("title"), {}, form["group"], {}, form.on("details")};
    for (size_t k = 0; k < fields.size(); ++k) {
        const std::string how = form["t" + std::to_string(k)];
        if (how != "-") {
            out.fields.push_back(fields[k].name);
            if (!how.empty()) {
                out.totals[fields[k].name] = how;
            }
        }
    }
    return out.fields.empty() ? std::nullopt : std::optional(out);
}

void Database::new_report() {
    CardReport first{str::say("Report %d", cards().reports.size() + 1), {}, "", {}, true};
    for (const CardField& f : cards().fields) {
        if (!f.hidden && f.type != "memo") {
            first.fields.push_back(f.name);
        }
        if (f.type == "money" || f.is_formula()) {
            first.totals[f.name] = "sum";
        }
    }
    if (const auto about = report_form(_s("New report"), first)) {
        {
            const Cards::Edit edit(cards());
            cards().put(cards().reports, about->title, *about);
        }
        show_report(about->title);
    }
}

void Database::choose_report() {
    const std::vector<std::string> names = sorted_names(cards().reports);
    if (names.empty()) {
        new_report();
        return;
    }
    std::vector<Text> items = wide_all(names);
    items.push_back(say("New report..."));
    const auto choice = ui().choose_or_delete({.title = say("Reports"),
                                               .items = items,
                                               .hint = say("Enter - show   Del - delete"),
                                               .can_delete = true});
    if (!choice) {
        return;
    }
    const auto i = static_cast<size_t>(choice->index);
    if (choice->erase) {
        if (i < names.size()) {
            const Cards::Edit edit(cards());
            cards().put(cards().reports, names[i], std::nullopt);
            message(str::say("Deleted: %s   Ctrl+Z - undo", names[i]));
        }
    } else if (i < names.size()) {
        show_report(names[i]);
    } else {
        new_report();
    }
}

// The report as text for the screen and the printer. "## " begins a heading.
std::string Database::report_text(const std::string& name) const {
    const Cards& d = cards();
    const CardReport& about = d.reports.at(name);
    const std::vector<Cards::Line> lines = d.report(about);
    std::vector<bool> right;
    for (const std::string& field : about.fields) {
        if (const auto i = d.index(field)) {
            right.push_back(d.fields[*i].is_numeric());
        }
    }
    std::vector<int> widths(right.size());
    for (const Cards::Line& line : lines) {
        if (line.kind == Cards::Line::head || line.kind == Cards::Line::row ||
            line.kind == Cards::Line::total) {
            for (size_t i = 0; i < widths.size(); ++i) {
                widths[i] =
                    std::max(widths[i], std::min(40, str::width(str::replace(line.texts[i], "\n", " "))));
            }
        }
    }
    int all = -2;
    for (const int width : widths) {
        all += width + 2;
    }
    const std::string rule = str::repeat("─", std::max(0, all));
    std::string out;
    for (size_t k = 0; k < lines.size(); ++k) {
        const auto& [kind, texts] = lines[k];
        if (kind == Cards::Line::title || kind == Cards::Line::group) {
            out += "## " + texts[0] + (kind == Cards::Line::title ? "\n\n" : "\n");
            continue;
        }
        if (kind == Cards::Line::total && (about.details || k + 1 == lines.size())) {
            out += rule + "\n";
        }
        std::vector<std::string> cells;
        for (size_t i = 0; i < texts.size(); ++i) {
            cells.push_back(str::pad(str::replace(texts[i], "\n", " "), widths[i], right[i]));
        }
        out += str::trim_end(str::join(cells, "  ")) + "\n";
        if (kind == Cards::Line::head) {
            out += rule + "\n";
        }
    }
    return str::trim_end(out, "\n");
}

void Database::show_report(const std::string& name) {
    const std::string text = report_text(name);
    ui().view_text(wide(name), wide(text));
    const std::string bare = str::replace(text, "## ", "");
    const auto next = choose_one(ui(), name,
                                 {_s("Close"), _s("Into the text editor"), _s("Print..."),
                                  _s("To a file: HTML, CSV..."), _s("Change the report...")});
    if (next == 1) {
        office_.new_text(*this, wide(name), wide(bare));
    } else if (next == 2) {
        print_text(bare);
    } else if (next == 3) {
        Cards::Table table;
        for (const Cards::Line& line : cards().report(cards().reports.at(name))) {
            if (!line.texts.empty() && line.kind != Cards::Line::title) {
                table.push_back(line.texts);
            }
        }
        export_as(name, {{".html", "HTML"}, {".csv", "CSV"}}, [&](const std::string& ext) {
            return ext == ".html" ? html_of(name, table) : csv_of(table);
        });
    } else if (next == 4) {
        if (const auto about = report_form(name, cards().reports.at(name))) {
            {
                const Cards::Edit edit(cards());
                cards().put(cards().reports, name, std::nullopt);
                cards().put(cards().reports, about->title, *about);
            }
            show_report(about->title);
        }
    }
}

// ================================================================ files
void Database::import_table() {
    const auto file = ui().choose_file({say("Import a table"), folder()});
    if (!file) {
        return;
    }
    const auto fresh = std::make_shared<Cards>();
    if (!read(*fresh, *file)) {
        return;
    }
    fresh->file.clear();
    fresh->stamp.reset();
    fresh->title = narrow(paths::to_text(file->stem()));
    Cards& now = cards();
    std::vector<std::optional<size_t>> same;
    std::vector<std::string> names;
    for (const CardField& f : fresh->fields) {
        same.push_back(now.index(f.name));
        if (same.back()) {
            names.push_back(f.name);
        }
    }
    const int answer =
        now.records.empty() || names.empty()
            ? 1
            : ui().ask({say("Import"),
                        say("Add the records to this database?\nFields with the same names: %s",
                            str::join(names, ", ")),
                        {say("&Add here"), say("&New database")}});
    if (answer < 0) {
        return;
    }
    if (answer == 1) {
        add(fresh);
        message(str::say("Records: %d. Check the kinds of the fields: menu Fields", fresh->records.size()));
        return;
    }
    int bad = 0;
    {
        const Cards::Edit edit(now);
        for (const auto& [n, record] : fresh->records) {
            Cards::Values values = now.blank();
            for (size_t i = 0; i < same.size(); ++i) {
                const CardValue& v = (*record)[i];
                if (!same[i] || v.empty() || now.fields[*same[i]].is_formula()) {
                    continue;
                }
                const CardField& to = now.fields[*same[i]];
                values[*same[i]] = fresh->fields[i].type == to.type ? v : convert(fresh->fields[i], to, v);
                bad += values[*same[i]].empty() ? 1 : 0;
            }
            now.add(std::move(values));
        }
    }
    tell_added(fresh->records.size(), bad);
}

void Database::export_table() {
    Text missing;
    export_as(
        _s("Export"),
        {{".xlsx", "Excel"}, {".csv", "CSV"}, {".ods", "LibreOffice"}, {".html", "HTML"}, {".pdf", "PDF"}},
        [&](const std::string& ext) {
            if (ext == ".pdf") {
                const auto book = cards().workbook();
                return sheetio::dump_pdf(*book, book->sheets, &missing);
            }
            return cards().dump(ext);
        });
    tell_missing(missing);
}

}  // namespace dornix
