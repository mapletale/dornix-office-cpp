// XML of office documents. The names have the prefixes that everybody uses ("w:p", "table:table"),
// whatever prefixes the file has and whichever of the versions of a namespace: ISO "strict" files and
// OpenOffice 1.x look like the usual ones.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "bytes.h"

namespace dornix::dom {

struct Node {
    std::string name;  // empty: this is a text
    std::string text;
    std::vector<std::pair<std::string, std::string>> attributes;
    std::vector<Node> kids;

    bool is(std::string_view n) const { return name == n; }
    std::string_view local() const;  // without the prefix
    const std::string* find(std::string_view attribute) const;
    std::string get(std::string_view attribute, const char* otherwise = "") const;
    int number(std::string_view attribute, int otherwise = 0) const;
    // "1", "true", "on"; an element without the attribute is on as well
    bool flag(std::string_view attribute, bool otherwise) const;
    void set(const std::string& attribute, std::string value);
    const Node* child(std::string_view n) const;
    Node* child(std::string_view n);
    // A child of a child: "a:tcPr/a:solidFill"
    const Node* at(std::string_view path) const;
    std::vector<const Node*> all(std::string_view n) const;
    std::string all_text() const;  // of everything inside
    // The element and everything in it. Return false: do not go inside.
    void visit(const std::function<bool(const Node&)>& action) const;
    void visit(const std::function<bool(Node&)>& action);
    const Node* first(std::string_view n) const;  // anywhere inside, or null
};

// Reads one event after another; for big files.
class Scanner {
  public:
    // The bytes must be UTF-8, see to_utf8().
    explicit Scanner(ByteView xml);
    enum Event { start, end, text, done };
    Event next();
    // Of the last start or end
    const std::string& name() const { return node_.name; }
    const Node& element() const { return node_; }
    std::string& content() { return text_; }  // of the last text
    // The rest of the element that has just started
    Node take();
    void skip();

  private:
    struct Open {
        std::string raw, name;
        size_t spaces;  // so many namespaces were known before it
    };
    std::string canonical(std::string_view raw, bool attribute) const;
    void read_tag();

    ByteView data_;
    size_t at_ = 0;
    std::vector<Open> open_;
    std::vector<std::pair<std::string, std::string>> spaces_;  // prefix of the file, usual prefix
    Node node_;
    std::string text_;
    bool closed_ = false;  // "<br/>" is a start and an end
};

// UTF-16 and old encodings, as the declaration says, to UTF-8
Bytes to_utf8(ByteView xml);

Node parse(ByteView xml);  // throws FormatError if there is no element
Bytes write(const Node& node);

std::string x(std::string_view s);     // text for XML: escaped, without the characters XML does not know
std::string attr(std::string_view s);  // the same in quotes

}  // namespace dornix::dom
