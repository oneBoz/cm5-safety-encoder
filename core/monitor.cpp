// core/monitor.cpp
#include "core/monitor.h"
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
      m_tolUrad(cfg::RadToUrad(p.cross.tolRad)), m_extSource(p.extBootSource), m_crossEl(p.cross) {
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

ExtSourceChange Monitor::SetExtSource(uint8_t source) {
    ExtSourceChange c{TolResult::Applied, m_extSource, m_extGen};
    if (source > cfg::EXT_SOURCE_SIM) {
        c.result = TolResult::OutOfBounds;
        return c;
    }
    if (!m_limit.Tripped()) {
        c.result = TolResult::Running;   // switching only while the relay is off
        return c;
    }
    if (source != m_extSource) {
        m_extSource = source;
        m_extGen++;
    }
    c.source = m_extSource;
    c.generation = m_extGen;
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
    s.extSim = m_extSource == cfg::EXT_SOURCE_SIM;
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
    // A state published for another source generation (before a switch, or
    // the old connection after it) never counts: disconnected (design D4).
    ExtInput ext = in.ext;
    if (ext.gen != m_extGen) {
        ext.connected = false;
        ext.hasSample = false;
    }
    m_extIn = ext;

    m_sup.CycleStart(in.nowUs, in.heartbeat);
    const bool zone = m_p.zoneEnabled;
    m_encStatus = m_enc.Update(in.ssi);
    m_extStatus = m_ext.Update(ext, in.nowUs);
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

} // namespace se
