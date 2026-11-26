// Task 2.2: HMAC-SHA256 against RFC 4231 test cases 1-4, 6, 7, and the
// constant-time tag compare.
#include "test.h"
#include "core/hmac_sha256.h"
#include <cstring>
#include <string>
#include <vector>

namespace {

std::string Hex(const uint8_t *d, size_t n) {
    static const char *x = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; i++) { s += x[d[i] >> 4]; s += x[d[i] & 15]; }
    return s;
}

std::string Hmac(const std::vector<uint8_t> &key, const std::string &msg) {
    uint8_t tag[32];
    se::HmacSha256(key.data(), key.size(), msg.data(), msg.size(), tag);
    return Hex(tag, 32);
}

std::vector<uint8_t> Rep(uint8_t b, size_t n) { return std::vector<uint8_t>(n, b); }

} // namespace

TEST(hmac_rfc4231_case1) {
    CHECK(Hmac(Rep(0x0b, 20), "Hi There") ==
          "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
}

TEST(hmac_rfc4231_case2) {
    CHECK(Hmac({'J', 'e', 'f', 'e'}, "what do ya want for nothing?") ==
          "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
}

TEST(hmac_rfc4231_case3) {
    CHECK(Hmac(Rep(0xaa, 20), std::string(50, '\xdd')) ==
          "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe");
}

TEST(hmac_rfc4231_case4) {
    std::vector<uint8_t> key;
    for (uint8_t i = 1; i <= 25; i++) key.push_back(i);
    CHECK(Hmac(key, std::string(50, '\xcd')) ==
          "82558a389a443c0ea4cc819899f2083a85f0faa3e578f8077a2e3ff46729665b");
}

TEST(hmac_rfc4231_case6_long_key) {
    CHECK(Hmac(Rep(0xaa, 131), "Test Using Larger Than Block-Size Key - Hash Key First") ==
          "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");
}

TEST(hmac_rfc4231_case7_long_key_and_data) {
    CHECK(Hmac(Rep(0xaa, 131),
               "This is a test using a larger than block-size key and a larger than "
               "block-size data. The key needs to be hashed before being used by the "
               "HMAC algorithm.") ==
          "9b09ffa71b942fcb27635fbcd5b0e944bfdc63644f0713938a7f51535c3a35e2");
}

TEST(hmac_constant_time_equal_any_byte) {
    uint8_t a[32], b[32];
    for (int i = 0; i < 32; i++) a[i] = (uint8_t)(i * 7 + 3);
    std::memcpy(b, a, 32);
    CHECK(se::ConstantTimeEqual(a, b, 32));
    for (int i = 0; i < 32; i++) {
        for (int bit = 0; bit < 8; bit++) {
            std::memcpy(b, a, 32);
            b[i] ^= (uint8_t)(1u << bit);
            CHECK(!se::ConstantTimeEqual(a, b, 32));
        }
    }
}
