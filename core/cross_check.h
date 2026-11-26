// core/cross_check.h - SSI single-turn angle vs. mapped external yaw.
// Spec: position-cross-check.
#ifndef SE_CROSS_CHECK_H
#define SE_CROSS_CHECK_H

#include <stdint.h>
#include "core/config.h"

namespace se {

constexpr double PI = 3.14159265358979323846;
constexpr double TWO_PI = 2.0 * PI;

// theta_ssi = singleturn * 2*pi / 4096
double SsiAngle(uint32_t position);

// Shortest angular distance between a and b, modulo 2*pi, in [0, pi].
// Non-finite input yields pi (maximum distance, fails safe).
double AngularDistance(double a, double b);

struct CrossCheckParams {
    double   tolRad = cfg::CROSS_TOL_RAD;
    uint32_t persistUs = cfg::CROSS_PERSIST_US;
};

struct CrossCheckResult {
    bool   evaluated;      // both channels valid this cycle
    double distance;       // rad, valid if evaluated
    bool   exceeded;       // distance > tolerance this cycle
    bool   discrepancy;    // exceeded continuously for > persistUs
};

class CrossCheck {
public:
    explicit CrossCheck(const CrossCheckParams &p = CrossCheckParams()) : m_p(p) {}
    void Reset() { m_running = false; }

    // ssiPosition is the trusted SSI position; thetaExt the mapped yaw.
    // While either channel is invalid the check is suspended and its
    // persistence timer restarts from zero once both are valid again.
    CrossCheckResult Update(bool ssiValid, uint32_t ssiPosition, bool extValid,
                            double thetaExt, uint64_t nowUs);

    // Instantaneous agreement check (used for acknowledgement gating).
    bool WithinTolerance(uint32_t ssiPosition, double thetaExt) const;

    // Active tolerance (rad). Changing it does not reset the persistence
    // timer: the next Update simply compares against the new value.
    // Bounds and the apply rule are enforced by Monitor::SetTolerance.
    void SetTolerance(double tolRad) { m_p.tolRad = tolRad; }
    double Tolerance() const { return m_p.tolRad; }

private:
    CrossCheckParams m_p;
    bool     m_running = false;
    uint64_t m_firstExceedUs = 0;
};

} // namespace se

#endif
