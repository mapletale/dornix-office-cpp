#include "builder.h"

#include <algorithm>
#include <map>

#include "str.h"
#include "unicode.h"

namespace dornix::documents {

using markup::Align;
using markup::Block;
using markup::Span;
using markup::Spans;

namespace {

constexpr int kLetter = 120;  // the usual width of a letter
constexpr int kFarRight = 16, kFarthest = 60;

void without_bold(Spans& spans) {
    for (Span& s : spans) {
        s.marks.bold = false;
    }
}

}  // namespace

void Builder::in_cell(const Spans& spans, Align align) {
    if (!cell_) {
        cell_.emplace();
        if (align != Align::left) {
            columns_.try_emplace(row_.size(), align);
        }
    } else if (!cell_->empty() && !spans.empty()) {
        cell_->push_back({"\n", {}, ""});
    }
    cell_->insert(cell_->end(), spans.begin(), spans.end());
}

void Builder::end_cell() {
    row_.push_back(cell_.value_or(Spans()));
    cell_.reset();
}

void Builder::end_row() {
    if (cell_ && !cell_->empty()) {
        end_cell();
    }
    cell_.reset();
    if (!row_.empty()) {
        rows_.push_back(std::move(row_));
    }
    row_.clear();
}

void Builder::end_table() {
    end_row();
    auto rows = std::move(rows_);
    const auto columns = std::move(columns_);
    rows_.clear();
    columns_.clear();
    size_t width = 0;  // without the empty columns at the end
    for (auto& row : rows) {
        for (size_t i = 0; i < row.size(); ++i) {
            row[i] = markup::join(row[i]);
            width = row[i].empty() ? width : std::max(width, i + 1);
        }
    }
    if (width == 0) {
        return;
    }
    if (width == 1 && rows.size() == 1) {  // a frame around a text
        out.push_back(Block::of_text(rows[0][0]));
        return;
    }
    for (auto& row : rows) {
        row.resize(width);
    }
    std::for_each(rows[0].begin(), rows[0].end(), without_bold);
    std::vector<Align> aligns(width);
    for (const auto& [i, align] : columns) {
        if (i < width) {
            aligns[i] = align;
        }
    }
    out.push_back(Block::of_table(std::move(rows), std::move(aligns)));
}

void Builder::add(Block block) {
    end_table();
    if (block.kind <= Block::quote) {
        block.spans = markup::join(block.spans);
        if (markup::is_blank(block.spans)) {
            return;
        }
    }
    out.push_back(std::move(block));
}

void Builder::code(const std::string& text) {
    end_table();
    if (out.empty() || out.back().kind != Block::code) {
        out.push_back(Block::of_code({}));
    }
    const auto lines = str::split(text, '\n');
    out.back().lines.insert(out.back().lines.end(), lines.begin(), lines.end());
}

void Builder::heading(int level, Spans spans) {
    without_bold(spans);
    for (Span& s : spans) {
        s.text = str::replace(s.text, "\n", " ");
    }
    add(Block::of_heading(std::clamp(level, 1, 6), std::move(spans)));
}

void Builder::paragraph(const Spans& spans, Align align, int left) {
    const int letters = left / kLetter;
    add(Block::of_text(spans, align,
                       align == Align::left && letters >= kFarRight ? std::min(letters, kFarthest) : 0));
}

void Builder::item(int depth, std::optional<int> number, const Spans& spans) {
    add(Block::of_item(depth, number, spans));
}

void Builder::quote(const Spans& spans) {
    add(Block::of_quote(spans));
}

int Builder::count(const std::string& list, int depth, int start) {
    auto& counters = counters_[list];
    const int number = ++counters.try_emplace(depth, start - 1).first->second;
    counters.erase(counters.upper_bound(depth), counters.end());
    return number;
}

void Builder::page() {
    end_table();
    if (!out.empty() && out.back().kind != Block::page) {
        out.push_back(Block::of_kind(Block::page));
    }
}

markup::Blocks Builder::done() {
    end_table();
    while (!out.empty() && out.back().kind == Block::page) {
        out.pop_back();
    }
    markup::tidy_depths(out);
    return std::move(out);
}

std::string symbol(char32_t code, const std::string& font) {
    // the letters that are met most; the rest are bullets and boxes
    static const std::map<char32_t, std::string> kSymbol = [] {
        std::map<char32_t, std::string> all = {
            {0xB7, "•"}, {0xA7, "♣"}, {0xAE, "→"}, {0xAC, "←"}, {0xAD, "↑"}, {0xAF, "↓"},
            {0xB3, "≥"}, {0xA3, "≤"}, {0xB9, "≠"}, {0xBB, "≈"}, {0xB1, "±"}, {0xB4, "×"},
            {0xB8, "÷"}, {0xA5, "∞"}, {0xB0, "°"}, {0xD6, "√"}, {0xE5, "∑"}, {0xF2, "∫"},
            {0xCE, "∈"}, {0xDE, "⇒"}, {0xDB, "⇔"}, {0xB2, "″"}, {0xA2, "′"}, {0xD2, "®"},
            {0xD3, "©"}, {0xD4, "™"}, {0x2D, "−"}, {0x22, "∀"}, {0x24, "∃"}};
        const Text latin = U"abgdezhqiklmnxoprstufcywGDQLXPSFYW",
                   greek = U"αβγδεζηθικλμνξοπρστυφχψωΓΔΘΛΞΠΣΦΨΩ";
        for (size_t i = 0; i < latin.size(); ++i) {
            all[latin[i]] = narrow(greek.substr(i, 1));
        }
        return all;
    }();
    static const std::map<char32_t, std::string> kWingdings = {
        {0xFC, "✓"}, {0xFB, "✗"}, {0xFE, "☑"}, {0xFD, "☒"}, {0xA8, "☐"}, {0x6F, "☐"},
        {0x71, "❑"}, {0xE0, "→"}, {0xDF, "←"}, {0xE8, "→"}, {0xF0, "⇨"}, {0x4A, "☺"},
        {0x4C, "☹"}, {0x28, "☎"}, {0x2A, "✉"}, {0xD8, "➢"}, {0x46, "☞"}, {0xAB, "★"}};
    if (code >= 0xF000) {
        code &= 0xFF;
    }
    if (code > 255) {
        return code < 0xD800 ? narrow(Text(1, code)) : "•";
    }
    const std::string name = str::lower(font);
    const auto& letters = str::contains(name, "ding") && !name.starts_with("symbol") ? kWingdings : kSymbol;
    if (const auto found = letters.find(code); found != letters.end()) {
        return found->second;
    }
    return &letters == &kSymbol && code >= 32 && code < 127 ? std::string(1, static_cast<char>(code)) : "•";
}

bool is_fixed_font(const std::string& name) {
    return name.starts_with("Courier") || name.starts_with("Consolas") || str::contains(name, "Mono");
}

std::string field_link(const std::string& instruction) {
    std::string s = str::trim(instruction);
    if (!s.starts_with("HYPERLINK") || s.size() < 11 || (s[9] != ' ' && s[9] != '\t' && s[9] != '"')) {
        return "";
    }
    s = str::trim(s.substr(9));
    if (s.starts_with("\\")) {  // a place inside of the document, or a switch
        return "";
    }
    return s.starts_with("\"") ? str::trim(s.substr(1, s.find('"', 1) - 1))
                               : s.substr(0, s.find_first_of(" \t"));
}

}  // namespace dornix::documents
