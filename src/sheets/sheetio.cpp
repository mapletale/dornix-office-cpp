#include "sheetio.h"
namespace dornix::sheetio {
void load(Workbook&, ByteView, const std::string& ext) { throw FormatError(ext); }
Bytes dump(const Workbook&, const std::string& ext) { throw FormatError(ext); }
}
