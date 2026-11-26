// core/hmac_sha256.cpp
#include "core/hmac_sha256.h"
#include "core/sha256.h"

namespace se {

void HmacSha256(const uint8_t *key, size_t keyLen, const void *msg, size_t msgLen,
                uint8_t tag[HMAC_SHA256_SIZE]) {
    uint8_t k0[64] = {0};
    if (keyLen > sizeof k0) {
        Sha256::Hash(key, keyLen, k0);
    } else {
        for (size_t i = 0; i < keyLen; i++) k0[i] = key[i];
    }
    uint8_t pad[64];
    for (size_t i = 0; i < 64; i++) pad[i] = (uint8_t)(k0[i] ^ 0x36);
    uint8_t inner[Sha256::DIGEST_SIZE];
    Sha256 h;
    h.Update(pad, sizeof pad);
    h.Update(msg, msgLen);
    h.Final(inner);

    for (size_t i = 0; i < 64; i++) pad[i] = (uint8_t)(k0[i] ^ 0x5c);
    h.Reset();
    h.Update(pad, sizeof pad);
    h.Update(inner, sizeof inner);
    h.Final(tag);

    // do not leave key material on the stack
    volatile uint8_t *v = k0;
    for (size_t i = 0; i < sizeof k0; i++) v[i] = 0;
    v = pad;
    for (size_t i = 0; i < sizeof pad; i++) v[i] = 0;
}

bool ConstantTimeEqual(const uint8_t *a, const uint8_t *b, size_t len) {
    uint8_t diff = 0;
    for (size_t i = 0; i < len; i++) diff |= (uint8_t)(a[i] ^ b[i]);
    return diff == 0;
}

} // namespace se
