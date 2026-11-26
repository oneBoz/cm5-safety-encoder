// firmware/boot_id.h - the per-start boot id (add-runtime-cross-tolerance D5).
//
// SHA-256 over hardware random words (RNG200, read with bounded waits so a
// silent RNG cannot hang start-up) and generic-counter samples taken around
// start-up steps whose duration varies from boot to boot. The first 4 bytes
// of the digest are the boot id; 0 is replaced by 1.
#ifndef SE_BOOT_ID_H
#define SE_BOOT_ID_H

#include <stdint.h>
#include "core/sha256.h"

namespace se {

class BootIdCollector {
public:
    // Adds the current CNTPCT_EL0 value.
    void AddCounterSample();
    // Adds up to 'words' RNG200 words; returns how many were read before the
    // timeout (0 if the RNG never produced data).
    unsigned AddHwRandom(unsigned words, unsigned timeoutUs);
    uint32_t Finish();
    unsigned Samples() const { return m_samples; }

private:
    Sha256   m_hash;
    unsigned m_samples = 0;
};

} // namespace se

#endif
