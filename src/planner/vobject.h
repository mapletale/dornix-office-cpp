// The text format shared by iCalendar and vCard: folded lines "NAME;PARAM=VALUE:VALUE".
#pragma once

#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "bytes.h"

namespace dornix::vobject {

struct Line {
    std::string name;
    std::string value;
    std::vector<std::pair<std::string, std::vector<std::string>>> params = {};
    std::optional<std::string> raw = {};  // as it was in the file

    const std::vector<std::string>* param(std::string_view key) const;
    std::string text() const;
    bool operator==(const Line&) const = default;
};

struct Node;
struct Component {
    std::string name;
    std::vector<Node> content;
    bool operator==(const Component&) const = default;
};
struct Node : std::variant<Line, Component> {
    using variant::variant;
    const Line* line() const { return std::get_if<Line>(this); }
    const Component* component(std::string_view name = {}) const {
        const auto* found = std::get_if<Component>(this);
        return found != nullptr && (name.empty() || found->name == name) ? found : nullptr;
    }
};

// Components that are not finished end with the file.
std::vector<Node> read(ByteView data);
Bytes write(const std::vector<Component>& components);

std::string escape(std::string_view text);
std::string unescape(std::string_view text);
// Split at separators that are not escaped, and unescape the parts.
std::vector<std::string> split(std::string_view value, char at);

}  // namespace dornix::vobject
