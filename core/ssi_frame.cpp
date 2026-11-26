// core/ssi_frame.cpp
#include "core/ssi_frame.h"
#include "core/config.h"

namespace se {

SsiFrameResult DecodeSsiFrame(const SsiRawFrame &raw) {
    SsiFrameResult r{};
    r.valid = false;
    r.reason = SsiInvalid::None;

    if (raw.nbits != cfg::SSI_FRAME_BITS) {
        r.reason = SsiInvalid::Truncated;
        return r;
    }
    uint32_t data = (raw.bits >> 1) & cfg::SSI_POS_MAX;
    r.position = data;
    r.multiturn = (uint16_t)(data >> cfg::SSI_ST_BITS);
    r.singleturn = (uint16_t)(data & (cfg::SSI_ST_COUNTS - 1));
    r.statusBit = (raw.bits & 1u) != 0;

    if (!raw.idleHigh) {
        r.reason = SsiInvalid::IdleLow;
    } else if (!raw.monoflopLow) {
        r.reason = SsiInvalid::NoMonoflop;
    } else if (r.statusBit) {
        r.reason = SsiInvalid::StatusBit;
    } else {
        r.valid = true;
    }
    return r;
}

} // namespace se
