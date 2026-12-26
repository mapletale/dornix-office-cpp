#include "formula.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <unordered_map>

#include "str.h"
#include "unicode.h"

namespace dornix {
namespace {

bool digit(char c) {
    return c >= '0' && c <= '9';
}
bool latin(char c) {
    return (c | 32) >= 'a' && (c | 32) <= 'z';
}

// The characters of names: letters of any alphabet, digits, "_". Returns the length in bytes, 0 if the
// character is something else.
size_t word_char(std::string_view s, size_t i, bool first) {
    if (i >= s.size()) {
        return 0;
    }
    const auto b = static_cast<unsigned char>(s[i]);
    if (b < 0x80) {
        return latin(s[i]) || s[i] == '_' || (digit(s[i]) && !first) ? 1 : 0;
    }
    size_t n = 1;
    while (i + n < s.size() && (static_cast<unsigned char>(s[i + n]) & 0xC0) == 0x80) {
        ++n;
    }
    const Text t = wide(s.substr(i, n));
    return t.size() == 1 && unicode::is_word(t[0]) && !(first && unicode::is_digit(t[0])) ? n : 0;
}

size_t word_length(std::string_view s, size_t i, std::string_view also) {
    const size_t from = i;
    size_t n = word_char(s, i, true);
    while (n > 0) {
        i += n;
        n = word_char(s, i, false);
        if (n == 0 && i < s.size() && also.find(s[i]) != also.npos) {
            n = 1;
        }
    }
    return i - from;
}

// The start of a token of each kind; 0 if there is no such token here
struct Lexer {
    std::string_view s;
    bool comma;

    // \$?[A-Za-z]{1,3}\$?\d{1,7}
    size_t cell(size_t i) const {
        const size_t from = i;
        i += at(i) == '$' ? 1 : 0;
        const size_t letters = count(i, latin, 3);
        if (letters == 0) {
            return 0;
        }
        i += letters;
        i += at(i) == '$' ? 1 : 0;
        const size_t digits = count(i, digit, 7);
        return digits == 0 ? 0 : i + digits - from;
    }
    size_t lines(size_t i, bool (*is)(char), size_t most) const {  // $A:$C or $1:$5
        const size_t from = i;
        for (int k = 0; k < 2; ++k) {
            if (k == 1) {
                if (at(i) != ':') {
                    return 0;
                }
                ++i;
            }
            i += at(i) == '$' ? 1 : 0;
            const size_t n = count(i, is, most);
            if (n == 0) {
                return 0;
            }
            i += n;
        }
        return i - from;
    }
    bool ends_ref(size_t i) const {
        return i >= s.size() || (word_char(s, i, false) == 0 && s[i] != '(' && s[i] != '.');
    }
    size_t place(size_t i, bool strict = true) const {
        const size_t a = cell(i);
        if (a > 0) {
            if (at(i + a) == ':') {
                const size_t b = cell(i + a + 1);
                if (b > 0 && (!strict || ends_ref(i + a + 1 + b))) {
                    return a + 1 + b;
                }
            }
            if (!strict || ends_ref(i + a)) {
                return a;
            }
        }
        for (const size_t n : {lines(i, latin, 3), lines(i, digit, 40)}) {
            if (n > 0 && (!strict || ends_ref(i + n))) {
                return n;
            }
        }
        return 0;
    }
    size_t quoted(size_t i) const {  // 'My ''sheet'''
        if (at(i) != '\'') {
            return 0;
        }
        const size_t from = i++;
        while (i < s.size()) {
            if (s[i] == '\'') {
                if (at(i + 1) != '\'') {
                    return i + 1 - from;
                }
                ++i;
            }
            ++i;
        }
        return 0;
    }
    size_t sheet(size_t i) const {  // with the "!"
        size_t n = quoted(i);
        if (n > 0 && n < 3) {
            return 0;
        }
        if (n == 0) {
            n = word_length(s, i, ".");
        }
        return n > 0 && at(i + n) == '!' ? n + 1 : 0;
    }
    size_t link(size_t i) const {
        size_t n = quoted(i);
        if (n > 0) {
            const std::string_view q = s.substr(i, n);
            const size_t open = q.find('[');
            const size_t close = q.find(']');
            if (open == q.npos || close == q.npos || close < open) {
                return 0;
            }
        } else if (at(i) == '[') {
            const size_t d = count(i + 1, digit, 9);
            if (d == 0 || at(i + 1 + d) != ']') {
                return 0;
            }
            n = d + 2;
            while (true) {
                const size_t w = word_char(s, i + n, false);
                if (w == 0 && at(i + n) != '.') {
                    break;
                }
                n += std::max<size_t>(w, 1);
            }
        } else {
            return 0;
        }
        if (at(i + n) != '!') {
            return 0;
        }
        ++n;
        size_t m = place(i + n, false);
        if (m == 0) {
            m = s.substr(i + n).starts_with("#REF!") ? 5 : word_length(s, i + n, ".");
        }
        return m == 0 ? 0 : n + m;
    }
    size_t deep(size_t i) const {  // Jan:Dec!A1
        size_t n = quoted(i);
        if (n > 0) {
            const std::string_view q = s.substr(i + 1, n - 2);
            if (std::count(q.begin(), q.end(), ':') != 1 || q.front() == ':' || q.back() == ':') {
                return 0;
            }
        } else {
            n = word_length(s, i, ".");
            if (n == 0 || at(i + n) != ':') {
                return 0;
            }
            const size_t m = word_length(s, i + n + 1, ".");
            if (m == 0) {
                return 0;
            }
            n += 1 + m;
        }
        if (at(i + n) != '!') {
            return 0;
        }
        const size_t c = cell(i + n + 1);
        if (c == 0) {
            return 0;
        }
        const size_t p = place(i + n + 1);
        return p == 0 ? 0 : n + 1 + p;
    }
    size_t number(size_t i) const {
        const size_t from = i;
        const size_t whole = count(i, digit, s.size());
        i += whole;
        if (comma) {
            if (whole > 0 && (at(i) == '.' || at(i) == ',') && digit(at(i + 1))) {
                i += 1 + count(i + 1, digit, s.size());
            } else if (whole == 0) {
                if (at(i) != '.' || !digit(at(i + 1))) {
                    return 0;
                }
                i += 1 + count(i + 1, digit, s.size());
            }
        } else {
            if (whole == 0 && (at(i) != '.' || !digit(at(i + 1)))) {
                return 0;
            }
            if (at(i) == '.') {
                i += 1 + count(i + 1, digit, s.size());
            }
        }
        if (at(i) == 'e' || at(i) == 'E') {
            size_t k = i + 1;
            k += at(k) == '-' || at(k) == '+' ? 1 : 0;
            const size_t n = count(k, digit, s.size());
            if (n > 0) {
                i = k + n;
            }
        }
        return i - from;
    }

    char at(size_t i) const { return i < s.size() ? s[i] : '\0'; }
    size_t count(size_t i, bool (*is)(char), size_t most) const {
        size_t n = 0;
        while (n < most && i + n < s.size() && is(s[i + n])) {
            ++n;
        }
        return n;
    }

    Token next(size_t i) const {
        const auto make = [&](Tok kind, size_t n) { return Token{kind, std::string(s.substr(i, n)), i}; };
        size_t n = 0;
        while (i + n < s.size()) {
            if (std::string_view(" \t\r\n").find(s[i + n]) != std::string_view::npos) {
                ++n;
            } else if (s.substr(i + n, 2) == "\u00a0") {
                n += 2;
            } else {
                break;
            }
        }
        if (n > 0) {
            return make(Tok::space, n);
        }
        if (s[i] == '"') {
            for (n = 1; i + n < s.size(); ++n) {
                if (s[i + n] == '"') {
                    if (at(i + n + 1) != '"') {
                        return make(Tok::string, n + 1);
                    }
                    ++n;
                }
            }
        }
        if (s[i] == '#') {
            for (const Err e :
                 {Err::div0, Err::na, Err::name, Err::num, Err::ref, Err::value, Err::null, Err::circ}) {
                if (s.substr(i).starts_with(code(e))) {
                    return make(Tok::error, std::string_view(code(e)).size());
                }
            }
        }
        if ((n = link(i)) > 0) {
            return make(Tok::link, n);
        }
        if ((n = deep(i)) > 0) {
            return make(Tok::deep, n);
        }
        const size_t head = sheet(i);
        if ((n = place(i + head)) > 0) {
            return make(Tok::ref, head + n);
        }
        if (head > 0 && s.substr(i + head).starts_with("#REF!")) {
            return make(Tok::bad_ref, head + 5);
        }
        if (head > 0 && (n = place(i)) > 0) {
            return make(Tok::ref, n);
        }
        if ((n = number(i)) > 0) {
            return make(Tok::number, n);
        }
        if ((n = word_length(s, i, ".")) > 0) {
            size_t k = i + n;
            while (k < s.size() && (s[k] == ' ' || s[k] == '\t' || s[k] == '\n' || s[k] == '\r')) {
                ++k;
            }
            if (at(k) == '(') {
                return make(Tok::func, n);
            }
        }
        if ((n = word_length(s, i, ".?")) > 0) {
            return make(Tok::name, n);
        }
        if (s[i] == '\\') {
            n = 1;
            while (const size_t w = word_char(s, i + n, false)) {
                n += w;
            }
            if (n > 1 && !digit(at(i + 1))) {
                return make(Tok::name, n);
            }
        }
        for (const std::string_view op : {"<=", ">=", "<>"}) {
            if (s.substr(i).starts_with(op)) {
                return make(Tok::op, 2);
            }
        }
        if (std::string_view("-+*/^&=<>%(){},;:\\").find(s[i]) != std::string_view::npos) {
            return make(Tok::op, 1);
        }
        throw FormulaError("unexpected character: " + str::part(s.substr(i), 0, 1), i);
    }
};

// ---------------------------------------------------------------- parser
int priority(const std::string& op) {
    if (op == "=" || op == "<>" || op == "<" || op == ">" || op == "<=" || op == ">=") {
        return 1;
    }
    return op == "&" ? 2 : op == "+" || op == "-" ? 3 : op == "*" || op == "/" ? 4 : op == "^" ? 5 : 0;
}

bool is_place(const Node& n) {  // what can be a reference
    return n.kind == Node::cell || n.kind == Node::range || n.kind == Node::name || n.kind == Node::call ||
           n.kind == Node::join || n.kind == Node::cross;
}

NodePtr make(Node::Kind kind, std::string text, std::vector<NodePtr> kids) {
    auto n = std::make_shared<Node>();
    n->kind = kind;
    n->text = std::move(text);
    n->kids = std::move(kids);
    return n;
}
NodePtr make(Value v) {
    auto n = std::make_shared<Node>();
    n->kind = Node::val;
    n->value = std::move(v);
    return n;
}

class Parser {
  public:
    explicit Parser(std::string_view text) : end_(text.size()) {
        for (Token& t : tokens(text)) {
            if (t.kind != Tok::space) {
                tokens_.push_back(std::move(t));
            }
        }
        if (tokens_.empty()) {
            throw FormulaError("empty formula");
        }
        tokens_.push_back({Tok::end, "", end_});
    }

    NodePtr all() {
        NodePtr n = expression(0);
        if (peek().kind != Tok::end) {
            throw FormulaError("unexpected: " + peek().text, peek().at);
        }
        return n;
    }

  private:
    const Token& peek() const { return tokens_[std::min(at_, tokens_.size() - 1)]; }
    const Token& next() {
        const Token& t = peek();
        ++at_;
        return t;
    }

    struct Deeper {
        explicit Deeper(int& depth) : depth_(depth) {
            if (++depth_ > 250) {
                --depth_;
                throw FormulaError("the formula is too deep");
            }
        }
        ~Deeper() { --depth_; }
        int& depth_;
    };

    NodePtr expression(int level) {
        const Deeper deeper(depth_);
        NodePtr left = unary();
        while (true) {
            const Token& t = peek();
            const int p = t.kind == Tok::op ? priority(t.text) : 0;
            if (p <= level) {
                return left;
            }
            const std::string op = next().text;
            left = make(Node::bin, op, {left, expression(p)});
        }
    }

    NodePtr unary() {
        const Deeper deeper(depth_);
        if (peek().op("+") || peek().op("-")) {
            const bool minus = next().text == "-";
            NodePtr n = unary();  // Excel: -2^2 is 4, the sign goes first
            return minus ? make(Node::neg, "", {n}) : n;
        }
        NodePtr n = atom();
        while (is_place(*n)) {  // A1:INDEX(...) and A1:B9 B2:C3
            const Tok k = peek().kind;
            if (peek().op(":")) {
                next();
                n = make(Node::join, "", {n, atom()});
            } else if (k == Tok::ref || k == Tok::name || k == Tok::func) {
                n = make(Node::cross, "", {n, atom()});
            } else {
                break;
            }
        }
        while (peek().op("%")) {
            next();
            n = make(Node::pct, "", {n});
        }
        return n;
    }

    NodePtr atom() {
        const Token t = next();
        switch (t.kind) {
            case Tok::number:
                return make(Value(std::strtod(t.text.c_str(), nullptr)));
            case Tok::string:
                return make(Value(str::replace(t.text.substr(1, t.text.size() - 2), "\"\"", "\"")));
            case Tok::error:
                return make(Value(*error_from(t.text)));
            case Tok::bad_ref:
                return make(Value(Err::ref));
            case Tok::ref:
                return reference(t.text, t.at);
            case Tok::link:
                return make(Node::link, "", {});
            case Tok::deep: {
                const size_t bang = t.text.rfind('!');
                const std::string sheets = str::trim(t.text.substr(0, bang), "'");
                std::string ref = t.text.substr(bang + 1);
                if (ref.find(':') == ref.npos) {
                    ref += ":" + ref;
                }
                Node n = *reference(ref, t.at);
                n.kind = Node::deep;
                n.sheet = sheets.substr(0, sheets.find(':'));
                n.last_sheet = sheets.substr(sheets.find(':') + 1);
                return std::make_shared<Node>(std::move(n));
            }
            case Tok::func:
                return call(t.text);
            case Tok::name: {
                const std::string up = str::upper(t.text);
                if (up == "TRUE" || up == "FALSE") {
                    return make(Value(up == "TRUE"));
                }
                return make(Node::name, t.text, {});
            }
            default:
                break;
        }
        if (t.op("(")) {
            NodePtr n = expression(0);
            if (peek().op(",") || peek().op(";")) {  // (A1:A3,C1:C3): several areas
                std::vector<NodePtr> all = {n};
                while (peek().op(",") || peek().op(";")) {
                    next();
                    all.push_back(expression(0));
                }
                n = make(Node::areas, "", std::move(all));
            }
            const Token& close = next();
            if (!close.op(")")) {
                throw FormulaError("expected )", close.at);
            }
            return n;
        }
        if (t.op("{")) {
            return array();
        }
        throw FormulaError("something is missing", t.at);
    }

    static NodePtr reference(const std::string& s, size_t pos) {
        auto [sheet, ref] = split_ref(s);
        const auto area = parse_range(ref);
        if (!area) {
            throw FormulaError("no such cell: " + ref, pos);
        }
        auto n = std::make_shared<Node>();
        n->kind = ref.find(':') != ref.npos ? Node::range : Node::cell;
        n->sheet = sheet;
        n->area = *area;
        return n;
    }

    NodePtr call(const std::string& typed) {
        std::string name = str::upper(typed);
        for (const std::string_view prefix : {"_XLFN.", "_XLWS."}) {
            if (name.starts_with(prefix)) {
                name.erase(0, prefix.size());
            }
        }
        const Token& open = next();
        if (!open.op("(")) {
            throw FormulaError("expected (", open.at);
        }
        std::vector<NodePtr> args;
        if (peek().op(")")) {
            next();
            return make(Node::call, name, {});
        }
        while (true) {
            if (peek().op(",") || peek().op(";") || peek().op(")")) {
                args.push_back(nullptr);
            } else {
                args.push_back(expression(0));
            }
            const Token& t = next();
            if (t.op(")")) {
                return make(Node::call, name, std::move(args));
            }
            if (!t.op(",") && !t.op(";")) {
                throw FormulaError("expected )", t.at);
            }
        }
    }

    NodePtr array() {
        Rows rows(1);
        while (true) {
            bool minus = false;
            while (peek().op("-") || peek().op("+")) {
                minus = (next().text == "-") != minus;
            }
            const NodePtr n = atom();
            if (n->kind != Node::val || n->value.is_array()) {
                throw FormulaError("only values can be in { }", peek().at);
            }
            rows.back().push_back(minus && n->value.is_number() ? Value(-n->value.number()) : n->value);
            const Token& t = next();
            if (t.op(";")) {
                rows.emplace_back();
            } else if (t.op("}")) {
                for (const auto& row : rows) {
                    if (row.size() != rows[0].size()) {
                        throw FormulaError("rows of different length", t.at);
                    }
                }
                return make(make_array(std::move(rows)));
            } else if (!t.op(",") && !t.op("\\")) {
                throw FormulaError("expected }", t.at);
            }
        }
    }

    std::vector<Token> tokens_;
    size_t at_ = 0;
    size_t end_;
    int depth_ = 0;
};

// ---------------------------------------------------------------- moving references
struct Part {
    bool col_fixed = false;
    int col = -1;  // -1: there is none
    bool row_fixed = false;
    int row = -1;
    bool operator==(const Part&) const = default;
};
using Parts = std::vector<Part>;

Parts read_parts(const std::string& ref) {
    Parts out;
    for (const std::string& p : str::split(ref, ':')) {
        Part x;
        size_t i = 0;
        const bool dollar = i < p.size() && p[i] == '$';
        i += dollar ? 1 : 0;
        const size_t from = i;
        while (i < p.size() && latin(p[i])) {
            ++i;
        }
        if (i > from) {
            x.col_fixed = dollar;
            x.col = col_index(std::string_view(p).substr(from, i - from));
            if (i < p.size() && p[i] == '$') {
                x.row_fixed = true;
                ++i;
            }
        } else {
            x.row_fixed = dollar;
        }
        if (i < p.size()) {
            x.row = std::atoi(p.c_str() + i) - 1;
        }
        out.push_back(x);
    }
    return out;
}

std::string write_parts(const Parts& parts) {
    std::string out;
    for (const Part& p : parts) {
        if (!out.empty()) {
            out += ':';
        }
        if (p.col >= 0) {
            out += p.col_fixed ? "$" : "";
            out += col_name(p.col);
        }
        if (p.row >= 0) {
            out += p.row_fixed ? "$" : "";
            out += std::to_string(p.row + 1);
        }
    }
    return out;
}

// change() edits the parts of every reference; false: it is #REF! now.
std::string rewrite(const std::string& text,
                    const std::function<bool(const std::optional<std::string>&, Parts&)>& change) {
    if (text.empty() || text[0] != '=') {
        return text;
    }
    std::vector<Token> all;
    try {
        all = tokens(std::string_view(text).substr(1));
    } catch (const FormulaError&) {
        return text;
    }
    std::string out = "=";
    for (const Token& t : all) {
        if (t.kind != Tok::ref) {
            out += t.text;
            continue;
        }
        const auto [sheet, ref] = split_ref(t.text);
        const Parts before = read_parts(ref);
        Parts parts = before;
        const bool alive = change(sheet, parts);
        if (alive && parts == before) {
            out += t.text;
            continue;
        }
        const size_t bang = t.text.rfind('!');
        out += bang == t.text.npos ? "" : t.text.substr(0, bang + 1);
        out += alive ? write_parts(parts) : "#REF!";
    }
    return out;
}

}  // namespace

const char* code(Err e) {
    constexpr const char* kCodes[] = {"#DIV/0!", "#N/A",    "#NAME?", "#NUM!",
                                      "#REF!",   "#VALUE!", "#NULL!", "#CIRC!"};
    return kCodes[static_cast<size_t>(e)];
}

std::optional<Err> error_from(std::string_view text) {
    for (const Err e :
         {Err::div0, Err::na, Err::name, Err::num, Err::ref, Err::value, Err::null, Err::circ}) {
        if (text == code(e)) {
            return e;
        }
    }
    return std::nullopt;
}

void Arr::each(const std::function<void(const Value&)>& visit) const {
    for (const auto& row : rows()) {
        for (const Value& v : row) {
            visit(v);
        }
    }
}

Value Arr::first() const {
    return height() > 0 && width() > 0 ? at(0, 0) : Value();
}

std::string col_name(int c) {
    std::string s;
    for (++c; c > 0; c = (c - 1) / 26) {
        s.insert(s.begin(), static_cast<char>('A' + (c - 1) % 26));
    }
    return s;
}

int col_index(std::string_view name) {
    int n = 0;
    for (const char ch : name) {
        n = std::min(n, 1 << 24) * 26 + (ch & ~32) - 64;
    }
    return n - 1;
}

std::string cell_name(int r, int c) {
    return col_name(c) + std::to_string(r + 1);
}

std::string range_name(const Area2& a) {
    return a.single() ? cell_name(a.r1, a.c1) : cell_name(a.r1, a.c1) + ":" + cell_name(a.r2, a.c2);
}

std::optional<Place> parse_cell(std::string_view text) {
    const std::string s = str::trim(text);
    const Lexer lexer{s, false};
    if (s.empty() || lexer.cell(0) != s.size()) {
        return std::nullopt;
    }
    const Parts p = read_parts(s);
    if (p[0].row < 0 || p[0].row >= kMaxRows || p[0].col >= kMaxCols) {
        return std::nullopt;
    }
    return Place{p[0].row, p[0].col};
}

std::optional<Area2> parse_range(std::string_view text) {
    const std::string s = str::replace(str::trim(text), "$", "");
    const size_t colon = s.find(':');
    const std::string a = s.substr(0, colon);
    const std::string b = colon == s.npos ? "" : s.substr(colon + 1);
    const auto letters = [](const std::string& x) {
        return !x.empty() && x.size() <= 3 && std::all_of(x.begin(), x.end(), latin);
    };
    if (letters(a) && letters(b)) {
        const auto [lo, hi] = std::minmax({col_index(a), col_index(b)});
        return hi < kMaxCols ? std::optional(Area2{0, lo, kMaxRows - 1, hi}) : std::nullopt;
    }
    if (str::is_digits(a) && str::is_digits(b)) {
        if (a.size() > 7 || b.size() > 7) {
            return std::nullopt;
        }
        const auto [lo, hi] = std::minmax({std::atoi(a.c_str()) - 1, std::atoi(b.c_str()) - 1});
        return lo >= 0 && hi < kMaxRows ? std::optional(Area2{lo, 0, hi, kMaxCols - 1}) : std::nullopt;
    }
    const auto p = parse_cell(a);
    const auto q = parse_cell(b.empty() ? a : b);
    if (!p || !q) {
        return std::nullopt;
    }
    return Area2{std::min(p->r, q->r), std::min(p->c, q->c), std::max(p->r, q->r), std::max(p->c, q->c)};
}

std::string quote_sheet(const std::string& name) {
    const bool plain = !name.empty() && word_length(name, 0, "") == name.size() &&
                       Lexer{name, false}.cell(0) != name.size() &&
                       !((name[0] == 'r' || name[0] == 'R' || name[0] == 'c' || name[0] == 'C') &&
                         (name.size() == 1 || str::is_digits(std::string_view(name).substr(1))));
    return plain ? name : "'" + str::replace(name, "'", "''") + "'";
}

std::vector<Token> tokens(std::string_view text, bool comma) {
    std::vector<Token> out;
    const Lexer lexer{text, comma};
    for (size_t i = 0; i < text.size(); i += out.back().text.size()) {
        out.push_back(lexer.next(i));
    }
    return out;
}

std::pair<std::optional<std::string>, std::string> split_ref(const std::string& text) {
    const size_t bang = text.rfind('!');
    if (bang == text.npos) {
        return {std::nullopt, text};
    }
    std::string sheet = text.substr(0, bang);
    if (sheet.size() >= 2 && sheet[0] == '\'') {
        sheet = str::replace(sheet.substr(1, sheet.size() - 2), "''", "'");
    }
    return {sheet, text.substr(bang + 1)};
}

NodePtr parse(const std::string& text) {
    static std::unordered_map<std::string, NodePtr> known;
    const auto found = known.find(text);
    if (found != known.end()) {
        return found->second;
    }
    NodePtr n = Parser(std::string_view(text).substr(!text.empty() && text[0] == '=' ? 1 : 0)).all();
    if (known.size() > 200000) {
        known.clear();
    }
    known.emplace(text, n);
    return n;
}

std::string shift(const std::string& text, int dr, int dc) {
    return rewrite(text, [&](const auto&, Parts& parts) {
        for (Part& p : parts) {
            if (p.col >= 0 && !p.col_fixed) {
                p.col += dc;
                if (p.col < 0 || p.col >= kMaxCols) {
                    return false;
                }
            }
            if (p.row >= 0 && !p.row_fixed) {
                p.row += dr;
                if (p.row < 0 || p.row >= kMaxRows) {
                    return false;
                }
            }
        }
        return true;
    });
}

std::optional<std::pair<int, int>> slide(int lo, int hi, int at, int n) {
    if (n >= 0) {
        return std::pair(lo >= at ? lo + n : lo, hi >= at ? hi + n : hi);
    }
    const int end = at - n;
    if (lo >= at && hi < end) {
        return std::nullopt;
    }
    return std::pair(lo < at ? lo : lo < end ? at : lo + n, hi < at ? hi : hi < end ? at - 1 : hi + n);
}

std::string insert_lines(const std::string& text, const std::string& home, const std::string& sheet,
                         bool rows, int at, int n) {
    const int limit = rows ? kMaxRows : kMaxCols;
    return rewrite(text, [&](const std::optional<std::string>& where, Parts& parts) {
        if (!str::same(where ? *where : home, sheet)) {
            return true;
        }
        const auto line = [&](Part& p) -> int& { return rows ? p.row : p.col; };
        if (line(parts[0]) < 0) {
            return true;
        }
        const bool straight = line(parts.front()) <= line(parts.back());
        const auto [lo, hi] = std::minmax({line(parts.front()), line(parts.back())});
        const auto now = slide(lo, hi, at, n);
        if (!now || now->first >= limit) {
            return false;
        }
        const int first = now->first;
        const int last = std::min(now->second, limit - 1);
        line(parts.front()) = straight ? first : last;
        line(parts.back()) = straight ? last : first;
        if (parts.size() == 1) {
            line(parts[0]) = first;
        }
        return true;
    });
}

std::string move_block(const std::string& text, const std::string& home, const std::string& sheet,
                       const Area2& area, int dr, int dc) {
    return rewrite(text, [&](const std::optional<std::string>& where, Parts& parts) {
        if (!str::same(where ? *where : home, sheet) ||
            !std::all_of(parts.begin(), parts.end(), [&](const Part& p) {
                return p.row >= 0 && p.col >= 0 && area.contains(p.row, p.col);
            })) {
            return true;
        }
        for (Part& p : parts) {
            p.row += dr;
            p.col += dc;
        }
        return true;
    });
}

std::string rename_sheet(const std::string& text, const std::string& old,
                         const std::optional<std::string>& now) {
    if (text.empty() || text[0] != '=' || text.find('!') == text.npos) {
        return text;
    }
    std::vector<Token> all;
    try {
        all = tokens(std::string_view(text).substr(1));
    } catch (const FormulaError&) {
        return text;
    }
    std::string out = "=";
    for (const Token& t : all) {
        if (t.kind == Tok::ref && t.text.find('!') != t.text.npos) {
            const auto [sheet, ref] = split_ref(t.text);
            if (str::same(*sheet, old)) {
                out += now ? quote_sheet(*now) + "!" + ref : "#REF!";
                continue;
            }
        }
        out += t.text;
    }
    return out;
}

std::pair<std::string, size_t> cycle_dollars(const std::string& text, size_t pos) {
    if (text.empty() || text[0] != '=') {
        return {text, pos};
    }
    const Lexer lexer{text, false};
    for (size_t i = 1; i < text.size(); ++i) {
        // Not in the middle of a word
        if (latin(text[i - 1]) || digit(text[i - 1]) || text[i - 1] == '_' || text[i - 1] == '$' ||
            static_cast<unsigned char>(text[i - 1]) >= 0x80) {
            continue;
        }
        const size_t n = lexer.cell(i);
        if (n == 0 || word_char(text, i + n, false) > 0 || lexer.at(i + n) == '(') {
            continue;
        }
        if (i <= pos && pos <= i + n) {
            Parts p = read_parts(text.substr(i, n));
            const bool c = p[0].col_fixed, r = p[0].row_fixed;
            p[0].col_fixed = c == r ? !c : !c && r;
            p[0].row_fixed = c == r ? !r : false;
            if (c && r) {
                p[0].col_fixed = false;
                p[0].row_fixed = true;
            }
            const std::string now = write_parts(p);
            return {text.substr(0, i) + now + text.substr(i + n), i + now.size()};
        }
        i += n;
    }
    return {text, pos};
}

std::string localize(const std::string& text, const Names& names, bool comma) {
    if (text.empty() || text[0] != '=' || (names.empty() && !comma)) {
        return text;
    }
    std::vector<Token> all;
    try {
        all = tokens(std::string_view(text).substr(1));
    } catch (const FormulaError&) {
        return text;
    }
    std::string out = "=";
    int depth = 0;
    for (Token& t : all) {
        std::string& s = t.text;
        if (t.kind == Tok::func || t.kind == Tok::name) {
            const std::string up = str::upper(s);
            const auto found = names.find(up);
            if (found != names.end() && (t.kind == Tok::func || up == "TRUE" || up == "FALSE")) {
                s = found->second;
            }
        } else if (comma && t.kind == Tok::number) {
            s = str::replace(s, ".", ",");
        } else if (t.kind == Tok::op) {
            depth += s == "{" ? 1 : s == "}" ? -1 : 0;
            if (s == "," && comma) {
                s = depth > 0 ? "\\" : ";";
            }
        }
        out += s;
    }
    return out;
}

std::string delocalize(const std::string& text, const Names& names, bool comma) {
    if (text.empty() || text[0] != '=') {
        return text;
    }
    std::string out = "=";
    int depth = 0;
    for (Token& t : tokens(std::string_view(text).substr(1), comma)) {
        std::string& s = t.text;
        if (t.kind == Tok::func || t.kind == Tok::name) {
            const std::string up = str::upper(s);
            const auto found = names.find(up);
            const std::string& english = found == names.end() ? up : found->second;
            if (t.kind == Tok::func || english == "TRUE" || english == "FALSE") {
                s = english;
            }
        } else if (t.kind == Tok::ref) {
            const size_t bang = s.rfind('!');
            const size_t from = bang == s.npos ? 0 : bang + 1;
            s = s.substr(0, from) + str::upper(s.substr(from));
        } else if (t.kind == Tok::number) {
            s = str::replace(s, ",", ".");
        } else if (t.kind == Tok::op) {
            depth += s == "{" ? 1 : s == "}" ? -1 : 0;
            if ((s == ";" && depth == 0) || (s == "\\" && depth > 0)) {
                s = ",";
            }
        }
        out += s;
    }
    return out;
}

}  // namespace dornix
