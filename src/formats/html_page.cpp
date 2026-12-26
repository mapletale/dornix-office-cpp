#include "html_page.h"

#include "numfmt.h"
#include "str.h"

namespace dornix {
namespace {

constexpr const char* kStyle =
    "body{font-family:Georgia,'Times New Roman',serif;max-width:46em;margin:2em auto;padding:0 "
    "1em;line-height:1.5;"
    "color:#111;background:#fff}h1,h2,h3,h4{font-family:Arial,sans-serif;line-height:1.2}"
    "table{border-collapse:collapse;margin:1em 0}td,th{border:1px solid #bbb;padding:4px 8px;text-align:left}"
    "th{background:#f2f2f2}pre,code{font-family:Consolas,'DejaVu Sans Mono',monospace;font-size:.92em}"
    "pre{background:#f6f6f6;padding:.7em;white-space:pre-wrap}blockquote{border-left:3px solid "
    "#bbb;margin-left:0;"
    "padding-left:1em;color:#444}.page{page-break-before:always}@media print{body{max-width:none;margin:0}}";

}  // namespace

std::string html_page(const std::string& title, const std::string& body) {
    return "<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><title>" + str::escape(title) +
           "</title>\n<style>" + kStyle + "</style></head>\n<body>\n" + body + "\n</body></html>\n";
}

Bytes csv_of(const std::vector<std::vector<std::string>>& rows) {
    const char separator = numfmt::decimal_mark() == ',' ? ';' : ',';
    Bytes out = "\xEF\xBB\xBF";
    for (const auto& row : rows) {
        for (size_t i = 0; i < row.size(); ++i) {
            const std::string& cell = row[i];
            const bool quote = cell.find_first_of(std::string("\"\r\n") + separator) != std::string::npos;
            out += (i > 0 ? std::string(1, separator) : "") +
                   (quote ? "\"" + str::replace(cell, "\"", "\"\"") + "\"" : cell);
        }
        out += "\r\n";
    }
    return out;
}

Bytes html_of(const std::string& title, const std::vector<std::vector<std::string>>& rows) {
    std::string body = "<h1>" + str::escape(title) + "</h1>\n<table>";
    const char* tag = "th";
    for (const auto& row : rows) {
        body += "\n<tr>";
        for (const std::string& cell : row) {
            body += std::string("<") + tag + ">" + str::replace(str::escape(cell), "\n", "<br>") + "</" +
                    tag + ">";
        }
        body += "</tr>";
        tag = "td";
    }
    return html_page(title, body + "\n</table>");
}

}  // namespace dornix
