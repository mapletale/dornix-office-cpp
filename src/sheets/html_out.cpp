// The workbook as a page for a browser.
#include "charts.h"
#include "sheetio.h"
#include "str.h"

namespace dornix::sheetio {
namespace {

std::string cell(const Workbook& book, const Sheet& s, int r, int c, const Area2* merged) {
    const Workbook::Look shown = book.shown(s, r, c);
    const CellStyle& style = *s.style(r, c);
    std::vector<std::string> css;
    if (style.bold) {
        css.emplace_back("font-weight:bold");
    }
    if (style.italic) {
        css.emplace_back("font-style:italic");
    }
    if (style.underline) {
        css.emplace_back("text-decoration:underline");
    }
    if (const std::string color =
            shown.color.empty() ? looks::exact_color(style) : looks::font_rgb(shown.color);
        !color.empty()) {
        css.push_back("color:#" + color);
    }
    if (!style.fill.empty()) {
        css.push_back("background:#" + looks::exact_fill(style));
    }
    if (!style.align.empty()) {
        css.push_back("text-align:" + style.align);
    }
    std::string out = "<td";
    if (shown.value.is_number() && style.align.empty()) {
        out += " class=\"n\"";
    }
    if (!css.empty()) {
        out += " style=\"" + str::join(css, ";") + "\"";
    }
    if (merged != nullptr) {
        out += str::format(" colspan=\"%d\" rowspan=\"%d\"", merged->width(), merged->height());
    }
    return out + ">" + str::escape(shown.text) + "</td>";
}

}  // namespace

Bytes dump_html(const Workbook& book, const std::vector<SheetPtr>& sheets) {
    std::string out =
        "<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><title>" + str::escape(book.name()) +
        "</title>\n<style>"
        "body{font-family:Calibri,Arial,sans-serif;margin:2em}table{border-collapse:collapse;margin:1em 0}"
        "td{border:1px solid #ccc;padding:2px 6px;white-space:pre-wrap}.n{text-align:right}"
        "@media print{body{margin:0}}</style></head><body>";
    for (const SheetPtr& s : sheets) {
        out += "<h2>" + str::escape(s->name) + "</h2><table>";
        const auto [height, width] = s->size();
        for (int r = 0; r < height; ++r) {
            if (s->hidden_rows.contains(r)) {
                continue;
            }
            out += "<tr>";
            for (int c = 0; c < width; ++c) {
                const Area2* merged = s->merged(r, c);
                if (s->hidden_cols.contains(c) ||
                    (merged != nullptr && (merged->r1 != r || merged->c1 != c))) {
                    continue;
                }
                out += cell(book, *s, r, c, merged);
            }
            out += "</tr>\n";
        }
        out += "</table>";
        for (const Chart& chart : s->charts) {
            out += charts::to_svg(chart, book.chart_data(*s, chart));
        }
    }
    return out + "</body></html>\n";
}

}  // namespace dornix::sheetio
