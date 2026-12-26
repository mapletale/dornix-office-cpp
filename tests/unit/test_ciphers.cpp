#include <doctest/doctest.h>

#include "ciphers.h"
#include "str.h"

using namespace dornix;

namespace {
Bytes counting(int from, int count) {
    Bytes out;
    for (int i = from; i < from + count; ++i) {
        out += static_cast<char>(i);
    }
    return out;
}
Bytes unhex(std::string_view s) {
    Bytes out;
    for (size_t i = 0; i < s.size(); i += 2) {
        out += static_cast<char>(std::stoi(std::string(s.substr(i, 2)), nullptr, 16));
    }
    return out;
}
}  // namespace

// The answers are made by OpenSSL.
TEST_CASE("hashes") {
    const Bytes data = counting(0, 200);
    CHECK(str::hex(ciphers::md5(data)) == "fb7001d34b8e82c9b579be5005d5b0a5");
    CHECK(str::hex(ciphers::sha1(data)) == "54d11e99127d159799dbce10f51a75e697780478");
    CHECK(str::hex(ciphers::sha256(data)) ==
          "1901da1c9f699b48f6b2636e65cbf73abf99d0441ef67f5c540a42f7051dec6f");
    CHECK(str::hex(ciphers::sha384(data)) ==
          "7ea4bb2534c67036f49de7beb5fe8a2478df04ff3fef40a9cd4923999a590e9912df1297217ce1a021aa2fb1013498b8");
    CHECK(str::hex(ciphers::sha512(data)) ==
          "986058e9895e2c2ab8f9e8cbdf801db12a44842a56a91d5a4e87b1fc98b293722c4664142e42c3c551ff898646268cd92b"
          "84ed230b8c94bed7798d4f27cd7465");
}

TEST_CASE("ciphers") {
    const Bytes data = counting(0, 200), key = counting(0, 32), iv = counting(100, 16);
    const Bytes half = key.substr(0, 16);
    CHECK(ciphers::aes_cbc_decrypt(key, iv,
                                   unhex("1b4dd132a4c840a32931649f08e9c042097899abe7ae5b31fbe063c45c9287b248d"
                                         "94c83a5b7217cd0c16a1fc65c6c42"
                                         "d19cf92877522f0a2e5dd4f00775b1add0b48ba0e3bbd5848c2ba590ded0cfa55aa"
                                         "c8db60d6757e051a8552f459dc7ec")) == data.substr(0, 96));
    CHECK(ciphers::aes_ecb_decrypt(half, unhex("0a940bb5416ef045f1c39458c653ea5a07feef74e1d5036e900eee118e949"
                                               "2935be87e2e5b447c944b21c9af7756c0d8"
                                               "03f2c3bdca826bf082d7cfb035cdb8c1d533e59b45a153ed7e5e9c5dfcfd4"
                                               "aaa3ef0b1a5e3059dab21fce23a7b61c4ca")) == data.substr(0, 96));
    Bytes out;
    Bytes sealed = unhex(
        "481adc657dec5099366b55e3d66864f252d314199f79e565bfc8b653e7bebb57b4c862e36837bd23d5da5214d16fe4e0"
        "2b6aaad4147f771fc2c896edd3bc9bb548cd994d920e7d42c326a7085dc77fa934294d67f390db9187a86c9f274e100e"
        "ee10f01d0f28de19db93b4aece60d687525af26cb50ccf43ca00e9caa6c976b8b21e1a2bedb7c4ac41c0dc8e050dd20d"
        "06566fd5c4de1005a908e4d67c8c3b65309085ff34794747c3f10b5c40d90d6126407f1a8306e478c0b8abf37e3da171"
        "0aeec4296cd0b2c6281e348dfb6d900ea820d26045e3ce54");
    CHECK(ciphers::aes_gcm_decrypt(key, iv.substr(0, 12), sealed, out));
    CHECK(out == data);
    sealed[5] = static_cast<char>(sealed[5] ^ 1);
    CHECK_FALSE(ciphers::aes_gcm_decrypt(key, iv.substr(0, 12), sealed, out));
    CHECK(ciphers::blowfish_cfb_decrypt(half, iv,
                                        unhex("3a69d327ba74cee0b8920efcbb92c001ed849807d1597283c373a21705c87e"
                                              "2f796667734a0d7cedbe6863ba111eaf59"
                                              "7ad337c35bc15d7b88463eef2018da91bfc0f2c2b9a3771f4e4bd6f59b0840"
                                              "b041a297ecaea34159a1b4d8550c712cd2"
                                              "96028a4673322f249cbd1b947ecb38a330a501649e7944dbda77f787821e20"
                                              "bbe45526a163d97f0deddbd148de076a07"
                                              "0258b472d4ca8b4cbceed35813613bf7ad9b629645f5b0b427df7e87de75c1"
                                              "ca12dddbac4ef6eda56ffa1726bdba3abd"
                                              "0a062b1752060bbf")) == data);
    CHECK(
        ciphers::Rc4(half).apply(unhex(
            "e99d42fa43e71fcb0ed29dcd02d02440c360934ce6a254f99787bfc2e52afd1d7b1b693c1426c43fa97e17f09e60d745"
            "b7a461bd0104c4fedfa53d9835fa1559c334213870a3ae5df6fb4b0997a78246ec23123c1f6f84b20178e32b43927eb4"
            "71a7855eafe957785dbf81517e5b331d6f50e53663ada77da151541b2750a3a69d7a94ec68922ede2128b769a5b02c78"
            "5901ba08028975e7c39e527b25aef7d9a58843c8306309dd82266c711a1641f8254f6c39215f1c730a8bbc26b5f91399"
            "6e7be92a26c3f316")) == data);
}

TEST_CASE("keys from passwords") {
    CHECK(str::hex(ciphers::pbkdf2_sha1("secret", "salt", 1000, 48)) ==
          "fa7bab9eff3a06a5271ccfb9b6d8728d0c7a334d748b03071eefdf53ea75c37472496c4cd9a21bcff87cbb89d972a9b9");
    CHECK(str::hex(ciphers::argon2id("secret", "saltsalt1", 3, 1024, 4, 32)) ==
          "a8ef082cf5a7dda60968b0adf4e40149f0e3b7c17f07dc194b56c3dccb64f785");
}
