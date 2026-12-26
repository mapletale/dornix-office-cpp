#include "package.h"

#include <algorithm>

#include "file_doc.h"
#include "str.h"

namespace dornix {
namespace {

std::string usual(const std::string& name) {
    std::string s = str::lower(str::replace(name, "\\", "/"));
    return s.substr(std::min(s.find_first_not_of('/'), s.size()));
}

[[noreturn]] void damaged() {
    throw FormatError(_s("The file is damaged or is not a document"));
}

}  // namespace

std::string folder_of(const std::string& part) {
    const size_t at = part.rfind('/');
    return at == part.npos ? "" : part.substr(0, at);
}

std::string join_part(const std::string& folder, const std::string& target) {
    std::vector<std::string> out;
    const std::string t = str::replace(target, "\\", "/");
    for (const std::string& step : str::split(t.starts_with('/') ? t : folder + "/" + t, '/')) {
        if (step == "..") {
            if (!out.empty()) {
                out.pop_back();
            }
        } else if (!step.empty() && step != ".") {
            out.push_back(step);
        }
    }
    return str::join(out, "/");
}

Package::Package(Bytes data) : data_(std::move(data)) {
    try {
        zip_.emplace(data_);
        for (const std::string& name : zip_->names()) {
            if (!name.ends_with('/')) {
                names_.emplace(usual(name), name);
            }
        }
    } catch (const zip::Error&) {
        zip_.reset();
        for (zip::File& file : zip::salvage(data_)) {
            names_.emplace(usual(file.name), file.name);
            parts_.emplace(file.name, std::move(file.data));
        }
    }
    if (names_.empty()) {
        damaged();
    }
}

Package::Package(std::map<std::string, Bytes> parts) : parts_(std::move(parts)) {
    for (const auto& [name, body] : parts_) {
        names_.emplace(usual(name), name);
    }
}

bool Package::contains(const std::string& name) const {
    return names_.contains(usual(name));
}

std::string Package::real_name(const std::string& name) const {
    const auto found = names_.find(usual(name));
    return found == names_.end() ? "" : found->second;
}

std::optional<Bytes> Package::read(const std::string& name) const {
    const auto found = names_.find(usual(name));
    if (found == names_.end()) {
        return std::nullopt;
    }
    if (!zip_) {
        return parts_.at(found->second);
    }
    try {
        return zip_->read(found->second);
    } catch (const zip::Error&) {
        damaged();
    }
}

std::optional<dom::Node> Package::xml(const std::string& name) const {
    const auto body = read(name);
    if (!body) {
        return std::nullopt;
    }
    return dom::parse(*body);
}

std::vector<std::string> Package::names() const {
    std::vector<std::string> out;
    for (const auto& [low, name] : names_) {
        out.push_back(name);
    }
    return out;
}

bool Package::any(const std::string& beginning) const {
    const std::string low = usual(beginning);
    const auto found = names_.lower_bound(low);
    return found != names_.end() && found->first.starts_with(low);
}

std::map<std::string, Package::Relation> Package::relations(const std::string& part) const {
    const std::string folder = folder_of(part);
    const std::string name = part.substr(folder.empty() ? 0 : folder.size() + 1);
    std::map<std::string, Relation> out;
    std::optional<dom::Node> root;
    try {
        root = xml((folder.empty() ? "" : folder + "/") + "_rels/" + name + ".rels");
    } catch (const FormatError&) {
        return out;
    }
    if (!root) {
        return out;
    }
    for (const dom::Node& r : root->kids) {
        if (r.local() != "Relationship") {
            continue;
        }
        const std::string type = r.get("Type"), target = r.get("Target");
        const bool outside = r.get("TargetMode") == "External";
        out[r.get("Id")] = {outside ? target : join_part(folder, target.substr(0, target.find('#'))),
                            type.substr(type.rfind('/') + 1), outside};
    }
    return out;
}

std::string Package::main_part() const {
    for (const auto& [id, r] : relations("")) {
        if (r.type == "officeDocument" && contains(r.target)) {
            return r.target;
        }
    }
    for (const char* name :
         {"word/document.xml", "xl/workbook.xml", "xl/workbook.bin", "ppt/presentation.xml"}) {
        if (contains(name)) {
            return name;
        }
    }
    return "";
}

}  // namespace dornix
