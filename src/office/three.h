// Long texts that are written in every language, not translated line by line.
#pragma once

#include <string_view>

#include "i18n.h"

namespace dornix {

template <typename T>
struct InLanguages {
    T english, russian, french;
    const T& now() const {
        const std::string_view code = language();
        return code == "ru" ? russian : code == "fr" ? french : english;
    }
};
using Three = InLanguages<std::string_view>;

}  // namespace dornix
