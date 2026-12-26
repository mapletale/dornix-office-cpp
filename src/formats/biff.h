// Formulas of binary Excel files (.xls, .xlsb) as text. In them a formula is a row of tokens in Polish
// notation, see "Ptg" in [MS-XLS] and [MS-XLSB].
#pragma once

#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "bytes.h"
#include "formula.h"
#include "value.h"

namespace dornix::biff {

// There is something in the formula that cannot be written as text.
class Unreadable : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

Err error(int number);
std::string built_in_name(int number);  // 6: Print_Area
// Characters after a byte of flags (Excel 97); moves the position after them
std::string unicode_string(ByteView data, size_t& at, size_t count);

class Decoder {
  public:
    // kind: 5 (Excel 5 and 95), 8 (Excel 97-2003) or 12 (xlsb)
    explicit Decoder(int kind, std::string codec = "cp1252") : codec(std::move(codec)), kind_(kind) {}

    std::string codec;
    std::vector<std::string> names;   // defined names in their order
    std::vector<std::string> sheets;  // names of the sheets
    struct Span {
        enum { own, gone, other_file } what = own;
        std::string first, last;
    };
    std::vector<Span> places;                              // for references to other sheets
    std::map<std::pair<int, int>, std::string> externals;  // (number of the place, number of the name): text
    struct Table {
        std::string sheet;
        Area2 area;
        int head = 1, totals = 0;
    };
    std::map<unsigned, Table> tables;

    // The formula with its "=". extra: what follows the tokens; near: the references are distances from
    // home. Throws Unreadable.
    std::string text(ByteView tokens, ByteView extra, Place home = {}, bool near = false) const;

  private:
    struct Corner {
        int r, c;
        bool rr, cr;  // relative
    };
    size_t cell_size() const { return kind_ == 5 ? 3 : kind_ == 8 ? 4 : 6; }
    int rows() const { return kind_ == 12 ? kMaxRows : kind_ == 5 ? 16384 : 65536; }
    int cols() const { return kind_ == 12 ? kMaxCols : 256; }
    Corner corner(ByteView d, size_t i) const;
    std::pair<Corner, Corner> area(ByteView d, size_t i) const;
    Corner moved(Corner p, Place home, bool near) const;
    std::string show(const Corner& a, const Corner& b) const;
    std::string prefix(size_t place) const;
    static std::string prefix(const std::string& first, const std::string& last);
    std::string table(unsigned number, unsigned flags, int c1, int c2, Place home) const;
    std::string array(ByteView d, size_t& i) const;

    int kind_;
};

}  // namespace dornix::biff
