// core/limit_monitor.cpp
#include "core/limit_monitor.h"

namespace se {

WindowResult CheckWindow(uint32_t position, const LimitParams &p) {
    int64_t pos = position;
    if (pos < p.limitMin) return WindowResult::Under;
    if (pos > p.limitMax) return WindowResult::Over;
    return WindowResult::Inside;
}

void LimitMonitor::Reset() {
    m_tripped = true;
    m_reason = TripReason::PowerUp;
    m_prevMask = 0;
}

uint32_t LimitMonitor::ActiveMask(const Conditions &c) const {
    uint32_t m = 0;
    if (c.overrun) m |= ReasonBit(TripReason::Overrun);
    if (c.outputMismatch) m |= ReasonBit(TripReason::OutputMismatch);
    if (c.netStale) m |= ReasonBit(TripReason::NetStale);
    if (!c.ssiTrusted) {
        m |= ReasonBit(TripReason::EncoderFault);
    } else {
        WindowResult w = m_p.useAzMdeg
            ? (c.azMdeg < m_p.azLimitMinMdeg ? WindowResult::Under
               : c.azMdeg > m_p.azLimitMaxMdeg ? WindowResult::Over : WindowResult::Inside)
            : CheckWindow(c.ssiPosition, m_p);
        if (w == WindowResult::Under) m |= ReasonBit(TripReason::UnderLimit);
        if (w == WindowResult::Over) m |= ReasonBit(TripReason::OverLimit);
    }
    if (!c.extValid) m |= ReasonBit(TripReason::ExtFault);
    if (c.discrepancy) m |= ReasonBit(TripReason::Discrepancy);
    return m;
}

TripReason LimitMonitor::FirstReason(uint32_t mask) {
    static const TripReason kOrder[] = {
        TripReason::Overrun,      TripReason::OutputMismatch, TripReason::NetStale,
        TripReason::EncoderFault, TripReason::UnderLimit,     TripReason::OverLimit,
        TripReason::ExtFault,     TripReason::Discrepancy,
    };
    for (TripReason r : kOrder) {
        if (mask & ReasonBit(r)) return r;
    }
    return TripReason::None;
}

TripReason LimitMonitor::AckBlocker(const Conditions &c) const {
    if (c.configBad) return TripReason::PowerUp;   // stays in the power-up trip
    TripReason r = FirstReason(ActiveMask(c));
    if (r != TripReason::None) return r;
    // Both channels valid but not (yet) a persisted discrepancy: the
    // acknowledgement still needs them to agree right now.
    if (!c.crossWithinTol) return TripReason::Discrepancy;
    return TripReason::None;
}

LimitResult LimitMonitor::Update(const Conditions &c, bool ackRequest) {
    LimitResult r{};
    r.ackBlockedBy = TripReason::None;
    uint32_t mask = ActiveMask(c);

    if (ackRequest) {
        if (!m_tripped) {
            r.ackIgnored = true;
        } else {
            TripReason blocker = AckBlocker(c);
            if (blocker == TripReason::None) {
                m_tripped = false;
                m_reason = TripReason::None;
                r.ackAccepted = true;
            } else {
                r.ackRejected = true;
                r.ackBlockedBy = blocker;
            }
        }
    }

    if (!m_tripped && mask != 0) {
        m_tripped = true;
        m_reason = FirstReason(mask);
        r.newTrip = true;
    }

    r.activeMask = mask;
    r.newlyActiveMask = mask & ~m_prevMask;
    m_prevMask = mask;
    r.tripped = m_tripped;
    r.reason = m_reason;
    return r;
}

bool LimitMonitor::TripNow(TripReason reason) {
    m_prevMask |= ReasonBit(reason);
    if (m_tripped) return false;
    m_tripped = true;
    m_reason = reason;
    return true;
}

} // namespace se
