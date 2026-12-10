// core/limit_monitor.h - travel window, latched trip state machine and
// acknowledgement gating. Spec: position-limit-monitoring.
#ifndef SE_LIMIT_MONITOR_H
#define SE_LIMIT_MONITOR_H

#include <stdint.h>
#include "core/config.h"
#include "core/types.h"

namespace se {

struct LimitParams {
    int64_t limitMin = cfg::LIMIT_MIN;
    int64_t limitMax = cfg::LIMIT_MAX;
    // Zone inhibit build: the window is in azimuth millidegrees instead
    // (spec zone-inhibit, "Azimuth hard window").
    bool    useAzMdeg = cfg::ZONE_INHIBIT;
    int32_t azLimitMinMdeg = cfg::AZ_LIMIT_MIN_MDEG;
    int32_t azLimitMaxMdeg = cfg::AZ_LIMIT_MAX_MDEG;
};

enum class WindowResult : uint8_t { Inside, Under, Over };

// Inclusive window check.
WindowResult CheckWindow(uint32_t position, const LimitParams &p);

// The trip conditions present in one cycle.
struct Conditions {
    bool       overrun = false;          // supervision faults (safe-output)
    bool       outputMismatch = false;
    bool       netStale = false;
    bool       ssiTrusted = false;
    uint32_t   ssiPosition = 0;
    int32_t    azMdeg = 0;               // used instead when useAzMdeg
    bool       configBad = false;        // start-up self-check failed: never ack
    bool       extValid = false;
    bool       discrepancy = false;      // cross-check declared (persisted)
    bool       crossWithinTol = false;   // instantaneous agreement (for ack)
};

// Bit for each TripReason, for condition sets.
constexpr uint32_t ReasonBit(TripReason r) { return 1u << (unsigned)r; }

struct LimitResult {
    bool       tripped;
    TripReason reason;          // latched first reason, None while running
    bool       newTrip;         // tripped in this cycle
    bool       ackAccepted;
    bool       ackRejected;
    bool       ackIgnored;      // ack while already running
    TripReason ackBlockedBy;    // first blocking condition if rejected
    uint32_t   activeMask;      // all conditions present this cycle
    uint32_t   newlyActiveMask; // conditions that became present this cycle
};

class LimitMonitor {
public:
    explicit LimitMonitor(const LimitParams &p = LimitParams()) : m_p(p) { Reset(); }

    // Power-up state: tripped with reason power-up.
    void Reset();

    // One cycle: acknowledgement (if requested) is evaluated first, then the
    // trip conditions. A trip is latched with its first reason.
    LimitResult Update(const Conditions &c, bool ackRequest);

    // Trip from a condition detected after Update() in the same cycle
    // (output readback). Returns true if this caused a new trip.
    bool TripNow(TripReason r);

    bool Tripped() const { return m_tripped; }
    TripReason Reason() const { return m_reason; }

    // All present trip conditions as a bit mask, and the first one by
    // priority: supervision, encoder-fault, under/over-limit, ext-fault,
    // discrepancy.
    uint32_t ActiveMask(const Conditions &c) const;
    static TripReason FirstReason(uint32_t mask);
    // First condition that blocks an acknowledgement (None = may ack).
    TripReason AckBlocker(const Conditions &c) const;

private:
    LimitParams m_p;
    bool        m_tripped;
    TripReason  m_reason;
    uint32_t    m_prevMask;
};

} // namespace se

#endif
