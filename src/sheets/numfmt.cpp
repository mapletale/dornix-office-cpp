#include "numfmt.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <map>
#include <unordered_map>

#include "str.h"
#include "unicode.h"

namespace dornix::numfmt {
namespace {

std::string decimal_option;
std::string currency_option;

const long kEpoch = dates::to_days({1899, 12, 30});

bool digit(char c) {
    return c >= '0' && c <= '9';
}

// A decimal number: digits * 10^exponent
struct Decimal {
    bool minus = false;
    std::string digits;  // without zeros at the start; empty is 0
    int exponent = 0;

    explicit Decimal(const std::string& s) {
        size_t i = 0;
        if (s[0] == '-') {
            minus = true;
            i = 1;
        }
        bool point = false;
        for (; i < s.size() && s[i] != 'e' && s[i] != 'E'; ++i) {
            if (s[i] == '.') {
                point = true;
                continue;
            }
            if (!digits.empty() || s[i] != '0') {
                digits += s[i];
            }
            exponent -= point ? 1 : 0;
        }
        if (i < s.size()) {
            exponent += std::atoi(s.c_str() + i + 1);
        }
    }

    // As text with so many digits after the point; a negative number of digits rounds to tens
    std::string round(int places, Round how) const {
        std::string d = digits;
        int e = exponent;
        const int cut = -places - e;  // so many digits go away
        if (cut > 0) {
            std::string gone;
            if (cut >= static_cast<int>(d.size())) {
                gone = std::string(static_cast<size_t>(cut) - d.size(), '0') + d;
                d.clear();
            } else {
                gone = d.substr(d.size() - static_cast<size_t>(cut));
                d.resize(d.size() - static_cast<size_t>(cut));
            }
            const bool any = gone.find_first_not_of('0') != gone.npos;
            if ((how == Round::half && gone[0] >= '5') || (how == Round::up && any)) {
                size_t k = d.size();
                while (k > 0 && d[k - 1] == '9') {
                    d[--k] = '0';
                }
                if (k == 0) {
                    d.insert(d.begin(), '1');
                } else {
                    ++d[k - 1];
                }
            }
            e = -places;
        }
        if (e > 0) {
            if (!d.empty()) {
                d.append(static_cast<size_t>(e), '0');
            }
            e = 0;
        }
        const int have = -e;
        const int want = std::max(places, 0);
        if (static_cast<int>(d.size()) <= have) {
            d.insert(0, static_cast<size_t>(have) + 1 - d.size(), '0');
        }
        std::string whole = d.substr(0, d.size() - static_cast<size_t>(have));
        std::string frac = d.substr(d.size() - static_cast<size_t>(have));
        frac.resize(static_cast<size_t>(want), '0');
        std::string out = frac.empty() ? whole : whole + "." + frac;
        if (minus && out.find_first_not_of("0.") != out.npos) {
            out.insert(out.begin(), '-');
        }
        return out;
    }
};

// Is it like 1 234 567,89? Returns it without the spaces.
std::optional<std::string> without_groups(std::string_view s, bool commas) {
    std::string out;
    size_t i = 0;
    if (i < s.size() && (s[i] == '-' || s[i] == '+')) {
        out += s[i++];
    }
    size_t n = 0;
    while (i < s.size() && digit(s[i])) {
        out += s[i++];
        ++n;
    }
    if (n < 1 || n > 3) {
        return std::nullopt;
    }
    int groups = 0;
    while (i < s.size()) {
        size_t gap = 0;
        if (commas) {
            gap = s[i] == ',' ? 1 : 0;
        } else {
            gap = s[i] == ' ' ? 1 : s.substr(i, 2) == "\u00a0" ? 2 : s.substr(i, 3) == "\u202f" ? 3 : 0;
        }
        if (gap == 0) {
            break;
        }
        const std::string_view three = s.substr(std::min(i + gap, s.size()), 3);
        if (three.size() < 3 || !str::is_digits(three)) {
            return std::nullopt;
        }
        out += three;
        i += gap + 3;
        ++groups;
    }
    if (groups == 0) {
        return std::nullopt;
    }
    if (i < s.size()) {
        if (s[i] != '.' && (commas || s[i] != ',')) {
            return std::nullopt;
        }
        if (!str::is_digits(s.substr(i + 1))) {
            return std::nullopt;
        }
        out += '.';
        out += s.substr(i + 1);
    }
    return out;
}

// [-+]?(\d+([.,]\d*)?|[.,]\d+)([eE][-+]?\d+)?
bool is_plain_number(std::string_view s) {
    size_t i = 0;
    const auto digits = [&] {
        const size_t from = i;
        while (i < s.size() && digit(s[i])) {
            ++i;
        }
        return i - from;
    };
    if (i < s.size() && (s[i] == '-' || s[i] == '+')) {
        ++i;
    }
    const size_t whole = digits();
    if (i < s.size() && (s[i] == '.' || s[i] == ',')) {
        ++i;
        if (digits() == 0 && whole == 0) {
            return false;
        }
    } else if (whole == 0) {
        return false;
    }
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
        ++i;
        if (i < s.size() && (s[i] == '-' || s[i] == '+')) {
            ++i;
        }
        if (digits() == 0) {
            return false;
        }
    }
    return i == s.size();
}

// Digits after the point at the end of the text
int decimals(const std::string& text) {
    const std::string s = str::trim(text);
    size_t i = s.size();
    while (i > 0 && digit(s[i - 1])) {
        --i;
    }
    if (i == s.size() || i == 0 || (s[i - 1] != '.' && s[i - 1] != ',')) {
        return 0;
    }
    return static_cast<int>(std::min<size_t>(s.size() - i, 10));
}

// ---------------------------------------------------------------- number formats
struct Item {
    enum Kind { literal, elapsed, general, half_day, date, exponent, number, at } kind;
    std::string text;
    bool is(Kind k, std::string_view t) const { return kind == k && text == t; }
    bool is_place() const { return kind == number && (text == "0" || text == "#" || text == "?"); }
};

struct Section {
    enum Kind { text, number, date, general } kind = text;
    std::string color;
    std::string condition;  // "<", ">=" ...
    double limit = 0;
    std::vector<Item> items;
    bool elapsed = false;
    bool half_day = false;
    // of a number
    std::string whole, frac;
    int percent = 0, scale = 0;
    bool groups = false, fraction = false;

    explicit Section(const std::string& code) {
        read(code);
        const auto has = [&](Item::Kind k) {
            return std::any_of(items.begin(), items.end(), [k](const Item& i) { return i.kind == k; });
        };
        half_day = has(Item::half_day);
        if (has(Item::date) || has(Item::elapsed) || half_day) {
            kind = date;
            for (size_t i = items.size(); i-- > 1;) {  // [s].000 has parts of a second
                Item& before = items[i - 1];
                if (items[i].is(Item::number, ".") && before.kind == Item::elapsed && before.text[0] == 's') {
                    size_t n = i + 1;
                    while (n < items.size() && items[n].is(Item::number, "0")) {
                        ++n;
                    }
                    before.text += "." + std::string(n - i - 1, '0');
                    items.erase(items.begin() + static_cast<long>(i), items.begin() + static_cast<long>(n));
                }
            }
        } else if (has(Item::general)) {
            kind = general;
        } else if (std::any_of(items.begin(), items.end(), [](const Item& i) { return i.is_place(); })) {
            kind = number;
            count_places();
        }
    }

  private:
    void read(const std::string& code) {
        const Text t = wide(code);
        size_t i = 0;
        const auto run = [&](std::u32string_view of) {
            const size_t from = i;
            while (i < t.size() && of.find(t[i]) != of.npos) {
                ++i;
            }
            return narrow(TextView(t).substr(from, i - from));
        };
        const auto starts = [&](std::u32string_view what) { return TextView(t).substr(i).starts_with(what); };
        while (i < t.size()) {
            const char32_t ch = t[i];
            if (ch == U'"') {
                const size_t end = t.find(U'"', i + 1);
                if (end != t.npos) {
                    items.push_back({Item::literal, narrow(TextView(t).substr(i + 1, end - i - 1))});
                    i = end + 1;
                    continue;
                }
            }
            if ((ch == U'\\' || ch == U'_' || ch == U'*') && i + 1 < t.size()) {
                if (ch == U'\\') {
                    items.push_back({Item::literal, narrow(t.substr(i + 1, 1))});
                } else if (ch == U'_') {
                    items.push_back({Item::literal, " "});
                }
                i += 2;
                continue;
            }
            if (ch == U'[') {
                const size_t end = t.find(U']', i);
                if (end != t.npos) {
                    bracket(narrow(TextView(t).substr(i + 1, end - i - 1)));
                    i = end + 1;
                    continue;
                }
            }
            if (starts(U"General")) {
                items.push_back({Item::general, ""});
                i += 7;
            } else if (starts(U"AM/PM")) {
                items.push_back({Item::half_day, "AM/PM"});
                i += 5;
            } else if (starts(U"A/P")) {
                items.push_back({Item::half_day, "A/P"});
                i += 3;
            } else if (ch < 128 &&
                       std::string_view("yYmMdDhHsS").find(static_cast<char>(ch)) != std::string_view::npos) {
                const char32_t low = ch | 32, up = ch & ~char32_t{32};
                std::string s = run(std::u32string{low, up});
                if (low == U's' && i + 1 < t.size() && t[i] == U'.' && t[i + 1] == U'0') {
                    ++i;
                    s += "." + run(U"0");
                }
                items.push_back({Item::date, str::lower(s)});
            } else if (ch == U'E' && i + 2 < t.size() && (t[i + 1] == U'+' || t[i + 1] == U'-') &&
                       t[i + 2] == U'0') {
                std::string s = narrow(t.substr(i, 2));
                i += 2;
                items.push_back({Item::exponent, s + run(U"0")});
            } else if (std::u32string_view(U"0#?.,%/").find(ch) != std::u32string_view::npos) {
                items.push_back({Item::number, narrow(t.substr(i++, 1))});
            } else if (ch == U'@') {
                items.push_back({Item::at, "@"});
                ++i;
            } else {
                items.push_back({Item::literal, narrow(t.substr(i++, 1))});
            }
        }
    }

    void bracket(const std::string& inside) {
        const std::string low = str::lower(inside);
        static const std::vector<std::string> kColors = {"red",  "blue",    "green", "yellow",
                                                         "cyan", "magenta", "white", "black"};
        if (std::find(kColors.begin(), kColors.end(), low) != kColors.end()) {
            color = low;
            return;
        }
        const size_t op = inside.find_first_not_of("<>=");
        if (op != inside.npos && op > 0 && op <= 2) {
            const std::string number_text = str::trim(inside.substr(op));
            if (const auto v = str::number(number_text)) {
                condition = inside.substr(0, op);
                limit = *v;
                return;
            }
        }
        if (!low.empty() && low[0] == '$') {
            const std::string symbol =
                inside.substr(1, inside.find('-') == inside.npos ? inside.npos : inside.find('-') - 1);
            if (!symbol.empty()) {
                items.push_back({Item::literal, symbol});
            }
        } else if (!low.empty() && (low[0] == 'h' || low[0] == 'm' || low[0] == 's') &&
                   low.find_first_not_of(low[0]) == low.npos) {
            items.push_back({Item::elapsed, low});
            elapsed = true;
        }
    }

    void count_places() {
        size_t last = 0;
        for (size_t i = 0; i < items.size(); ++i) {
            fraction = fraction || items[i].is(Item::number, "/");
            if (items[i].is_place()) {
                last = i;
            }
        }
        bool seen = false;
        for (size_t i = 0; i < items.size(); ++i) {
            const Item& item = items[i];
            if (item.is(Item::literal, "%") || item.is(Item::number, "%")) {
                ++percent;
            } else if (item.is_place()) {
                (seen ? frac : whole) += item.text;
            } else if (item.is(Item::number, ".")) {
                seen = true;
            } else if (item.is(Item::number, ",")) {
                if (i > last) {
                    ++scale;
                } else {
                    groups = true;
                }
            }
        }
    }
};

const std::vector<Section>& sections(const std::string& code) {
    static std::unordered_map<std::string, std::vector<Section>> known;
    const auto found = known.find(code);
    if (found != known.end()) {
        return found->second;
    }
    if (known.size() > 2000) {
        known.clear();
    }
    std::vector<Section> out;
    std::string part;
    bool quoted = false;
    for (size_t i = 0; i < code.size(); ++i) {
        const char ch = code[i];
        if (ch == '"') {
            quoted = !quoted;
        }
        if (ch == '\\' && !quoted) {
            part += code.substr(i, 2);
            ++i;
        } else if (ch == ';' && !quoted) {
            out.emplace_back(part);
            part.clear();
        } else {
            part += ch;
        }
    }
    out.emplace_back(part);
    return known.emplace(code, std::move(out)).first->second;
}

bool holds(const Section& s, double v) {
    const std::string& op = s.condition;
    return op == "<"    ? v < s.limit
           : op == ">"  ? v > s.limit
           : op == "="  ? v == s.limit
           : op == "<=" ? v <= s.limit
           : op == ">=" ? v >= s.limit
           : op == "<>" ? v != s.limit
                        : false;
}

std::pair<const Section*, double> pick(const std::vector<Section>& all, double v) {
    if (std::any_of(all.begin(), all.end(), [](const Section& s) { return !s.condition.empty(); })) {
        for (const Section& s : all) {
            if (!s.condition.empty() && holds(s, v)) {
                // a section only for negative numbers says itself how they look
                const bool negative = s.condition[0] == '<' && s.condition != "<>" && s.limit <= 0;
                return {&s, negative ? std::fabs(v) : v};
            }
        }
        for (const Section& s : all) {
            if (s.condition.empty()) {
                return {&s, v};
            }
        }
        return {&all.back(), v};
    }
    if (v < 0 && all.size() > 1) {
        return {&all[1], -v};
    }
    if (v == 0 && all.size() > 2) {
        return {&all[2], v};
    }
    return {&all[0], v};
}

std::string show_fraction(double v) {
    // The nearest fraction with a denominator up to 99
    const double x = std::fabs(v);
    const double whole = std::floor(x);
    const double part = x - whole;
    long best_n = 0, best_d = 1;
    double best = part;
    for (long d = 1; d <= 99; ++d) {
        const long n = std::lround(part * static_cast<double>(d));
        const double off = std::fabs(part - static_cast<double>(n) / static_cast<double>(d));
        if (off < best - 1e-15) {
            best = off;
            best_n = n;
            best_d = d;
        }
    }
    double w = whole;
    if (best_n == best_d) {
        w += 1;
        best_n = 0;
    }
    std::string out;
    if (w != 0 || best_n == 0) {
        out = str::format("%.0f", w);
    }
    if (best_n != 0) {
        out += (out.empty() ? "" : " ") + str::format("%ld/%ld", best_n, best_d);
    }
    return (v < 0 ? "-" : "") + out;
}

std::string show_number(const Section& s, double v) {
    if (s.fraction) {
        return show_fraction(v);
    }
    const auto exponent =
        std::find_if(s.items.begin(), s.items.end(), [](const Item& i) { return i.kind == Item::exponent; });
    const int places = static_cast<int>(s.frac.size());
    int power = 0;
    std::string d;
    if (exponent == s.items.end() && s.scale == 0) {
        Decimal exact(str::shortest(v));
        exact.exponent += 2 * s.percent;
        d = exact.round(places, Round::half);
    } else {
        v = v * std::pow(100, s.percent) / std::pow(1000, s.scale);
        if (exponent != s.items.end() && v != 0) {
            power = static_cast<int>(std::floor(std::log10(std::fabs(v))));
            v = v / std::pow(10, power);
            if (std::fabs(std::atof(fixed(v, places).c_str())) >= 10) {
                v /= 10;
                ++power;
            }
        }
        d = fixed(v, places);
    }
    const bool minus = d[0] == '-';
    if (minus) {
        d.erase(0, 1);
    }
    const size_t point = d.find('.');
    std::string whole = d.substr(0, point);
    std::string frac = point == d.npos ? "" : d.substr(point + 1);
    const size_t zero = s.whole.find('0');
    const size_t least =
        zero == s.whole.npos ? 0 : s.whole.size() - std::min(zero, s.whole.find_first_not_of('#'));
    whole.erase(0, std::min(whole.find_first_not_of('0'), whole.size()));
    if (whole.size() < least) {
        whole.insert(0, least - whole.size(), '0');
    }
    if (s.groups) {
        for (size_t i = whole.size(); i > 3;) {
            i -= 3;
            whole.insert(i, group_mark());
        }
    }
    size_t keep = 0;
    if (s.frac.find('0') != s.frac.npos) {
        std::string f = str::trim_end(s.frac, "#");
        keep = str::trim_end(f, "?").size();
    }
    while (frac.size() > keep && frac.back() == '0') {
        frac.pop_back();
    }
    std::string text = whole;
    if (!frac.empty()) {
        text += decimal_mark() + frac;
    } else if (s.frac.find('0') != s.frac.npos) {
        text += decimal_mark();
    }
    std::string out = minus ? "-" : "";
    bool done = false;
    for (const Item& item : s.items) {
        if (item.kind == Item::literal || item.is(Item::number, "%")) {
            out += item.text;
        } else if (item.kind == Item::exponent) {
            out += "E";
            out += power < 0 ? "-" : item.text[1] == '+' ? "+" : "";
            out += str::zfill(std::to_string(std::abs(power)), item.text.size() - 2);
        } else if (item.kind == Item::number && !done && item.text != ",") {
            out += text;
            done = true;
        }
    }
    return out;
}

std::optional<std::string> show_date(const Section& s, double v) {
    long long total = 0;
    int micro = 0;
    dates::DateTime t;
    std::string out;
    const auto places_of = [](const std::string& x) {
        const size_t dot = x.find('.');
        return dot == x.npos ? size_t{0} : x.size() - dot - 1;
    };
    if (s.elapsed) {
        size_t digits = 0;
        for (const Item& i : s.items) {
            if (i.kind == Item::date || i.kind == Item::elapsed) {
                digits = std::max(digits, places_of(i.text));
            }
        }
        const double exact = std::atof(fixed(std::fabs(v) * 86400, static_cast<int>(digits)).c_str());
        if (exact > 1e15) {
            return std::nullopt;
        }
        total = static_cast<long long>(exact);
        t = dates::add_seconds({{1900, 1, 1}, {}}, total % 86400);
        micro = static_cast<int>(std::lround((exact - static_cast<double>(total)) * 1e6));
        out = v < 0 ? "-" : "";
    } else {
        const auto when = from_serial(v);
        if (!when) {
            return std::nullopt;
        }
        t = *when;
    }
    const auto parts_of_second = [&](const std::string& x) {
        const size_t n = places_of(x);
        return n == 0 ? "" : "." + str::format("%06d", micro).substr(0, n);
    };
    bool minutes = false;  // after hours "mm" means minutes
    for (size_t i = 0; i < s.items.size(); ++i) {
        const Item& item = s.items[i];
        const std::string& x = item.text;
        const size_t length = std::min(x.find('.'), x.size());
        const auto put = [&](long long n, size_t width) { out += str::zfill(std::to_string(n), width); };
        if (item.kind == Item::elapsed) {
            put(x[0] == 'h' ? total / 3600 : x[0] == 'm' ? total / 60 : total, length);
            out += parts_of_second(x);
            minutes = x[0] == 'h';
        } else if (item.kind == Item::half_day) {
            out += t.time.hour < 12 ? "AM" : "PM";
        } else if (item.kind != Item::date) {
            if (item.kind == Item::literal || item.kind == Item::number) {
                out += x;
            }
        } else if (x[0] == 'y') {
            x.size() <= 2 ? put(t.date.year % 100, 2) : put(t.date.year, 4);
        } else if (x[0] == 'd') {
            if (x.size() >= 3) {
                const char* names = x.size() == 3
                                        ? "Mo Tu We Th Fr Sa Su"
                                        : "Monday Tuesday Wednesday Thursday Friday Saturday Sunday";
                out += str::words(_s(names))[static_cast<size_t>(dates::weekday(t.date))];
            } else {
                put(t.date.day, x.size());
            }
        } else if (x[0] == 'h') {
            const int h = s.half_day ? (t.time.hour % 12 == 0 ? 12 : t.time.hour % 12) : t.time.hour;
            put(h, std::min<size_t>(x.size(), 2));
            minutes = true;
        } else if (x[0] == 's') {
            put(t.time.second, std::min<size_t>(length, 2));
            out += parts_of_second(x);
            minutes = false;
        } else {
            const auto later = std::find_if(s.items.begin() + static_cast<long>(i) + 1, s.items.end(),
                                            [](const Item& y) { return y.kind == Item::date; });
            const bool before_seconds = later != s.items.end() && later->text[0] == 's';
            if (x.size() <= 2 && (minutes || s.elapsed || before_seconds)) {
                put(t.time.minute, x.size());
                minutes = false;
            } else if (x.size() <= 2) {
                put(t.date.month, x.size());
            } else {
                const std::string name =
                    str::words(_s("January February March April May June July August September "
                                  "October November December"))[static_cast<size_t>(t.date.month - 1)];
                out += x.size() == 3 ? str::part(name, 0, 3) : name;
            }
        }
    }
    return out;
}

}  // namespace

void configure(const std::string& decimal, const std::string& currency_) {
    decimal_option = decimal;
    currency_option = currency_;
}

char decimal_mark() {
    return !decimal_option.empty() ? decimal_option[0] : std::string_view(language()) == "en" ? '.' : ',';
}

std::string group_mark() {
    return decimal_mark() == '.' ? "," : "\u00a0";
}

std::string currency() {
    if (!currency_option.empty()) {
        return currency_option;
    }
    const std::string_view l = language();
    return l == "ru" ? "₽" : l == "fr" ? "€" : "$";
}

std::string currency_code(const std::string& symbol_, int digits) {
    const std::string symbol = symbol_.empty() ? currency() : symbol_;
    const std::string num = digits > 0 ? "#,##0." + std::string(static_cast<size_t>(digits), '0') : "#,##0";
    const bool before = symbol == "$" || symbol == "£" || symbol == "¥";
    return before ? "\"" + symbol + "\"" + num : num + " \"" + symbol + "\"";
}

double to_serial(const dates::Date& d) {
    return static_cast<double>(dates::to_days(d) - kEpoch);
}
double to_serial(const dates::Time& t) {
    return t.seconds() / 86400.0;
}
double to_serial(const dates::DateTime& t) {
    return to_serial(t.date) + to_serial(t.time);
}

std::optional<dates::DateTime> from_serial(double n) {
    if (!(n >= 0 && n < kMaxSerial)) {
        return std::nullopt;
    }
    const double day = std::floor(n);
    const long long seconds = std::llrint((n - day) * 86400);
    return dates::add_seconds({dates::from_days(kEpoch + static_cast<long>(day)), {}}, seconds);
}

std::optional<double> parse_number(std::string_view text) {
    std::string s = str::replace(str::trim(text), "\u2212", "-");
    if (s.empty() || s.size() > 400 ||
        !(digit(s[0]) || s[0] == '-' || s[0] == '+' || s[0] == '.' || s[0] == ',')) {
        return std::nullopt;
    }
    if (auto plain = without_groups(s, false)) {
        s = *plain;
    } else if (decimal_mark() == '.' && (plain = without_groups(s, true))) {
        s = *plain;
    } else if (is_plain_number(s)) {
        std::replace(s.begin(), s.end(), ',', '.');
    } else {
        return std::nullopt;
    }
    const double v = std::strtod(s.c_str(), nullptr);
    return std::isinf(v) ? std::nullopt : std::optional(v);
}

bool is_true_word(std::string_view up) {
    return up == "TRUE" || up == "ИСТИНА" || up == "VRAI";
}
bool is_false_word(std::string_view up) {
    return up == "FALSE" || up == "ЛОЖЬ" || up == "FAUX";
}

Input parse_input(std::string_view text) {
    const std::string s = str::trim(text);
    if (s.empty()) {
        return {text.empty() ? Value() : Value(std::string(text)), ""};
    }
    if (text[0] == '\'') {
        return {std::string(text.substr(1)), ""};
    }
    if (const auto n = parse_number(s)) {
        const bool grouped = !is_plain_number(str::replace(s, "\u2212", "-"));
        return {*n, grouped ? (decimals(s) > 0 ? "#,##0.00" : "#,##0") : ""};
    }
    if (s.back() == '%') {
        const std::string rest = s.substr(0, s.size() - 1);
        if (const auto n = parse_number(rest)) {
            return {*n / 100, decimals(rest) > 0 ? "0.00%" : "0%"};
        }
    }
    for (const char* symbol : {"$", "€", "£", "¥", "₽", "₴", "₸", "₺", "₹"}) {
        const size_t at = s.find(symbol);
        if (at != s.npos) {
            std::string rest = s;
            rest.erase(at, std::string_view(symbol).size());
            if (const auto n = parse_number(rest)) {
                return {*n, currency_code(symbol, decimals(rest) > 0 ? 2 : 0)};
            }
        }
    }
    if (s.size() <= 20) {
        const std::string up = str::upper(s);
        if (is_true_word(up)) {
            return {true, ""};
        }
        if (is_false_word(up)) {
            return {false, ""};
        }
    }
    if (s.size() <= 60 && std::any_of(s.begin(), s.end(), digit)) {
        if (const auto d = dates::parse_date(s, true); d && d->year >= 1900) {
            const bool iso = s.size() > 4 && s[4] == '-' && str::is_digits(s.substr(0, 4));
            return {to_serial(*d), iso ? "yyyy-mm-dd" : dates::date_code()};
        }
        if (s.find(':') != s.npos) {
            const size_t gap = s.find(' ');
            if (gap != s.npos) {
                const auto d = dates::parse_date(s.substr(0, gap), true);
                const auto t = d ? dates::parse_time(s.substr(gap + 1)) : std::nullopt;
                if (d && t) {
                    return {to_serial(dates::DateTime{*d, *t}), dates::date_code() + " hh:mm"};
                }
            }
            if (const auto t = dates::parse_time(s)) {
                return {to_serial(*t), std::count(s.begin(), s.end(), ':') == 2 ? "hh:mm:ss" : "hh:mm"};
            }
        }
    }
    return {std::string(text), ""};
}

bool is_date_code(const std::string& code) {
    return !code.empty() && sections(code)[0].kind == Section::date;
}

std::string general(double v, int width) {
    if (v == 0) {
        return "0";
    }
    const auto with_mark = [](std::string s) {
        std::replace(s.begin(), s.end(), '.', decimal_mark());
        return s;
    };
    const double size = std::fabs(v);
    if (v == std::floor(v) && size < 1e11) {
        return str::format("%.0f", v);
    }
    if (size >= 1e-5 && size < 1e11) {
        int digits = 10;
        const int whole = static_cast<int>(str::format("%.0f", std::floor(size)).size());
        while (true) {
            std::string s = str::format("%.*f", std::max(0, digits - whole), v);
            if (s.find('.') != s.npos) {
                s = str::trim_end(str::trim_end(s, "0"), ".");
            }
            if (s == "-0" || s.empty()) {
                s = "0";
            }
            if (width == 0 || static_cast<int>(s.size()) <= width || digits <= whole) {
                return with_mark(s);
            }
            --digits;
        }
    }
    for (int places = 5;; --places) {
        const std::string all = str::format("%.*E", places, v);
        const size_t e = all.find('E');
        std::string m = all.substr(0, e);
        if (m.find('.') != m.npos) {
            m = str::trim_end(str::trim_end(m, "0"), ".");
        }
        const std::string s = m + all.substr(e, 2) + str::zfill(all.substr(e + 2), 2);
        if (width == 0 || static_cast<int>(s.size()) <= width || places == 0) {
            return with_mark(s);
        }
    }
}

std::string precise(double v) {
    if (v == std::floor(v) && std::fabs(v) < 1e15) {
        return str::format("%.0f", v == 0 ? 0.0 : v);
    }
    std::string s = str::upper(str::shortest(v));
    std::replace(s.begin(), s.end(), '.', decimal_mark());
    return s;
}

std::string bool_text(bool v) {
    return v ? _s("TRUE") : _s("FALSE");
}

Shown show(const Value& value, const std::string& code_, int width) {
    if (value.empty()) {
        return {};
    }
    if (value.is_bool()) {
        return {bool_text(value.boolean()), ""};
    }
    if (value.is_error()) {
        return {dornix::code(value.error()), "red"};
    }
    if (value.is_array()) {
        return show(value.array()->first(), code_, width);
    }
    if (value.is_text()) {
        if (code_.find('@') != code_.npos && code_ != "@") {
            const auto& all = sections(code_);
            const Section& s = all.size() > 3 ? all[3] : all.back();
            if (std::any_of(s.items.begin(), s.items.end(),
                            [](const Item& i) { return i.kind == Item::at; })) {
                std::string out;
                for (const Item& i : s.items) {
                    out += i.kind == Item::at ? value.text() : i.text;
                }
                return {out, s.color};
            }
        }
        return {value.text(), ""};
    }
    const double v = value.number();
    if (std::isnan(v) || std::isinf(v)) {
        return {"#NUM!", ""};
    }
    if (code_.empty() || code_ == "General" || code_ == "@") {
        return {general(v, width), ""};
    }
    const auto [s, x] = pick(sections(code_), v);
    std::string out;
    switch (s->kind) {
        case Section::date: {
            const auto text = show_date(*s, x);
            return text ? Shown{*text, s->color} : Shown{"#####", ""};
        }
        case Section::general:
            for (const Item& i : s->items) {
                out += i.kind == Item::general ? general(x, width) : i.kind == Item::literal ? i.text : "";
            }
            return {out, s->color};
        case Section::number:
            return {show_number(*s, x), s->color};
        default:
            out = x < 0 && !s->items.empty() ? "-" : "";
            for (const Item& i : s->items) {
                out += i.kind == Item::literal ? i.text : "";
            }
            return {out, s->color};
    }
}

namespace {
// The parts of one section and what kind of style it is: "number", "date" ...
std::pair<std::string, std::string> odf_parts(const Section& s) {
    std::string out, tag;
    const auto literal = [&](const std::string& text) {
        out += "<number:text>" + str::escape(text) + "</number:text>";
    };
    static const std::map<std::string, std::string> kColors = {
        {"red", "ff0000"},  {"blue", "0000ff"},    {"green", "00ff00"}, {"yellow", "ffff00"},
        {"cyan", "00ffff"}, {"magenta", "ff00ff"}, {"white", "ffffff"}, {"black", "000000"}};
    if (const auto color = kColors.find(s.color); color != kColors.end()) {
        out += "<style:text-properties fo:color=\"#" + color->second + "\"/>";
    }
    const auto number_part = [&](const char* name, int places, int whole, const std::string& more) {
        out += std::string("<number:") + name +
               str::format(" number:decimal-places=\"%d\" number:min-integer-digits=\"%d\"", places, whole) +
               more + "/>";
    };
    if (s.kind == Section::date) {
        tag = "time";
        bool clock = false;
        for (size_t i = 0; i < s.items.size(); ++i) {
            const Item& item = s.items[i];
            if (item.kind == Item::half_day) {
                out += "<number:am-pm/>";
            } else if (item.kind != Item::date && item.kind != Item::elapsed) {
                literal(item.text);
            } else {
                const char kind = item.text[0];
                const auto later = std::find_if(s.items.begin() + static_cast<long>(i) + 1, s.items.end(),
                                                [](const Item& x) { return x.kind == Item::date; });
                const size_t point = item.text.find('.');
                const size_t size = std::min(point, item.text.size());
                const std::string style = size == 2 || size == 4 ? " number:style=\"long\"" : "";
                if (item.kind == Item::date && (kind == 'y' || kind == 'd')) {
                    tag = "date";
                }
                if (kind == 'm' && (clock || item.kind == Item::elapsed ||
                                    (later != s.items.end() && later->text[0] == 's'))) {
                    out += "<number:minutes" + style + "/>";
                } else if (kind == 'm') {
                    tag = "date";
                    out += "<number:month" + style + (size > 2 ? " number:textual=\"true\"" : "") + "/>";
                } else if (kind == 'd' && size > 2) {
                    out += "<number:day-of-week" + style + "/>";
                } else {
                    out += std::string("<number:") +
                           (kind == 'y'   ? "year"
                            : kind == 'd' ? "day"
                            : kind == 'h' ? "hours"
                                          : "seconds") +
                           style +
                           (point != item.text.npos ? " number:decimal-places=\"" +
                                                          std::to_string(item.text.size() - point - 1) + "\""
                                                    : "") +
                           "/>";
                }
                clock = kind == 'h';
            }
        }
        return {tag, out};
    }
    tag = s.percent > 0 ? "percentage" : "number";
    const int whole = static_cast<int>(std::count(s.whole.begin(), s.whole.end(), '0'));
    bool done = false;
    for (const Item& item : s.items) {
        if (item.kind == Item::literal || item.is(Item::number, "%")) {
            literal(item.text);
        } else if (item.kind == Item::general) {
            out += "<number:number number:min-integer-digits=\"1\"/>";
        } else if (item.kind == Item::at) {
            tag = "text";
            out += "<number:text-content/>";
        } else if (item.kind == Item::number && !done) {
            const auto power = std::find_if(s.items.begin(), s.items.end(),
                                            [](const Item& i) { return i.kind == Item::exponent; });
            if (s.fraction) {
                out +=
                    "<number:fraction number:min-integer-digits=\"0\" number:min-numerator-digits=\"1\" "
                    "number:min-denominator-digits=\"" +
                    std::to_string(
                        std::max<size_t>(1, (s.whole.size() - (s.whole.starts_with('#') ? 1 : 0)) / 2)) +
                    "\"/>";
            } else if (power != s.items.end()) {
                number_part("scientific-number", static_cast<int>(s.frac.size()), whole,
                            " number:min-exponent-digits=\"" + std::to_string(power->text.size() - 2) + "\"");
            } else {
                number_part(
                    "number", static_cast<int>(s.frac.size()), whole,
                    std::string(" number:min-decimal-places=\"") +
                        std::to_string(std::count(s.frac.begin(), s.frac.end(), '0')) + "\"" +
                        (s.groups ? " number:grouping=\"true\"" : "") +
                        (s.scale > 0
                             ? " number:display-factor=\"1" +
                                   std::string(static_cast<size_t>(3 * std::min(s.scale, 4)), '0') + "\""
                             : ""));
            }
            done = true;
        }
    }
    return {tag, out};
}
}  // namespace

std::string to_odf(const std::string& code, const std::string& name) {
    if (code.empty()) {
        return "";
    }
    const auto& all = sections(code);
    const auto style = [&](const Section& s, const std::string& own_name, const std::string& more,
                           const std::string& maps) {
        const auto [tag, parts] = odf_parts(s);
        return "<number:" + tag + "-style style:name=\"" + own_name + "\"" +
               (s.elapsed ? " number:truncate-on-overflow=\"false\"" : "") + more + ">" + parts + maps +
               "</number:" + tag + "-style>";
    };
    // The whole code is kept in the title: OpenDocument cannot say everything.
    const std::string title = " number:title=\"" + str::escape("Dornix: " + code) + "\"";
    const size_t count = std::min<size_t>(all.size(), 3);
    std::string out, maps;
    for (size_t i = 0; i + 1 < count; ++i) {
        std::string condition = all[i].condition.empty() ? (i == 1       ? "<0"
                                                            : count == 2 ? ">=0"
                                                                         : ">0")
                                                         : all[i].condition + str::shortest(all[i].limit);
        if (condition.starts_with("<>")) {
            condition = "!=" + condition.substr(2);
        }
        const std::string part = name + "P" + std::to_string(i);
        out += style(all[i], part, " style:volatile=\"true\"", "");
        maps += "<style:map style:condition=\"value()" + str::escape(condition) +
                "\" style:apply-style-name=\"" + part + "\"/>";
    }
    Section last = all[count - 1];
    if (count == 2 && all[0].condition.empty() && last.condition.empty() &&
        !std::any_of(last.items.begin(), last.items.end(), [](const Item& i) {
            return i.kind == Item::literal && (i.text == "-" || i.text == "(");
        })) {
        last.items.insert(last.items.begin(), {Item::literal, ""});
    }
    return out + style(last, name, title, maps);
}

std::string fixed(double v, int digits, Round how) {
    return Decimal(str::shortest(v)).round(digits, how);
}

double round_to(double v, int digits, Round how) {
    if (digits > 300 || digits < -300) {
        return digits > 0 ? v : 0;
    }
    return std::strtod(Decimal(str::format("%.15g", v)).round(digits, how).c_str(), nullptr);
}

std::vector<std::pair<std::string, std::string>> presets() {
    const std::string d = dates::date_code();
    return {{"", _s("General")},
            {"0", _s("Whole number")},
            {"0.00", _s("Two decimals")},
            {"#,##0", _s("Thousands")},
            {"#,##0.00", _s("Thousands, two decimals")},
            {currency_code(), _s("Currency")},
            {currency_code("", 0), _s("Currency, whole")},
            {"#,##0.00;[Red]-#,##0.00", _s("Negative in red")},
            {"0%", _s("Percent")},
            {"0.00%", _s("Percent, two decimals")},
            {"0.00E+00", _s("Scientific")},
            {"# ?/?", _s("Fraction")},
            {d, _s("Date")},
            {"d mmmm yyyy", _s("Date in words")},
            {"yyyy-mm-dd", _s("Date, ISO")},
            {"mmmm yyyy", _s("Month and year")},
            {"dddd", _s("Day of the week")},
            {"hh:mm", _s("Time")},
            {"[h]:mm", _s("Hours over 24")},
            {d + " hh:mm", _s("Date and time")},
            {"@", _s("Text")}};
}

}  // namespace dornix::numfmt
