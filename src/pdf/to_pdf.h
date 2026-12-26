// Texts as PDF files, on pages of A4.
#pragma once

#include <string>

#include "bytes.h"
#include "markup.h"

namespace dornix::pdf {

inline constexpr double kPageWidth = 595.276, kPageHeight = 841.89;

// missing: gets the letters that no font has, see Writer::missing()
Bytes of_document(const markup::Blocks& blocks, const std::string& title = "", Text* missing = nullptr);
Bytes of_text(TextView text, const std::string& title = "", Text* missing = nullptr);
// What to tell about them; empty if there are none
std::string note(const Text& missing);

}  // namespace dornix::pdf
