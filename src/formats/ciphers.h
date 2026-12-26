// Old and new ways in which other office programs protect files. Only for reading and writing their
// files: DED's own protection is in crypt.h.
#pragma once

#include <cstdint>
#include <string>

#include "bytes.h"

namespace dornix::ciphers {

Bytes md5(ByteView data);
Bytes sha1(ByteView data);
Bytes sha256(ByteView data);
Bytes sha384(ByteView data);
Bytes sha512(ByteView data);

class Rc4 {
  public:
    explicit Rc4(ByteView key);
    Bytes apply(ByteView data);  // goes on where the last call has stopped
    void skip(size_t n);

  private:
    uint8_t next();
    uint8_t s_[256];
    uint8_t i_ = 0, j_ = 0;
};

// Keys of 16, 24 or 32 bytes. Data that is no multiple of 16 bytes is cut.
Bytes aes_ecb_decrypt(ByteView key, ByteView data);
Bytes aes_cbc_decrypt(ByteView key, ByteView iv, ByteView data);
Bytes aes_cbc_encrypt(ByteView key, ByteView iv, ByteView data);
// Empty and false if the tag at the end of the data is wrong
bool aes_gcm_decrypt(ByteView key, ByteView iv, ByteView data, Bytes& out);
Bytes blowfish_cfb_decrypt(ByteView key, ByteView iv, ByteView data);

Bytes pbkdf2_sha1(ByteView password, ByteView salt, int rounds, size_t size);
// Memory in KiB; an empty answer if the parameters are impossible
Bytes argon2id(ByteView password, ByteView salt, uint32_t passes, uint32_t memory, uint32_t lanes,
               size_t size);

}  // namespace dornix::ciphers
