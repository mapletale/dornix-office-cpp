// The database: records with fields, kept in one JSON file; reading CSV, workbooks and dBase.
#pragma once

#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

#include "dates.h"
#include "file_doc.h"
#include "value.h"
#include "workbook.h"

namespace dornix {

// Nothing, a number, yes or no, a text, a date or an error of a formula
class CardValue {
  public:
    CardValue() = default;
    CardValue(double v) : v_(v) {}                // NOLINT: values are written as they are
    CardValue(bool v) : v_(v) {}                  // NOLINT
    CardValue(std::string v) : v_(std::move(v)) {}  // NOLINT
    CardValue(const char*) = delete;
    CardValue(const dates::Date& v) : v_(v) {}    // NOLINT
    CardValue(Err v) : v_(v) {}                   // NOLINT

    const double* number() const { return std::get_if<double>(&v_); }
    const bool* boolean() const { return std::get_if<bool>(&v_); }
    const std::string* text() const { return std::get_if<std::string>(&v_); }
    const dates::Date* date() const { return std::get_if<dates::Date>(&v_); }
    const Err* error() const { return std::get_if<Err>(&v_); }
    bool empty() const { return v_.index() == 0 || (text() != nullptr && text()->empty()); }
    bool is_no() const { return empty() || (boolean() != nullptr && !*boolean()); }  // empty or not checked
    bool operator==(const CardValue&) const = default;

  private:
    std::variant<std::monostate, double, bool, std::string, dates::Date, Err> v_;
};

class Misfit : public std::runtime_error {  // a value of another type; the text is for the person
    using std::runtime_error::runtime_error;
};

struct CardField {
    std::string name;
    std::string type = "text";
    std::vector<std::string> choices = {};
    std::string formula = {};  // [Price]*[Count] with English names of functions
    std::optional<int> digits = {};
    int width = 0;
    bool hidden = false;
    std::string usual = {};  // the value for new records; "=": today
    bool operator==(const CardField&) const = default;

    bool is_formula() const { return type == "formula"; }
    bool is_numeric() const { return type == "number" || type == "money" || type == "formula"; }
    std::string number_format() const;
    std::string show(const CardValue& v) const;
    std::string edit_text(const CardValue& v) const;  // as it is typed
    CardValue read(const std::string& text) const;    // throws Misfit
};

using Names2 = std::vector<std::pair<std::string, std::string>>;  // (id, how it is called)
Names2 field_types();
Names2 card_operations();  // of conditions
Names2 card_totals();
bool is_yes(const std::string& text);
// A name for a field: it stands in square brackets in formulas.
std::string clean_field_name(const std::string& text);
CardValue convert(const CardField& from, const CardField& to, const CardValue& v);

struct CardTest {
    std::string field, operation, text;
    bool operator==(const CardTest&) const = default;
};
struct CardOrder {
    std::string field;
    bool descending = false;
    bool operator==(const CardOrder&) const = default;
};
struct CardQuery {
    std::vector<CardTest> tests;
    bool any = false;  // one condition is enough
    std::vector<CardOrder> order;
    bool operator==(const CardQuery&) const = default;
};
struct CardReport {
    std::string title;
    std::vector<std::string> fields;
    std::string group;                          // a field, or empty
    std::map<std::string, std::string> totals;  // field: sum, avg, count, min, max
    bool details = true;                        // records too, not only totals
    bool operator==(const CardReport&) const = default;
};

class Cards final : public FileDoc {
  public:
    using Values = std::vector<CardValue>;
    using Record = std::shared_ptr<const Values>;
    using Table = std::vector<std::vector<std::string>>;

    Cards();
    ~Cards() override;

    std::vector<CardField> fields;
    std::map<int, Record> records;  // by number, one value for every field
    CardQuery query;                // which are shown and in what order
    std::map<std::string, CardQuery> queries;
    std::map<std::string, CardReport> reports;

    std::string usual_ext() const override { return ".dxdb"; }
    void load(ByteView data, const std::string& ext) override;
    Bytes dump(const std::string& ext) override;
    bool is_empty() const override { return records.empty() && fields.size() <= 1; }
    void changed() override { shown_.reset(); }

    // ------------------------------------------------------------ values
    std::optional<size_t> index(const std::string& name) const;
    CardValue value(int number, size_t field) const;  // calculated if it is a formula
    std::string text(int number, size_t field) const { return fields[field].show(value(number, field)); }
    std::string read_formula(const std::string& typed) const;  // in the stored form; throws FormulaError
    std::string show_formula(const CardField& field) const;
    // Records that pass the filter, in the chosen order
    const std::vector<int>& shown() const;

    // ------------------------------------------------------------ changes, inside of an Edit
    int add(std::optional<Values> values = std::nullopt);
    Values blank() const;
    void set(int number, size_t field, CardValue v);
    // Another name or type. Values that do not fit the new type are lost: see misfits().
    void set_field(size_t i, const CardField& field);
    int misfits(size_t i, const CardField& field) const;
    void add_field(size_t at, const CardField& field);
    void delete_field(size_t i);
    void move_field(size_t from, size_t to);

    // ------------------------------------------------------------ tables and reports
    Table table() const;        // of what is shown, with the headings
    Table list_table() const;   // without hidden fields
    std::shared_ptr<Workbook> workbook() const;  // numbers and dates as such
    struct Line {
        enum Kind { title, head, row, group, total, gap } kind;
        std::vector<std::string> texts;
    };
    std::vector<Line> report(const CardReport& about) const;
    std::string total(const std::string& how, const std::vector<int>& numbers, size_t field) const;

  private:
    struct Key;
    struct Calculator;
    void load_json(ByteView data);
    void load_table(ByteView data, const std::string& ext);
    void take_rows(const std::vector<std::string>& names, std::vector<Values> rows,
                   const std::vector<std::string>& types = {});
    static Key key(const CardValue& v);
    std::function<bool(int)> tester(const CardTest& test) const;
    Table table_of(const std::vector<size_t>& cols) const;
    void change_records(const std::function<void(Values&)>& change);

    int last_ = 0;
    mutable std::optional<std::vector<int>> shown_;
    mutable std::unique_ptr<Calculator> calculator_;
};

struct DbfTable {
    std::vector<std::string> names, types;
    std::vector<Cards::Values> rows;
};
DbfTable read_dbf(ByteView data);  // dBase III/IV or FoxPro; throws FormatError

Bytes csv_of(const Cards::Table& rows);
Bytes html_of(const std::string& title, const Cards::Table& rows);

}  // namespace dornix
