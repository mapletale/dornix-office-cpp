// Texts in the parts of an OpenDocument file that is not a text document, such as a slide.
#pragma once

#include <memory>

#include "dom.h"
#include "markup.h"
#include "package.h"

namespace dornix::documents {

class OdfReader;

class OdfText {
  public:
    explicit OdfText(const Package& package);
    ~OdfText();
    OdfText(const OdfText&) = delete;
    OdfText& operator=(const OdfText&) = delete;

    const dom::Node& root() const;                // of content.xml
    markup::Blocks blocks(const dom::Node& el);  // everything inside of the element

  private:
    std::unique_ptr<OdfReader> reader_;
};

double odf_length(const std::string& s);  // "2.5cm", "1in", "12pt" in cm

}  // namespace dornix::documents
