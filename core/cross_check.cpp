// core/cross_check.cpp
#include "core/cross_check.h"

namespace se {

double SsiAngle(uint32_t position) {
    uint32_t st = position & (cfg::SSI_ST_COUNTS - 1);
    return (double)st * TWO_PI / (double)cfg::SSI_ST_COUNTS;
}

double AngularDistance(double a, double b) {
    double d = a - b;
    if (!__builtin_isfinite(d)) return PI;
    // Inputs are bounded (|theta| < ~4*pi), so a few steps suffice; the
    // bound keeps the loop finite whatever the input.
    for (int i = 0; i < 16 && d > PI; i++) d -= TWO_PI;
    for (int i = 0; i < 16 && d < -PI; i++) d += TWO_PI;
    if (d > PI || d < -PI) return PI;
    return d < 0 ? -d : d;
}

bool CrossCheck::WithinTolerance(uint32_t ssiPosition, double thetaExt) const {
    return !(AngularDistance(SsiAngle(ssiPosition), thetaExt) > m_p.tolRad);
}

CrossCheckResult CrossCheck::Update(bool ssiValid, uint32_t ssiPosition, bool extValid,
                                    double thetaExt, uint64_t nowUs) {
    CrossCheckResult r{};
    if (!ssiValid || !extValid) {
        m_running = false;
        return r;
    }
    r.evaluated = true;
    r.distance = AngularDistance(SsiAngle(ssiPosition), thetaExt);
    r.exceeded = !(r.distance <= m_p.tolRad);  // NaN counts as exceeded
    if (!r.exceeded) {
        m_running = false;  // one good cycle resets the timer
        return r;
    }
    if (!m_running) {
        m_running = true;
        m_firstExceedUs = nowUs;
    }
    r.discrepancy = nowUs - m_firstExceedUs > m_p.persistUs;
    return r;
}

} // namespace se
