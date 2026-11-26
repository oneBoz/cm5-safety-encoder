// core/sha256.cpp - SHA-256 per FIPS 180-4.
#include "core/sha256.h"

namespace se {

namespace {

const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

inline uint32_t Rotr(uint32_t x, unsigned n) { return (x >> n) | (x << (32 - n)); }

} // namespace

void Sha256::Reset() {
    m_h[0] = 0x6a09e667; m_h[1] = 0xbb67ae85; m_h[2] = 0x3c6ef372; m_h[3] = 0xa54ff53a;
    m_h[4] = 0x510e527f; m_h[5] = 0x9b05688c; m_h[6] = 0x1f83d9ab; m_h[7] = 0x5be0cd19;
    m_bufLen = 0;
    m_totalLen = 0;
}

void Sha256::Block(const uint8_t *p) {
    uint32_t w[64];
    for (unsigned i = 0; i < 16; i++) {
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 |
               (uint32_t)p[4 * i + 2] << 8 | (uint32_t)p[4 * i + 3];
    }
    for (unsigned i = 16; i < 64; i++) {
        uint32_t s0 = Rotr(w[i - 15], 7) ^ Rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = Rotr(w[i - 2], 17) ^ Rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = m_h[0], b = m_h[1], c = m_h[2], d = m_h[3];
    uint32_t e = m_h[4], f = m_h[5], g = m_h[6], h = m_h[7];
    for (unsigned i = 0; i < 64; i++) {
        uint32_t S1 = Rotr(e, 6) ^ Rotr(e, 11) ^ Rotr(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = h + S1 + ch + K[i] + w[i];
        uint32_t S0 = Rotr(a, 2) ^ Rotr(a, 13) ^ Rotr(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    m_h[0] += a; m_h[1] += b; m_h[2] += c; m_h[3] += d;
    m_h[4] += e; m_h[5] += f; m_h[6] += g; m_h[7] += h;
}

void Sha256::Update(const void *data, size_t len) {
    const uint8_t *p = static_cast<const uint8_t *>(data);
    m_totalLen += len;
    while (len > 0) {
        if (m_bufLen == 0 && len >= 64) {
            Block(p);
            p += 64;
            len -= 64;
            continue;
        }
        size_t n = 64 - m_bufLen;
        if (n > len) n = len;
        for (size_t i = 0; i < n; i++) m_buf[m_bufLen + i] = p[i];
        m_bufLen += n;
        p += n;
        len -= n;
        if (m_bufLen == 64) {
            Block(m_buf);
            m_bufLen = 0;
        }
    }
}

void Sha256::Final(uint8_t digest[DIGEST_SIZE]) {
    uint64_t bits = m_totalLen * 8;
    m_buf[m_bufLen++] = 0x80;
    if (m_bufLen > 56) {
        while (m_bufLen < 64) m_buf[m_bufLen++] = 0;
        Block(m_buf);
        m_bufLen = 0;
    }
    while (m_bufLen < 56) m_buf[m_bufLen++] = 0;
    for (int i = 7; i >= 0; i--) m_buf[m_bufLen++] = (uint8_t)(bits >> (8 * i));
    Block(m_buf);
    for (unsigned i = 0; i < 8; i++) {
        digest[4 * i]     = (uint8_t)(m_h[i] >> 24);
        digest[4 * i + 1] = (uint8_t)(m_h[i] >> 16);
        digest[4 * i + 2] = (uint8_t)(m_h[i] >> 8);
        digest[4 * i + 3] = (uint8_t)(m_h[i]);
    }
    Reset();
}

void Sha256::Hash(const void *data, size_t len, uint8_t digest[DIGEST_SIZE]) {
    Sha256 s;
    s.Update(data, len);
    s.Final(digest);
}

} // namespace se
