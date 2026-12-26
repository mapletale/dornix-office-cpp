#include "forms.h"

#include <algorithm>

#include "clipboard.h"
#include "unicode.h"

namespace dornix {
namespace {

constexpr int kTab = 4;

bool is_left_press(const Event& event) {
    return event.kind == Event::Kind::mouse && event.mouse.action == Mouse::Action::press &&
           event.mouse.button == 1;
}

int columns(TextView text) {
    return static_cast<int>(textutil::display_width(text, kTab));
}

Text copied_here;  // if the system has no clipboard

}  // namespace

std::vector<Text> wide_all(const std::vector<std::string>& texts) {
    std::vector<Text> out;
    out.reserve(texts.size());
    for (const std::string& text : texts) {
        out.push_back(wide(text));
    }
    return out;
}

// ================================================================ TextArea
void TextArea::set(TextView text) {
    lines_ = textutil::split_lines(text);
    go_to(at_);
    undo_.clear();
    kind_.clear();
}

void TextArea::go_to(Position at) {
    at_.row = std::clamp<Index>(at.row, 0, std::ssize(lines_) - 1);
    at_.col = std::clamp<Index>(at.col, 0, std::ssize(lines_[static_cast<size_t>(at_.row)]));
    anchor_.reset();
}

void TextArea::to_end() {
    at_.row = std::ssize(lines_) - 1;
    at_.col = std::ssize(lines_.back());
}

std::optional<std::pair<Position, Position>> TextArea::selection() const {
    if (!anchor_ || *anchor_ == at_) {
        return std::nullopt;
    }
    return std::minmax(*anchor_, at_);
}

Text TextArea::selected() const {
    const auto range = selection();
    if (!range) {
        return {};
    }
    const auto [a, b] = *range;
    Text out;
    for (Index row = a.row; row <= b.row; ++row) {
        const TextView line = lines_[static_cast<size_t>(row)];
        const Index from = row == a.row ? a.col : 0;
        const Index to = row == b.row ? b.col : std::ssize(line);
        out += (row > a.row ? U"\n" : U"") +
               Text(line.substr(static_cast<size_t>(from), static_cast<size_t>(to - from)));
    }
    return out;
}

bool TextArea::erase_selection() {
    const auto range = selection();
    anchor_.reset();
    if (!range) {
        return false;
    }
    const auto [a, b] = *range;
    Text& first = lines_[static_cast<size_t>(a.row)];
    first = first.substr(0, static_cast<size_t>(a.col)) +
            lines_[static_cast<size_t>(b.row)].substr(static_cast<size_t>(b.col));
    lines_.erase(lines_.begin() + a.row + 1, lines_.begin() + b.row + 1);
    at_ = a;
    return true;
}

void TextArea::select(Position from, Position to) {
    go_to(from);
    const Position begin = at_;
    go_to(to);
    anchor_ = begin;
}

void TextArea::remember(const char* kind) {
    if (kind_ != kind || kind_ == "edit") {
        undo_.push_back({lines_, at_});
        if (undo_.size() > 200) {
            undo_.erase(undo_.begin());
        }
    }
    kind_ = kind;
}

void TextArea::insert(TextView text) {
    erase_selection();
    std::vector<Text> parts = textutil::split_lines(text);
    Text& line = lines_[static_cast<size_t>(at_.row)];
    const Text tail = line.substr(static_cast<size_t>(at_.col));
    line.resize(static_cast<size_t>(at_.col));
    line += parts.front();
    if (parts.size() > 1) {
        lines_.insert(lines_.begin() + at_.row + 1, parts.begin() + 1, parts.end());
        at_.row += std::ssize(parts) - 1;
    }
    Text& last = lines_[static_cast<size_t>(at_.row)];
    at_.col = std::ssize(last);
    last += tail;
}

std::vector<TextArea::Row> TextArea::rows() const {
    std::vector<Row> out;
    for (Index i = 0; i < std::ssize(lines_); ++i) {
        const Text& line = lines_[static_cast<size_t>(i)];
        const auto starts = textutil::wrap_points(line, std::max(1, width_), kTab);
        for (size_t k = 0; k < starts.size(); ++k) {
            out.push_back({i, starts[k], k + 1 < starts.size() ? starts[k + 1] : std::ssize(line)});
        }
    }
    return out;
}

size_t TextArea::row_of_cursor(const std::vector<Row>& rows) const {
    size_t found = 0;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].line == at_.row && rows[i].begin <= at_.col) {
            found = i;
        }
    }
    return found;
}

namespace {

// The character of the piece begin..end at the column x. last: the piece ends with the line.
Index col_at(TextView line, Index begin, Index end, Index x, bool last) {
    Index col = begin;
    while (col < end &&
           columns(line.substr(static_cast<size_t>(begin), static_cast<size_t>(col + 1 - begin))) <= x) {
        ++col;
    }
    return !last && col == end && col > begin ? col - 1 : col;
}

}  // namespace

bool TextArea::move_vertically(int step) {
    const std::vector<Row> all = rows();
    const auto from = static_cast<Index>(row_of_cursor(all));
    const Index to = std::clamp<Index>(from + step, 0, std::ssize(all) - 1);
    if (from == to) {
        return false;
    }
    const Row& now = all[static_cast<size_t>(from)];
    const Index x =
        columns(TextView(lines_[static_cast<size_t>(at_.row)])
                    .substr(static_cast<size_t>(now.begin), static_cast<size_t>(at_.col - now.begin)));
    const Row& row = all[static_cast<size_t>(to)];
    const Text& line = lines_[static_cast<size_t>(row.line)];
    at_ = {row.line, col_at(line, row.begin, row.end, x, row.end == std::ssize(line))};
    return true;
}

bool TextArea::move(const std::string& key) {
    const Text& line = lines_[static_cast<size_t>(at_.row)];
    if (key == "Left") {
        if (at_.col > 0) {
            --at_.col;
        } else if (at_.row > 0) {
            --at_.row;
            at_.col = std::ssize(lines_[static_cast<size_t>(at_.row)]);
        }
    } else if (key == "Right") {
        if (at_.col < std::ssize(line)) {
            ++at_.col;
        } else if (at_.row + 1 < std::ssize(lines_)) {
            at_ = {at_.row + 1, 0};
        }
    } else if (key == "Up" || key == "Down") {
        return move_vertically(key == "Up" ? -1 : 1);
    } else if (key == "PgUp" || key == "PgDn") {
        move_vertically(key == "PgUp" ? -8 : 8);
    } else if (key == "Home") {
        at_.col = 0;
    } else if (key == "End") {
        at_.col = std::ssize(line);
    } else if (key == "C-Home") {
        at_ = {};
    } else if (key == "C-End") {
        to_end();
    } else if (key == "C-Left") {
        at_.col = textutil::word_left(line, at_.col);
    } else if (key == "C-Right") {
        at_.col = textutil::word_right(line, at_.col);
    }
    return true;
}

bool TextArea::handle(const Event& event) {
    static const std::set<std::string> kMoves{"Left", "Right", "Up",     "Down",  "Home",   "End",
                                              "PgUp", "PgDn",  "C-Home", "C-End", "C-Left", "C-Right"};
    if (event.kind == Event::Kind::paste) {
        remember("edit");
        insert(event.text);
        return true;
    }
    if (event.kind != Event::Kind::key) {
        return false;
    }
    const std::string& key = event.key;
    std::string base = key;
    if (const size_t shift = key.find("S-"); key.size() > 2 && shift != key.npos) {
        base.erase(shift, 2);
    }
    if (kMoves.contains(base)) {
        if (base != key) {
            anchor_ = anchor_ ? anchor_ : at_;
            move(base);
            return true;
        }
        anchor_.reset();
        return move(key);
    }
    const auto here = static_cast<size_t>(at_.row);
    if (key == "Enter") {
        remember("edit");
        insert(U"\n");
    } else if ((key == "Backspace" || key == "Del") && selection()) {
        remember("edit");
        erase_selection();
    } else if (key == "Backspace") {
        remember("erase");
        if (at_.col > 0) {
            lines_[here].erase(static_cast<size_t>(--at_.col), 1);
        } else if (at_.row > 0) {
            at_ = {at_.row - 1, std::ssize(lines_[here - 1])};
            lines_[here - 1] += lines_[here];
            lines_.erase(lines_.begin() + at_.row + 1);
        }
    } else if (key == "Del") {
        remember("erase");
        if (at_.col < std::ssize(lines_[here])) {
            lines_[here].erase(static_cast<size_t>(at_.col), 1);
        } else if (here + 1 < lines_.size()) {
            lines_[here] += lines_[here + 1];
            lines_.erase(lines_.begin() + at_.row + 1);
        }
    } else if (key == "C-k" || key == "F8") {
        remember("edit");
        lines_.erase(lines_.begin() + at_.row);
        if (lines_.empty()) {
            lines_.emplace_back();
        }
        go_to({at_.row, 0});
    } else if (key == "M-Up" || key == "M-Down") {
        const Index other = at_.row + (key == "M-Down" ? 1 : -1);
        if (other >= 0 && other < std::ssize(lines_)) {
            remember("edit");
            std::swap(lines_[here], lines_[static_cast<size_t>(other)]);
            at_.row = other;
        }
    } else if (key == "C-a") {
        anchor_ = Position{};
        to_end();
    } else if (key == "C-c" || key == "C-Ins" || key == "C-x" || key == "S-Del") {
        if (selection()) {
            copied_here = selected();
            clipboard::copy(copied_here);
            if (key == "C-x" || key == "S-Del") {
                remember("edit");
                erase_selection();
            }
        }
    } else if (key == "C-z") {
        if (!undo_.empty()) {
            lines_ = std::move(undo_.back().lines);
            at_ = undo_.back().at;
            undo_.pop_back();
            kind_.clear();
            anchor_.reset();
        }
    } else if (key == "C-v" || key == "S-Ins") {
        const auto outside = clipboard::paste();
        const Text text = outside && !outside->empty() ? *outside : copied_here;
        if (!text.empty()) {
            remember("edit");
            insert(text);
        }
    } else if (event.character != 0) {
        remember("type");
        insert(TextView(&event.character, 1));
    } else {
        return false;
    }
    return true;
}

void TextArea::click(int row, int col) {
    const std::vector<Row> all = rows();
    const Row& found = all[static_cast<size_t>(std::clamp<Index>(top_ + row, 0, std::ssize(all) - 1))];
    const Text& line = lines_[static_cast<size_t>(found.line)];
    at_ = {found.line, col_at(line, found.begin, found.end, col, found.end == std::ssize(line))};
    anchor_.reset();
}

std::optional<Screen::Place> TextArea::draw(Ui& ui, const Ui::Box& box, const Style& style, bool focused,
                                            const std::function<std::optional<Style>(Index)>& look) {
    width_ = box.width - 1;
    const std::vector<Row> all = rows();
    const auto here = static_cast<Index>(row_of_cursor(all));
    top_ = std::clamp(top_, here - box.height + 1, here);
    top_ = std::clamp<Index>(top_, 0, std::ssize(all) - 1);
    const auto chosen = focused ? selection() : std::nullopt;
    const auto piece = [&](const Row& row, Index from, Index to) {
        const Text& line = lines_[static_cast<size_t>(row.line)];
        Text out;
        for (Index i = from; i < to; ++i) {
            const char32_t ch = line[static_cast<size_t>(i)];
            const Index x = textutil::display_width(
                TextView(line).substr(static_cast<size_t>(row.begin), static_cast<size_t>(i - row.begin)),
                kTab);
            out += ch == U'\t' ? Text(static_cast<size_t>(kTab - x % kTab), U' ') : Text(1, ch);
        }
        return out;
    };
    for (int n = 0; n < box.height; ++n) {
        const int y = box.row + n;
        if (top_ + n >= std::ssize(all)) {
            ui.screen().fill(y, box.col, box.width, style);
            continue;
        }
        const Row& row = all[static_cast<size_t>(top_ + n)];
        const Style line_style = (look ? look(row.line) : std::nullopt).value_or(style);
        ui.screen().fill(y, box.col, box.width, line_style);
        ui.screen().put(y, box.col, piece(row, row.begin, row.end), line_style, box.width);
        if (chosen && chosen->first.row <= row.line && row.line <= chosen->second.row) {
            const auto [a, b] = *chosen;
            const Index from = row.line == a.row ? std::max(row.begin, a.col) : row.begin;
            const Index to = row.line == b.row ? std::min(row.end, b.col) : row.end;
            const bool line_end =
                row.line < b.row && row.end == std::ssize(lines_[static_cast<size_t>(row.line)]);
            if (from <= to) {
                const int x = columns(piece(row, row.begin, from));
                ui.screen().put(y, box.col + x, piece(row, from, to) + (line_end ? U" " : U""),
                                ui.style(Role::sel), box.width - x);
            }
        }
    }
    if (!focused) {
        return std::nullopt;
    }
    const int x =
        columns(piece(all[static_cast<size_t>(here)], all[static_cast<size_t>(here)].begin, at_.col));
    return Screen::Place{box.row + static_cast<int>(here - top_), box.col + std::min(x, box.width - 1)};
}

// ================================================================ Form
Form& Form::edit(std::string name, std::string label, std::string_view value, std::vector<Text> history) {
    inputs_.push_back(
        {Kind::edit, std::move(name), std::move(label), LineEdit(wide(value), std::move(history))});
    return *this;
}

Form& Form::keep() {
    inputs_.back().line.keep_text();
    return *this;
}

Form& Form::check(std::string name, std::string label, bool on) {
    Input input{Kind::check, std::move(name), std::move(label), LineEdit()};
    input.on = on;
    inputs_.push_back(std::move(input));
    return *this;
}

Form& Form::choice(std::string name, std::string label, Items items, const std::string& value) {
    Input input{Kind::choice, std::move(name), std::move(label), LineEdit()};
    const auto found =
        std::find_if(items.begin(), items.end(), [&](const auto& item) { return item.first == value; });
    input.chosen = found == items.end() ? 0 : static_cast<size_t>(found - items.begin());
    input.items = std::move(items);
    inputs_.push_back(std::move(input));
    return *this;
}

Form& Form::date(std::string name, std::string label, std::optional<dates::Date> value, bool need) {
    Input input{Kind::date, std::move(name), std::move(label),
                LineEdit(value ? wide(dates::show(*value)) : Text())};
    input.on = need;
    inputs_.push_back(std::move(input));
    return *this;
}

Form& Form::text(std::string name, std::string label, std::string_view value, int rows) {
    Input input{Kind::text, std::move(name), std::move(label), LineEdit(), TextArea(wide(value))};
    input.rows = rows;
    inputs_.push_back(std::move(input));
    return *this;
}

Form& Form::label(std::string label, bool heading) {
    Input input{Kind::label, {}, std::move(label), LineEdit()};
    input.on = heading;
    inputs_.push_back(std::move(input));
    return *this;
}

const Form::Input& Form::input(std::string_view name) const {
    return *std::find_if(inputs_.begin(), inputs_.end(), [&](const Input& i) { return i.name == name; });
}

std::string Form::operator[](std::string_view name) const {
    const Input& i = input(name);
    return i.kind == Kind::text     ? narrow(i.area.text())
           : i.kind == Kind::choice ? i.items[i.chosen].first
                                    : narrow(i.line.text());
}

bool Form::on(std::string_view name) const {
    return input(name).on;
}

std::optional<dates::Date> Form::day(std::string_view name) const {
    return dates::parse_date(narrow(input(name).line.text()));
}

std::string Form::wrong_date() {
    for (size_t i = 0; i < inputs_.size(); ++i) {
        if (inputs_[i].kind != Kind::date) {
            continue;
        }
        const std::string typed = str::trim(narrow(inputs_[i].line.text()));
        if (!typed.empty() && !dates::parse_date(typed)) {
            focus_ = i;
            return str::say("This is not a date: %s", typed);
        }
        if (typed.empty() && inputs_[i].on) {
            focus_ = i;
            return _s("A date is required");
        }
    }
    return "";
}

void Form::step(int direction) {
    const size_t count = inputs_.size();
    do {
        focus_ = (focus_ + count + static_cast<size_t>(direction + static_cast<int>(count))) % count;
    } while (inputs_[focus_].kind == Kind::label);
}

void Form::draw() {
    const auto [rows, cols] = ui_.screen().size();
    const int width = std::min(width_, cols - 2);
    std::vector<Text> lines;
    if (!about_.empty()) {
        lines = wrap_text(wide(about_), std::max(10, width - 6));
    }
    std::vector<int> heights;
    bool has_date = false;
    int total = 0;
    for (const Input& i : inputs_) {
        heights.push_back(i.rows);
        total += i.rows;
        has_date = has_date || i.kind == Kind::date;
    }
    const int extra = note_ || verify_ || has_date ? 1 : 0;
    int room = rows - 6 - extra - static_cast<int>(lines.size());
    if (room < 3 && !lines.empty()) {
        lines.clear();
        room = rows - 6 - extra;
    }
    for (size_t i = 0; i < inputs_.size(); ++i) {  // long texts give way first
        while (inputs_[i].kind == Kind::text && total > room && heights[i] > 2) {
            --heights[i];
            --total;
        }
    }
    ui_.draw_background();
    const int body = std::max(1, std::min(total, room));
    box_ = ui_.centered(body + static_cast<int>(lines.size()) + extra + 4, width);
    ui_.draw_frame(box_, wide(title_));
    const Style& plain = ui_.style(Role::dialog);
    const int left = box_.col + 3;
    const int inside = box_.width - 6;
    int row = box_.row + 1;
    for (const Text& line : lines) {
        ui_.screen().put(row++, left, line, plain, inside);
    }
    // Scroll so that the field with the focus is seen in full
    int before = 0;
    for (size_t i = 0; i < focus_; ++i) {
        before += heights[i];
    }
    top_ = std::min(top_, before);
    top_ = std::max(top_, before + heights[focus_] - body);
    top_ = std::clamp(top_, 0, std::max(0, total - body));
    int longest = 0;
    for (const Input& i : inputs_) {
        if (i.kind != Kind::check && i.kind != Kind::label) {
            longest = std::max(longest, columns(HotLabel(wide(i.label)).text));
        }
    }
    label_width_ = std::min(longest + 2, inside / 2);
    zones_.clear();
    std::optional<Screen::Place> cursor;
    int line = -top_;
    for (size_t i = 0; i < inputs_.size(); ++i) {
        for (int part = 0; part < heights[i]; ++part, ++line) {
            if (line < 0 || line >= body) {
                continue;
            }
            // A long text is drawn at once with its first visible line
            const int visible = part == 0 || line == 0 ? std::min(heights[i] - part, body - line) : 0;
            const auto place = draw_input(inputs_[i], i == focus_, row + line, left, inside, part, visible);
            cursor = i == focus_ && place ? place : cursor;
            zones_.push_back({row + line, i, part});
        }
    }
    ui_.draw_scrollbar(row, box_.col + box_.width - 1, body, top_, total);
    const int bottom = box_.row + box_.height;
    if (!wrong_.empty()) {
        put(ui_, bottom - 3, left, wrong_, ui_.style(Role::error), inside);
    } else if (note_) {
        put(ui_, bottom - 3, left, note_(*this), plain, inside);
    }
    const Kind kind = inputs_[focus_].kind;
    std::string hint = !hint_.empty()         ? hint_
                       : kind == Kind::choice ? _s("Left/Right, Space - choose   Enter - OK   Esc - cancel")
                       : kind == Kind::date   ? _s("F4 - calendar   Enter - OK   Esc - cancel")
                       : kind == Kind::text   ? _s("F2 - OK   Tab - next field   Esc - cancel")
                                              : _s("Enter - OK   Esc - cancel   Tab - next field");
    while (str::width(hint) > inside && str::contains(hint, "   ")) {
        hint.resize(hint.rfind("   "));  // whole hints only
    }
    put(ui_, bottom - 2, left, hint, ui_.style(Role::dialog_hot), inside);
    ui_.show(cursor);
}

std::optional<Screen::Place> Form::draw_input(Input& input, bool focused, int row, int col, int width,
                                              int part, int height) {
    const Style& plain = ui_.style(Role::dialog);
    const Style& hot = ui_.style(Role::dialog_hot);
    Screen& screen = ui_.screen();
    if (input.kind == Kind::label) {
        put(ui_, row, col, input.label, input.on ? ui_.style(Role::dialog_title) : plain, width);
        return std::nullopt;
    }
    if (input.kind == Kind::check) {
        const Style& style = focused ? ui_.style(Role::list_sel) : plain;
        screen.put(row, col, input.on ? U"[x] " : U"[ ] ", style);
        ui_.put_label(row, col + 4, HotLabel(wide(input.label)), style, focused ? style : hot, width - 4);
        return focused ? std::optional(Screen::Place{row, col + 1}) : std::nullopt;
    }
    if (part == 0) {
        ui_.put_label(row, col, HotLabel(wide(input.label)), plain, hot, label_width_ - 1);
    }
    const Style& style = ui_.style(focused ? Role::input_focus : Role::input);
    const int left = col + label_width_;
    const int room = width - label_width_;
    if (input.kind == Kind::choice) {
        screen.fill(row, left, room, style);
        put(ui_, row, left, "◄ " + str::pad(input.items[input.chosen].second, std::max(0, room - 4)) + " ►",
            style, room);
        return focused ? std::optional(Screen::Place{row, left + 2}) : std::nullopt;
    }
    if (input.kind == Kind::text) {
        return height > 0 ? input.area.draw(ui_, {row, left, height, room}, style, focused) : std::nullopt;
    }
    const Screen::Place place = input.line.draw(screen, row, left, room, style, focused);
    return focused ? std::optional(place) : std::nullopt;
}

bool Form::run() {
    if (inputs_[focus_].kind == Kind::label) {
        step(1);
    }
    while (true) {
        draw();
        const Event event = ui_.read();
        if (event.kind == Event::Kind::resize) {
            continue;
        }
        wrong_.clear();
        const std::string& key = event.key;
        Input& input = inputs_[focus_];
        if (key == "Esc") {
            return false;
        }
        if (key == "F2" || key == "C-s" || (key == "Enter" && input.kind != Kind::text)) {
            wrong_ = wrong_date();
            if (wrong_.empty() && verify_) {
                wrong_ = verify_(*this);
            }
            if (wrong_.empty()) {
                return true;
            }
            continue;
        }
        if (event.kind == Event::Kind::mouse) {
            click(event.mouse);
        } else if (key == "Tab" || key == "S-Tab") {
            step(key == "Tab" ? 1 : -1);
        } else if (input.kind == Kind::text) {
            if (!input.area.handle(event) && (key == "Up" || key == "Down")) {
                step(key == "Up" ? -1 : 1);
            }
        } else if (key == "Up" || key == "Down") {
            step(key == "Up" ? -1 : 1);
        } else if (const Text name = wide(key); name.size() == 3 && name.starts_with(U"M-")) {
            for (size_t i = 0; i < inputs_.size(); ++i) {
                if (is_hot_key(name[2], HotLabel(wide(inputs_[i].label)).letter())) {
                    focus_ = i;
                    inputs_[i].on = inputs_[i].kind == Kind::check ? !inputs_[i].on : inputs_[i].on;
                    break;
                }
            }
        } else if (input.kind == Kind::check) {
            input.on = key == " " ? !input.on : input.on;
        } else if (input.kind == Kind::choice) {
            choose(input, event);
        } else if (input.kind == Kind::date && key == "F4") {
            if (const auto day = pick_date(ui_, dates::parse_date(narrow(input.line.text())))) {
                input.line.set(wide(dates::show(*day)));
            }
        } else {
            input.line.handle(event);
        }
    }
}

void Form::turn(Input& input, int step) {
    input.chosen = (input.chosen + input.items.size() +
                    static_cast<size_t>(step + static_cast<int>(input.items.size()))) %
                   input.items.size();
}

void Form::open_list(Input& input) {
    Ui::List list{
        HotLabel(wide(str::trim_end(input.label, ": "))).text, {}, static_cast<Index>(input.chosen)};
    for (const auto& [value, label] : input.items) {
        list.items.push_back(wide(label));
    }
    input.chosen = static_cast<size_t>(ui_.choose(list).value_or(static_cast<Index>(input.chosen)));
}

void Form::choose(Input& input, const Event& event) {
    if (event.key == "Left" || event.key == "Right") {
        turn(input, event.key == "Right" ? 1 : -1);
    } else if (event.key == " " || event.key == "F4") {
        open_list(input);
    } else if (event.character != 0) {
        for (size_t step = 1; step <= input.items.size(); ++step) {
            const size_t i = (input.chosen + step) % input.items.size();
            const Text label = wide(input.items[i].second);
            if (!label.empty() && is_hot_key(event.character, label[0])) {
                input.chosen = i;
                break;
            }
        }
    }
}

void Form::click(const Mouse& mouse) {
    if (mouse.action == Mouse::Action::wheel_up || mouse.action == Mouse::Action::wheel_down) {
        step(mouse.action == Mouse::Action::wheel_up ? -1 : 1);
        return;
    }
    if (mouse.action != Mouse::Action::press || mouse.button != 1) {
        return;
    }
    const int left = box_.col + 3 + label_width_;
    for (const Zone& zone : zones_) {
        Input& input = inputs_[zone.input];
        if (zone.row != mouse.row || mouse.col <= box_.col || mouse.col >= box_.col + box_.width - 1 ||
            input.kind == Kind::label) {
            continue;
        }
        focus_ = zone.input;
        if (input.kind == Kind::check) {
            input.on = !input.on;
        } else if (input.kind == Kind::text) {
            input.area.click(zone.part, mouse.col - left);
        } else if (input.kind == Kind::choice && mouse.col >= left) {
            if (mouse.col < left + 2) {
                turn(input, -1);
            } else if (mouse.col >= box_.col + box_.width - 5) {
                turn(input, 1);
            } else {
                open_list(input);
            }
        }
        return;
    }
}

// ================================================================ calendars
std::string month_name(int month) {
    static constexpr const char* kNames =
        N_("January February March April May June July August September October November December");
    return str::words(_s(kNames)).at(static_cast<size_t>(month - 1));
}

std::string weekday_name(int weekday) {
    static constexpr const char* kNames = N_("Monday Tuesday Wednesday Thursday Friday Saturday Sunday");
    return str::words(_s(kNames)).at(static_cast<size_t>(weekday % 7));
}

std::string month_day(const dates::Date& day) {
    if (dates::month_first()) {
        return month_name(day.month) + " " + std::to_string(day.day);
    }
    static constexpr const char* kNames =
        N_("january|february|march|april|may|june|july|august|september|october|november|december (after a "
           "day)");
    const std::string names = _s(kNames);
    return std::to_string(day.day) + " " +
           str::split(names.substr(0, names.find(" (")), '|').at(static_cast<size_t>(day.month - 1));
}

std::string weekday_short(int weekday) {
    return str::words(_s("Mo Tu We Th Fr Sa Su")).at(static_cast<size_t>(weekday % 7));
}

int& first_weekday() {
    static int day = 0;
    return day;
}

std::vector<std::vector<dates::Date>> month_weeks(int year, int month, int first) {
    dates::Date day{year, month, 1};
    day = day + -((dates::weekday(day) - first + 7) % 7);
    std::vector<std::vector<dates::Date>> out;
    do {
        std::vector<dates::Date>& week = out.emplace_back();
        for (int i = 0; i < 7; ++i, day = day + 1) {
            week.push_back(day);
        }
    } while (day.month == month);
    return out;
}

void draw_month(Ui& ui, int row, int col, const dates::Date& chosen, int first, const std::set<long>& marks,
                std::optional<Style> base) {
    for (int i = 0; i < 7; ++i) {
        put(ui, row, col + i * 3, str::pad(weekday_short(first + i), 2), ui.style(Role::dialog_title));
    }
    const dates::Date now = dates::today();
    const auto weeks = month_weeks(chosen.year, chosen.month, first);
    for (size_t r = 0; r < weeks.size(); ++r) {
        for (size_t c = 0; c < 7; ++c) {
            const dates::Date& day = weeks[r][c];
            if (day.month != chosen.month) {
                continue;
            }
            const Style style = day == chosen                         ? ui.style(Role::list_sel)
                                : day == now                          ? ui.style(Role::status_acc)
                                : marks.contains(dates::to_days(day)) ? ui.style(Role::dialog_hot)
                                                                      : base.value_or(ui.style(Role::dialog));
            put(ui, row + 1 + static_cast<int>(r), col + static_cast<int>(c) * 3, str::format("%2d", day.day),
                style);
        }
    }
}

std::optional<dates::Date> month_day_at(int row, int col, int year, int month, int first) {
    const auto weeks = month_weeks(year, month, first);
    if (row < 1 || row > std::ssize(weeks) || col < 0 || col >= 21) {
        return std::nullopt;
    }
    const dates::Date day = weeks[static_cast<size_t>(row - 1)][static_cast<size_t>(col / 3)];
    return day.month == month ? std::optional(day) : std::nullopt;
}

std::optional<dates::Date> pick_date(Ui& ui, std::optional<dates::Date> start) {
    const int first = first_weekday();
    dates::Date day = start.value_or(dates::today());
    while (true) {
        ui.draw_background();
        const Ui::Box box = ui.centered(12, 30);
        ui.draw_frame(box, wide(month_name(day.month) + " " + std::to_string(day.year)));
        draw_month(ui, box.row + 1, box.col + 4, day, first);
        put(ui, box.row + box.height - 2, box.col + 2, _s("PgUp/PgDn - month"), ui.style(Role::dialog_hot),
            box.width - 4);
        ui.show();
        const Event event = ui.read();
        const std::string& key = event.key;
        dates::Date to = day;
        if (key == "Left" || key == "Right" || key == "Up" || key == "Down") {
            to = day + (key == "Left" ? -1 : key == "Right" ? 1 : key == "Up" ? -7 : 7);
        } else if (key == "PgUp" || key == "PgDn") {
            to = dates::add_months(day, key == "PgDn" ? 1 : -1);
        } else if (key == "Home") {
            to = dates::today();
        } else if (key == "Enter" || key == " ") {
            return day;
        } else if (key == "Esc" || key == "F10") {
            return std::nullopt;
        } else if (is_left_press(event)) {
            if (const auto hit = month_day_at(event.mouse.row - box.row - 1, event.mouse.col - box.col - 4,
                                              day.year, day.month, first)) {
                return hit;
            }
        }
        day = dates::is_valid(to) ? to : day;
    }
}

// ================================================================ lists
std::optional<size_t> choose_one(Ui& ui, const std::string& title, const std::vector<std::string>& items,
                                 size_t selected, bool filter, const std::string& hint) {
    Ui::List list{wide(title), wide_all(items), static_cast<Index>(selected), wide(hint), filter};
    const auto i = ui.choose(list);
    return i ? std::optional(static_cast<size_t>(*i)) : std::nullopt;
}

std::optional<size_t> choose_row(Ui& ui, const std::string& title,
                                 const std::vector<std::vector<std::string>>& rows,
                                 const std::vector<std::string>& heads, size_t selected,
                                 const std::string& hint) {
    std::vector<int> widths;
    for (size_t i = 0; i < heads.size(); ++i) {
        int width = str::width(heads[i]);
        for (const auto& row : rows) {
            width = std::max(width, str::width(row[i]));
        }
        widths.push_back(width);
    }
    const int room = ui.screen().size().cols - 12 - 2 * static_cast<int>(heads.size());
    int total = 0;
    for (const int width : widths) {
        total += width;
    }
    while (total > room) {
        const auto widest = std::max_element(widths.begin(), widths.end());
        if (*widest <= 6) {
            break;
        }
        --*widest;
        --total;
    }
    Ui::List list{wide(title), {}, static_cast<Index>(selected), wide(hint), true};
    for (const auto& row : rows) {
        std::string line;
        for (size_t i = 0; i < row.size(); ++i) {
            line += (i > 0 ? "  " : "") + str::pad(row[i], widths[i]);
        }
        list.items.push_back(wide(line));
        list.full.push_back(wide(str::join(row, " ")));
    }
    const auto i = ui.choose(list);
    return i ? std::optional(static_cast<size_t>(*i)) : std::nullopt;
}

bool confirm(Ui& ui, const std::string& title, const std::string& text, int chosen) {
    return ui.ask({wide(title), wide(text), {}, chosen}) == 0;
}

}  // namespace dornix
