#include "charts.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <numeric>

#include "numfmt.h"
#include "str.h"
#include "unicode.h"

namespace dornix::charts {

const std::vector<std::string> kSlots{"blue", "yellow", "cyan", "magenta", "green", "red", "gray", "white"};

namespace {

constexpr TextView kFills = U"█▓▒░█▓▒░";
constexpr TextView kMarks = U"■♦•○▲▼◊□";
constexpr const char* kHex[] = {"#257de0", "#f47230", "#00b894", "#f2a600",
                                "#ee7fac", "#008a17", "#6a4ce2", "#ec4647"};
constexpr double kPi = 3.14159265358979323846;

using List = std::vector<std::optional<double>>;
using AllSeries = std::vector<std::pair<std::string, List>>;
using Strings = std::vector<std::string>;

int iround(double v) {
    return static_cast<int>(std::nearbyint(std::clamp(v, -1e6, 1e6)));
}

double rounded(double v, int digits) {
    return str::to_double(str::format("%.*g", digits, v));
}

const std::optional<double>& value_at(const List& list, size_t i) {
    static const std::optional<double> none;
    return i < list.size() ? list[i] : none;
}

int widest(const Strings& texts, size_t count) {
    int width = 0;
    for (size_t i = 0; i < std::min(count, texts.size()); ++i) {
        width = std::max(width, str::width(texts[i]));
    }
    return width;
}

std::string left_part(const std::string& text, int width) {
    return str::pad(text, std::min(str::width(text), width));
}

struct Limits {
    double low = std::numeric_limits<double>::infinity();
    double high = -std::numeric_limits<double>::infinity();
    int label = 0;  // the longest label
    bool empty() const { return low > high; }
};
Limits limits(const AllSeries& series) {
    Limits out;
    for (const auto& [name, list] : series) {
        for (const auto& v : list) {
            if (v) {
                out.low = std::min(out.low, *v);
                out.high = std::max(out.high, *v);
                out.label = std::max(out.label, str::width(label(*v)));
            }
        }
    }
    return out;
}

struct Share {
    std::string name;
    double value;
};
// Parts of a whole that are above zero; what does not fit is one part
std::vector<Share> shares(const Strings& cats, const List& values, size_t most, double& total) {
    std::vector<Share> out;
    total = 0;
    for (size_t i = 0; i < std::min(cats.size(), values.size()); ++i) {
        if (values[i] && *values[i] > 0) {
            out.push_back({cats[i], *values[i]});
            total += *values[i];
        }
    }
    if (out.size() > most && most > 0) {
        double rest = 0;
        for (size_t i = most - 1; i < out.size(); ++i) {
            rest += out[i].value;
        }
        out.resize(most - 1);
        out.push_back({_s("Other"), rest});
    }
    return out;
}

Text repeat(char32_t ch, int times) {
    return Text(static_cast<size_t>(std::max(0, times)), ch);
}

void draw_shares(Canvas& canvas, int top, const Strings& cats, const List& values) {
    const int room = std::max(1, canvas.height() - top);
    double total = 0;
    const std::vector<Share> parts = shares(cats, values, static_cast<size_t>(room), total);
    if (parts.empty()) {
        canvas.put(canvas.height() / 2, 2, _s("Shares need numbers above zero"));
        return;
    }
    const int count = static_cast<int>(parts.size());
    const int gap = count * 2 - 1 <= room ? 1 : 0;
    int names = 0;
    for (const Share& part : parts) {
        names = std::max(names, str::width(part.name));
    }
    names = std::min(names, std::max(6, canvas.width() / 3));
    const int space = std::max(1, canvas.width() - names - 18);
    int row = top;
    for (int i = 0; i < count; ++i) {
        const auto& [name, value] = parts[static_cast<size_t>(i)];
        const int size = std::max(1, iround(value / total * space));
        canvas.put(row, 0, str::pad(name, names));
        canvas.put(row, names + 1, repeat(U'█', size), i % static_cast<int>(kSlots.size()));
        canvas.put(row, names + 1 + size, repeat(U'░', space - size), kMuted);
        canvas.put(row, names + 2 + space,
                   str::pad(numfmt::show(value / total, "0.0%").text, 6, true) + "  " + label(value));
        row += 1 + gap;
    }
}

void draw_bars(Canvas& canvas, int top, const Strings& cats, const AllSeries& series, const Limits& all) {
    const int room = canvas.height() - top;
    const int per = static_cast<int>(series.size());
    const int count = static_cast<int>(cats.size());
    const int gap = static_cast<long>(count) * (per + 1) - 1 <= room ? 1 : 0;
    const int shown = std::max(1, std::min(count, (room + gap) / (per + gap)));
    const int names = std::min(widest(cats, static_cast<size_t>(shown)), std::max(6, canvas.width() / 3));
    const double low = std::min(0.0, all.low);
    const double high = std::max(0.0, all.high);
    const int space = std::max(4, canvas.width() - names - 3 - all.label * (low < 0 ? 2 : 1) - 1);
    const double unit = space / (high > low ? high - low : 1);
    const int zero = names + 2 + iround(-low * unit) + (low < 0 ? all.label + 1 : 0);
    int row = top;
    for (int i = 0; i < std::min(shown, count); ++i) {
        for (int k = 0; k < per; ++k, ++row) {
            if (k == 0) {
                canvas.put(row, 0, str::pad(cats[static_cast<size_t>(i)], names));
            }
            canvas.put(row, zero - 1, Text(U"│"), kMuted);
            const auto& v = value_at(series[static_cast<size_t>(k)].second, static_cast<size_t>(i));
            if (!v) {
                continue;
            }
            const char32_t fill = kFills[static_cast<size_t>(k)];
            const int half = iround(std::abs(*v) * unit * 2);
            Text body = repeat(fill, half / 2);
            if (half % 2 != 0 && *v > 0 && fill == U'█') {
                body += U'▌';
            }
            const int size = static_cast<int>(body.size());
            if (*v >= 0) {
                canvas.put(row, zero, body, k);
                canvas.put(row, zero + size + (size > 0 ? 1 : 0), label(*v));
            } else {
                canvas.put(row, zero - 1 - size, body, k);
                canvas.put(row, zero - 2 - size - str::width(label(*v)), label(*v));
            }
        }
        row += gap;
    }
    if (shown < count) {
        canvas.put(canvas.height() - 1, 0,
                   str::pad(str::say("... and %d more", count - shown), canvas.width()), kMuted);
    }
}

class Plot {
  public:
    Plot(Canvas& canvas, int top, const std::string& kind, const Strings& cats, const AllSeries& series,
         const Limits& all)
        : canvas_(canvas),
          top_(top),
          kind_(kind),
          cats_(cats),
          series_(series),
          low_(all.low),
          high_(all.high) {}

    void draw() {
        const bool line = kind_ == "line";
        if (!line || (low_ > 0 && low_ < high_ * 0.6)) {
            low_ = std::min(0.0, low_);  // columns always grow from zero
        }
        high_ = line ? high_ : std::max(0.0, high_);
        height_ = canvas_.height() - top_ - 2;  // below: the axis and the names
        if (height_ < 3) {
            canvas_.put(top_, 0, _s("Window too small"));
            return;
        }
        const std::vector<double> marks = ticks(low_, high_, std::max(2, std::min(height_ / 2, 6)));
        low_ = marks.front();
        high_ = marks.back();
        int labels = 0;
        for (const double t : marks) {
            labels = std::max(labels, str::width(label(t)));
        }
        left_ = labels + 2;
        width_ = canvas_.width() - left_ - 1;
        base_ = top_ + height_;
        for (const double t : marks) {
            const int row = std::clamp(base_ - iround(height_of(t) / 2), top_, base_);
            canvas_.put(row, 0, str::pad(label(t), labels, true));
            canvas_.put(row, labels + 1, Text(U"┤"), kMuted);
            canvas_.put(row, left_, repeat(U'─', width_), kMuted);
        }
        for (int row = top_; row <= base_; ++row) {
            if (canvas_.is_free(row, labels + 1)) {
                canvas_.put(row, labels + 1, Text(U"│"), kMuted);
            }
        }
        slot_ = static_cast<double>(width_) / static_cast<double>(std::max<size_t>(cats_.size(), 1));
        for (size_t i = 0; i < cats_.size(); ++i) {
            centers_.push_back(left_ + slot_ * static_cast<double>(i) + slot_ / 2);
        }
        if (kind_ == "column" && slot_ >= static_cast<double>(series_.size())) {
            draw_columns();
        } else {  // more columns than places: neighbours are joined
            draw_lines(line);
        }
        draw_names();
    }

  private:
    // In half lines above the bottom
    double height_of(double v) const { return (v - low_) / (high_ - low_) * height_ * 2; }

    void draw_columns() {
        const int per = static_cast<int>(series_.size());
        const int bar = std::min(std::max(1, static_cast<int>((slot_ - 1) / per)), 12);
        const int zero = iround(height_of(0));
        const int gap = bar > 2 && per > 1 ? 1 : 0;
        for (size_t i = 0; i < centers_.size(); ++i) {
            const int left = static_cast<int>(centers_[i] - bar * per / 2.0);
            for (int k = 0; k < per; ++k) {
                const auto& v = value_at(series_[static_cast<size_t>(k)].second, i);
                if (!v) {
                    continue;
                }
                int a = std::min(zero, iround(height_of(*v)));
                int b = std::max(zero, iround(height_of(*v)));
                b += a == b && *v != 0 ? 1 : 0;
                for (int half = a / 2; half < (b + 1) / 2; ++half) {
                    const bool low = a <= half * 2;
                    const bool high = b >= half * 2 + 2;
                    const char32_t ch = low && high ? kFills[static_cast<size_t>(k)] : low ? U'▄' : U'▀';
                    canvas_.put(base_ - 1 - half, left + k * bar, repeat(ch, bar - gap), k);
                }
            }
        }
    }

    void draw_lines(bool line) {
        std::vector<size_t> order(series_.size());
        std::iota(order.begin(), order.end(), 0);
        if (!line) {  // small areas stand before large ones
            const auto size = [&](size_t k) {
                double sum = 0;
                for (const auto& v : series_[k].second) {
                    sum += v ? std::abs(*v) : 0;
                }
                return sum;
            };
            std::stable_sort(order.begin(), order.end(),
                             [&](size_t a, size_t b) { return size(a) > size(b); });
        }
        for (const size_t k : order) {
            const int slot = static_cast<int>(k);
            std::vector<std::pair<double, double>> points;
            for (size_t i = 0; i < std::min(cats_.size(), series_[k].second.size()); ++i) {
                if (const auto& v = series_[k].second[i]) {
                    points.emplace_back(centers_[i], *v);
                }
            }
            for (size_t i = 0; i + 1 < points.size(); ++i) {
                const auto [xa, a] = points[i];
                const auto [xb, b] = points[i + 1];
                for (int x = static_cast<int>(xa); x <= static_cast<int>(xb); ++x) {
                    const double t = xb > xa ? std::clamp((x - xa) / (xb - xa), 0.0, 1.0) : 0;
                    const int row = base_ - iround(height_of(a + (b - a) * t) / 2);
                    if (line) {
                        canvas_.put(row, x, Text(U"·"), slot);
                    } else {
                        for (int y = std::max(row, 0); y < base_; ++y) {
                            canvas_.put(y, x, Text(1, kFills[k]), slot);
                        }
                    }
                }
            }
            if (line) {
                for (const auto& [x, v] : points) {
                    canvas_.put(base_ - iround(height_of(v) / 2), static_cast<int>(x), Text(1, kMarks[k]),
                                slot);
                }
            }
        }
    }

    // Names of the points: all that fit without touching
    void draw_names() {
        const int longest = std::min(std::max(1, widest(cats_, cats_.size())), 12);
        const size_t every =
            static_cast<size_t>(std::max(1.0, std::ceil((longest + 1) / std::max(slot_, 0.01))));
        int end = -1;
        for (size_t i = 0; i < cats_.size(); i += every) {
            const std::string name =
                left_part(cats_[i], std::max(static_cast<int>(slot_ * static_cast<double>(every)) - 1, 1));
            const int width = str::width(name);
            const int x =
                std::max(0, std::min(static_cast<int>(centers_[i]) - width / 2, canvas_.width() - width));
            if (x > end) {
                canvas_.put(base_ + 1, x, name);
                end = x + width;
            }
        }
    }

    Canvas& canvas_;
    int top_;
    const std::string& kind_;
    const Strings& cats_;
    const AllSeries& series_;
    double low_, high_;
    int height_ = 0, left_ = 0, width_ = 0, base_ = 0;
    double slot_ = 1;
    std::vector<double> centers_;
};

}  // namespace

std::vector<std::pair<std::string, std::string>> kind_names() {
    return {{"column", _s("Columns")},
            {"bar", _s("Bars")},
            {"line", _s("Lines")},
            {"area", _s("Areas")},
            {"pie", _s("Shares (pie)")}};
}

std::vector<double> ticks(double low, double high, int n) {
    if (low == high) {
        low = std::min(low, 0.0);
        high = std::max(high, 0.0);
        high = low == high ? 1 : high;
    }
    // halves: the difference of the largest numbers is more than a number can be
    const double raw =
        std::max((high / 2 - low / 2) / std::max(1, n) * 2, std::numeric_limits<double>::min());
    if (!std::isfinite(raw)) {
        return {low, high};
    }
    const double power = std::pow(10, std::floor(std::log10(raw)));
    double step = 20 * power;
    for (const double m : {1.0, 2.0, 2.5, 5.0, 10.0}) {
        if (m * power >= raw * 0.9999) {
            step = m * power;
            break;
        }
    }
    std::vector<double> out;
    const double first = std::floor(low / step + 1e-9);
    const double last = std::ceil(high / step - 1e-9);
    for (double i = first; i <= last && out.size() < 1000; ++i) {
        out.push_back(rounded(i * step, 12));
    }
    if (out.size() < 2 || out.front() == out.back()) {
        out = {low, high};  // numbers too close to each other for steps
    }
    return out;
}

std::string label(double v) {
    struct Size {
        double from, unit;
        const char* name;
    };
    for (const Size& size :
         {Size{1e12, 1e12, N_("T")}, {1e9, 1e9, N_("B")}, {1e6, 1e6, N_("M")}, {1e4, 1e3, N_("K")}}) {
        if (std::abs(v) >= size.from) {
            return numfmt::show(rounded(v / size.unit, 4)).text + _s(size.name);
        }
    }
    return numfmt::show(rounded(v, 6), "", 9).text;
}

Canvas::Canvas(int width, int height)
    : width_(std::max(1, width)),
      height_(std::max(1, height)),
      cells_(static_cast<size_t>(width_) * static_cast<size_t>(height_)) {}

bool Canvas::is_free(int row, int col) const {
    return row >= 0 && row < height_ && col >= 0 && col < width_ && at(row, col).text == U" ";
}

void Canvas::put(int row, int col, const std::string& text, int slot) {
    put(row, col, wide(text), slot);
}

void Canvas::put(int row, int col, const Text& text, int slot) {
    if (row < 0 || row >= height_) {
        return;
    }
    for (char32_t ch : text) {
        ch = ch < U' ' ? U' ' : ch;
        const int width = unicode::width(ch);
        if (width == 0) {
            if (col > 0 && col <= width_) {
                at(row, col - 1).text += ch;
            }
            continue;
        }
        if (col >= 0 && col + width <= width_) {
            at(row, col) = {Text(1, ch), slot};
            if (width == 2) {
                at(row, col + 1) = {Text(), slot};
            }
        }
        col += width;
    }
}

std::vector<Canvas::Segment> Canvas::segments(int row) const {
    std::vector<Segment> out;
    for (int col = 0; col < width_; ++col) {
        const Cell& cell = at(row, col);
        if (out.empty() || out.back().slot != cell.slot) {
            out.push_back({{}, cell.slot});
        }
        out.back().text += cell.text;
    }
    return out;
}

std::string Canvas::text() const {
    std::string out;
    for (int row = 0; row < height_; ++row) {
        Text line;
        for (int col = 0; col < width_; ++col) {
            line += at(row, col).text;
        }
        out += (row > 0 ? "\n" : "") + str::trim_end(narrow(line), " ");
    }
    return out;
}

Canvas draw(const std::string& kind, const std::string& title, const Data& data, int width, int height) {
    Canvas canvas(width, height);
    int top = 0;
    if (!title.empty()) {
        canvas.put(0, std::max(0, (canvas.width() - str::width(title)) / 2), title);
        top = 1;
    }
    AllSeries series = data.series;
    if (series.size() > kSlots.size()) {
        series.resize(kSlots.size());
    }
    const Limits all = limits(series);
    if (all.empty() || data.cats.empty()) {
        canvas.put(canvas.height() / 2, 2, _s("There are no numbers to show"));
        return canvas;
    }
    if (kind == "pie") {
        draw_shares(canvas, top, data.cats, series[0].second);
        return canvas;
    }
    if (series.size() > 1) {
        const TextView marks = kind == "line" ? kMarks : kFills;
        int col = 1;
        for (size_t i = 0; i < series.size(); ++i) {
            const std::string name = left_part(series[i].first, 24);
            const int size = str::width(name);
            if (col + size + 4 > canvas.width() && col > 1) {
                break;
            }
            canvas.put(top, col, Text(1, marks[i]), static_cast<int>(i));
            canvas.put(top, col + 2, name);
            col += size + 4;
        }
        ++top;
    }
    if (kind == "bar") {
        draw_bars(canvas, top, data.cats, series, all);
    } else {
        Plot(canvas, top, kind, data.cats, series, all).draw();
    }
    return canvas;
}

// ================================================================ SVG
namespace {

std::string tip(const std::string& name, const std::string& cat, double v) {
    std::string out;
    for (const std::string& part : {name, cat, numfmt::show(v).text}) {
        if (!part.empty()) {
            out += (out.empty() ? "" : " · ") + part;
        }
    }
    return "<title>" + str::escape(out) + "</title>";
}

std::string svg_pie(const Data& data, int height) {
    double total = 0;
    const std::vector<Share> parts = shares(data.cats, data.series[0].second, 8, total);
    const double cx = 190;
    const double cy = height / 2.0 + 12;
    const double radius = std::min(height / 2.0 - 40, 150.0);
    double a = -kPi / 2;
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        const auto& [name, value] = parts[i];
        const double b = a + value / total * 2 * kPi;
        if (parts.size() == 1) {
            out += str::format("<circle cx=\"%g\" cy=\"%g\" r=\"%g\" fill=\"%s\">", cx, cy, radius, kHex[0]) +
                   tip("", name, value) + "</circle>";
        } else {
            out += str::format(
                       "<path d=\"M%g %gL%.2f %.2fA%g %g 0 %d 1 %.2f %.2fZ\" fill=\"%s\" stroke=\"#ffffff\" "
                       "stroke-width=\"2\">",
                       cx, cy, cx + radius * std::cos(a), cy + radius * std::sin(a), radius, radius,
                       b - a > kPi ? 1 : 0, cx + radius * std::cos(b), cy + radius * std::sin(b), kHex[i]) +
                   tip("", name, value) + "</path>";
        }
        a = b;
        const int y = 60 + static_cast<int>(i) * 24;
        out += str::format(
                   "<rect x=\"400\" y=\"%d\" width=\"12\" height=\"12\" rx=\"2\" fill=\"%s\"/><text "
                   "x=\"420\" y=\"%d\">",
                   y, kHex[i], y + 11) +
               str::escape(name) + " - " + str::escape(numfmt::show(value / total, "0.0%").text) + "</text>";
    }
    return out;
}

size_t longest(const Strings& texts) {
    size_t out = 0;
    for (const std::string& text : texts) {
        out = std::max(out, str::length(text));
    }
    return out;
}

std::string svg_plot(const Chart& chart, const Data& data, const AllSeries& series, const Limits& all,
                     int width, int height) {
    std::string out;
    if (series.size() > 1) {
        int x = 60;
        for (size_t i = 0; i < series.size(); ++i) {
            out += str::format(
                       "<rect x=\"%d\" y=\"34\" width=\"12\" height=\"12\" rx=\"2\" fill=\"%s\"/><text "
                       "x=\"%d\" y=\"44\">",
                       x, kHex[i], x + 17) +
                   str::escape(series[i].first) + "</text>";
            x += 34 + 7 * static_cast<int>(str::length(series[i].first));
        }
    }
    const double least = chart.kind == "line" && all.low > 0.6 * all.high ? all.low : std::min(0.0, all.low);
    const std::vector<double> marks = ticks(least, std::max(0.0, all.high), 5);
    const double low = marks.front();
    const double high = marks.back();
    const bool flat = chart.kind == "bar";
    const int names = static_cast<int>(longest(data.cats));
    Strings labels;
    for (const double t : marks) {
        labels.push_back(label(t));
    }
    const int left = 20 + (flat ? std::min(180, 7 * names) : 7 * static_cast<int>(longest(labels)));
    const int top = 60;
    const int right = width - 40;
    const int bottom = height - 36;
    const auto place = [&](double v) {
        const double t = (v - low) / (high - low);
        return flat ? left + t * (right - left) : bottom - t * (bottom - top);
    };
    for (size_t i = 0; i < marks.size(); ++i) {
        const double p = place(marks[i]);
        out +=
            flat ? str::format(
                       "<line x1=\"%.1f\" y1=\"%d\" x2=\"%.1f\" y2=\"%d\" stroke=\"#e4e4e4\"/><text "
                       "x=\"%.1f\" "
                       "y=\"%d\" fill=\"#666666\" text-anchor=\"middle\">",
                       p, top, p, bottom, p, bottom + 18)
                 : str::format(
                       "<line x1=\"%d\" y1=\"%.1f\" x2=\"%d\" y2=\"%.1f\" stroke=\"#e4e4e4\"/><text x=\"%d\" "
                       "y=\"%.1f\" fill=\"#666666\" text-anchor=\"end\">",
                       left, p, right, p, left - 8, p + 4);
        out += str::escape(labels[i]) + "</text>";
    }
    const size_t count = data.cats.size();
    const double slot = static_cast<double>(flat ? bottom - top : right - left) / static_cast<double>(count);
    const auto every =
        static_cast<size_t>(std::max(1.0, std::ceil((flat ? 16 : 8 * std::min(12, names) + 8) / slot)));
    const auto middle = [&](size_t i) { return slot * (static_cast<double>(i) + 0.5); };
    for (size_t i = 0; i < count; i += every) {
        const std::string name =
            str::length(data.cats[i]) <= 24 ? data.cats[i] : str::part(data.cats[i], 0, 23) + "…";
        out += flat ? str::format("<text x=\"%d\" y=\"%.1f\" text-anchor=\"end\">", left - 8,
                                  top + middle(i) + 4)
                    : str::format("<text x=\"%.1f\" y=\"%d\" text-anchor=\"middle\">", left + middle(i),
                                  bottom + 18);
        out += str::escape(name) + "</text>";
    }
    const bool columns = flat || chart.kind == "column";
    const double per = static_cast<double>(series.size());
    const double thick = std::min(24.0, std::max(1.0, slot * 0.8 / per - 2));
    for (size_t k = 0; k < series.size(); ++k) {
        const std::string name = series.size() > 1 ? series[k].first : "";
        const List& list = series[k].second;
        std::string path, dots;
        double first = -1, last = 0;
        const size_t points = std::min(count, list.size());
        for (size_t i = 0; i < points; ++i) {
            if (!list[i]) {
                continue;
            }
            const double v = *list[i];
            if (columns) {
                const double start =
                    (flat ? top : left) + middle(i) + (static_cast<double>(k) - per / 2) * (thick + 2) + 1;
                const double a = std::min(place(0), place(v));
                const double size = std::max(place(0), place(v)) - a;
                out +=
                    str::format(
                        "<rect x=\"%.1f\" y=\"%.1f\" width=\"%.1f\" height=\"%.1f\" rx=\"%g\" fill=\"%s\">",
                        flat ? a : start, flat ? start : a, flat ? size : thick, flat ? thick : size,
                        std::min(3.0, thick / 3), kHex[k]) +
                    tip(name, data.cats[i], v) + "</rect>";
                continue;
            }
            const double x = left + middle(i);
            path += str::format("%s%.1f,%.1f", path.empty() ? "" : " ", x, place(v));
            first = first < 0 ? x : first;
            last = x;
            const std::string dot = str::format(
                                        "<circle cx=\"%.1f\" cy=\"%.1f\" r=\"4\" fill=\"%s\" "
                                        "stroke=\"#ffffff\" stroke-width=\"2\">",
                                        x, place(v), kHex[k]) +
                                    tip(name, data.cats[i], v) + "</circle>";
            dots = points <= 60 ? dots + dot : dot;
        }
        if (columns || path.empty()) {
            continue;
        }
        if (chart.kind == "area") {
            out += str::format("<polygon points=\"%.1f,%.1f ", first, place(0)) + path +
                   str::format(" %.1f,%.1f\" fill=\"%s\" opacity=\"0.12\"/>", last, place(0), kHex[k]);
        }
        out += "<polyline points=\"" + path +
               str::format(
                   "\" fill=\"none\" stroke=\"%s\" stroke-width=\"2\" stroke-linejoin=\"round\" "
                   "stroke-linecap=\"round\"/>",
                   kHex[k]) +
               dots;
    }
    return out;
}

}  // namespace

std::string to_svg(const Chart& chart, const Data& data, int width, int height) {
    AllSeries series = data.series;
    if (series.size() > std::size(kHex)) {
        series.resize(std::size(kHex));
    }
    const Limits all = limits(series);
    std::string out =
        str::format(
            "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 %d %d\" width=\"%d\" height=\"%d\" "
            "role=\"img\" font-family=\"Calibri,Arial,sans-serif\" font-size=\"12\" fill=\"#191919\">"
            "<rect width=\"100%%\" height=\"100%%\" fill=\"#ffffff\"/>"
            "<text x=\"%d\" y=\"22\" font-size=\"16\" text-anchor=\"middle\">",
            width, height, width, height, width / 2) +
        str::escape(chart.title) + "</text>";
    if (!all.empty() && !data.cats.empty()) {
        out +=
            chart.kind == "pie" ? svg_pie(data, height) : svg_plot(chart, data, series, all, width, height);
    }
    return out + "</svg>";
}

}  // namespace dornix::charts
