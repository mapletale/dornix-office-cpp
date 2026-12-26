// A presentation as one page that shows itself in any browser: arrows, F - full screen.
#include "deck.h"
#include "picture.h"
#include "str.h"

namespace dornix {
namespace {

constexpr const char* kStyle =
    "html,body{margin:0;height:100%;background:BACK;color:TEXT;font-family:Calibri,Arial,sans-serif}"
    "section{display:none;box-sizing:border-box;height:100vh;padding:6vh "
    "7vw;font-size:3.2vh;line-height:1.35;overflow:auto}"
    "section.on{display:block}h1{color:TITLE;font-size:6vh;margin:0 0 "
    "4vh}.cover{text-align:center;padding-top:28vh}.cover h1{font-size:8vh}"
    ".cols{display:flex;gap:4vw}.cols>div{flex:1;min-width:0}img{max-width:100%;max-height:65vh}table{border-"
    "collapse:collapse}"
    "td,th{border:1px solid;padding:.3em "
    ".7em;text-align:left}th{background:ACCENT;color:BACK}pre{font-size:.85em}a{color:ACCENT}"
    "li{margin:.3em 0}#n{position:fixed;right:2vw;bottom:2vh;opacity:.6}"
    "@media print{section{display:block;page-break-after:always}#n{display:none}}";

constexpr const char* kScript =
    "var s=document.querySelectorAll('section'),i=(parseInt(location.hash.slice(1))||1)-1;"
    "function "
    "go(k){i=Math.max(0,Math.min(s.length-1,k));s.forEach(function(e,j){e.className=e.className.replace(/ "
    "?on/,'')+(j==i?' on':'')});"
    "location.hash=i+1;document.getElementById('n').textContent=(i+1)+' / '+s.length}"
    "document.onkeydown=function(e){var k=e.key;if(k=='ArrowRight'||k==' '||k=='PageDown')go(i+1);else "
    "if(k=='ArrowLeft'||k=='PageUp')go(i-1);"
    "else if(k=='Home')go(0);else if(k=='End')go(s.length-1);else "
    "if(k=='f'||k=='F'||k=='а')document.documentElement.requestFullscreen()};"
    "document.onclick=function(e){if(e.target.tagName!='A')go(i+1)};go(i)";

std::string body_of(const markup::Blocks& blocks) {
    const std::string page = markup::to_html(blocks);
    const size_t from = page.find("<body>") + 6, to = page.rfind("</body>");
    return str::trim(page.substr(from, to - from), "\n");
}

}  // namespace

std::string deck_to_html(const Deck& deck) {
    const DeckTheme& theme = deck_theme(deck.theme);
    std::string out;
    for (const Slide& s : deck.slides) {
        if (s.hidden) {
            continue;
        }
        out += std::string("<section") + (s.cover ? " class=\"cover\"" : "") + "><h1>" +
               markup::spans_html(markup::parse_inline(s.title)) + "</h1><div class=\"cols\">";
        for (const std::string& column : s.columns()) {
            out += "<div>";
            for (const Chunk& part : chunks(column)) {
                if (part.kind != Chunk::picture) {
                    out += body_of(part.blocks) + "\n";
                    continue;
                }
                const Bytes data = deck.picture(part.name);
                const auto size = pictures::size_of(data);
                out += size ? "<img alt=\"" + str::escape(part.alt) + "\" src=\"data:image/" + size->type +
                                  ";base64," + str::base64(data) + "\">\n"
                            : "<p>[" + str::escape(part.alt.empty() ? part.name : part.alt) + "]</p>\n";
            }
            out += "</div>";
        }
        out += "</div></section>\n";
    }
    std::string style = kStyle;
    for (const auto& [word, color] : {std::pair("BACK", theme.background), std::pair("TEXT", theme.text),
                                      std::pair("TITLE", theme.title), std::pair("ACCENT", theme.accent)}) {
        style = str::replace(style, word, str::format("#%06X", color));
    }
    return "<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><title>" + str::escape(deck.heading()) +
           "</title><style>" + style + "</style></head><body>\n" + out + "<div id=\"n\"></div><script>" +
           kScript + "</script></body></html>\n";
}

}  // namespace dornix
