// The objects of a PDF file. Damaged files are read as well: their tables of places are not needed.
#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "bytes.h"

namespace dornix::pdf {

struct Object;
using Dictionary = std::map<std::string, Object, std::less<>>;

struct Object {
    enum Kind { null, boolean, number, string, name, array, dictionary, stream, reference, word };
    Kind kind = null;
    double value = 0;  // also the number of a reference
    std::string text;  // a string, a name, an operator
    std::vector<Object> items;
    std::shared_ptr<Dictionary> dict;
    ByteView data;  // of a stream, as it is in the file
    int owner = 0;  // the object that a stream is in, for its password

    bool is(Kind k) const { return kind == k; }
    bool is_name(std::string_view n) const { return kind == name && text == n; }
    int integer() const {
        return (kind == number || kind == reference) && value > -2e9 && value < 2e9 ? static_cast<int>(value)
                                                                                    : 0;
    }
};

// Reads one object after another: a content of a page, a table of letters.
class Lexer {
  public:
    explicit Lexer(ByteView data, size_t at = 0) : data_(data), at_(at) {}
    // An operator is a word; at the end it is an empty one. Without references: "1 0 R" are three.
    Object next(int depth = 0);
    size_t at() const { return at_; }
    void go(size_t at) { at_ = at; }
    void skip_space();

  private:
    Object string();
    Object hex_string();
    ByteView data_;
    size_t at_;
};

class File {
  public:
    explicit File(ByteView data);  // throws FormatError
    File(const File&) = delete;
    File& operator=(const File&) = delete;

    // What a reference means; other objects are returned as they are.
    const Object& follow(const Object& o) const;
    const Object& get(const Object& dictionary, std::string_view key) const;
    Bytes content(const Object& stream) const;  // unpacked
    std::vector<const Object*> pages() const;
    std::string title() const;

  private:
    struct Place {
        size_t at = 0;  // in the file, or in the content of the container
        int container = 0;
        size_t order = 0;  // objects that come later in the file replace the earlier ones
    };
    void scan();
    void read_containers();
    void unlock();
    Object read_object(int number, const Place& place) const;
    Bytes decrypt(ByteView data, int number) const;
    void decrypt_strings(Object& o, int number) const;
    void add_pages(const Object& node, std::vector<const Object*>& out, int depth) const;

    ByteView data_;
    std::map<int, Place> places_;
    std::map<int, Bytes> containers_;
    mutable std::map<int, std::unique_ptr<Object>> known_;
    Dictionary trailer_;
    Bytes key_;
    enum { open, rc4, aes128, aes256 } lock_ = open;
};

std::string text_of(ByteView string);  // of a title: UTF-16, UTF-8 or the encoding of PDF

}  // namespace dornix::pdf
