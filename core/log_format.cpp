// core/log_format.cpp
#include "core/log_format.h"
#include "core/text.h"

namespace se {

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

size_t FormatStatus(const StatusSnapshot &s, uint64_t nowUs, char *buf, size_t cap, bool elManual,
                    bool extSwitchable) {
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
        if (elManual) t.Str(" el_src=manual");
    }
    if (extSwitchable) t.Str(s.extSim ? " ext_src=sim" : " ext_src=real");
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

size_t FormatTestBuildLine(int32_t startMdeg, int32_t slewMdegPerMs, char *buf, size_t cap) {
    TextBuf t(buf, cap);
    t.Str("TEST BUILD: elevation is manual (start ").Fixed(startMdeg / 1000.0, 3)
        .Str(" deg, slew ").Fixed(slewMdegPerMs, 3, false).Str(" deg/s)");   // mdeg/ms == deg/s
    return t.Len();
}

size_t FormatTestEl(uint64_t timeUs, TolResult r, int32_t requestedMdeg, int32_t targetMdeg,
                    uint32_t generation, const uint8_t ip[4], char *buf, size_t cap) {
    TextBuf t(buf, cap);
    auto from = [&t, ip]() {
        t.Str(" from ").U32(ip[0]).Ch('.').U32(ip[1]).Ch('.').U32(ip[2]).Ch('.').U32(ip[3]);
    };
    t.Timestamp(timeUs).Str(" TESTEL ");
    if (r == TolResult::Applied) {
        t.Str("target=").Fixed(targetMdeg / 1000.0, 3).Str(" gen=").U32(generation);
        from();
    } else {
        t.Str("request ").Fixed(requestedMdeg / 1000.0, 3);
        from();
        t.Str(" not applied: ").Str(TolResultName(r)).Str(" (target ").Fixed(targetMdeg / 1000.0, 3).Ch(')');
    }
    return t.Len();
}

static const char *SourceName(uint8_t source) { return source == cfg::EXT_SOURCE_SIM ? "sim" : "real"; }

size_t FormatExtSwitchBootLine(uint8_t bootSource, char *buf, size_t cap) {
    TextBuf t(buf, cap);
    t.Str("BENCH BUILD: external encoder switchable (boot source ").Str(SourceName(bootSource)).Ch(')');
    return t.Len();
}

size_t FormatExtSource(uint64_t timeUs, TolResult r, uint8_t source, uint32_t generation,
                       const uint8_t ip[4], char *buf, size_t cap) {
    TextBuf t(buf, cap);
    t.Timestamp(timeUs).Str(" EXTSRC ");
    if (r == TolResult::Applied) t.Str("source=").Str(SourceName(source)).Str(" gen=").U32(generation);
    else t.Str("refused: ").Str(TolResultName(r)).Str(" source=").Str(SourceName(source));
    t.Str(" from ").U32(ip[0]).Ch('.').U32(ip[1]).Ch('.').U32(ip[2]).Ch('.').U32(ip[3]);
    return t.Len();
}

} // namespace se
