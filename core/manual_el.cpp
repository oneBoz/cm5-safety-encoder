// core/manual_el.cpp
#include "core/manual_el.h"

namespace se {

ManualElSource::ManualElSource(int32_t startMdeg, int32_t slewMdeg, int32_t minMdeg,
                               int32_t maxMdeg, int64_t zeroRaw, int64_t ratio)
    : m_target(startMdeg), m_out(startMdeg), m_slew(slewMdeg), m_min(minMdeg), m_max(maxMdeg),
      m_zero(zeroRaw), m_ratio(ratio) {}

bool ManualElSource::SetTarget(int32_t mdeg) {
    if (mdeg < m_min || mdeg > m_max) return false;
    m_target = mdeg;
    return true;
}

void ManualElSource::Step() {
    int32_t d = m_target - m_out;
    if (d > m_slew) d = m_slew;
    if (d < -m_slew) d = -m_slew;
    m_out += d;
}

void ManualElSource::Frame(SsiRawFrame *out) const {
    // Inverse of AxisMdeg, rounded to the nearest count.
    int64_t num = (int64_t)m_out * 4096 * m_ratio;
    int64_t counts = num >= 0 ? (num + 180000) / 360000 : -((-num + 180000) / 360000);
    uint32_t raw = (uint32_t)(m_zero + counts) & cfg::SSI_POS_MAX;
    out->bits = raw << 1;   // status bit S = 0
    out->nbits = cfg::SSI_FRAME_BITS;
    out->idleHigh = true;
    out->monoflopLow = true;
    out->durationUs = 0;
}

} // namespace se
