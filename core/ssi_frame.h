// core/ssi_frame.h - SSI frame decoding and per-frame checks.
// Spec: encoder-acquisition (frame acquisition, line-idle, monoflop, status bit).
#ifndef SE_SSI_FRAME_H
#define SE_SSI_FRAME_H

#include <stdint.h>
#include "core/hal.h"
#include "core/types.h"

namespace se {

struct SsiFrameResult {
    bool       valid;
    SsiInvalid reason;      // None if valid
    uint32_t   position;    // 24-bit: multiturn * 4096 + singleturn
    uint16_t   multiturn;
    uint16_t   singleturn;
    bool       statusBit;
};

// Decodes a raw frame and applies the per-frame checks in this order:
// truncated, idle-low, no-monoflop, status-bit. Plausibility (jump) is
// checked later by the EncoderMonitor, which knows the trusted position.
SsiFrameResult DecodeSsiFrame(const SsiRawFrame &raw);

} // namespace se

#endif
