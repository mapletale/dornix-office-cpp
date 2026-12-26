#include "open_up.h"

#include <algorithm>
#include <functional>
#include <map>
#include <set>

#include "binary.h"
#include "codepages.h"
#include "exporting.h"
#include "file_store.h"
#include "ole.h"
#include "protection.h"
#include "str.h"

namespace dornix::formats {
namespace {

using Exts = std::set<std::string>;

// the second list of every program is opened with the help of LibreOffice
const Exts kDocuments = {".docx", ".docm", ".dotx", ".dotm", ".doc", ".dot", ".rtf",   ".odt",
                         ".ott",  ".fodt", ".sxw",  ".stw",  ".wri", ".mht", ".mhtml", ".pdf"};
const Exts kOfficeDocuments = {".wps", ".wpd", ".wpt", ".hwp", ".pages", ".abw", ".zabw",
                               ".lwp", ".cwk", ".sdw", ".602", ".mcw",   ".uot"};
const Exts kTables = {".xlsx", ".xlsm", ".xltx", ".xltm", ".xlsb", ".xls", ".xlt", ".xla", ".xlw", ".ods",
                      ".ots",  ".fods", ".sxc",  ".stc",  ".csv",  ".tsv", ".tab", ".slk", ".dif"};
const Exts kOfficeTables = {".wks", ".wk1", ".wk3",     ".wk4",      ".123", ".wb1", ".wb2", ".wb3",
                            ".wq1", ".wq2", ".numbers", ".gnumeric", ".sdc", ".uos", ".et"};
const Exts kSlides = {".pptx", ".pptm", ".ppsx", ".ppsm", ".potx", ".potm", ".ppt",
                      ".pps",  ".pot",  ".odp",  ".otp",  ".fodp", ".sxi",  ".sti"};
const Exts kOfficeSlides = {".key", ".sdd", ".uop", ".dps"};
// names under which other files are met too
const Exts kUnsure = {".xml", ".doc", ".dot", ".xls", ".xlt", ".ppt", ".pps",
                      ".pot", ".rtf", ".wri", ".slk", ".dif", ".mht", ".mhtml"};
// a plain text under one of these names is a damaged file
const Exts kZipped = {".docx", ".docm", ".dotx", ".dotm", ".odt",  ".ott", ".sxw", ".xlsx",
                      ".xlsm", ".xltx", ".xltm", ".xlsb", ".ods",  ".ots", ".sxc", ".pptx",
                      ".pptm", ".ppsx", ".ppsm", ".potx", ".potm", ".odp", ".otp", ".sxi"};

FormatError damaged() {
    return FormatError(_s("The file is damaged or is not a document"));
}

Opened of_package(Kind kind, std::shared_ptr<const Package> package) {
    return {kind, {}, std::move(package), nullptr};
}

// ---------------------------------------------------------------- one XML file with everything
void turn_word2003(dom::Node& el, std::vector<std::string>& links) {
    for (dom::Node& k : el.kids) {
        turn_word2003(k, links);
    }
    if (!el.name.starts_with("w03:")) {
        if (el.name.ends_with(":sect") || el.name.ends_with(":sub-section")) {
            el.name = "w:customXml";
        }
        return;
    }
    static const std::map<std::string, std::string, std::less<>> kNames = {{"hlink", "hyperlink"},
                                                                           {"listPr", "numPr"},
                                                                           {"ilfo", "numId"},
                                                                           {"nfc", "numFmt"},
                                                                           {"listDef", "abstractNum"},
                                                                           {"list", "num"},
                                                                           {"ilst", "abstractNumId"},
                                                                           {"subSection", "customXml"},
                                                                           {"footnote", "footnoteReference"},
                                                                           {"endnote", "endnoteReference"}};
    std::string tag = el.name.substr(4);
    if (const auto found = kNames.find(tag); found != kNames.end()) {
        tag = found->second;
    }
    for (auto& [name, value] : el.attributes) {
        if (name.starts_with("w03:")) {
            name = "w:" + name.substr(4);
        }
    }
    el.name = "w:" + tag;
    if (tag == "hyperlink" && el.find("w:dest") != nullptr) {
        links.push_back(el.get("w:dest"));
        el.set("r:id", "rId" + std::to_string(links.size()));
    } else if (tag == "r" && el.child("w:r") != nullptr) {  // LibreOffice puts one into another
        el.name = "w:smartTag";
    } else if (tag == "name") {
        el.set("w:val", str::replace(el.get("w:val"), "_20_", " "));
    } else if (tag == "numFmt") {
        const std::string v = el.get("w:val");
        el.set("w:val", v == "23"    ? "bullet"
                        : v == "255" ? "none"
                        : v == "4"   ? "lowerLetter"
                        : v == "3"   ? "upperLetter"
                        : v == "2"   ? "lowerRoman"
                        : v == "1"   ? "upperRoman"
                                     : "decimal");
    } else if (tag == "abstractNum") {
        el.set("w:abstractNumId", el.get("w:listDefId"));
    } else if (tag == "num") {
        el.set("w:numId", el.get("w:ilfo"));
    } else if (tag == "p") {
        if (dom::Node* pr = el.child("w:pPr")) {  // the style is the first in DOCX
            std::stable_partition(pr->kids.begin(), pr->kids.end(),
                                  [](const dom::Node& n) { return n.is("w:pStyle"); });
        }
    }
}

// Word 2003 XML is the ancestor of DOCX: most of it has only another namespace.
std::shared_ptr<const Package> word2003(dom::Node root) {
    std::string title;
    if (const dom::Node* t = root.first("o:Title")) {
        title = t->all_text();
    }
    std::vector<std::string> links;
    turn_word2003(root, links);
    const dom::Node* body = root.child("w:body");
    if (body == nullptr) {
        throw damaged();
    }
    const auto part = [](const char* tag, const std::vector<const dom::Node*>& inside) {
        dom::Node el{tag, "", {}, {}};
        for (const dom::Node* n : inside) {
            el.kids.push_back(*n);
        }
        return dom::write(el);
    };
    std::map<std::string, Bytes> parts;
    parts["word/document.xml"] = part("w:document", {body});
    Bytes rels = "<Relationships>";
    for (size_t i = 0; i < links.size(); ++i) {
        rels += "<Relationship Id=\"rId" + std::to_string(i + 1) +
                "\" Type=\"hyperlink\" Target=" + dom::attr(links[i]) + " TargetMode=\"External\"/>";
    }
    parts["word/_rels/document.xml.rels"] = rels + "</Relationships>";
    if (const dom::Node* styles = root.child("w:styles")) {
        parts["word/styles.xml"] = dom::write(*styles);
    }
    if (const dom::Node* lists = root.child("w:lists")) {
        std::vector<const dom::Node*> inside = lists->all("w:abstractNum");
        const auto more = lists->all("w:num");
        inside.insert(inside.end(), more.begin(), more.end());
        parts["word/numbering.xml"] = part("w:numbering", inside);
    }
    if (!title.empty()) {
        parts["docProps/core.xml"] =
            "<cp:coreProperties><dc:title>" + dom::x(title) + "</dc:title></cp:coreProperties>";
    }
    return std::make_shared<Package>(std::move(parts));
}

std::shared_ptr<const Package> flat_package(const dom::Node& root) {
    std::map<std::string, Bytes> parts;
    for (const dom::Node* p : root.all("pkg:part")) {
        const std::string name = p->get("pkg:name").substr(p->get("pkg:name").starts_with("/") ? 1 : 0);
        const dom::Node *body = p->child("pkg:xmlData"), *raw = p->child("pkg:binaryData");
        if (body != nullptr) {
            for (const dom::Node& k : body->kids) {
                if (!k.name.empty()) {
                    parts[name] = dom::write(k);
                    break;
                }
            }
        } else if (raw != nullptr) {
            parts[name] = str::from_base64(raw->all_text());
        }
    }
    return std::make_shared<Package>(std::move(parts));
}

std::optional<Kind> kind_of_odf(const dom::Node& root) {
    const dom::Node* body = root.child("office:body");
    if (body == nullptr) {
        return std::nullopt;
    }
    for (const auto& [tag, kind] : {std::pair("office:text", Kind::odt),
                                    {"office:spreadsheet", Kind::ods},
                                    {"office:presentation", Kind::odp},
                                    {"office:drawing", Kind::odp}}) {
        if (body->child(tag) != nullptr) {
            return kind;
        }
    }
    return std::nullopt;
}

Kind kind_of_main(const Package& package, const std::string& main);

std::optional<Opened> open_xml(ByteView data) {
    const ByteView head = data.substr(0, 8192);
    const auto has = [&](std::string_view s) { return head.find(s) != head.npos; };
    if (has("urn:schemas-microsoft-com:office:spreadsheet") && has("Workbook")) {
        return Opened{Kind::xml2003, {}, nullptr, std::make_shared<dom::Node>(dom::parse(data))};
    }
    if (has("schemas.microsoft.com/office/word/2003/wordml")) {
        return of_package(Kind::docx, word2003(dom::parse(data)));
    }
    if (has("schemas.microsoft.com/office/2006/xmlPackage")) {
        auto package = flat_package(dom::parse(data));
        const Kind kind = kind_of_main(*package, package->main_part());
        return of_package(kind, std::move(package));
    }
    if (has("opendocument:xmlns:office") && has("office:document") && !has("office:document-")) {
        const auto kind = kind_of_odf(dom::parse(data));
        if (!kind) {
            return std::nullopt;
        }
        const Bytes all(data);
        return of_package(
            *kind, std::make_shared<Package>(std::map<std::string, Bytes>{
                       {"content.xml", all}, {"styles.xml", all}, {"meta.xml", all}, {"settings.xml", all}}));
    }
    return std::nullopt;
}

// ---------------------------------------------------------------- archives
Kind kind_of_main(const Package& package, const std::string& main) {
    if (main.empty()) {
        return Kind::other;
    }
    if (str::lower(main).ends_with(".bin")) {
        return Kind::xlsb;
    }
    const Bytes text = dom::to_utf8(package.read(main).value_or(""));
    dom::Scanner scanner(text);
    if (scanner.next() != dom::Scanner::start) {
        return Kind::other;
    }
    const std::string_view tag = scanner.element().local();
    return tag == "document"       ? Kind::docx
           : tag == "workbook"     ? Kind::xlsx
           : tag == "presentation" ? Kind::pptx
                                   : Kind::other;
}

Opened open_zip(ByteView data) {
    auto package = std::make_shared<Package>(Bytes(data));
    if (package->contains("content.xml")) {
        if (package->contains("META-INF/manifest.xml") &&
            str::contains(package->read("META-INF/manifest.xml").value_or(""), "encryption-data")) {
            throw protection::Locked();
        }
        const Bytes content = package->read("content.xml").value_or("");
        if (content.find("http://openoffice.org/2000/") != content.npos) {
            return of_package(kind_of_odf(odf_part(*package, "content.xml")).value_or(Kind::other), package);
        }
        for (const auto& [tag, kind] : {std::pair("<office:text", Kind::odt),
                                        {"<office:spreadsheet", Kind::ods},
                                        {"<office:presentation", Kind::odp},
                                        {"<office:drawing", Kind::odp}}) {
            const size_t at = content.find(tag);
            const char after = at == content.npos
                                   ? 'x'
                                   : content[std::min(at + std::string_view(tag).size(), content.size() - 1)];
            if (after == '>' || after == '/' || after == ' ' || after == '\n' || after == '\r' ||
                after == '\t') {
                return of_package(kind, package);
            }
        }
        return of_package(kind_of_odf(odf_part(*package, "content.xml")).value_or(Kind::other), package);
    }
    return Opened{kind_of_main(*package, package->main_part()), Bytes(data), package, nullptr};
}

bool looks_like_html(ByteView head) {
    const std::string low = str::lower(codepages::from_latin1(head));
    for (const char* tag :
         {"<!doctype html", "<html", "<head", "<body", "<table", "<meta", "<style", "<div", "<p"}) {
        for (size_t at = low.find(tag); at != low.npos; at = low.find(tag, at + 1)) {
            const char after =
                at + std::string_view(tag).size() < low.size() ? low[at + std::string_view(tag).size()] : ' ';
            if (after == '>' || after == ' ' || after == '\n' || after == '\r' || after == '\t') {
                return true;
            }
        }
    }
    return false;
}

}  // namespace

// ==================================================================== what is it?
Opened open_up(ByteView data, const std::string& ext) {
    using namespace binary;
    const auto plain = [&](Kind kind) { return Opened{kind, Bytes(data), nullptr, nullptr}; };
    if (Ole::is_ole(data)) {
        const Ole ole{Bytes(data)};
        // Excel's own password for "read only"
        const auto opened = [&](ByteView locked) {
            auto out = protection::unlock(locked, "VelvetSweatshop");
            if (!out) {
                throw protection::Locked();
            }
            return std::move(*out);
        };
        if (ole.contains("encryptedpackage")) {
            return open_up(opened(data), ext);
        }
        const bool slides = ole.contains("powerpoint document");
        const Kind kind = slides && ext != ".doc" && ext != ".xls"           ? Kind::ppt
                          : ole.contains("worddocument")                     ? Kind::doc
                          : ole.contains("workbook") || ole.contains("book") ? Kind::xls
                          : slides                                           ? Kind::ppt
                                                                             : Kind::other;
        if (kind != Kind::other && protection::is_locked(data)) {
            return {kind, opened(data), nullptr, nullptr};
        }
        return plain(kind);
    }
    if (data.starts_with("PK") || (data.substr(0, 512).find("PK\3\4") != data.npos &&
                                   (ext == ".docx" || ext == ".xlsx" || ext == ".pptx"))) {
        return open_zip(data);
    }
    const auto begin = data.substr(0, 2048).find_first_not_of(ByteView("\xEF\xBB\xBF \t\r\n\0", 8));
    ByteView head = begin == data.npos ? ByteView() : data.substr(begin, 2048);
    if (head.starts_with("{\\rt")) {
        return plain(Kind::rtf);
    }
    if (data.substr(0, 1024).find("%PDF-") != data.npos) {
        return plain(Kind::pdf);
    }
    const unsigned first = u16(data, 0), second = u16(data, 2);
    if (((first == 0xBE31 || first == 0xBE32) && second == 0) || first == 0xA5DB || first == 0xA59B) {
        return plain(Kind::wri);
    }
    if ((first == 0x0009 || first == 0x0209 || first == 0x0409 || first == 0x0809) &&
        (second == 4 || second == 6 || second == 8 || second == 16)) {
        return plain(Kind::xls);
    }
    if ((ext == ".slk" || ext == ".xls") && data.starts_with("ID") && data.size() > 2 &&
        ByteView(";\r\n").find(data[2]) != data.npos) {
        return plain(Kind::slk);
    }
    if ((ext == ".dif" || ext == ".xls") && head.starts_with("TABLE") &&
        str::contains(head.substr(0, 30), "0,1")) {
        return plain(Kind::dif);
    }
    if (ext == ".csv" || ext == ".tsv" || ext == ".tab" || ext == ".txt") {
        return plain(Kind::text);
    }
    Bytes other;
    ByteView source = data;
    if (first == 0xFEFF || first == 0xFFFE) {
        source = other = dom::to_utf8(data);
        head = source.substr(0, 2048);
    }
    if (head.starts_with("<?xml") || head.starts_with("<w:wordDocument") || head.starts_with("<Workbook") ||
        head.starts_with("<office:document") || head.starts_with("<pkg:package") ||
        head.starts_with("<ss:Workbook")) {
        if (auto got = open_xml(source)) {
            return std::move(*got);
        }
    }
    const std::string low = str::lower(codepages::from_latin1(head.substr(0, 200)));
    if (low.starts_with("from ") || low.starts_with("mime-version:") ||
        low.starts_with("content-type: multipart") ||
        str::contains(data.substr(0, 2048), "\nMIME-Version:")) {
        return plain(Kind::html);
    }
    if (looks_like_html(head)) {
        return plain(Kind::html);
    }
    if (kZipped.contains(ext) ||
        (source.data() == data.data() && data.substr(0, 1024).find('\0') != data.npos)) {
        return plain(Kind::other);
    }
    return plain(Kind::text);
}

dom::Node odf_part(const Package& package, const std::string& name) {
    const Bytes body = package.read(name).value_or("");
    dom::Node root = dom::parse(body);
    if (body.find("http://openoffice.org/2000/") == body.npos) {
        return root;
    }
    if (dom::Node* inner = root.child("office:body"); inner != nullptr && name == "content.xml") {
        const std::string kind = root.get("office:class", "text");
        dom::Node all{kind.starts_with("text") ? "office:text"
                      : kind == "spreadsheet"  ? "office:spreadsheet"
                                               : "office:presentation",
                      "",
                      {},
                      std::move(inner->kids)};
        inner->kids.clear();
        inner->kids.push_back(std::move(all));
    }
    root.visit([](dom::Node& el) {
        if (el.is("style:style") || el.is("style:default-style")) {  // one element there, several here
            std::vector<dom::Node> more;
            for (dom::Node& pr : el.kids) {
                if (!pr.is("style:properties")) {
                    continue;
                }
                for (const char* sort : {"style:paragraph-properties", "style:table-cell-properties",
                                         "style:table-column-properties", "style:table-row-properties"}) {
                    more.push_back({sort, "", pr.attributes, {}});
                }
                if (pr.get("style:text-underline", "none") != "none") {
                    pr.set("style:text-underline-style", "solid");
                }
                if (pr.get("style:text-crossing-out", "none") != "none") {
                    pr.set("style:text-line-through-style", "solid");
                }
                pr.name = "style:text-properties";
            }
            el.kids.insert(el.kids.end(), more.begin(), more.end());
        } else if (el.is("text:ordered-list") || el.is("text:unordered-list")) {
            el.name = "text:list";
        } else if (el.is("text:footnote") || el.is("text:endnote")) {
            el.name = "text:note";
            for (dom::Node& k : el.kids) {
                k.name = str::replace(str::replace(k.name, "footnote-", "note-"), "endnote-", "note-");
            }
        } else if (el.is("text:h") && el.find("text:level") != nullptr) {
            el.set("text:outline-level", el.get("text:level"));
        } else if (el.is("table:sub-table")) {
            el.name = "table:table";
        }
        for (const char* key : {"value", "value-type", "date-value", "time-value", "string-value",
                                "boolean-value", "currency"}) {
            if (const std::string* v = el.find(std::string("table:") + key)) {
                const std::string copy = *v;
                el.set(std::string("office:") + key, copy);
            }
        }
        for (auto& [key, value] : el.attributes) {
            if (key == "xlink:href" && value.starts_with("#Pictures/")) {
                value.erase(0, 1);
            }
        }
        return true;
    });
    return root;
}

// ==================================================================== programs
Program program_of(Kind kind) {
    switch (kind) {
        case Kind::docx:
        case Kind::odt:
        case Kind::doc:
        case Kind::rtf:
        case Kind::pdf:
        case Kind::wri:
            return Program::writer;
        case Kind::xlsx:
        case Kind::xlsb:
        case Kind::xls:
        case Kind::ods:
        case Kind::xml2003:
        case Kind::slk:
        case Kind::dif:
            return Program::sheets;
        case Kind::pptx:
        case Kind::ppt:
        case Kind::odp:
            return Program::slides;
        default:
            return Program::none;
    }
}

Program program_by_name(const std::string& ext) {
    return ext == ".dxdb" || ext == ".dbf"                              ? Program::base
           : ext == ".ics"                                              ? Program::calendar
           : ext == ".vcf"                                              ? Program::contacts
           : kTables.contains(ext) || kOfficeTables.contains(ext)       ? Program::sheets
           : kSlides.contains(ext) || kOfficeSlides.contains(ext)       ? Program::slides
           : kDocuments.contains(ext) || kOfficeDocuments.contains(ext) ? Program::writer
                                                                        : Program::none;
}

bool only_for_office(const std::string& ext) {
    return kOfficeDocuments.contains(ext) || kOfficeTables.contains(ext) || kOfficeSlides.contains(ext);
}

Program program_of_file(const std::filesystem::path& file) {
    const std::string ext = ext_of(file);
    const Program by_name = program_by_name(ext);
    Bytes data;
    try {
        data = files::read(file).data;
    } catch (const std::system_error&) {
        return by_name;
    }
    const bool is_known = Ole::is_ole(data) || data.starts_with("PK\3\4") || data.starts_with("{\\rtf") ||
                          data.starts_with("%PDF-");
    const bool unsure = kUnsure.contains(ext) || only_for_office(ext);
    if (data.empty() || !(unsure || (by_name == Program::none && is_known))) {
        return by_name;
    }
    Opened got;
    try {
        got = open_up(data, ext);
    } catch (const FormatError&) {  // damaged or locked: the program will say so
        return by_name;
    }
    if ((got.kind == Kind::text && ext != ".xls" &&
         ext != ".xlt") ||  // .dot of Graphviz, .key of a certificate
        (got.kind == Kind::html && (ext == ".xml" || ext.empty()))) {
        return Program::none;
    }
    const Program program = program_of(got.kind);
    return program == Program::none ? by_name : program;
}

void check_program(Kind kind, Program wanted) {
    const Program program = program_of(kind);
    if (program != Program::none && program != wanted) {
        const std::string name = program == Program::writer   ? _s("Text")
                                 : program == Program::sheets ? _s("Sheets")
                                                              : _s("Slides");
        throw Final(str::say("This file belongs to another program of the office: %s", name));
    }
}

// ==================================================================== LibreOffice
bool has_office() {
    return exporting::has_office();
}

Bytes by_office(ByteView data, const std::string& ext, const std::string& to) {
    try {
        return exporting::by_office(data, ext.size() > 1 ? ext.substr(1) : "bin", to.substr(1));
    } catch (const exporting::NoOffice&) {
        throw FormatError(_s("This needs LibreOffice (soffice), and it is not installed."));
    } catch (const exporting::Error&) {
        throw FormatError(_s("Conversion failed."));
    } catch (const std::system_error&) {
        throw FormatError(_s("Conversion failed."));
    }
}

void read_or_convert(ByteView data, const std::string& ext, const std::string& to,
                     const std::function<void(ByteView, const std::string&)>& read) {
    try {
        read(data, ext);
        return;
    } catch (const Final&) {
        throw;
    } catch (const protection::Locked&) {
        throw;
    } catch (const std::exception&) {  // a damaged file can break any reader in any way
        if (data.empty() || !has_office()) {
            throw;
        }
        Bytes plain;
        try {
            plain = by_office(data, ext, to);
        } catch (const FormatError&) {
            plain.clear();
        }
        if (plain.empty()) {
            throw;
        }
        read(plain, to);
    }
}

}  // namespace dornix::formats
