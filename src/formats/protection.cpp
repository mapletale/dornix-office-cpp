#include "protection.h"

#include <algorithm>
#include <array>
#include <functional>
#include <map>

#include "binary.h"
#include "ciphers.h"
#include "codepages.h"
#include "dom.h"
#include "ole.h"
#include "str.h"
#include "zip.h"

namespace dornix::protection {
namespace {

using namespace binary;
using namespace ciphers;

[[noreturn]] void unknown_way() {
    throw FormatError(_s("This kind of protection is not supported"));
}

Bytes little(uint32_t v) {
    Bytes out;
    for (int i = 0; i < 4; ++i) {
        out += static_cast<char>(v >> (8 * i) & 0xFF);
    }
    return out;
}

// ==================================================================== Office 97-2003
// A stream is encrypted in blocks, every one has a key of its own.
using KeyOfBlock = std::function<Bytes(uint32_t)>;

Bytes rc4_blocks(const KeyOfBlock& key, ByteView data, size_t size) {
    Bytes out;
    for (size_t at = 0, n = 0; at < data.size(); at += size, ++n) {
        out += Rc4(key(static_cast<uint32_t>(n))).apply(data.substr(at, size));
    }
    return out;
}

// The key from the header of the encryption; nothing if the password is wrong. It begins with the version.
std::optional<KeyOfBlock> rc4_key(ByteView header, const std::string& password) {
    const Bytes text = codepages::to_utf16(password);
    const unsigned major = u16(header, 0), minor = u16(header, 2);
    KeyOfBlock key;
    ByteView verifier, hash;
    bool old = false;
    if (major == 1 && minor == 1) {
        const Bytes salt(part(header, 4, 16));
        const Bytes seed = md5(text).substr(0, 5) + salt;
        Bytes all;
        for (int i = 0; i < 16; ++i) {
            all += seed;
        }
        key = [first = md5(all).substr(0, 5)](uint32_t block) { return md5(first + little(block)); };
        verifier = part(header, 20, 16);
        hash = part(header, 36, 16);
        old = true;
    } else if (major >= 2 && major <= 4 && minor == 2) {
        const size_t size = u32(header, 8);
        unsigned bits = u32(header, 12 + 16);
        bits = bits == 0 ? 40 : bits;
        const ByteView check = part(header, 12 + size);
        const Bytes salt(part(check, 4, 16));
        if (bits > 128 || u32(header, 12 + 8) != 0x6801) {
            unknown_way();
        }
        key = [first = sha1(salt + text), bits](uint32_t block) {
            Bytes k = sha1(first + little(block)).substr(0, bits / 8);
            k.resize(bits == 40 ? 16 : bits / 8);
            return k;
        };
        verifier = part(check, 20, 16);
        hash = part(check, 40, 20);
    } else {
        unknown_way();
    }
    Rc4 stream(key(0));
    const Bytes plain = stream.apply(verifier), given = stream.apply(hash);
    if (given != (old ? md5(plain) : sha1(plain))) {
        return std::nullopt;
    }
    return key;
}

// "XOR obfuscation" of Excel 95 and earlier
struct Xor {
    std::array<uint8_t, 16> bytes{};
    uint16_t verifier = 0;

    explicit Xor(ByteView password) {
        static constexpr uint8_t kPad[] = {0xBB, 0xFF, 0xFF, 0xBA, 0xFF, 0xFF, 0xB9, 0x80,
                                           0x00, 0xBE, 0x0F, 0x00, 0xBF, 0x0F, 0x00};
        static constexpr uint16_t kStart[] = {0xE1F0, 0x1D0F, 0xCC9C, 0x84C0, 0x110C, 0x0E10, 0xF1CE, 0x313E,
                                              0x1872, 0xE139, 0xD40F, 0x84F9, 0x280C, 0xA96A, 0x4EC3};
        static constexpr uint16_t kMatrix[] = {
            0xAEFC, 0x4DD9, 0x9BB2, 0x2745, 0x4E8A, 0x9D14, 0x2A09, 0x7B61, 0xF6C2, 0xFDA5, 0xEB6B, 0xC6F7,
            0x9DCF, 0x2BBF, 0x4563, 0x8AC6, 0x05AD, 0x0B5A, 0x16B4, 0x2D68, 0x5AD0, 0x0375, 0x06EA, 0x0DD4,
            0x1BA8, 0x3750, 0x6EA0, 0xDD40, 0xD849, 0xA0B3, 0x5147, 0xA28E, 0x553D, 0xAA7A, 0x44D5, 0x6F45,
            0xDE8A, 0xAD35, 0x4A4B, 0x9496, 0x390D, 0x721A, 0xEB23, 0xC667, 0x9CEF, 0x29FF, 0x53FE, 0xA7FC,
            0x5FD9, 0x47D3, 0x8FA6, 0x0F6D, 0x1EDA, 0x3DB4, 0x7B68, 0xF6D0, 0xB861, 0x60E3, 0xC1C6, 0x93AD,
            0x377B, 0x6EF6, 0xDDEC, 0x45A0, 0x8B40, 0x06A1, 0x0D42, 0x1A84, 0x3508, 0x6A10, 0xAA51, 0x4483,
            0x8906, 0x022D, 0x045A, 0x08B4, 0x1168, 0x76B4, 0xED68, 0xCAF1, 0x85C3, 0x1BA7, 0x374E, 0x6E9C,
            0x3730, 0x6E60, 0xDCC0, 0xA9A1, 0x4363, 0x86C6, 0x1DAD, 0x3331, 0x6662, 0xCCC4, 0x89A9, 0x0373,
            0x06E6, 0x0DCC, 0x1021, 0x2042, 0x4084, 0x8108, 0x1231, 0x2462, 0x48C4};
        const size_t n = std::min<size_t>(password.size(), 15);
        if (n == 0) {
            return;
        }
        unsigned check = 0;
        const auto add = [&](unsigned c) { check = ((check >> 14 & 1) | (check << 1 & 0x7FFF)) ^ c; };
        for (size_t i = n; i-- > 0;) {
            add(u8(password, i));
        }
        add(static_cast<unsigned>(n));
        verifier = static_cast<uint16_t>(check ^ 0xCE4B);
        uint16_t key = kStart[n - 1];
        size_t element = 104;
        for (size_t i = n; i-- > 0;) {
            for (unsigned ch = u8(password, i), bit = 0; bit < 7; ++bit, ch <<= 1, --element) {
                key ^= (ch & 0x40) != 0 ? kMatrix[element] : 0;
            }
        }
        for (size_t i = 0; i < 16; ++i) {
            const unsigned c = i < n ? u8(password, i) : kPad[i - n];
            const unsigned x = (c ^ (i % 2 == 1 ? key >> 8 : key & 0xFF)) & 0xFF;
            bytes[i] = static_cast<uint8_t>(x >> 1 | x << 7);
        }
    }
};

// The records of a workbook up to the one that says how it is encrypted
std::optional<ByteView> file_pass(ByteView book) {
    for (size_t at = 0; at + 4 <= book.size();) {
        const unsigned op = u16(book, at), size = u16(book, at + 2);
        if (op == 0x2F) {
            return part(book, at + 4, size);
        }
        if (op == 0x0A || op == 0x85 || (at == 0 && (op & 0xFF) != 0x09)) {
            return std::nullopt;
        }
        at += 4 + size;
    }
    return std::nullopt;
}

std::optional<Bytes> unlock_workbook(const Bytes& book, const std::string& password) {
    const ByteView pass = file_pass(book).value_or(ByteView());
    std::optional<KeyOfBlock> key;
    std::optional<Xor> old;
    if (pass.size() == 4 || u16(pass, 0) == 0) {
        const ByteView numbers = pass.size() == 4 ? pass : part(pass, 2);
        for (const std::string& page : {std::string("cp1252"), std::string("cp1251")}) {
            Bytes bytes;  // one byte for a letter
            for (const char32_t c : wide(password)) {
                char out = '?';
                for (int b = 0; b < 256; ++b) {
                    const Bytes one(1, static_cast<char>(b));
                    if (wide(codepages::decode(one, page)) == Text(1, c)) {
                        out = one[0];
                        break;
                    }
                }
                bytes += out;
            }
            const Xor made(bytes);
            if (made.verifier == u16(numbers, 2)) {
                old = made;
                break;
            }
        }
    } else {
        key = rc4_key(part(pass, 2), password);
    }
    if (!old && !key) {
        return std::nullopt;
    }
    Bytes plain = key ? rc4_blocks(*key, book, 1024) : Bytes();
    Bytes out = book;
    for (size_t at = 0; at + 4 <= book.size();) {
        const unsigned op = u16(book, at);
        const size_t size = std::min<size_t>(u16(book, at + 2), book.size() - at - 4);
        size_t from = 0;
        switch (op) {
            case 0x2F:  // take it away, so that the workbook is an ordinary one
                out[at] = '\0';
                std::fill_n(out.begin() + static_cast<long>(at) + 4, size, '\0');
                [[fallthrough]];
            case 0x809:
            case 0x409:
            case 0x209:
            case 0x09:
            case 0x194:
            case 0x195:
            case 0xE1:
            case 0x138:
            case 0x196:
                from = size;
                break;
            case 0x85:
                from = 4;
                break;
            default:
                break;
        }
        for (size_t i = from; i < size; ++i) {
            const size_t k = at + 4 + i;
            if (key) {
                out[k] = plain[k];
            } else {
                const size_t n = (at + 4 + size + i - from + (op == 0x85 ? 4 : 0)) % 16;
                const unsigned x = u8(book, k) ^ old->bytes[n];
                out[k] = static_cast<char>((x >> 5 | x << 3) & 0xFF);
            }
        }
        at += 4 + size;
    }
    return out;
}

std::string table_of(ByteView doc) {
    return (u16(doc, 10) & 0x200) != 0 ? "1table" : "0table";
}

bool unlock_doc(Ole& ole, const std::string& password) {
    Bytes doc = ole.read("worddocument").value_or("");
    const Bytes table = ole.read(table_of(doc)).value_or("");
    if ((u16(doc, 10) & 0x8000) != 0) {
        unknown_way();
    }
    const auto key = rc4_key(part(table, 0, u32(doc, 14)), password);
    if (!key) {
        return false;
    }
    constexpr size_t kPlain = 0x44;  // the beginning is not encrypted
    Bytes plain = doc.substr(0, kPlain) + rc4_blocks(*key, doc, 512).substr(std::min(kPlain, doc.size()));
    plain[11] = static_cast<char>(plain[11] & ~0x81);
    std::fill_n(plain.begin() + 14, 4, '\0');
    ole.overwrite("worddocument", plain);
    ole.overwrite(table_of(doc), rc4_blocks(*key, table, 512));
    if (const auto data = ole.read("data")) {
        ole.overwrite("data", rc4_blocks(*key, *data, 512));
    }
    return true;
}

struct Slides {
    std::map<uint32_t, uint32_t> places;  // of the objects by their numbers
    uint32_t lock = 0;                    // the number of the object with the encryption
    size_t edit = 0;
};
Slides slide_objects(ByteView user, ByteView doc) {
    Slides out;
    out.edit = u32(user, 16);
    if (u16(doc, out.edit + 2) == 0x0FF5 && u32(doc, out.edit + 4) >= 0x20) {
        out.lock = u32(doc, out.edit + 8 + 28);
    }
    size_t edit = out.edit;
    for (int n = 0; n < 1000 && u16(doc, edit + 2) == 0x0FF5; ++n) {
        const size_t list = u32(doc, edit + 8 + 12);
        const size_t end = list + 8 + u32(doc, list + 4);
        for (size_t at = list + 8; at + 4 <= std::min(end, doc.size());) {
            const uint32_t head = u32(doc, at);
            at += 4;
            for (uint32_t i = 0; i < head >> 20; ++i, at += 4) {
                out.places.emplace((head & 0xFFFFF) + i, u32(doc, at));  // the newest is met first
            }
        }
        edit = u32(doc, edit + 8 + 8);
        if (edit == 0) {
            break;
        }
    }
    return out;
}

bool unlock_slides(Ole& ole, const std::string& password) {
    Bytes user = ole.read("current user").value_or("");
    Bytes doc = ole.read("powerpoint document").value_or("");
    const Slides all = slide_objects(user, doc);
    const auto found = all.places.find(all.lock);
    if (found == all.places.end()) {
        unknown_way();
    }
    const size_t lock = found->second;
    const auto key = rc4_key(part(doc, lock + 8, u32(doc, lock + 4)), password);
    if (!key) {
        return false;
    }
    for (const auto& [number, place] : all.places) {
        const unsigned kind = u16(doc, place + 2);
        if (number == all.lock || kind == 0x0FF5 || kind == 0x1772 || place >= doc.size()) {
            continue;
        }
        const Bytes head = Rc4((*key)(number)).apply(part(doc, place, 8));
        const Bytes plain = Rc4((*key)(number)).apply(part(doc, place, 8 + size_t{u32(head, 4)}));
        std::copy(plain.begin(), plain.end(), doc.begin() + place);
    }
    // an ordinary file from now on
    std::fill_n(doc.begin() + static_cast<long>(all.edit) + 8 + 28, 4, '\0');
    const Bytes usual = little(0xE391C05F);
    std::copy(usual.begin(), usual.end(), user.begin() + 12);
    // pictures: every field of a record begins with the first key again
    if (auto pictures = ole.read("pictures")) {
        for (size_t at = 0; at + 8 <= pictures->size();) {
            const auto open = [&](size_t from, size_t count) {
                const Bytes plain = Rc4((*key)(0)).apply(part(*pictures, from, count));
                std::copy(plain.begin(), plain.end(), pictures->begin() + static_cast<long>(from));
            };
            open(at, 8);
            const size_t end = at + 8 + u32(*pictures, at + 4);
            const unsigned kind = u16(*pictures, at + 2), instance = u16(*pictures, at) >> 4;
            size_t from = at + 8;
            const int ids = instance == 0x3D5 || instance == 0x217 || instance == 0x543 ||
                                    instance == 0x6E1 || instance == 0x6E3 || instance == 0x6E5 ||
                                    instance == 0x7A9
                                ? 2
                                : 1;
            for (int i = 0; i < ids && from + 16 <= pictures->size(); ++i, from += 16) {
                open(from, 16);
            }
            const size_t more = kind >= 0xF01A && kind <= 0xF01C ? 34 : 1;
            if (from + more <= pictures->size()) {
                open(from, more);
                from += more;
            }
            if (end > pictures->size() || end <= at) {
                break;
            }
            open(from, end - std::min(from, end));
            at = end;
        }
        ole.overwrite("pictures", *pictures);
    }
    ole.overwrite("powerpoint document", doc);
    ole.overwrite("current user", user);
    return true;
}

bool is_ole_locked(const Ole& ole) {
    if (ole.contains("encryptedpackage")) {
        return true;
    }
    for (const char* name : {"workbook", "book"}) {
        if (const auto book = ole.read(name)) {
            return file_pass(*book).has_value();
        }
    }
    if (const auto doc = ole.read("worddocument"); doc && doc->size() > 32 && u16(*doc, 2) > 0x65) {
        return (u16(*doc, 10) & 0x100) != 0;
    }
    if (const auto doc = ole.read("powerpoint document")) {
        const Bytes user = ole.read("current user").value_or("");
        return slide_objects(user, *doc).lock != 0;
    }
    return false;
}

// ==================================================================== Office 2007 and later
Bytes digest(const std::string& name, ByteView data) {
    const std::string n = str::lower(name);
    return n == "sha512"   ? sha512(data)
           : n == "sha384" ? sha384(data)
           : n == "sha256" ? sha256(data)
           : n == "md5"    ? md5(data)
                           : sha1(data);
}

std::optional<Bytes> unlock_package(const Ole& ole, const std::string& password) {
    const Bytes info = ole.read("encryptioninfo").value_or("");
    const Bytes body = ole.read("encryptedpackage").value_or("");
    const Bytes text = codepages::to_utf16(password);
    const uint64_t size = u64(body, 0);
    const ByteView data = part(body, 8);
    Bytes out;
    if (u16(info, 2) == 4) {  // "agile"
        const dom::Node root = dom::parse(part(info, 8));
        const dom::Node* how = root.first("keyData");
        const dom::Node* mine = nullptr;
        root.visit([&](const dom::Node& n) {
            if (n.local() == "encryptedKey") {
                mine = &n;
            }
            if (n.local() == "keyData") {
                how = &n;
            }
            return true;
        });
        if (how == nullptr || mine == nullptr || str::upper(how->get("cipherAlgorithm")) != "AES" ||
            how->get("cipherChaining") == "ChainingModeCFB") {
            unknown_way();
        }
        const std::string hash = mine->get("hashAlgorithm");
        const Bytes salt = str::from_base64(mine->get("saltValue"));
        const auto bits = static_cast<size_t>(mine->number("keyBits", 256));
        Bytes h = digest(hash, salt + text);
        const int rounds = mine->number("spinCount");
        for (int i = 0; i < std::min(rounds, 10000000); ++i) {
            h = digest(hash, little(static_cast<uint32_t>(i)) + h);
        }
        const auto open = [&](const char* name, ByteView block) {
            Bytes key = digest(hash, h + Bytes(block));
            key.resize(bits / 8, '\x36');
            Bytes iv = salt;
            iv.resize(16, '\x36');
            return aes_cbc_decrypt(key, iv, str::from_base64(mine->get(name)));
        };
        const Bytes check = open("encryptedVerifierHashInput", "\xFE\xA7\xD2\x76\x3B\x4B\x9E\x79")
                                .substr(0, static_cast<size_t>(mine->number("saltSize", 16)));
        const Bytes given = open("encryptedVerifierHashValue", "\xD7\xAA\x0F\x6D\x30\x61\x34\x4E");
        const Bytes real = digest(hash, check);
        if (given.substr(0, real.size()) != real) {
            return std::nullopt;
        }
        const Bytes key =
            open("encryptedKeyValue", ByteView("\x14\x6E\x0B\xE7\xAB\xAC\xD0\xD6", 8)).substr(0, bits / 8);
        const Bytes start = str::from_base64(how->get("saltValue"));
        const std::string how_hash = how->get("hashAlgorithm");
        for (size_t at = 0, n = 0; at < data.size(); at += 4096, ++n) {
            Bytes iv = digest(how_hash, start + little(static_cast<uint32_t>(n)));
            iv.resize(16, '\x36');
            out += aes_cbc_decrypt(key, iv, data.substr(at, 4096));
        }
    } else if (u16(info, 2) == 2 || u16(info, 2) == 3) {
        const size_t head = u32(info, 8);
        const unsigned kind = u32(info, 12 + 8);
        const size_t bits = u32(info, 12 + 16);
        if (kind != 0x660E && kind != 0x660F && kind != 0x6610 && kind != 0) {
            unknown_way();
        }
        const ByteView check = part(info, 12 + head);
        Bytes h = sha1(Bytes(part(check, 4, 16)) + text);
        for (uint32_t i = 0; i < 50000; ++i) {
            h = sha1(little(i) + h);
        }
        h = sha1(h + little(0));
        Bytes one(64, '\x36'), two(64, '\x5C');
        for (size_t i = 0; i < 20; ++i) {
            one[i] = static_cast<char>(one[i] ^ h[i]);
            two[i] = static_cast<char>(two[i] ^ h[i]);
        }
        const Bytes key = (sha1(one) + sha1(two)).substr(0, bits / 8);
        const Bytes plain = aes_ecb_decrypt(key, part(check, 20, 16));
        const Bytes given = aes_ecb_decrypt(key, part(check, 40, 32));
        if (plain.empty()) {
            unknown_way();
        }
        if (given.substr(0, 20) != sha1(plain)) {
            return std::nullopt;
        }
        out = aes_ecb_decrypt(key, data);
    } else {
        unknown_way();
    }
    out.resize(static_cast<size_t>(std::min<uint64_t>(size, out.size())));
    return out;
}

// ==================================================================== OpenDocument
// Every part has its own key made from the password.
std::optional<Bytes> unlock_odf(ByteView data, const std::string& password) {
    const zip::Reader z(data);
    const dom::Node manifest = dom::parse(z.read("META-INF/manifest.xml").value_or(""));
    std::map<std::string, Bytes> parts;
    for (const dom::Node* entry : manifest.all("manifest:file-entry")) {
        const dom::Node* lock = entry->child("manifest:encryption-data");
        if (lock == nullptr) {
            continue;
        }
        const std::string name = entry->get("manifest:full-path");
        const dom::Node *how = lock->child("manifest:algorithm"),
                        *key = lock->child("manifest:key-derivation");
        const dom::Node* start = lock->child("manifest:start-key-generation");
        if (how == nullptr || key == nullptr) {
            unknown_way();
        }
        const bool new_hash =
            start != nullptr &&
            str::contains(str::lower(start->get("manifest:start-key-generation-name")), "sha256");
        const std::string kind = str::lower(how->get("manifest:algorithm-name"));
        const Bytes iv = str::from_base64(how->get("manifest:initialisation-vector"));
        const Bytes salt = str::from_base64(key->get("manifest:salt"));
        const auto size = static_cast<size_t>(std::clamp(key->number("manifest:key-size", 16), 1, 64));
        const Bytes seed = new_hash ? sha256(password) : sha1(password);
        const Bytes body = z.read(name).value_or("");
        Bytes secret;
        if (str::contains(str::lower(key->get("manifest:key-derivation-name")), "pbkdf2")) {
            secret = pbkdf2_sha1(
                seed, salt, std::clamp(key->number("manifest:iteration-count", 1024), 1, 10000000), size);
        } else {
            const auto number = [&](std::string_view local) -> uint32_t {
                for (const auto& [n, v] : key->attributes) {
                    if (n.ends_with(local)) {
                        return static_cast<uint32_t>(str::to_int(v));
                    }
                }
                return 0;
            };
            secret = argon2id(seed, salt, number("argon2-iterations"), number("argon2-memory"),
                              number("argon2-lanes"), size);
        }
        if (secret.empty()) {
            unknown_way();
        }
        Bytes plain;
        if (str::contains(kind, "gcm")) {
            const ByteView sealed = body.starts_with(iv) ? ByteView(body).substr(iv.size()) : ByteView(body);
            if (!aes_gcm_decrypt(secret, iv, sealed, plain)) {
                return std::nullopt;
            }
        } else if (str::contains(kind, "blowfish")) {
            plain = blowfish_cfb_decrypt(secret, iv, body);
        } else if (str::contains(kind, "cbc")) {
            plain = aes_cbc_decrypt(secret, iv, body);
            const size_t pad = plain.empty() ? 0 : u8(plain, plain.size() - 1);
            if (pad >= 1 && pad <= 16) {
                plain.resize(plain.size() - std::min(pad, plain.size()));
            }
        } else {
            unknown_way();
        }
        const std::string sum = lock->get("manifest:checksum"),
                          sum_kind = str::lower(lock->get("manifest:checksum-type"));
        if (!sum.empty() && (str::contains(sum_kind, "sha1") || str::contains(sum_kind, "sha256"))) {
            const ByteView checked = str::contains(sum_kind, "1k") ? part(plain, 0, 1024) : ByteView(plain);
            if (str::from_base64(sum) !=
                (str::contains(sum_kind, "sha256") ? sha256(checked) : sha1(checked))) {
                return std::nullopt;
            }
        }
        parts[name] = zip::inflate_some(plain);
        if (parts[name].empty() && entry->number("manifest:size") > 0) {
            return std::nullopt;
        }
    }
    if (const auto whole = parts.find("encrypted-package"); whole != parts.end()) {
        return whole->second;
    }
    std::vector<zip::File> out;
    for (const std::string& name : z.names()) {
        if (name.ends_with('/')) {
            continue;
        }
        const auto found = parts.find(name);
        Bytes body = found != parts.end() ? found->second : z.read(name).value_or("");
        if (name == "META-INF/manifest.xml") {
            for (size_t at = 0; (at = body.find("<manifest:encryption-data")) != body.npos;) {
                const size_t end = body.find("</manifest:encryption-data>", at);
                body.erase(at, end == body.npos ? body.npos : end + 27 - at);
            }
        }
        out.push_back({name, std::move(body), name == "mimetype"});
    }
    return zip::pack(out);
}

}  // namespace

Locked::Locked() : FormatError(_s("The file is protected by a password: open it in the office")) {}

bool is_locked(ByteView data) {
    try {
        if (Ole::is_ole(data)) {
            return is_ole_locked(Ole(Bytes(data)));
        }
        if (data.starts_with("PK")) {
            const auto manifest = zip::Reader(data).read("META-INF/manifest.xml");
            return manifest && str::contains(*manifest, "encryption-data");
        }
        return data.starts_with("\x09\x08") && file_pass(data).has_value();
    } catch (const std::exception&) {
        return false;
    }
}

std::optional<Bytes> unlock(ByteView data, const std::string& password) {
    if (data.starts_with("PK")) {
        return unlock_odf(data, password);
    }
    if (!Ole::is_ole(data)) {
        return unlock_workbook(Bytes(data), password);
    }
    Ole ole{Bytes(data)};
    if (ole.contains("encryptedpackage")) {
        return unlock_package(ole, password);
    }
    for (const char* name : {"workbook", "book"}) {
        if (const auto book = ole.read(name)) {
            const auto plain = unlock_workbook(*book, password);
            if (!plain) {
                return std::nullopt;
            }
            ole.overwrite(name, *plain);
            return ole.data();
        }
    }
    if (ole.contains("worddocument") ? unlock_doc(ole, password) : unlock_slides(ole, password)) {
        return ole.data();
    }
    return std::nullopt;
}

}  // namespace dornix::protection
