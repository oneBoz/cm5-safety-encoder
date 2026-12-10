// core/monitor.cpp
#include "core/monitor.h"
#include "core/text.h"
#include <string.h>

namespace se {

namespace {
LimitParams LimitsFor(const MonitorParams &p) {
    LimitParams l = p.limits;
    l.useAzMdeg = p.zoneEnabled;     // the zone build's window is in azimuth degrees
    return l;
}
}  // namespace

Monitor::Monitor(const MonitorParams &p)
    : m_p(p), m_ext(p.ext), m_cross(p.cross), m_limit(LimitsFor(p)), m_sup(p.supervisor),
      m_tolUrad(cfg::RadToUrad(p.cross.tolRad)), m_crossEl(p.cross) {
    m_p.limits = LimitsFor(p);
    if (m_p.zoneEnabled) {
        m_mapOk = m_p.zoneMap != nullptr && ZoneMapHashOk(*m_p.zoneMap);
        if (m_p.zoneMap) ZoneMapSha16(*m_p.zoneMap, m_sha16);
    }
}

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
        m_crossEl.SetTolerance((double)valueUrad * 1e-6);
    }
    c.activeUrad = m_tolUrad;
    c.generation = m_tolGen;
    return c;
}

Subject Monitor::SubjectOf(TripReason r) const {
    if (!m_p.zoneEnabled) return Subject::None;
    switch (r) {
    case TripReason::EncoderFault:
        return m_encStatus.trusted ? Subject::El : Subject::Az;
    case TripReason::Discrepancy:
        if (m_crossResult.discrepancy) return Subject::Az;
        if (m_crossElResult.discrepancy) return Subject::El;
        return !m_azWithinTol || m_elWithinTol ? Subject::Az : Subject::El;   // ack gating
    case TripReason::OutputMismatch:
        return m_inhMismatch && !m_sup.OutputMismatch() ? Subject::Inhibit : Subject::None;
    default:
        return Subject::None;
    }
}

void Monitor::AddEvent(MonitorOutputs *o, EventType t, TripReason r, Subject subj) {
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
    e.subject = subj;
    if (subj == Subject::El) e.ssiInvalid = m_elStatus.frameReason;
    e.azMdeg = m_azMdeg;
    e.elMdeg = m_elMdeg;
    e.cellC = m_zoneStep.cell.c;
    e.cellR = m_zoneStep.cell.r;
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
    s.zoneEnabled = m_p.zoneEnabled;
    if (m_p.zoneEnabled) {
        s.elTrusted = m_elStatus.trusted;
        s.elPosition = m_elStatus.position;
        s.azMdeg = m_azMdeg;
        s.elMdeg = m_elMdeg;
        s.cellInside = m_zoneStep.cell.inside;
        s.cellC = m_zoneStep.cell.c;
        s.cellR = m_zoneStep.cell.r;
        s.inhibit = !o->inhibitHigh;
        s.zoneCause = (uint8_t)m_zoneStep.cause;
        memcpy(s.mapSha16, m_sha16, sizeof s.mapSha16);
    }
    // worstCycleUs is measured and filled in by the firmware
}

MonitorOutputs Monitor::Step(const MonitorInputs &in) {
    MonitorOutputs o{};
    if (m_first) m_startUs = in.nowUs;
    m_nowUs = in.nowUs;
    m_cycle++;
    m_extIn = in.ext;

    m_sup.CycleStart(in.nowUs, in.heartbeat);
    const bool zone = m_p.zoneEnabled;
    m_encStatus = m_enc.Update(in.ssi);
    m_extStatus = m_ext.Update(in.ext, in.nowUs);
    m_crossResult = m_cross.Update(m_encStatus.trusted, m_encStatus.position, m_extStatus.valid,
                                   m_extStatus.thetaExt, in.nowUs);
    double thetaPitch = 0.0;
    if (zone) {
        m_elStatus = m_encEl.Update(in.ssiEl);
        thetaPitch = MapYaw(m_extStatus.pitch, m_p.pitchSign, m_p.pitchOffsetRad);
        m_crossElResult = m_crossEl.Update(m_elStatus.trusted, m_elStatus.position,
                                           m_extStatus.valid, thetaPitch, in.nowUs);
        m_azMdeg = AxisMdeg(m_encStatus.position, m_p.azZeroRaw, m_p.azRatio);
        m_elMdeg = AxisMdeg(m_elStatus.position, m_p.elZeroRaw, m_p.elRatio);
    }

    Conditions c;
    c.overrun = m_sup.OverrunThisCycle();
    c.netStale = m_sup.NetStale();
    c.outputMismatch = m_sup.OutputMismatch() || m_inhMismatch;  // previous readback
    c.ssiTrusted = m_encStatus.trusted && (!zone || m_elStatus.trusted);
    c.ssiPosition = m_encStatus.position;
    c.azMdeg = m_azMdeg;
    c.configBad = zone && !m_mapOk;
    c.extValid = m_extStatus.valid;
    c.discrepancy = m_crossResult.discrepancy || (zone && m_crossElResult.discrepancy);
    m_azWithinTol = m_encStatus.trusted && m_extStatus.valid &&
                    m_cross.WithinTolerance(m_encStatus.position, m_extStatus.thetaExt);
    m_elWithinTol = !zone || (m_elStatus.trusted && m_extStatus.valid &&
                              m_crossEl.WithinTolerance(m_elStatus.position, thetaPitch));
    c.crossWithinTol = m_azWithinTol && m_elWithinTol;

    bool wasTripped = m_limit.Tripped();
    LimitResult r = m_limit.Update(c, in.ackRequest);

    if (m_first) {
        AddEvent(&o, EventType::Trip, TripReason::PowerUp);
        m_first = false;
    }
    if (m_encStatus.newFault)
        AddEvent(&o, EventType::EncoderFault, TripReason::EncoderFault,
                 zone ? Subject::Az : Subject::None);
    if (zone && m_elStatus.newFault)
        AddEvent(&o, EventType::EncoderFault, TripReason::EncoderFault, Subject::El);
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
    if (r.ackRejected)
        AddEvent(&o, EventType::AckRejected, r.ackBlockedBy, SubjectOf(r.ackBlockedBy));
    if (r.ackIgnored) AddEvent(&o, EventType::AckIgnored, TripReason::None);
    if (r.newTrip) AddEvent(&o, EventType::Trip, r.reason, SubjectOf(r.reason));
    // Later reasons are only logged: conditions that became present while
    // tripped (excluding the one that caused the trip in this cycle).
    if (wasTripped || r.newTrip) {
        uint32_t also = r.newlyActiveMask;
        if (r.newTrip) also &= ~ReasonBit(r.reason);
        for (unsigned b = 1; b <= (unsigned)TripReason::NetStale; b++) {
            if (also & (1u << b))
                AddEvent(&o, EventType::AlsoFault, (TripReason)b, SubjectOf((TripReason)b));
        }
    }

    // Zone inhibit: live, after the trip decision of this cycle.
    if (zone) {
        // A position counts as known only if it is trusted AND this cycle's
        // frame is valid: one bad frame already inhibits (spec "Position
        // unknown"), while the relay trips only once the fault is declared.
        m_zoneStep = m_zone.Step(m_mapOk ? m_p.zoneMap : nullptr, !m_limit.Tripped(),
                                 m_encStatus.trusted && m_encStatus.frameValid,
                                 m_elStatus.trusted && m_elStatus.frameValid, m_azMdeg, m_elMdeg);
        if (m_zoneStep.entered) AddEvent(&o, EventType::ZoneEnter, TripReason::None);
        if (m_zoneStep.cleared) AddEvent(&o, EventType::ZoneClear, TripReason::None);
        o.inhibitHigh = m_zoneStep.pinHigh;
    }

    o.relay = !m_limit.Tripped();
    o.healthy = !c.overrun && !c.netStale && !c.outputMismatch;
    FillSnapshot(&o);
    return o;
}

void Monitor::CheckOutputs(bool relayReadback, bool inhibitReadback, MonitorOutputs *out) {
    bool relayBad = m_sup.CheckOutput(out->relay, relayReadback) != TripReason::None;
    m_inhMismatch = out->inhibitHigh != inhibitReadback;
    if (!relayBad && !m_inhMismatch) return;
    out->healthy = false;
    Subject subj = SubjectOf(TripReason::OutputMismatch);
    if (m_limit.TripNow(TripReason::OutputMismatch)) {
        AddEvent(out, EventType::Trip, TripReason::OutputMismatch, subj);
    } else {
        AddEvent(out, EventType::AlsoFault, TripReason::OutputMismatch, subj);
    }
    out->relay = false;
    out->inhibitHigh = false;
    if (m_zoneStep.cause == ZoneCause::None) m_zoneStep.cause = ZoneCause::Tripped;
    m_zoneStep.pinHigh = false;
    FillSnapshot(out);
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
    case EventType::ZoneEnter:
    case EventType::ZoneClear:
        t.Str(e.type == EventType::ZoneEnter ? "ZONE inhibit az=" : "ZONE clear az=")
            .Fixed(e.azMdeg / 1000.0, 1).Str(" el=").Fixed(e.elMdeg / 1000.0, 1)
            .Str(" cell=").U32(e.cellC).Ch(',').U32(e.cellR);
        return t.Len();
    }
    if (e.type != EventType::ExtChange && e.type != EventType::AckIgnored) {
        if (e.reason == TripReason::ExtFault && e.extInvalid != ExtInvalid::None) {
            t.Str(" (").Str(ExtInvalidName(e.extInvalid)).Ch(')');
        }
        if (e.reason == TripReason::EncoderFault && e.ssiInvalid != SsiInvalid::None &&
            e.type != EventType::EncoderFault) {
            t.Str(" (").Str(SsiInvalidName(e.ssiInvalid)).Ch(')');
        }
        if (e.subject != Subject::None) t.Str(" on ").Str(SubjectName(e.subject));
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
    if (s.zoneEnabled) {
        t.Str(" az=");
        if (s.ssiTrusted) t.Fixed(s.azMdeg / 1000.0, 1); else t.Str("untrusted");
        t.Str(" el=");
        if (s.elTrusted) t.Fixed(s.elMdeg / 1000.0, 1); else t.Str("untrusted");
        t.Str(" cell=");
        if (s.cellInside) t.U32(s.cellC).Ch(',').U32(s.cellR); else t.Str("none");
        t.Str(" inhibit=").U32(s.inhibit ? 1 : 0).Str(" cause=")
            .Str(ZoneCauseName((ZoneCause)s.zoneCause)).Str(" map=").Str(s.mapSha16);
    }
    return t.Len();
}

size_t FormatZoneMapLine(const ZoneMap *m, bool hashOk, char *buf, size_t cap) {
    TextBuf t(buf, cap);
    if (m == nullptr) return t.Str("ZONE map missing: the board stays tripped").Len();
    char sha[17];
    ZoneMapSha16(*m, sha);
    t.Str("ZONE map ").U32(m->cols).Ch('x').U32(m->rows).Str(" @")
        .Fixed(m->cellMdeg / 1000.0, 1, false).Str("deg sha=").Str(sha);
    if (!hashOk) t.Str(" HASH MISMATCH: the board stays tripped");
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
