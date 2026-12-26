#include "engine.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "numfmt.h"
#include "str.h"

namespace dornix {
namespace {

double apply_number(char op, double a, double b) {
    double v = 0;
    switch (op) {
        case '+':
            v = a + b;
            break;
        case '-':
            v = a - b;
            break;
        case '*':
            v = a * b;
            break;
        case '/':
            if (b == 0) {
                fail(Err::div0);
            }
            v = a / b;
            break;
        default:
            if (a == 0 && b == 0) {
                fail(Err::num);
            }
            if (a == 0 && b < 0) {
                fail(Err::div0);
            }
            v = std::pow(a, b);
    }
    if ((op == '+' || op == '-') && v != 0 && std::fabs(v) < 1e-15 * std::max(std::fabs(a), std::fabs(b))) {
        return 0;  // 0.1+0.2-0.3, as in Excel
    }
    return finite(v);
}

Value apply(const std::string& op, const Value& a, const Value& b) {
    if (op.size() == 1 && std::string_view("+-*/^").find(op[0]) != std::string_view::npos) {
        const double x = to_number(a);
        return apply_number(op[0], x, to_number(b));
    }
    if (op == "&") {
        const std::string x = to_text(a);
        return x + to_text(b);
    }
    const int r = compare(a, b);
    return op == "="    ? r == 0
           : op == "<>" ? r != 0
           : op == "<"  ? r < 0
           : op == ">"  ? r > 0
           : op == "<=" ? r <= 0
                        : r >= 0;
}

Value good(const Value& v) {
    if (v.is_error()) {
        fail(v.error());
    }
    return v;
}

void each_of(const Value& v, const std::function<void(const Value&)>& visit) {
    if (v.is_array()) {
        v.array()->each(visit);
    } else {
        visit(v);
    }
}

}  // namespace

const Range* range_of(const Value& v) {
    return v.is_array() ? dynamic_cast<const Range*>(v.array().get()) : nullptr;
}

// ---------------------------------------------------------------- ranges
Area2 Range::used() const {
    const auto [h, w] = sheet.size();
    return {area.r1, area.c1, std::min(area.r2, h - 1), std::min(area.c2, w - 1)};
}

const Rows& Range::rows() const {
    if (!taken_) {
        const Area2 u = used();
        for (int r = u.r1; r <= std::max(u.r2, u.r1); ++r) {
            std::vector<Value> row;
            for (int c = u.c1; c <= std::max(u.c2, u.c1); ++c) {
                row.push_back(engine.value(sheet, r, c));
            }
            rows_.push_back(std::move(row));
        }
        taken_ = true;
    }
    return rows_;
}

void Range::each(const std::function<void(const Value&)>& visit) const {
    if (!taken_) {
        const Area2 u = used();
        if (u.r2 < u.r1 || u.c2 < u.c1) {
            return;
        }
        if (static_cast<double>(u.height()) * u.width() >
            4.0 * static_cast<double>(sheet.cells.size()) + 64) {
            std::vector<Place> there;  // it is mostly empty
            for (const auto& [p, cell] : sheet.cells) {
                if (u.contains(p.r, p.c)) {
                    there.push_back(p);
                }
            }
            std::sort(there.begin(), there.end());
            for (const Place& p : there) {
                visit(engine.value(sheet, p.r, p.c));
            }
            return;
        }
        for (int r = u.r1; r <= u.r2; ++r) {
            for (int c = u.c1; c <= u.c2; ++c) {
                visit(engine.value(sheet, r, c));
            }
        }
        return;
    }
    Arr::each(visit);
}

// ---------------------------------------------------------------- values
double to_number(const Value& v) {
    if (v.is_number()) {
        return v.number();
    }
    if (v.empty()) {
        return 0;
    }
    if (v.is_bool()) {
        return v.boolean() ? 1 : 0;
    }
    if (v.is_error()) {
        fail(v.error());
    }
    if (v.is_array()) {
        return to_number(v.array()->first());
    }
    if (!str::is_blank(v.text())) {
        const Value n = numfmt::parse_input(v.text()).value;
        if (n.is_number()) {
            return n.number();
        }
    }
    fail(Err::value);
}

std::string to_text(const Value& v) {
    if (v.is_text()) {
        return v.text();
    }
    if (v.empty()) {
        return "";
    }
    if (v.is_error()) {
        fail(v.error());
    }
    if (v.is_array()) {
        return to_text(v.array()->first());
    }
    if (v.is_bool()) {
        return numfmt::bool_text(v.boolean());
    }
    return numfmt::precise(std::strtod(str::format("%.15g", v.number()).c_str(), nullptr));
}

bool to_bool(const Value& v) {
    if (v.is_bool()) {
        return v.boolean();
    }
    if (v.is_text()) {
        const std::string up = str::upper(v.text());
        if (numfmt::is_true_word(up)) {
            return true;
        }
        if (numfmt::is_false_word(up)) {
            return false;
        }
        fail(Err::value);
    }
    return to_number(v) != 0;
}

Order order(const Value& v) {
    if (v.is_bool()) {
        return {2, v.boolean() ? 1.0 : 0.0, ""};
    }
    if (v.is_text()) {
        return {1, 0, str::lower(v.text())};
    }
    return {0, v.is_number() ? v.number() : 0, ""};
}

int compare(const Value& a, const Value& b) {
    good(a);
    good(b);
    if (a.is_number() && b.is_number()) {
        const double x = a.number(), y = b.number();
        if (x == y || std::fabs(x - y) <= 1e-15 * std::max(std::fabs(x), std::fabs(y))) {
            return 0;
        }
        return x < y ? -1 : 1;
    }
    const auto filled = [](const Value& v, const Value& other) -> Value {
        return !v.empty() ? v : other.is_text() ? Value("") : other.is_bool() ? Value(false) : Value(0);
    };
    const Order x = order(filled(a, b)), y = order(filled(b, a));
    if (x.kind == 0 && y.kind == 0) {
        return x.number < y.number ? -1 : x.number > y.number ? 1 : 0;
    }
    return x < y ? -1 : y < x ? 1 : 0;
}

double finite(double v) {
    if (std::isnan(v) || std::isinf(v)) {
        fail(Err::num);
    }
    return v;
}

Value broadcast(const std::function<Value(const std::vector<Value>&)>& fn, const std::vector<Value>& args) {
    double h = 0, w = 0, most_h = 0, most_w = 0;
    for (const Value& a : args) {
        if (a.is_array()) {
            h = std::max<double>(h, a.array()->height());
            w = std::max<double>(w, a.array()->width());
        }
    }
    if (h == 0) {
        return fn(args);
    }
    std::vector<const Rows*> rows;
    for (const Value& a : args) {
        rows.push_back(a.is_array() ? &a.array()->rows() : nullptr);
        if (rows.back() != nullptr && !rows.back()->empty()) {
            most_h = std::max<double>(most_h, static_cast<double>(rows.back()->size()));
            most_w = std::max<double>(most_w, static_cast<double>(rows.back()->front().size()));
        }
    }
    if (h * w > 2000000) {
        h = std::min(h, most_h);
        w = std::min(w, most_w);
    }
    Rows out(static_cast<size_t>(h));
    std::vector<Value> one(args.size());
    for (size_t i = 0; i < out.size(); ++i) {
        out[i].resize(static_cast<size_t>(w));
        for (size_t j = 0; j < out[i].size(); ++j) {
            for (size_t k = 0; k < args.size(); ++k) {
                if (rows[k] == nullptr) {
                    one[k] = args[k];
                    continue;
                }
                const Arr& a = *args[k].array();
                const size_t y = a.height() == 1 ? 0 : i, x = a.width() == 1 ? 0 : j;
                if (y < rows[k]->size() && x < (*rows[k])[y].size()) {
                    one[k] = (*rows[k])[y][x];
                } else {
                    one[k] = y < static_cast<size_t>(a.height()) && x < static_cast<size_t>(a.width())
                                 ? Value()
                                 : Value(Err::na);
                }
            }
            try {
                out[i][j] = fn(one);
            } catch (const XlError& e) {
                out[i][j] = e.code;
            }
        }
    }
    return make_array(std::move(out));
}

// ---------------------------------------------------------------- calculation
Value Engine::value(const Sheet& s, int r, int c) {
    const Cell* cell = s.cell(r, c);
    if (cell == nullptr) {
        return {};
    }
    if (!cell->is_formula()) {
        return cell->v;
    }
    const Key key{&s, r, c};
    const auto found = cache_.find(key);
    if (found != cache_.end()) {
        return found->second;
    }
    if (busy_.contains(key)) {
        fail(Err::circ);
    }
    if (busy_.empty()) {
        return deep(key);
    }
    if (depth_ >= 40) {  // asked for from inside of another formula
        throw Later{key};
    }
    ++depth_;
    try {
        const Value v = calculate(key);
        --depth_;
        return v;
    } catch (...) {
        --depth_;
        throw;
    }
}

// Long chains (a running total of 100 000 lines) must not depend on the size of the stack. When a
// chain gets long, the cell at its end is calculated first and then the waiting ones once more.
Value Engine::deep(const Key& first) {
    std::vector<Key> waiting = {first};
    while (!waiting.empty()) {
        const Key key = waiting.back();
        depth_ = 0;
        try {
            if (!cache_.contains(key)) {
                calculate(key);
            }
            waiting.pop_back();
        } catch (const Later& later) {
            busy_.insert(key);
            waiting.push_back(later.key);
        }
        if (!waiting.empty()) {
            busy_.erase(waiting.back());
        }
    }
    return cache_[first];
}

Value Engine::calculate(const Key& key) {
    const std::string& formula = key.sheet->cell(key.r, key.c)->v.text();
    struct Mark {
        Mark(Engine& e, const Key& k) : engine(e), key(k) {
            engine.busy_.insert(key);
            engine.where_.push_back(key);
        }
        ~Mark() {
            engine.where_.pop_back();
            engine.busy_.erase(key);
        }
        Engine& engine;
        const Key key;
    };
    const auto known = [&](Err e) -> Value {  // what we cannot calculate has the answer of the file
        const auto kept = key.sheet->known.find({key.r, key.c});
        return kept != key.sheet->known.end() && kept->second.first == formula ? kept->second.second
                                                                               : Value(e);
    };
    Value out;
    {
        const Mark mark(*this, key);
        try {
            const NodePtr tree = parse(formula);
            out = single(*tree, *key.sheet, key.r, key.c, false);
            if (out.empty()) {
                out = 0;
            }
        } catch (const XlError& e) {
            out = e.code == Err::name || e.code == Err::ref ? known(e.code) : Value(e.code);
        } catch (const FormulaError&) {
            out = known(Err::name);
        }
    }
    cache_[key] = out;
    return out;
}

// =A1:A5 in row 3 means A3, as before dynamic arrays.
Value Engine::one_of(const Value& v, int r, int c) {
    if (!v.is_array()) {
        return v;
    }
    if (const Range* a = range_of(v); a != nullptr && !a->area.single()) {
        if (a->width() == 1 && a->area.r1 <= r && r <= a->area.r2) {
            return a->at(r - a->area.r1, 0);
        }
        if (a->height() == 1 && a->area.c1 <= c && c <= a->area.c2) {
            return a->at(0, c - a->area.c1);
        }
    }
    return v.array()->first();
}

// The value of a formula in one cell. A range where one value is needed (=A:A&"!", =LEN(A1:A9)) means
// its cell in the same row or column: files are full of whole columns in such places.
Value Engine::single(const Node& node, const Sheet& s, int r, int c, bool inside) {
    switch (node.kind) {
        case Node::bin: {
            const Value a = single(*node.kids[0], s, r, c, true);
            return apply(node.text, a, single(*node.kids[1], s, r, c, true));
        }
        case Node::neg:
            return -to_number(single(*node.kids[0], s, r, c, true));
        case Node::pct:
            return to_number(single(*node.kids[0], s, r, c, true)) / 100;
        default:
            break;
    }
    Value v;
    const auto is_wide = [](const NodePtr& k) {
        return k != nullptr && (k->kind == Node::range || k->kind == Node::name);
    };
    const Func* f = node.kind == Node::call ? function(node.text) : nullptr;
    if (f != nullptr && !f->lazy && !f->refs && std::any_of(node.kids.begin(), node.kids.end(), is_wide)) {
        Node changed = node;
        for (NodePtr& k : changed.kids) {
            if (is_wide(k)) {
                auto one = std::make_shared<Node>();
                one->kind = Node::val;
                one->value = single(*k, s, r, c, true);
                k = one;
            }
        }
        v = ev(changed, s);
    } else {
        v = ev(node, s);
    }
    if (inside) {
        if (const Range* a = range_of(v)) {
            const bool fits =
                (a->height() == 1 && (a->width() == 1 || (a->area.c1 <= c && c <= a->area.c2))) ||
                (a->width() == 1 && a->area.r1 <= r && r <= a->area.r2);
            if (!fits) {
                fail(Err::value);
            }
        }
    }
    v = one_of(v, r, c);
    return v;
}

// ---------------------------------------------------------------- the tree
Value Engine::ev(const Node& node, const Sheet& s) {
    switch (node.kind) {
        case Node::val:
            return good(node.value);
        case Node::cell:
            return good(value(sheet(node.sheet, s), node.area.r1, node.area.c1));
        case Node::bin: {
            const Value a = ev(*node.kids[0], s);
            const Value b = ev(*node.kids[1], s);
            if (a.is_array() || b.is_array()) {
                return broadcast([&](const std::vector<Value>& v) { return apply(node.text, v[0], v[1]); },
                                 {a, b});
            }
            return apply(node.text, a, b);
        }
        case Node::call:
            return call(node, s);
        case Node::range:
            return ArrPtr(std::make_shared<Range>(*this, sheet(node.sheet, s), node.area));
        case Node::neg:
            return broadcast([](const std::vector<Value>& v) -> Value { return -to_number(v[0]); },
                             {ev(*node.kids[0], s)});
        case Node::pct:
            return broadcast([](const std::vector<Value>& v) -> Value { return to_number(v[0]) / 100; },
                             {ev(*node.kids[0], s)});
        case Node::name: {
            const auto target = book_.names.find(str::lower(node.text));
            if (target == book_.names.end() || ++depth_ > 200) {
                fail(Err::name);
            }
            try {
                const Value v = ref(*parse(target->second), s);
                --depth_;
                return v;
            } catch (const FormulaError&) {
                --depth_;
                fail(Err::name);
            } catch (...) {
                --depth_;
                throw;
            }
        }
        case Node::join:
        case Node::cross: {
            const Value a = ref(*node.kids[0], s);
            return two(node.kind, a, ref(*node.kids[1], s));
        }
        case Node::deep: {
            const auto index = [&](const std::string& name) {
                for (size_t i = 0; i < book_.sheets.size(); ++i) {
                    if (str::same(book_.sheets[i]->name, name)) {
                        return i;
                    }
                }
                fail(Err::ref);
            };
            auto [i, j] = std::minmax({index(*node.sheet), index(node.last_sheet)});
            std::vector<Value> all;
            for (size_t k = i; k <= j; ++k) {
                Range(*this, *book_.sheets[k], node.area).each([&](const Value& v) { all.push_back(v); });
            }
            return make_array({std::move(all)});
        }
        case Node::link:
            fail(Err::ref);  // a cell of another file
        case Node::areas: {
            std::vector<Value> all;
            for (const NodePtr& k : node.kids) {
                each_of(ref(*k, s), [&](const Value& v) { all.push_back(v); });
            }
            return make_array({std::move(all)});
        }
    }
    fail(Err::value);
}

// The range from one place to another, or what two ranges have in common
Value Engine::two(Node::Kind kind, const Value& x, const Value& y) {
    const Range* a = range_of(x);
    const Range* b = range_of(y);
    if (a == nullptr || b == nullptr || &a->sheet != &b->sheet) {
        fail(Err::value);
    }
    const Area2 &p = a->area, &q = b->area;
    Area2 out{std::min(p.r1, q.r1), std::min(p.c1, q.c1), std::max(p.r2, q.r2), std::max(p.c2, q.c2)};
    if (kind == Node::cross) {
        out = {std::max(p.r1, q.r1), std::max(p.c1, q.c1), std::min(p.r2, q.r2), std::min(p.c2, q.c2)};
        if (out.r1 > out.r2 || out.c1 > out.c2) {
            fail(Err::null);
        }
    }
    return ArrPtr(std::make_shared<Range>(*this, a->sheet, out));
}

const Sheet& Engine::sheet(const std::optional<std::string>& name, const Sheet& current) const {
    if (!name) {
        return current;
    }
    const SheetPtr s = book_.find(*name);
    if (s == nullptr) {
        fail(Err::ref);
    }
    return *s;
}

Value Engine::ref(const Node& node, const Sheet& s) {
    if (node.kind == Node::cell) {
        return ArrPtr(std::make_shared<Range>(*this, sheet(node.sheet, s), node.area));
    }
    return ev(node, s);
}

Value Engine::call(const Node& node, const Sheet& s) {
    const Func* f = function(node.text);
    if (f == nullptr) {
        fail(Err::name);
    }
    const int n = static_cast<int>(node.kids.size());
    if (n < f->low || n > f->high) {
        fail(Err::value);
    }
    const auto checked = [](Value v) {
        if (v.is_number()) {
            finite(v.number());
        }
        return v;
    };
    if (f->lazy) {
        return checked(f->lazy(*this, s, node.kids));
    }
    Args args;
    args.reserve(node.kids.size());
    bool arrays = false;
    for (const NodePtr& k : node.kids) {
        args.push_back(k == nullptr ? Value() : f->refs ? ref(*k, s) : ev(*k, s));
        arrays = arrays || args.back().is_array();
    }
    if (f->refs || !arrays) {
        return checked(f->fn(args));
    }
    return broadcast(
        [&](const std::vector<Value>& v) {
            for (const Value& x : v) {
                good(x);
            }
            return checked(f->fn(v));
        },
        args);
}

Value Engine::evaluate(const std::string& formula, const Sheet& s, int r, int c) {
    where_.push_back({&s, r, c});
    Value out;
    try {
        while (true) {
            try {
                out = one_of(ev(*parse(formula), s), r, c);
                break;
            } catch (const Later& later) {
                deep(later.key);
            }
        }
    } catch (const XlError& e) {
        out = e.code;
    } catch (const FormulaError&) {
        out = Err::name;
    }
    where_.pop_back();
    return out;
}

}  // namespace dornix
