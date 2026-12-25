// The programs of the office.
#include "editor.h"
#include "i18n.h"
#include "office.h"

namespace dornix {

const std::vector<ProgramInfo>& all_programs() {
    static const std::vector<ProgramInfo> all{
        {"writer", "Dornix Editor (DED)", N_("Letters, notes and documents: Word, LibreOffice, RTF, PDF, any text"),
         N_("Texts, documents"), "F2", [](Office& office) -> std::unique_ptr<Program> { return std::make_unique<Editor>(office); }},
    };
    return all;
}

const ProgramInfo* program_info(std::string_view name) {
    for (const ProgramInfo& info : all_programs()) {
        if (name == info.name) {
            return &info;
        }
    }
    return nullptr;
}

}  // namespace dornix
