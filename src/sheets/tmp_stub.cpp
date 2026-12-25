#include "sheetio.h"
namespace dornix::sheetio {
LostSet load_xlsb(Workbook&, const Package&) { not_a_workbook(); }
LostSet load_xls(Workbook&, ByteView) { not_a_workbook(); }
LostSet load_sylk(Workbook&, ByteView) { not_a_workbook(); }
LostSet load_dif(Workbook&, ByteView) { not_a_workbook(); }
LostSet load_xml2003(Workbook&, const dom::Node&) { not_a_workbook(); }
}
