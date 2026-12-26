// Ready documents: letter, resume, budget, invoice, loan and so on.
#pragma once

#include <memory>

#include "office.h"
#include "program.h"

namespace dornix {

class Workbook;

void choose_template(Program& asker, Office& office);
std::shared_ptr<Workbook> template_book(size_t index);  // null if this one is not a table

}  // namespace dornix
