#include "ciphers.h"

#include <sodium.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <memory>
#include <vector>

namespace dornix::ciphers {
namespace {

#include "ciphers.inc"

uint8_t at(ByteView s, size_t i) {
    return static_cast<uint8_t>(s[i]);
}

template <typename Word>
Word big(const char* p) {
    Word out = 0;
    for (size_t i = 0; i < sizeof(Word); ++i) {
        out = static_cast<Word>(out << 8) | static_cast<uint8_t>(p[i]);
    }
    return out;
}
template <typename Word>
void put_big(char* p, Word v) {
    for (size_t i = sizeof(Word); i-- > 0; v = static_cast<Word>(v >> 8)) {
        p[i] = static_cast<char>(v & 0xFF);
    }
}

// The data with the end that hashes add: 0x80, zeros and the length in bits
Bytes padded(ByteView data, size_t block, bool little) {
    Bytes out(data);
    out += '\x80';
    const size_t length = block / 8;
    while (out.size() % block != block - length) {
        out += '\0';
    }
    out.append(length - 8, '\0');
    for (size_t i = 0; i < 8; ++i) {
        const size_t shift = little ? 8 * i : 56 - 8 * i;
        out += static_cast<char>((static_cast<uint64_t>(data.size()) * 8 >> shift) & 0xFF);
    }
    return out;
}

using Sha1State = std::array<uint32_t, 5>;
constexpr Sha1State kSha1Start = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};

void sha1_block(Sha1State& state, const char* block) {
    std::array<uint32_t, 80> w;
    for (size_t i = 0; i < 16; ++i) {
        w[i] = big<uint32_t>(block + 4 * i);
    }
    for (size_t i = 16; i < 80; ++i) {
        w[i] = std::rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }
    auto [a, b, c, d, e] = state;
    for (size_t i = 0; i < 80; ++i) {
        const uint32_t mix = i < 20   ? ((b & c) | (~b & d)) + 0x5A827999
                             : i < 40 ? (b ^ c ^ d) + 0x6ED9EBA1
                             : i < 60 ? ((b & c) | (b & d) | (c & d)) + 0x8F1BBCDC
                                      : (b ^ c ^ d) + 0xCA62C1D6;
        const uint32_t next = std::rotl(a, 5) + mix + e + w[i];
        e = d;
        d = c;
        c = std::rotl(b, 30);
        b = a;
        a = next;
    }
    state = {state[0] + a, state[1] + b, state[2] + c, state[3] + d, state[4] + e};
}

Bytes sha2_long(ByteView data, std::array<uint64_t, 8> state, size_t size) {
    const Bytes all = padded(data, 128, false);
    for (size_t from = 0; from < all.size(); from += 128) {
        std::array<uint64_t, 80> w;
        for (size_t i = 0; i < 16; ++i) {
            w[i] = big<uint64_t>(all.data() + from + 8 * i);
        }
        for (size_t i = 16; i < 80; ++i) {
            const uint64_t p = w[i - 15], q = w[i - 2];
            w[i] = w[i - 16] + w[i - 7] + (std::rotr(p, 1) ^ std::rotr(p, 8) ^ (p >> 7)) +
                   (std::rotr(q, 19) ^ std::rotr(q, 61) ^ (q >> 6));
        }
        auto [a, b, c, d, e, f, g, h] = state;
        for (size_t i = 0; i < 80; ++i) {
            const uint64_t x = h + (std::rotr(e, 14) ^ std::rotr(e, 18) ^ std::rotr(e, 41)) +
                               ((e & f) ^ (~e & g)) + kRoots[i] + w[i];
            const uint64_t y =
                (std::rotr(a, 28) ^ std::rotr(a, 34) ^ std::rotr(a, 39)) + ((a & b) ^ (a & c) ^ (b & c));
            h = g;
            g = f;
            f = e;
            e = d + x;
            d = c;
            c = b;
            b = a;
            a = x + y;
        }
        const std::array<uint64_t, 8> more = {a, b, c, d, e, f, g, h};
        for (size_t i = 0; i < 8; ++i) {
            state[i] += more[i];
        }
    }
    Bytes out(64, '\0');
    for (size_t i = 0; i < 8; ++i) {
        put_big(out.data() + 8 * i, state[i]);
    }
    out.resize(size);
    return out;
}

// ---------------------------------------------------------------- AES
uint8_t twice(uint8_t x) {
    return static_cast<uint8_t>((x << 1) ^ ((x & 0x80) != 0 ? 0x1B : 0));
}
uint8_t times(uint8_t x, uint8_t y) {
    uint8_t out = 0;
    for (; y != 0; y >>= 1, x = twice(x)) {
        out ^= (y & 1) != 0 ? x : 0;
    }
    return out;
}

struct Boxes {
    std::array<uint8_t, 256> box{}, back{};
    std::array<std::array<uint8_t, 256>, 4> mixed{};  // times 14, 11, 13, 9
    Boxes() {
        uint8_t p = 1, q = 1;
        do {
            p = static_cast<uint8_t>(p ^ twice(p));  // times 3
            q ^= static_cast<uint8_t>(q << 1);       // divided by 3
            q ^= static_cast<uint8_t>(q << 2);
            q ^= static_cast<uint8_t>(q << 4);
            q ^= (q & 0x80) != 0 ? 0x09 : 0;
            box[p] = static_cast<uint8_t>(q ^ std::rotl(q, 1) ^ std::rotl(q, 2) ^ std::rotl(q, 3) ^
                                          std::rotl(q, 4) ^ 0x63);
        } while (p != 1);
        box[0] = 0x63;
        for (size_t i = 0; i < 256; ++i) {
            back[box[i]] = static_cast<uint8_t>(i);
            const auto x = static_cast<uint8_t>(i);
            mixed[0][i] = times(x, 14);
            mixed[1][i] = times(x, 11);
            mixed[2][i] = times(x, 13);
            mixed[3][i] = times(x, 9);
        }
    }
};
const Boxes kAes;

class Aes {
  public:
    explicit Aes(ByteView key) : rounds_(key.size() / 4 + 6), keys_(16 * (rounds_ + 1)) {
        const size_t n = key.size();
        std::memcpy(keys_.data(), key.data(), n);
        uint8_t more = 1;
        for (size_t i = n; i < keys_.size(); i += 4) {
            std::array<uint8_t, 4> w = {keys_[i - 4], keys_[i - 3], keys_[i - 2], keys_[i - 1]};
            if (i % n == 0) {
                w = {static_cast<uint8_t>(kAes.box[w[1]] ^ more), kAes.box[w[2]], kAes.box[w[3]],
                     kAes.box[w[0]]};
                more = twice(more);
            } else if (n > 24 && i % n == 16) {
                for (uint8_t& x : w) {
                    x = kAes.box[x];
                }
            }
            for (size_t k = 0; k < 4; ++k) {
                keys_[i + k] = keys_[i + k - n] ^ w[k];
            }
        }
    }
    void encrypt(uint8_t* s) const {
        add(s, 0);
        for (size_t round = 1; round <= rounds_; ++round) {
            std::array<uint8_t, 16> t;
            for (size_t i = 0; i < 16; ++i) {
                t[i] = kAes.box[s[(i + 4 * (i % 4)) % 16]];
            }
            for (size_t c = 0; c < 16; c += 4) {
                const uint8_t all = t[c] ^ t[c + 1] ^ t[c + 2] ^ t[c + 3];
                for (size_t k = 0; k < 4; ++k) {
                    s[c + k] =
                        round == rounds_ ? t[c + k] : t[c + k] ^ all ^ twice(t[c + k] ^ t[c + (k + 1) % 4]);
                }
            }
            add(s, round);
        }
    }
    void decrypt(uint8_t* s) const {
        add(s, rounds_);
        for (size_t round = rounds_; round-- > 0;) {
            std::array<uint8_t, 16> t;
            for (size_t i = 0; i < 16; ++i) {
                t[(i + 4 * (i % 4)) % 16] = kAes.back[s[i]];
            }
            std::memcpy(s, t.data(), 16);
            add(s, round);
            if (round == 0) {
                break;
            }
            for (size_t c = 0; c < 16; c += 4) {
                std::memcpy(t.data(), s + c, 4);
                for (size_t k = 0; k < 4; ++k) {
                    s[c + k] = kAes.mixed[0][t[k]] ^ kAes.mixed[1][t[(k + 1) % 4]] ^
                               kAes.mixed[2][t[(k + 2) % 4]] ^ kAes.mixed[3][t[(k + 3) % 4]];
                }
            }
        }
    }

  private:
    void add(uint8_t* s, size_t round) const {
        for (size_t i = 0; i < 16; ++i) {
            s[i] ^= keys_[16 * round + i];
        }
    }
    size_t rounds_;
    std::vector<uint8_t> keys_;
};

bool is_aes_key(ByteView key) {
    return key.size() == 16 || key.size() == 24 || key.size() == 32;
}

// ---------------------------------------------------------------- Blowfish
class Blowfish {
  public:
    explicit Blowfish(ByteView key) {
        std::copy_n(kPi.begin(), 18, p_.begin());
        std::copy_n(kPi.begin() + 18, 1024, s_.begin());
        size_t k = 0;
        for (uint32_t& x : p_) {
            uint32_t w = 0;
            for (int i = 0; i < 4; ++i) {
                w = w << 8 | at(key, k++ % key.size());
            }
            x ^= w;
        }
        uint32_t l = 0, r = 0;
        for (size_t i = 0; i < 18; i += 2) {
            encrypt(l, r);
            p_[i] = l;
            p_[i + 1] = r;
        }
        for (size_t i = 0; i < 1024; i += 2) {
            encrypt(l, r);
            s_[i] = l;
            s_[i + 1] = r;
        }
    }
    void encrypt(uint32_t& l, uint32_t& r) const {
        for (size_t i = 0; i < 16; ++i) {
            l ^= p_[i];
            r ^= ((s_[l >> 24] + s_[256 + (l >> 16 & 0xFF)]) ^ s_[512 + (l >> 8 & 0xFF)]) +
                 s_[768 + (l & 0xFF)];
            std::swap(l, r);
        }
        std::swap(l, r);
        r ^= p_[16];
        l ^= p_[17];
    }

  private:
    std::array<uint32_t, 18> p_{};
    std::array<uint32_t, 1024> s_{};
};

}  // namespace

// ==================================================================== hashes
Bytes md5(ByteView data) {
    static constexpr std::array<int, 16> kTurns = {7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};
    static const std::array<uint32_t, 64> kSines = [] {
        // floor(2^32 * |sin(i + 1)|)
        return std::array<uint32_t, 64>{
            0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
            0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
            0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
            0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
            0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
            0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
            0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
            0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
    }();
    std::array<uint32_t, 4> state = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    const Bytes all = padded(data, 64, true);
    for (size_t from = 0; from < all.size(); from += 64) {
        std::array<uint32_t, 16> w;
        for (size_t i = 0; i < 16; ++i) {
            const size_t k = from + 4 * i;
            w[i] = at(all, k) | at(all, k + 1) << 8 | at(all, k + 2) << 16 |
                   static_cast<uint32_t>(at(all, k + 3)) << 24;
        }
        auto [a, b, c, d] = state;
        for (size_t i = 0; i < 64; ++i) {
            const size_t round = i / 16;
            const uint32_t f = round == 0   ? (b & c) | (~b & d)
                               : round == 1 ? (d & b) | (~d & c)
                               : round == 2 ? b ^ c ^ d
                                            : c ^ (b | ~d);
            const size_t k = round == 0 ? i : round == 1 ? 5 * i + 1 : round == 2 ? 3 * i + 5 : 7 * i;
            const uint32_t next = b + std::rotl(a + f + kSines[i] + w[k % 16], kTurns[4 * round + i % 4]);
            a = d;
            d = c;
            c = b;
            b = next;
        }
        state = {state[0] + a, state[1] + b, state[2] + c, state[3] + d};
    }
    Bytes out;
    for (const uint32_t x : state) {
        for (int i = 0; i < 4; ++i) {
            out += static_cast<char>(x >> (8 * i) & 0xFF);
        }
    }
    return out;
}

Bytes sha1(ByteView data) {
    Sha1State state = kSha1Start;
    const Bytes all = padded(data, 64, false);
    for (size_t from = 0; from < all.size(); from += 64) {
        sha1_block(state, all.data() + from);
    }
    Bytes out(20, '\0');
    for (size_t i = 0; i < 5; ++i) {
        put_big(out.data() + 4 * i, state[i]);
    }
    return out;
}

Bytes sha256(ByteView data) {
    Bytes out(crypto_hash_sha256_BYTES, '\0');
    crypto_hash_sha256(reinterpret_cast<unsigned char*>(out.data()),
                       reinterpret_cast<const unsigned char*>(data.data()), data.size());
    return out;
}
Bytes sha384(ByteView data) {
    return sha2_long(data, kStart384, 48);
}
Bytes sha512(ByteView data) {
    return sha2_long(data, kStart512, 64);
}

// ==================================================================== ciphers
Rc4::Rc4(ByteView key) {
    for (int i = 0; i < 256; ++i) {
        s_[i] = static_cast<uint8_t>(i);
    }
    uint8_t j = 0;
    for (size_t i = 0; i < 256 && !key.empty(); ++i) {
        j = static_cast<uint8_t>(j + s_[i] + at(key, i % key.size()));
        std::swap(s_[i], s_[j]);
    }
}
uint8_t Rc4::next() {
    j_ = static_cast<uint8_t>(j_ + s_[++i_]);
    std::swap(s_[i_], s_[j_]);
    return s_[static_cast<uint8_t>(s_[i_] + s_[j_])];
}
Bytes Rc4::apply(ByteView data) {
    Bytes out(data);
    for (char& c : out) {
        c = static_cast<char>(static_cast<uint8_t>(c) ^ next());
    }
    return out;
}
void Rc4::skip(size_t n) {
    while (n-- > 0) {
        next();
    }
}

Bytes aes_ecb_decrypt(ByteView key, ByteView data) {
    if (!is_aes_key(key)) {
        return {};
    }
    const Aes aes(key);
    Bytes out(data.substr(0, data.size() / 16 * 16));
    for (size_t i = 0; i < out.size(); i += 16) {
        aes.decrypt(reinterpret_cast<uint8_t*>(out.data()) + i);
    }
    return out;
}

Bytes aes_cbc_decrypt(ByteView key, ByteView iv, ByteView data) {
    if (iv.size() < 16) {
        return {};
    }
    Bytes out = aes_ecb_decrypt(key, data);
    for (size_t i = 0; i < out.size(); ++i) {
        out[i] = static_cast<char>(out[i] ^ (i < 16 ? iv[i] : data[i - 16]));
    }
    return out;
}

Bytes aes_cbc_encrypt(ByteView key, ByteView iv, ByteView data) {
    if (!is_aes_key(key) || iv.size() < 16) {
        return {};
    }
    const Aes aes(key);
    Bytes out(data.substr(0, data.size() / 16 * 16));
    for (size_t i = 0; i < out.size(); i += 16) {
        for (size_t k = 0; k < 16; ++k) {
            out[i + k] = static_cast<char>(out[i + k] ^ (i == 0 ? iv[k] : out[i + k - 16]));
        }
        aes.encrypt(reinterpret_cast<uint8_t*>(out.data()) + i);
    }
    return out;
}

bool aes_gcm_decrypt(ByteView key, ByteView iv, ByteView data, Bytes& out) {
    if (!is_aes_key(key) || iv.size() != 12 || data.size() < 16) {
        return false;
    }
    const Aes aes(key);
    struct Block {
        uint64_t high = 0, low = 0;
    };
    const auto read = [](const uint8_t* p) {
        const auto* s = reinterpret_cast<const char*>(p);
        return Block{big<uint64_t>(s), big<uint64_t>(s + 8)};
    };
    std::array<uint8_t, 16> zero{};
    aes.encrypt(zero.data());
    const Block h = read(zero.data());
    Block hash;
    // four bits at a time
    std::array<Block, 16> table{};
    table[8] = h;
    for (size_t i = 4; i > 0; i /= 2) {
        const Block& v = table[i * 2];
        table[i] = {(v.high >> 1) ^ ((v.low & 1) != 0 ? 0xE100000000000000ull : 0),
                    v.low >> 1 | v.high << 63};
    }
    for (size_t i = 2; i < 16; i *= 2) {
        for (size_t j = 1; j < i; ++j) {
            table[i + j] = {table[i].high ^ table[j].high, table[i].low ^ table[j].low};
        }
    }
    static const std::array<uint64_t, 16> kLast = [] {
        std::array<uint64_t, 16> last{};
        for (uint64_t i = 0; i < 16; ++i) {
            uint64_t v = i, sum = 0;  // the bits that fall out on the right come back on the left
            for (int k = 0; k < 4; ++k) {
                sum = (sum >> 1) ^ ((v & 1) != 0 ? 0xE100000000000000ull : 0);
                v >>= 1;
            }
            last[i] = sum;
        }
        return last;
    }();
    const auto add = [&](const uint8_t* p) {
        const Block b = read(p);
        const Block x{hash.high ^ b.high, hash.low ^ b.low};
        Block z;
        for (int half = 0; half < 2; ++half) {
            uint64_t v = half == 0 ? x.low : x.high;
            for (int i = 0; i < 16; ++i, v >>= 4) {
                const uint64_t rest = z.low & 15;
                z = {(z.high >> 4) ^ kLast[rest], z.low >> 4 | z.high << 60};
                z.high ^= table[v & 15].high;
                z.low ^= table[v & 15].low;
            }
        }
        hash = z;
    };
    const ByteView body = data.substr(0, data.size() - 16);
    std::array<uint8_t, 16> counter{};
    std::memcpy(counter.data(), iv.data(), 12);
    const auto stream = [&](uint32_t n) {
        std::array<uint8_t, 16> block = counter;
        put_big(reinterpret_cast<char*>(block.data()) + 12, n);
        aes.encrypt(block.data());
        return block;
    };
    out.assign(body);
    for (size_t i = 0; i < body.size(); i += 16) {
        std::array<uint8_t, 16> block{};
        const size_t n = std::min<size_t>(16, body.size() - i);
        std::memcpy(block.data(), body.data() + i, n);
        add(block.data());
        const auto mask = stream(static_cast<uint32_t>(i / 16 + 2));
        for (size_t k = 0; k < n; ++k) {
            out[i + k] = static_cast<char>(block[k] ^ mask[k]);
        }
    }
    std::array<uint8_t, 16> sizes{};
    put_big(reinterpret_cast<char*>(sizes.data()) + 8, static_cast<uint64_t>(body.size()) * 8);
    add(sizes.data());
    std::array<char, 16> tag;
    put_big(tag.data(), hash.high);
    put_big(tag.data() + 8, hash.low);
    const auto mask = stream(1);
    for (size_t i = 0; i < 16; ++i) {
        if (static_cast<uint8_t>(tag[i]) != (at(data, body.size() + i) ^ mask[i])) {
            out.clear();
            return false;
        }
    }
    return true;
}

Bytes blowfish_cfb_decrypt(ByteView key, ByteView iv, ByteView data) {
    if (key.empty() || iv.size() < 8) {
        return {};
    }
    const Blowfish fish(key);
    Bytes last(iv.substr(0, 8));
    Bytes out(data);
    for (size_t i = 0; i < data.size(); i += 8) {
        auto l = big<uint32_t>(last.data()), r = big<uint32_t>(last.data() + 4);
        fish.encrypt(l, r);
        std::array<char, 8> mask;
        put_big(mask.data(), l);
        put_big(mask.data() + 4, r);
        for (size_t k = 0; k < 8 && i + k < data.size(); ++k) {
            out[i + k] = static_cast<char>(data[i + k] ^ mask[k]);
        }
        last.assign(data.substr(i, 8));
        last.resize(8);
    }
    return out;
}

// ==================================================================== keys from passwords
Bytes pbkdf2_sha1(ByteView password, ByteView salt, int rounds, size_t size) {
    Bytes key = password.size() > 64 ? sha1(password) : Bytes(password);
    key.resize(64);
    Sha1State inner = kSha1Start, outer = kSha1Start;
    Bytes pad = key;
    for (char& c : pad) {
        c ^= 0x36;
    }
    sha1_block(inner, pad.data());
    pad = key;
    for (char& c : pad) {
        c ^= 0x5C;
    }
    sha1_block(outer, pad.data());
    Bytes out;
    for (uint32_t block = 1; out.size() < size; ++block) {
        Bytes number(4, '\0');
        put_big(number.data(), block);
        // the first round has a text of any length
        Bytes in(64, '\x36'), over(64, '\x5C');
        for (size_t i = 0; i < 64; ++i) {
            in[i] = static_cast<char>(in[i] ^ key[i]);
            over[i] = static_cast<char>(over[i] ^ key[i]);
        }
        Bytes u = sha1(over + sha1(in + Bytes(salt) + number));
        Bytes sum = u;
        std::array<char, 64> text{};
        text[20] = '\x80';
        text[62] = static_cast<char>((64 + 20) * 8 >> 8);
        text[63] = static_cast<char>((64 + 20) * 8 & 0xFF);
        std::memcpy(text.data(), u.data(), 20);
        std::array<uint32_t, 5> total;
        for (size_t i = 0; i < 5; ++i) {
            total[i] = big<uint32_t>(u.data() + 4 * i);
        }
        for (int round = 1; round < rounds; ++round) {
            Sha1State state = inner;
            sha1_block(state, text.data());
            for (size_t i = 0; i < 5; ++i) {
                put_big(text.data() + 4 * i, state[i]);
            }
            state = outer;
            sha1_block(state, text.data());
            for (size_t i = 0; i < 5; ++i) {
                put_big(text.data() + 4 * i, state[i]);
                total[i] ^= state[i];
            }
        }
        for (size_t i = 0; i < 5; ++i) {
            put_big(sum.data() + 4 * i, total[i]);
        }
        out += sum;
    }
    out.resize(size);
    return out;
}

namespace {
using Block = std::array<uint64_t, 128>;

void add_little(Bytes& out, uint64_t v, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        out += static_cast<char>(v >> (8 * i) & 0xFF);
    }
}

Bytes blake(ByteView data, size_t size) {
    Bytes out(size, '\0');
    crypto_generichash_blake2b(reinterpret_cast<unsigned char*>(out.data()), size,
                               reinterpret_cast<const unsigned char*>(data.data()), data.size(), nullptr, 0);
    return out;
}

Bytes long_hash(ByteView data, size_t size) {
    Bytes text;
    add_little(text, size, 4);
    text += data;
    if (size <= 64) {
        return blake(text, size);
    }
    Bytes out, v = blake(text, 64);
    for (; size - out.size() > 64; v = blake(v, std::min<size_t>(64, size - out.size()))) {
        out += v.substr(0, 32);
        if (size - out.size() <= 64) {
            return out + blake(v, size - out.size());
        }
    }
    return out;
}

void mix(uint64_t& a, uint64_t& b, uint64_t& c, uint64_t& d) {
    const auto step = [](uint64_t x, uint64_t y) { return x + y + 2 * (x & 0xFFFFFFFF) * (y & 0xFFFFFFFF); };
    a = step(a, b);
    d = std::rotr(d ^ a, 32);
    c = step(c, d);
    b = std::rotr(b ^ c, 24);
    a = step(a, b);
    d = std::rotr(d ^ a, 16);
    c = step(c, d);
    b = std::rotr(b ^ c, 63);
}

void fill_block(const Block& prev, const Block& other, Block& out, bool keep) {
    Block r;
    for (size_t i = 0; i < 128; ++i) {
        r[i] = prev[i] ^ other[i];
    }
    Block z = r;
    const auto round = [&](const std::array<size_t, 16>& k) {
        for (size_t i = 0; i < 4; ++i) {
            mix(z[k[i]], z[k[4 + i]], z[k[8 + i]], z[k[12 + i]]);
        }
        for (size_t i = 0; i < 4; ++i) {
            mix(z[k[i]], z[k[4 + (i + 1) % 4]], z[k[8 + (i + 2) % 4]], z[k[12 + (i + 3) % 4]]);
        }
    };
    std::array<size_t, 16> k;
    for (size_t i = 0; i < 8; ++i) {
        for (size_t j = 0; j < 16; ++j) {
            k[j] = 16 * i + j;
        }
        round(k);
    }
    for (size_t i = 0; i < 8; ++i) {
        for (size_t j = 0; j < 8; ++j) {
            k[2 * j] = 2 * i + 16 * j;
            k[2 * j + 1] = 2 * i + 16 * j + 1;
        }
        round(k);
    }
    for (size_t i = 0; i < 128; ++i) {
        out[i] = z[i] ^ r[i] ^ (keep ? out[i] : 0);
    }
}
}  // namespace

Bytes argon2id(ByteView password, ByteView salt, uint32_t passes, uint32_t memory, uint32_t lanes,
               size_t size) {
    if (passes == 0 || passes > 1000 || lanes == 0 || lanes > 64 || memory < 8 * lanes ||
        memory > (1U << 20) || size < 4 || size > 1024) {
        return {};
    }
    Bytes start;
    for (const uint32_t v :
         {lanes, static_cast<uint32_t>(size), memory, passes, uint32_t{0x13}, uint32_t{2}}) {
        add_little(start, v, 4);
    }
    for (const ByteView part : {password, salt, ByteView(), ByteView()}) {
        add_little(start, part.size(), 4);
        start += part;
    }
    const Bytes first = blake(start, 64);
    const uint32_t segment = memory / (4 * lanes), length = 4 * segment, all = length * lanes;
    const auto cells = std::make_unique<Block[]>(all);
    for (uint32_t lane = 0; lane < lanes; ++lane) {
        for (uint32_t i = 0; i < 2; ++i) {
            Bytes text = first;
            add_little(text, i, 4);
            add_little(text, lane, 4);
            const Bytes bytes = long_hash(text, 1024);
            for (size_t k = 0; k < 128; ++k) {
                uint64_t v = 0;
                for (size_t n = 8; n-- > 0;) {
                    v = v << 8 | at(bytes, 8 * k + n);
                }
                cells[lane * length + i][k] = v;
            }
        }
    }
    static constexpr Block kZero{};
    for (uint32_t pass = 0; pass < passes; ++pass) {
        for (uint32_t slice = 0; slice < 4; ++slice) {
            for (uint32_t lane = 0; lane < lanes; ++lane) {
                const bool by_counter = pass == 0 && slice < 2;
                Block input{}, addresses{};
                input = {pass, lane, slice, all, passes, 2};
                const auto next_addresses = [&] {
                    ++input[6];
                    Block t{};
                    fill_block(kZero, input, t, false);
                    fill_block(kZero, t, addresses, false);
                };
                uint32_t i = 0;
                if (pass == 0 && slice == 0) {
                    i = 2;
                    next_addresses();
                }
                for (; i < segment; ++i) {
                    const uint32_t column = slice * segment + i;
                    const uint32_t here = lane * length + column;
                    const uint32_t before = lane * length + (column + length - 1) % length;
                    if (by_counter && i % 128 == 0) {
                        next_addresses();
                    }
                    const uint64_t random = by_counter ? addresses[i % 128] : cells[before][0];
                    const uint32_t from =
                        pass == 0 && slice == 0 ? lane : static_cast<uint32_t>((random >> 32) % lanes);
                    const bool same = from == lane;
                    uint32_t area = pass == 0 ? slice * segment : length - segment;
                    area = same ? area + i - 1 : i == 0 ? area - 1 : area;
                    uint64_t x = random & 0xFFFFFFFF;
                    x = x * x >> 32;
                    x = area - 1 - (area * x >> 32);
                    const uint32_t begin = pass == 0 || slice == 3 ? 0 : (slice + 1) * segment;
                    const uint32_t other = from * length + static_cast<uint32_t>((begin + x) % length);
                    fill_block(cells[before], cells[other], cells[here], pass != 0);
                }
            }
        }
    }
    Block last = cells[length - 1];
    for (uint32_t lane = 1; lane < lanes; ++lane) {
        for (size_t k = 0; k < 128; ++k) {
            last[k] ^= cells[lane * length + length - 1][k];
        }
    }
    Bytes bytes;
    for (const uint64_t v : last) {
        add_little(bytes, v, 8);
    }
    return long_hash(bytes, size);
}

}  // namespace dornix::ciphers
