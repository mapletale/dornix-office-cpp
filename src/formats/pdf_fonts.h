// What the bytes of a text in a PDF mean.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "pdf_file.h"

namespace dornix::pdf {

class Font {
  public:
    Font(const File& file, const Object& font);

    struct Letter {
        std::string text;
        double width = 0;       // of 1 unit of the size
        bool is_space = false;  // a byte 32: "Tw" makes it wider
    };
    std::vector<Letter> read(ByteView string) const;
    bool bold = false, italic = false, fixed = false;

  private:
    void read_simple(const Object& font);
    void read_composite(const Object& font);
    void read_unicode(ByteView map);

    const File& file_;
    bool is_composite_ = false;
    std::string page_;                // composite: an old code page, "utf-16be", or empty: by numbers
    std::vector<std::string> names_;  // simple: the text of every byte
    std::map<unsigned, std::string> unicode_;
    std::map<unsigned, double> widths_;
    double usual_width_ = 0.5;
    size_t bytes_ = 1;  // for a letter
};

}  // namespace dornix::pdf
