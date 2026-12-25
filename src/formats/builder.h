// What the readers of old files share: paragraphs that come one after another become blocks.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "markup.h"

namespace dornix::documents {

class Builder {
  public:
    markup::Blocks out;

    // Tables. A cell can have several paragraphs.
    void in_cell(const markup::Spans& spans, markup::Align align = markup::Align::left);
    void end_cell();
    void end_row();
    void end_table();

    void add(markup::Block block);  // any other block
    // Lines of a program; those that come one after another are one block.
    void code(const std::string& text);
    void heading(int level, markup::Spans spans);
    // left: the margin in 1/20 of a point
    void paragraph(const markup::Spans& spans, markup::Align align = markup::Align::left, int left = 0);
    void item(int depth, std::optional<int> number, const markup::Spans& spans);
    void quote(const markup::Spans& spans);
    int count(const std::string& list, int depth, int start = 1);  // the next number of a numbered list
    void page();
    markup::Blocks done();

  private:
    std::vector<std::vector<markup::Spans>> rows_;
    std::vector<markup::Spans> row_;
    std::optional<markup::Spans> cell_;
    std::map<size_t, markup::Align> columns_;
    std::map<std::string, std::map<int, int>> counters_;
};

// A letter of a font of pictures, as an ordinary one
std::string symbol(char32_t code, const std::string& font = "");
bool is_fixed_font(const std::string& name);
// The address of a HYPERLINK field, or nothing
std::string field_link(const std::string& instruction);

}  // namespace dornix::documents
