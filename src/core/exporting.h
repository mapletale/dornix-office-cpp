// The text in formats of other programs.
#pragma once

#include "bytes.h"

namespace dornix::exporting {

// Bytes that could not be decoded are shown as U+FFFD: other programs do not know our way to keep them.
Text without_broken_bytes(TextView text);

Bytes to_html(TextView text, TextView title);
Bytes to_rtf(TextView text);
Bytes to_docx(TextView text);

}  // namespace dornix::exporting
