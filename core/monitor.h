// core/monitor.h - the complete safety cycle as a pure function of its inputs
// (design D3). The same code runs in host tests and on core 1.
//
// Per cycle the firmware does:
//   out = monitor.Step(inputs);          // decide
//   relay.Write(out.relay);              // drive
//   monitor.CheckOutput(relay.ReadBack(), &out);   // readback, may trip
//   relay.Write(out.relay);              // (low again if it tripped)
//   publish out.snapshot, post out.events, kick watchdog if out.healthy
#ifndef SE_MONITOR_H
#define SE_MONITOR_H

#include <stddef.h>
#include <stdint.h>
#include "core/cross_check.h"
#include "core/encoder_monitor.h"
#include "core/ext_channel.h"
#include "core/hal.h"
#include "core/limit_monitor.h"
#include "core/supervisor.h"
#include "core/types.h"
#include "core/zone.h"

namespace se {

struct MonitorParams {
    LimitParams      limits;
    ExtChannelParams ext;
    CrossCheckParams cross;      // cross.tolRad is the start-up tolerance
    SupervisorParams supervisor;
    uint32_t         tolMinUrad = cfg::CROSS_TOL_MIN_URAD;  // runtime bounds, inclusive
    uint32_t         tolMaxUrad = cfg::CROSS_TOL_MAX_URAD;
    uint32_t         testPos = cfg::TEST_POS;          // bench notification threshold
    uint32_t         testPosHyst = cfg::TEST_POS_HYST;
    // Zone inhibit (openspec add-az-el-zone-inhibit). With zoneEnabled the
    // monitor also reads the elevation encoder, cross-checks it against the
    // external pitch, uses the azimuth window in degrees (limits.useAzMdeg is
    // set from zoneEnabled) and drives the inhibit output. zoneMap must then
    // point to a map whose hash checks out, or the board stays tripped.
    bool             zoneEnabled = cfg::ZONE_INHIBIT;
    const ZoneMap   *zoneMap = nullptr;
    int64_t          azZeroRaw = cfg::AZ_ZERO_RAW;
    int64_t          azRatio = cfg::AZ_RATIO;
    int64_t          elZeroRaw = cfg::EL_ZERO_RAW;
    int64_t          elRatio = cfg::EL_RATIO;
    int              pitchSign = cfg::PITCH_SIGN;
    double           pitchOffsetRad = cfg::PITCH_OFFSET_RAD;
};

// Outcome of Monitor::SetTolerance.
struct TolChange {
    TolResult result;
    uint32_t  oldUrad;       // active tolerance before the request
    uint32_t  activeUrad;    // active tolerance after the request
    uint32_t  generation;    // after the request
};

struct MonitorInputs {
    uint64_t    nowUs;       // cycle start time, 1 MHz monotonic
    SsiRawFrame ssi;         // this cycle's frame (azimuth)
    SsiRawFrame ssiEl;       // elevation frame (zone inhibit only)
    ExtInput    ext;         // latest external-channel mailbox contents
    bool        ackRequest;  // operator typed "ack" on the serial console
    uint32_t    heartbeat;   // core-0 heartbeat counter
};

enum class EventType : uint8_t {
    Trip,          // first (latched) trip
    AlsoFault,     // a further condition became present while tripped
    AckAccepted,
    AckRejected,
    AckIgnored,    // ack while running
    EncoderFault,  // encoder fault declared (3 invalid frames)
    ExtChange,     // external channel validity changed
    PosAbove,      // trusted position rose above testPos (notification only)
    PosBelow,      // and fell back to testPos - testPosHyst or lower
    ZoneEnter,     // the zone set the inhibit state      ("ZONE inhibit")
    ZoneClear,     // the zone cleared it (left the ring) ("ZONE clear")
};

struct MonitorEvent {
    EventType  type;
    uint64_t   timeUs;       // since the first monitoring cycle
    TripReason reason;       // trip / also / ack-block reason
    ExtInvalid extInvalid;   // external sub-reason at the time
    SsiInvalid ssiInvalid;   // last frame's invalid reason at the time
    bool       ssiTrusted;
    uint32_t   position;
    uint32_t   tolUrad;      // active cross-check tolerance at the time
    uint32_t   threshold;    // PosAbove: testPos; PosBelow: testPos - testPosHyst
    Subject    subject;      // axis or output the event is about (zone build)
    int32_t    azMdeg;       // ZoneEnter/ZoneClear: position and cell
    int32_t    elMdeg;
    uint16_t   cellC;
    uint16_t   cellR;
};

constexpr size_t MAX_EVENTS_PER_CYCLE = 12;

struct MonitorOutputs {
    bool           relay;       // true = energise (only while running)
    bool           inhibitHigh; // zone build: drive the inhibit output high (allowed)
    bool           healthy;     // cycle completed without supervision fault
    StatusSnapshot snapshot;
    MonitorEvent   events[MAX_EVENTS_PER_CYCLE];
    size_t         nEvents;
};

class Monitor {
public:
    explicit Monitor(const MonitorParams &p = MonitorParams());

    MonitorOutputs Step(const MonitorInputs &in);

    // Tolerance set request (spec position-cross-check, "Tolerance change
    // apply rule"). Called by the safety core between cycles, i.e. before the
    // Step that will use the value; "tripped" is the latched state now.
    //   out of [tolMinUrad, tolMaxUrad]      -> OutOfBounds, unchanged
    //   value <= active                      -> Applied (any state)
    //   value >  active and tripped          -> Applied
    //   value >  active and running          -> Running, unchanged
    // Never clears a trip. The generation counts value changes.
    TolChange SetTolerance(uint32_t valueUrad);
    uint32_t ActiveToleranceUrad() const { return m_tolUrad; }
    uint32_t ToleranceGeneration() const { return m_tolGen; }

    // Output readback for the cycle just stepped; trips on mismatch and then
    // sets out->relay = false and updates the snapshot and events.
    void CheckOutput(bool readback, MonitorOutputs *out);
    // Zone build: the same for both outputs. Each readback is compared with
    // what was commanded; a mismatch on either trips (output-mismatch) and
    // commands both outputs low (spec zone-inhibit, "Inhibit output readback").
    void CheckOutputs(bool relayReadback, bool inhibitReadback, MonitorOutputs *out);

    // Zone build: false if the map was missing or failed its hash check at
    // start-up; the board then never leaves the power-up trip.
    bool ZoneMapOk() const { return m_mapOk; }

    const EncoderMonitor &Encoder() const { return m_enc; }
    const Supervisor &Super() const { return m_sup; }
    bool Tripped() const { return m_limit.Tripped(); }

private:
    void AddEvent(MonitorOutputs *o, EventType t, TripReason r, Subject subj = Subject::None);
    Subject SubjectOf(TripReason r) const;
    void FillSnapshot(MonitorOutputs *o);

    MonitorParams  m_p;
    EncoderMonitor m_enc;
    ExtChannel     m_ext;
    CrossCheck     m_cross;
    LimitMonitor   m_limit;
    Supervisor     m_sup;

    // last cycle's view, for snapshot/events
    uint64_t       m_nowUs = 0;
    uint64_t       m_startUs = 0;     // time of the first cycle (uptime origin)
    uint32_t       m_cycle = 0;
    EncoderStatus  m_encStatus{};
    ExtStatus      m_extStatus{};
    CrossCheckResult m_crossResult{};
    ExtInput       m_extIn{};
    bool           m_first = true;
    uint32_t       m_tolUrad;         // active cross-check tolerance
    uint32_t       m_tolGen = 0;
    bool           m_prevExtValid = false;
    ExtInvalid     m_prevExtReason = ExtInvalid::None;
    bool           m_posAbove = false;  // last trusted position was above testPos
    // zone inhibit
    EncoderMonitor m_encEl;
    CrossCheck     m_crossEl;
    ZoneInhibit    m_zone;
    EncoderStatus  m_elStatus{};
    CrossCheckResult m_crossElResult{};
    ZoneStep       m_zoneStep{};
    int32_t        m_azMdeg = 0;
    int32_t        m_elMdeg = 0;
    bool           m_mapOk = false;
    bool           m_inhMismatch = false;   // last inhibit readback differed
    bool           m_azWithinTol = false;   // instantaneous cross-check agreement
    bool           m_elWithinTol = false;
    char           m_sha16[17] = {};
};

// Log line for an event, e.g.
//   "[   12.345678] TRIP over-limit pos=200001"
//   "[   12.345678] TRIP ext-fault (ext-timeout) pos=150000"
//   "[   12.345678] ack rejected: over-limit pos=200001"
//   "[   12.345678] POS above 2048 pos=2050"
//   "[   12.345678] POS back at or below 2032 pos=2000"
size_t FormatEvent(const MonitorEvent &e, char *buf, size_t cap);

// Boot line of the zone build (spec zone-inhibit, "Boot log"), e.g.
//   "ZONE map 540x90 @1.0deg sha=3f9c0a12b7d4e855"
// with " HASH MISMATCH: the board stays tripped" appended if the start-up
// check failed.
size_t FormatZoneMapLine(const ZoneMap *m, bool hashOk, char *buf, size_t cap);

// Periodic status line, e.g.
//   "[    5.000000] STATUS running pos=150000 yaw=+0.500000 pitch=+0.100000
//    ssi_bad=0 ext_rej=0 cyc_max=42us"
size_t FormatStatus(const StatusSnapshot &s, uint64_t nowUs, char *buf, size_t cap);

// Log line for a tolerance set request that passed authentication, e.g.
//   "[   12.345678] TOL 0.100000 -> 0.050000 rad (gen 1) from 192.168.2.44"
//   "[   12.345678] TOL request 0.200000 rad from 192.168.2.44 not applied: running (active 0.100000)"
size_t FormatTolChange(uint64_t timeUs, uint32_t requestedUrad, const TolChange &c,
                       const uint8_t ip[4], char *buf, size_t cap);

} // namespace se

#endif
