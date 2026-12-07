// core/monitor.cpp
#include "core/monitor.h"
#include "core/text.h"

namespace se {

Monitor::Monitor(const MonitorParams &p)
    : m_p(p), m_ext(p.ext), m_cross(p.cross), m_limit(p.limits), m_sup(p.supervisor),
      m_tolUrad(cfg::RadToUrad(p.cross.tolRad)) {}

TolChange Monitor::SetTolerance(uint32_t valueUrad) {
    TolChange c{TolResult::Applied, m_tolUrad, m_tolUrad, m_tolGen};
    if (valueUrad < m_p.tolMinUrad || valueUrad > m_p.tolMaxUrad) {
        c.result = TolResult::OutOfBounds;
        return c;
    }
    if (valueUrad > m_tolUrad && !m_limit.Tripped()) {
        c.result = TolResult::Running;   // loosening only while the relay is off
        return c;
    }
    if (valueUrad != m_tolUrad) {
        m_tolUrad = valueUrad;
        m_tolGen++;
        m_cross.SetTolerance((double)valueUrad * 1e-6);
    }
    c.activeUrad = m_tolUrad;
    c.generation = m_tolGen;
    return c;
}

void Monitor::AddEvent(MonitorOutputs *o, EventType t, TripReason r) {
    if (o->nEvents >= MAX_EVENTS_PER_CYCLE) return;
    MonitorEvent &e = o->events[o->nEvents++];
    e.type = t;
    e.timeUs = m_nowUs - m_startUs;
    e.reason = r;
    e.extInvalid = m_extStatus.reason;
    e.ssiInvalid = m_encStatus.frameReason;
    e.ssiTrusted = m_encStatus.trusted;
    e.position = m_encStatus.position;
    e.tolUrad = m_tolUrad;
    e.threshold = t == EventType::PosBelow ? m_p.testPos - m_p.testPosHyst : m_p.testPos;
}

void Monitor::FillSnapshot(MonitorOutputs *o) {
    StatusSnapshot &s = o->snapshot;
    s.cycle = m_cycle;
    s.uptimeMs = (uint32_t)((m_nowUs - m_startUs) / 1000);
    s.tripped = m_limit.Tripped();
    s.reason = m_limit.Reason();
    s.ssiTrusted = m_encStatus.trusted;
    s.ssiPosition = m_encStatus.position;
    s.extValid = m_extStatus.valid;
    s.extInvalid = m_extStatus.reason;
    s.yaw = m_extStatus.yaw;
    s.pitch = m_extStatus.pitch;
    s.crossDistance = m_crossResult.evaluated ? m_crossResult.distance : 0.0;
    s.ssiInvalidFrames = m_enc.Counters().invalidFrames;
    s.extRejected = m_extIn.rejected;
    s.overrunGapUs = m_sup.MaxGapUs();
    s.crossEvaluated = m_crossResult.evaluated;
    s.activeTolUrad = m_tolUrad;
    s.tolGeneration = m_tolGen;
    // worstCycleUs is measured and filled in by the firmware
}

MonitorOutputs Monitor::Step(const MonitorInputs &in) {
    MonitorOutputs o{};
    if (m_first) m_startUs = in.nowUs;
    m_nowUs = in.nowUs;
    m_cycle++;
    m_extIn = in.ext;

    m_sup.CycleStart(in.nowUs, in.heartbeat);
    m_encStatus = m_enc.Update(in.ssi);
    m_extStatus = m_ext.Update(in.ext, in.nowUs);
    m_crossResult = m_cross.Update(m_encStatus.trusted, m_encStatus.position, m_extStatus.valid,
                                   m_extStatus.thetaExt, in.nowUs);

    Conditions c;
    c.overrun = m_sup.OverrunThisCycle();
    c.netStale = m_sup.NetStale();
    c.outputMismatch = m_sup.OutputMismatch();  // from the previous readback
    c.ssiTrusted = m_encStatus.trusted;
    c.ssiPosition = m_encStatus.position;
    c.extValid = m_extStatus.valid;
    c.discrepancy = m_crossResult.discrepancy;
    c.crossWithinTol = m_encStatus.trusted && m_extStatus.valid &&
                       m_cross.WithinTolerance(m_encStatus.position, m_extStatus.thetaExt);

    bool wasTripped = m_limit.Tripped();
    LimitResult r = m_limit.Update(c, in.ackRequest);

    if (m_first) {
        AddEvent(&o, EventType::Trip, TripReason::PowerUp);
        m_first = false;
    }
    if (m_encStatus.newFault) AddEvent(&o, EventType::EncoderFault, TripReason::EncoderFault);
    if (m_extStatus.valid != m_prevExtValid || m_extStatus.reason != m_prevExtReason) {
        AddEvent(&o, EventType::ExtChange, TripReason::None);
        m_prevExtValid = m_extStatus.valid;
        m_prevExtReason = m_extStatus.reason;
    }
    // Bench test position: notification only, independent of the trip state.
    // Untrusted frames leave the state as it is (the position is held).
    if (m_encStatus.trusted) {
        uint32_t p = m_encStatus.position;
        if (!m_posAbove && p > m_p.testPos) {
            m_posAbove = true;
            AddEvent(&o, EventType::PosAbove, TripReason::None);
        } else if (m_posAbove && p <= m_p.testPos - m_p.testPosHyst) {
            m_posAbove = false;
            AddEvent(&o, EventType::PosBelow, TripReason::None);
        }
    }
    if (r.ackAccepted) AddEvent(&o, EventType::AckAccepted, TripReason::None);
    if (r.ackRejected) AddEvent(&o, EventType::AckRejected, r.ackBlockedBy);
    if (r.ackIgnored) AddEvent(&o, EventType::AckIgnored, TripReason::None);
    if (r.newTrip) AddEvent(&o, EventType::Trip, r.reason);
    // Later reasons are only logged: conditions that became present while
    // tripped (excluding the one that caused the trip in this cycle).
    if (wasTripped || r.newTrip) {
        uint32_t also = r.newlyActiveMask;
        if (r.newTrip) also &= ~ReasonBit(r.reason);
        for (unsigned b = 1; b <= (unsigned)TripReason::NetStale; b++) {
            if (also & (1u << b)) AddEvent(&o, EventType::AlsoFault, (TripReason)b);
        }
    }

    o.relay = !m_limit.Tripped();
    o.healthy = !c.overrun && !c.netStale && !c.outputMismatch;
    FillSnapshot(&o);
    return o;
}

void Monitor::CheckOutput(bool readback, MonitorOutputs *out) {
    if (m_sup.CheckOutput(out->relay, readback) == TripReason::None) return;
    out->healthy = false;
    if (m_limit.TripNow(TripReason::OutputMismatch)) {
        AddEvent(out, EventType::Trip, TripReason::OutputMismatch);
    } else {
        AddEvent(out, EventType::AlsoFault, TripReason::OutputMismatch);
    }
    out->relay = false;
    FillSnapshot(out);
}

// ------------------------------------------------------------ formatting

namespace {
void Position(TextBuf &t, bool trusted, uint32_t pos) {
    t.Str(" pos=");
    if (trusted) t.U32(pos);
    else t.Str("untrusted");
}
} // namespace

size_t FormatEvent(const MonitorEvent &e, char *buf, size_t cap) {
    TextBuf t(buf, cap);
    t.Timestamp(e.timeUs).Ch(' ');
    switch (e.type) {
    case EventType::Trip:
        t.Str("TRIP ").Str(TripReasonName(e.reason));
        break;
    case EventType::AlsoFault:
        t.Str("also ").Str(TripReasonName(e.reason)).Str(" (latched reason unchanged)");
        break;
    case EventType::AckAccepted:
        t.Str("ACK accepted: running tol=").Fixed((double)e.tolUrad * 1e-6, 6, false);
        break;
    case EventType::AckRejected:
        t.Str("ack rejected: ").Str(TripReasonName(e.reason));
        break;
    case EventType::AckIgnored:
        t.Str("ack ignored: not tripped");
        break;
    case EventType::EncoderFault:
        t.Str("encoder fault declared (").Str(SsiInvalidName(e.ssiInvalid)).Ch(')');
        break;
    case EventType::ExtChange:
        if (e.extInvalid == ExtInvalid::None) t.Str("external channel valid");
        else t.Str("external channel invalid: ").Str(ExtInvalidName(e.extInvalid));
        break;
    case EventType::PosAbove:
        t.Str("POS above ").U32(e.threshold);
        break;
    case EventType::PosBelow:
        t.Str("POS back at or below ").U32(e.threshold);
        break;
    }
    if (e.type != EventType::ExtChange && e.type != EventType::AckIgnored) {
        if (e.reason == TripReason::ExtFault && e.extInvalid != ExtInvalid::None) {
            t.Str(" (").Str(ExtInvalidName(e.extInvalid)).Ch(')');
        }
        if (e.reason == TripReason::EncoderFault && e.ssiInvalid != SsiInvalid::None &&
            e.type != EventType::EncoderFault) {
            t.Str(" (").Str(SsiInvalidName(e.ssiInvalid)).Ch(')');
        }
        Position(t, e.ssiTrusted, e.position);
    }
    return t.Len();
}

size_t FormatStatus(const StatusSnapshot &s, uint64_t nowUs, char *buf, size_t cap) {
    TextBuf t(buf, cap);
    t.Timestamp(nowUs).Str(" STATUS ");
    if (s.tripped) t.Str("tripped: ").Str(TripReasonName(s.reason));
    else t.Str("running");
    Position(t, s.ssiTrusted, s.ssiPosition);
    if (s.extValid) {
        t.Str(" yaw=").Fixed(s.yaw, 6).Str(" pitch=").Fixed(s.pitch, 6);
    } else {
        t.Str(" ext=").Str(ExtInvalidName(s.extInvalid));
    }
    t.Str(" ssi_bad=").U32(s.ssiInvalidFrames).Str(" ext_rej=").U32(s.extRejected);
    t.Str(" cyc_max=").U32(s.worstCycleUs).Str("us gap_max=").U32(s.overrunGapUs).Str("us");
    t.Str(" tol=").Fixed((double)s.activeTolUrad * 1e-6, 6, false);
    return t.Len();
}

size_t FormatTolChange(uint64_t timeUs, uint32_t requestedUrad, const TolChange &c,
                       const uint8_t ip[4], char *buf, size_t cap) {
    TextBuf t(buf, cap);
    t.Timestamp(timeUs).Str(" TOL ");
    auto rad = [&t](uint32_t urad) { t.Fixed((double)urad * 1e-6, 6, false); };
    auto from = [&t, ip]() {
        t.Str(" from ").U32(ip[0]).Ch('.').U32(ip[1]).Ch('.').U32(ip[2]).Ch('.').U32(ip[3]);
    };
    if (c.result == TolResult::Applied) {
        rad(c.oldUrad);
        if (c.activeUrad != c.oldUrad) {
            t.Str(" -> ");
            rad(c.activeUrad);
            t.Str(" rad");
        } else {
            t.Str(" rad unchanged");
        }
        t.Str(" (gen ").U32(c.generation).Ch(')');
        from();
    } else {
        t.Str("request ");
        rad(requestedUrad);
        t.Str(" rad");
        from();
        t.Str(" not applied: ").Str(TolResultName(c.result)).Str(" (active ");
        rad(c.activeUrad);
        t.Ch(')');
    }
    return t.Len();
}

} // namespace se
