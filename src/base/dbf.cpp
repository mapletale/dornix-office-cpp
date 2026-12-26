// Tables of dBase and FoxPro.
#include <algorithm>
#include <cmath>

#include "binary.h"
#include "cards.h"
#include "codepages.h"
#include "str.h"

namespace dornix {
namespace {

using namespace binary;

struct Column {
    std::string name;
    char kind;
    size_t size;
    int digits;
};

const char* codepage(uint8_t mark) {
    switch (mark) {
        case 0x01:
            return "cp437";
        case 0x02:
            return "cp850";
        case 0x03:
        case 0x57:
            return "cp1252";
        case 0x26:
        case 0x65:
            return "cp866";
        case 0xC9:
            return "cp1251";
        default:
            return nullptr;
    }
}

const char* guess(ByteView body) {
    const auto between = [&](uint8_t low, uint8_t high) {
        return std::count_if(body.begin(), body.end(), [&](char ch) {
            return static_cast<uint8_t>(ch) >= low && static_cast<uint8_t>(ch) <= high;
        });
    };
    return between(0x80, 0xFF) == 0                    ? "cp1252"
           : between(0x80, 0xAF) > between(0xC0, 0xFF) ? "cp866"
                                                       : "cp1251";
}

const char* type_of(char kind) {
    switch (kind) {
        case 'N':
        case 'F':
        case 'I':
        case 'B':
            return "number";
        case 'Y':
            return "money";
        case 'D':
            return "date";
        case 'L':
            return "bool";
        case 'M':
            return "memo";
        default:
            return "text";
    }
}

CardValue read(const Column& column, ByteView raw, const std::string& codec) {
    const std::string text = str::trim_end(raw, std::string_view(" \0", 2));
    const std::string bare = str::trim(text);
    switch (column.kind) {
        case 'N':
        case 'F':
            if (const auto number = str::number(bare); number && std::isfinite(*number)) {
                return *number;
            }
            return {};
        case 'I':
            return static_cast<double>(s32(raw, 0));
        case 'Y':
            return static_cast<double>(static_cast<int64_t>(u64(raw, 0))) / 10000;
        case 'B':
            return column.size == 8 && std::isfinite(f64(raw, 0)) ? CardValue(f64(raw, 0)) : CardValue();
        case 'D': {
            const auto number = bare.size() == 8 && str::is_digits(bare) ? str::integer(bare) : std::nullopt;
            const int n = static_cast<int>(number.value_or(0));
            const dates::Date day{n / 10000, n / 100 % 100, n % 100};
            return number && dates::is_valid(day) ? CardValue(day) : CardValue();
        }
        case 'L':
            return bare.empty() || bare == "?" ? CardValue()
                                               : CardValue(str::contains("TtYy", bare.substr(0, 1)));
        case 'M':
            return {};  // the texts are in another file
        default:
            return text.empty() ? CardValue() : CardValue(codepages::decode(text, codec));
    }
}

}  // namespace

DbfTable read_dbf(ByteView data) {
    const auto damaged = [] { return FormatError(_s("The file is damaged or is not a dBase table")); };
    if (data.size() < 33) {
        throw damaged();
    }
    const size_t head = u16(data, 8);
    const size_t size = u16(data, 10);
    std::vector<Column> columns;
    size_t total = 1;
    for (size_t i = 32; i + 32 <= std::min(head, data.size()) && data[i] != 0x0D; i += 32) {
        const ByteView name = part(data, i, 11);
        columns.push_back(
            {std::string(name.substr(0, name.find('\0'))), data[i + 11], u8(data, i + 16), u8(data, i + 17)});
        total += columns.back().size;
    }
    if (columns.empty() || size < total || head > data.size()) {
        throw damaged();
    }
    const char* known = codepage(u8(data, 29));
    const std::string codec = known != nullptr ? known : guess(part(data, head, size * 2000));
    DbfTable out;
    for (const Column& column : columns) {
        out.names.push_back(codepages::decode(column.name, codec));
        out.types.emplace_back(type_of(column.kind));
    }
    const size_t count = std::min<size_t>(u32(data, 4), (data.size() - head) / size);
    for (size_t r = 0; r < count; ++r) {
        const ByteView record = part(data, head + r * size, size);
        if (record.starts_with('*')) {  // deleted
            continue;
        }
        Cards::Values row;
        size_t at = 1;
        for (const Column& column : columns) {
            row.push_back(read(column, part(record, at, column.size), codec));
            at += column.size;
        }
        out.rows.push_back(std::move(row));
    }
    return out;
}

}  // namespace dornix
