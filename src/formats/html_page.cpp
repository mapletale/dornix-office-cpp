#include "html_page.h"

#include "str.h"

namespace dornix {
namespace {

constexpr const char* kStyle =
    "body{font-family:Georgia,'Times New Roman',serif;max-width:46em;margin:2em auto;padding:0 1em;line-height:1.5;"
    "color:#111;background:#fff}h1,h2,h3,h4{font-family:Arial,sans-serif;line-height:1.2}"
    "table{border-collapse:collapse;margin:1em 0}td,th{border:1px solid #bbb;padding:4px 8px;text-align:left}"
    "th{background:#f2f2f2}pre,code{font-family:Consolas,'DejaVu Sans Mono',monospace;font-size:.92em}"
    "pre{background:#f6f6f6;padding:.7em;white-space:pre-wrap}blockquote{border-left:3px solid #bbb;margin-left:0;"
    "padding-left:1em;color:#444}.page{page-break-before:always}@media print{body{max-width:none;margin:0}}";

}  // namespace

std::string html_page(const std::string& title, const std::string& body) {
    return "<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><title>" + str::escape(title) + "</title>\n<style>" + kStyle +
           "</style></head>\n<body>\n" + body + "\n</body></html>\n";
}

}  // namespace dornix
