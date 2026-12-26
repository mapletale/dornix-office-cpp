// The programs of the office.
#include "calendar.h"
#include "contacts.h"
#include "database.h"
#include "editor.h"
#include "i18n.h"
#include "office.h"
#include "sheets_app.h"
#include "slides_app.h"

namespace dornix {

const std::vector<ProgramInfo>& all_programs() {
    static const std::vector<ProgramInfo> all{
        {"writer", "Dornix Editor (DED)",
         N_("Letters, notes and documents: Word, LibreOffice, RTF, PDF, any text"), N_("Texts, documents"),
         "F2", [](Office& office) -> std::unique_ptr<Program> { return std::make_unique<Editor>(office); }},
        {"sheets", N_("Sheets"), N_("Calculations, lists, charts: Excel, LibreOffice, CSV"),
         N_("Tables, charts"), "F4",
         [](Office& office) -> std::unique_ptr<Program> { return std::make_unique<SheetsApp>(office); }},
        {"base", N_("Database"), N_("Card files: forms, filters, reports, mail merge"), N_("Cards, reports"),
         "F5", [](Office& office) -> std::unique_ptr<Program> { return std::make_unique<Database>(office); }},
        {"slides", N_("Slides"), N_("Presentations and the show: PowerPoint, Markdown"), N_("Presentations"),
         "F6",
         [](Office& office) -> std::unique_ptr<Program> { return std::make_unique<SlidesApp>(office); }},
        {"calendar", N_("Calendar"), N_("Meetings, birthdays, tasks and reminders"), N_("Plans, tasks"), "F7",
         [](Office& office) -> std::unique_ptr<Program> { return std::make_unique<Calendar>(office); }},
        {"contacts", N_("Contacts"), N_("Address book: vCard, labels, letters"), N_("Address book"), "F8",
         [](Office& office) -> std::unique_ptr<Program> { return std::make_unique<Contacts>(office); }},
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
