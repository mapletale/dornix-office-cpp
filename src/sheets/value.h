// Values of cells: nothing, a number, TRUE or FALSE, a text, an error or a rectangle of values.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace dornix {

enum class Err : uint8_t { div0, na, name, num, ref, value, null, circ };
const char* code(Err e);  // "#DIV/0!"
std::optional<Err> error_from(std::string_view text);

class Arr;
using ArrPtr = std::shared_ptr<const Arr>;

class Value {
  public:
    Value() = default;
    Value(double v) : v_(v == 0 ? 0.0 : v) {}  // NOLINT: values are written as they are; -0 is 0
    Value(int v) : v_(static_cast<double>(v)) {}                // NOLINT
    Value(long v) : v_(static_cast<double>(v)) {}               // NOLINT
    Value(long long v) : v_(static_cast<double>(v)) {}          // NOLINT
    Value(size_t v) : v_(static_cast<double>(v)) {}             // NOLINT
    Value(bool v) : v_(v) {}                                    // NOLINT
    Value(std::string v) : v_(std::move(v)) {}                  // NOLINT
    Value(const char* v) : v_(std::string(v)) {}                // NOLINT
    Value(Err e) : v_(e) {}                                     // NOLINT
    Value(ArrPtr a) : v_(std::move(a)) {}                       // NOLINT

    bool empty() const { return v_.index() == 0; }
    bool is_number() const { return v_.index() == 1; }
    bool is_bool() const { return v_.index() == 2; }
    bool is_text() const { return v_.index() == 3; }
    bool is_error() const { return v_.index() == 4; }
    bool is_array() const { return v_.index() == 5; }

    double number() const { return *std::get_if<double>(&v_); }
    bool boolean() const { return *std::get_if<bool>(&v_); }
    const std::string& text() const { return *std::get_if<std::string>(&v_); }
    Err error() const { return *std::get_if<Err>(&v_); }
    const ArrPtr& array() const { return *std::get_if<ArrPtr>(&v_); }

    // Nothing, or a text without letters
    bool blank() const { return empty() || (is_text() && text().empty()); }
    bool operator==(const Value&) const = default;

  private:
    std::variant<std::monostate, double, bool, std::string, Err, ArrPtr> v_;
};

using Rows = std::vector<std::vector<Value>>;

// A rectangle of values
class Arr {
  public:
    Arr() = default;
    explicit Arr(Rows rows) : rows_(std::move(rows)) {}
    virtual ~Arr() = default;
    virtual int height() const { return static_cast<int>(rows_.size()); }
    virtual int width() const { return rows_.empty() ? 0 : static_cast<int>(rows_[0].size()); }
    // Cells of a sheet beyond its used part are not here.
    virtual const Rows& rows() const { return rows_; }
    virtual void each(const std::function<void(const Value&)>& visit) const;
    virtual Value at(int i, int j) const { return rows_[static_cast<size_t>(i)][static_cast<size_t>(j)]; }
    Value first() const;

  protected:
    mutable Rows rows_;
};

inline Value make_array(Rows rows) {
    return Value(ArrPtr(std::make_shared<Arr>(std::move(rows))));
}

}  // namespace dornix
