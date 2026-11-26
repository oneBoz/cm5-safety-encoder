// Task 2.1: SHA-256 against the FIPS 180-4 / NIST example vectors.
#include "test.h"
#include "core/sha256.h"
#include <cstring>
#include <string>

namespace {

std::string Hex(const uint8_t *d, size_t n) {
    static const char *x = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; i++) { s += x[d[i] >> 4]; s += x[d[i] & 15]; }
    return s;
}

std::string HashOf(const std::string &m) {
    uint8_t d[32];
    se::Sha256::Hash(m.data(), m.size(), d);
    return Hex(d, 32);
}

} // namespace

TEST(sha256_empty) {
    CHECK(HashOf("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
}

TEST(sha256_abc) {
    CHECK(HashOf("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

TEST(sha256_448_bit) {
    CHECK(HashOf("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

TEST(sha256_million_a) {
    // Fed in odd-sized chunks to exercise buffering across block boundaries.
    se::Sha256 s;
    std::string chunk(997, 'a');
    size_t left = 1000000;
    while (left > 0) {
        size_t n = left < chunk.size() ? left : chunk.size();
        s.Update(chunk.data(), n);
        left -= n;
    }
    uint8_t d[32];
    s.Final(d);
    CHECK(Hex(d, 32) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST(sha256_block_boundaries) {
    // 55, 56, 63, 64, 65 bytes hit every padding branch; compare one-shot
    // against byte-by-byte updates.
    for (size_t n : {55u, 56u, 63u, 64u, 65u, 119u, 120u}) {
        std::string m(n, 'x');
        uint8_t a[32], b[32];
        se::Sha256::Hash(m.data(), n, a);
        se::Sha256 s;
        for (size_t i = 0; i < n; i++) s.Update(&m[i], 1);
        s.Final(b);
        CHECK(std::memcmp(a, b, 32) == 0);
    }
    // 56 x 'a' known value (two-block padding case).
    CHECK(HashOf(std::string(56, 'a')) ==
          "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a");
}
