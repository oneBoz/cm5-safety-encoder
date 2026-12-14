// core/manual_el.h - manual elevation for the bench test build (EL_SOURCE=manual).
// Spec: manual-elevation-test-source. Produces the frames an elevation encoder
// would send for a target angle, moving toward it at a fixed slew rate.
#ifndef SE_MANUAL_EL_H
#define SE_MANUAL_EL_H

#include <stdint.h>
#include "core/config.h"
#include "core/hal.h"

namespace se {

class ManualElSource {
public:
    explicit ManualElSource(int32_t startMdeg = cfg::EL_MANUAL_START_MDEG,
                            int32_t slewMdeg = cfg::EL_MANUAL_SLEW_MDEG_PER_MS,
                            int32_t minMdeg = cfg::EL_TRAVEL_MIN_MDEG,
                            int32_t maxMdeg = cfg::EL_TRAVEL_MAX_MDEG,
                            int64_t zeroRaw = cfg::EL_ZERO_RAW, int64_t ratio = cfg::EL_RATIO);

    // Returns false and keeps the target if mdeg is outside the travel.
    bool SetTarget(int32_t mdeg);
    // One 1 ms cycle: move toward the target by at most the slew, stop on it.
    void Step();
    // A valid 25-clock frame (status bit 0) for the current output.
    void Frame(SsiRawFrame *out) const;

    int32_t Target() const { return m_target; }
    int32_t Output() const { return m_out; }

private:
    int32_t m_target, m_out, m_slew, m_min, m_max;
    int64_t m_zero, m_ratio;
};

} // namespace se

#endif
