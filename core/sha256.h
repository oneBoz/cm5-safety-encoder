// core/sha256.h - SHA-256 (FIPS 180-4). No allocation, no library calls.
#ifndef SE_SHA256_H
#define SE_SHA256_H

#include <stddef.h>
#include <stdint.h>

namespace se {

class Sha256 {
public:
    static constexpr size_t DIGEST_SIZE = 32;

    Sha256() { Reset(); }
    void Reset();
    void Update(const void *data, size_t len);
    void Final(uint8_t digest[DIGEST_SIZE]);

    // One-shot convenience.
    static void Hash(const void *data, size_t len, uint8_t digest[DIGEST_SIZE]);

private:
    void Block(const uint8_t *p);

    uint32_t m_h[8];
    uint8_t  m_buf[64];
    size_t   m_bufLen;
    uint64_t m_totalLen;
};

} // namespace se

#endif
