// Files that Microsoft Office and LibreOffice have protected by a password.
#pragma once

#include <optional>
#include <string>

#include "bytes.h"
#include "file_doc.h"

namespace dornix::protection {

// The file needs a password.
class Locked : public FormatError {
  public:
    Locked();
};

bool is_locked(ByteView data);
// The file without its password; nothing if the password is wrong. Throws FormatError if the way of
// protection is not known.
std::optional<Bytes> unlock(ByteView data, const std::string& password);

}  // namespace dornix::protection
