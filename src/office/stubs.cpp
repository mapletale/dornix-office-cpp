#include "converter.h"
#include "templates.h"
namespace dornix {
void choose_template(App&) {}
Bytes convert(ByteView, std::string, const std::string&, const std::filesystem::path&) { return {}; }
int convert_file(const std::filesystem::path&, const std::filesystem::path&) { return 1; }
std::string office_help(const std::string&) { return ""; }
}
