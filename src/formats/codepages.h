// Old code pages of Windows, DOS and Mac, more than the text editor offers in its menu.
#pragma once

#include <string>

#include "bytes.h"

namespace dornix::codepages {

// name: "cp1251", "windows-1251", "shift_jis", "utf-8". Letters that do not exist become U+FFFD.
std::string decode(ByteView data, const std::string& name);
std::string from_utf16(ByteView data, bool big = false);
Bytes to_utf16(std::string_view utf8);
std::string from_latin1(ByteView data);
// For a charset of a font in Windows (204 is Russian) and for the number of a language; an empty
// name if it is not known
std::string of_charset(int charset);
std::string of_language(int language);
std::string of_number(int page);  // 1251 -> "cp1251", 65001 -> "utf-8", 1200 -> "utf-16"
bool known(const std::string& name);

// The encoding of an unknown text, by itself; the text in UTF-8
std::string guess(ByteView data);

}  // namespace dornix::codepages
