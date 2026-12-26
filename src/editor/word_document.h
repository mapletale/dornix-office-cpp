// A document of Word, LibreOffice and the like that is shown and edited as Markdown.
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "buffer.h"

namespace dornix {

class WordDocument final : public Converter {
  public:
    explicit WordDocument(std::string ext, std::string title = {})
        : ext_(std::move(ext)), title_(std::move(title)) {}

    static bool can_write(const std::string& ext);  // ".docx"
    static Bytes encode(TextView markdown, const std::string& ext, const std::string& title = {});

    Text read(ByteView data) override;  // throws FormatError
    Bytes write(const Text& text) const override;

    const std::string& ext() const { return ext_; }
    const std::string& title() const { return title_; }

    std::vector<std::string> lost;  // what the file has and we cannot keep
    bool agreed = false;            // the person knows about that

  private:
    std::string ext_;
    std::string title_;
};

}  // namespace dornix
