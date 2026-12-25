// A document that is an archive with parts: DOCX, XLSX, PPTX, ODT, ODS, ODP.
#pragma once

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "bytes.h"
#include "dom.h"
#include "zip.h"

namespace dornix {

class Package {
  public:
    explicit Package(Bytes data);  // throws FormatError; from damaged archives it takes what it can
    explicit Package(std::map<std::string, Bytes> parts);
    Package(const Package&) = delete;
    Package& operator=(const Package&) = delete;

    // Names are compared without case, "\" is "/".
    bool contains(const std::string& name) const;
    std::string real_name(const std::string& name) const;  // as it is written in the archive
    std::optional<Bytes> read(const std::string& name) const;
    std::optional<dom::Node> xml(const std::string& name) const;  // nothing if there is no such part
    std::vector<std::string> names() const;
    bool any(const std::string& beginning) const;  // is there a part whose name begins so?

    struct Relation {
        std::string target;  // the name of the part, or the address of something outside
        std::string type;    // the last part of its name: "image"
        bool outside = false;
    };
    std::map<std::string, Relation> relations(const std::string& part) const;
    // The main part: "word/document.xml"
    std::string main_part() const;

  private:
    void index();
    Bytes data_;
    std::optional<zip::Reader> zip_;
    std::map<std::string, Bytes> parts_;
    std::map<std::string, std::string> names_;  // the usual form in small letters: as it is
};

// "a/b" and "../c/d.xml" -> "a/c/d.xml"; a leading "/" begins from the top.
std::string join_part(const std::string& folder, const std::string& target);
std::string folder_of(const std::string& part);

}  // namespace dornix
