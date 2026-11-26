// core/hmac_sha256.h - HMAC-SHA256 (RFC 2104 / FIPS 198-1) on core/sha256.
// Authenticates tolerance set requests and replies (design D3).
#ifndef SE_HMAC_SHA256_H
#define SE_HMAC_SHA256_H

#include <stddef.h>
#include <stdint.h>

namespace se {

constexpr size_t HMAC_SHA256_SIZE = 32;

// tag = HMAC-SHA256(key, msg). Keys longer than 64 bytes are hashed first.
void HmacSha256(const uint8_t *key, size_t keyLen, const void *msg, size_t msgLen,
                uint8_t tag[HMAC_SHA256_SIZE]);

// Compares two byte strings in time independent of where they differ.
bool ConstantTimeEqual(const uint8_t *a, const uint8_t *b, size_t len);

} // namespace se

#endif
