// add-az-el-zone-inhibit: Monitor::Step with the zone inhibit enabled, driven
// cycle by cycle like core 1 (tasks 3.2-3.5; spec zone-inhibit scenarios).
#include "test.h"
#include "fakes.h"
#include "core/log_format.h"
#include "core/monitor.h"
#include "core/sha256.h"
#include "core/text.h"
#include "firmware/zone_map.h"
#include <string>
#include <vector>

using se::TripReason;
using se::ZoneCause;

namespace {

// 10 x 5 map, 1 deg cells: azimuth 0..10 deg, elevation 0..5 deg. Inhibit:
// cell (4,2); exit ring: cells (3..5, 1..3).
struct TestMap {
    uint8_t enter[7] = {};
    uint8_t exit[7] = {};
    uint8_t sha[32] = {};
    se::ZoneMap m{0, 0, 1000, 10, 5, enter, exit, sha};
    static void Set(uint8_t *b, int c, int r) { int i = r * 10 + c; b[i >> 3] |= (uint8_t)(1u << (i & 7)); }
    TestMap() {
        Set(enter, 4, 2);
        for (int r = 1; r <= 3; r++)
            for (int c = 3; c <= 5; c++) Set(exit, c, r);
        Rehash();
    }
    // The canonical bytes, laid out independently of core/zone.cpp.
    void Rehash() {
        uint8_t buf[16 + 7 + 7] = {0, 0, 0, 0, 0, 0, 0, 0, 0xe8, 0x03, 0, 0, 10, 0, 5, 0};
        for (int i = 0; i < 7; i++) { buf[16 + i] = enter[i]; buf[23 + i] = exit[i]; }
        se::Sha256::Hash(buf, sizeof buf, sha);
    }
};

constexpr int64_t AZ_ZERO = 100000;   // raw count at azimuth 0
constexpr int64_t EL_ZERO = 1000;     // raw count at elevation 0

uint32_t AzRaw(double deg) { return (uint32_t)(AZ_ZERO + (int64_t)(deg * 4096.0 / 360.0 + 0.5)); }
uint32_t ElRaw(double deg) { return (uint32_t)(EL_ZERO + (int64_t)(deg * 4096.0 / 360.0 + 0.5)); }

struct ZRig {
    TestMap map;
    se::Monitor mon;
    setest::FakeRelay relay;
    setest::FakeRelay inhibit;      // the inhibit pin (high = allowed)
    uint64_t now = 1000000;
    uint32_t heartbeat = 0;
    uint32_t az = AzRaw(1.5), el = ElRaw(0.5);   // cell (1,0): allowed
    bool azConnected = true, elConnected = true;
    double pitchOffset = 0.0;       // fault injection: pitch disagrees with elevation
    se::ExtInput ext{};
    std::vector<std::string> log;
    std::vector<bool> inhibitHistory;
    se::MonitorOutputs last{};

    static se::MonitorParams Params(const se::ZoneMap *m) {
        se::MonitorParams p;
        p.zoneEnabled = true;
        p.zoneMap = m;
        p.azZeroRaw = AZ_ZERO;
        p.azRatio = 1;
        p.elZeroRaw = EL_ZERO;
        p.elRatio = 1;
        p.limits.azLimitMinMdeg = -5000;
        p.limits.azLimitMaxMdeg = 15000;
        p.pitchSign = 1;
        p.pitchOffsetRad = 0.0;
        return p;
    }
    explicit ZRig(bool corrupt = false) : mon(Params(corrupt ? Corrupt() : &map.m)) {}
    const se::ZoneMap *Corrupt() { map.enter[0] ^= 1; return &map.m; }

    void Cycle(bool ack = false) {
        now += 1000;
        heartbeat++;
        ext.connected = true;
        ext.hasSample = true;
        ext.rxTimeUs = now - 300;
        ext.yaw = se::SsiAngle(az);
        ext.pitch = se::SsiAngle(el) + pitchOffset;
        ext.accepted++;
        se::MonitorInputs in{};
        in.nowUs = now;
        in.ssi = azConnected ? setest::CleanFrame(az) : setest::UnpluggedFrame();
        in.ssiEl = elConnected ? setest::CleanFrame(el) : setest::UnpluggedFrame();
        in.ext = ext;
        in.ackRequest = ack;
        in.heartbeat = heartbeat;
        last = mon.Step(in);
        relay.Write(last.relay);
        inhibit.Write(last.inhibitHigh);
        mon.CheckOutputs(relay.ReadBack(), inhibit.ReadBack(), &last);
        relay.Write(last.relay);
        inhibit.Write(last.inhibitHigh);
        inhibitHistory.push_back(inhibit.level);
        char buf[160];
        for (size_t i = 0; i < last.nEvents; i++) {
            se::FormatEvent(last.events[i], buf, sizeof buf);
            log.emplace_back(buf);
        }
    }
    void Cycles(int n) { for (int i = 0; i < n; i++) Cycle(); }
    void Run() { Cycles(3); Cycle(true); }       // past power-up, acknowledged
    // Move in small steps (the encoder jump check allows 300 counts/ms).
    void MoveTo(double azDeg, double elDeg) {
        uint32_t ta = AzRaw(azDeg), te = ElRaw(elDeg);
        while (az != ta || el != te) {
            az = az < ta ? (ta - az > 100 ? az + 100 : ta) : (az - ta > 100 ? az - 100 : ta);
            el = el < te ? (te - el > 100 ? el + 100 : te) : (el - te > 100 ? el - 100 : te);
            Cycle();
        }
    }
    int Count(const std::string &a) const {
        int n = 0;
        for (const std::string &l : log) n += l.find(a) != std::string::npos;
        return n;
    }
    bool LogHas(const std::string &a, const std::string &b = "") const {
        for (const std::string &l : log)
            if (l.find(a) != std::string::npos && l.find(b) != std::string::npos) return true;
        return false;
    }
    ZoneCause Cause() const { return (ZoneCause)last.snapshot.zoneCause; }
};

}  // namespace

// ------------------------------------------------------------ 3.2 elevation encoder

TEST(zone_el_becomes_trusted) {
    ZRig r;
    r.elConnected = false;
    r.Cycles(5);
    CHECK(!r.last.snapshot.elTrusted);
    r.elConnected = true;
    r.Cycle();
    CHECK(!r.last.snapshot.elTrusted);        // first valid frame: not yet
    r.Cycle();
    CHECK(r.last.snapshot.elTrusted);         // second: trusted
}

TEST(zone_el_encoder_fault) {
    ZRig r;
    r.Run();
    CHECK(!r.last.snapshot.tripped);
    CHECK(r.inhibit.level);
    r.elConnected = false;                    // data line cut: no monoflop
    r.Cycle();
    CHECK(!r.inhibit.level);                  // the inhibit drops at the first bad frame
    CHECK(!r.last.snapshot.tripped);          // the relay waits for the fault declaration
    r.Cycles(2);
    CHECK(r.last.snapshot.tripped);           // 3rd bad frame: within 3 ms of the first
    CHECK(r.last.snapshot.reason == TripReason::EncoderFault);
    CHECK(r.LogHas("TRIP encoder-fault", "on el"));
    CHECK(r.LogHas("encoder fault declared (no-monoflop) on el"));
    CHECK_EQ(r.Count("encoder fault declared"), 1);
    CHECK(!r.relay.level);
    CHECK(!r.inhibit.level);
}

TEST(zone_az_fault_names_az) {
    ZRig r;
    r.Run();
    r.azConnected = false;
    r.Cycles(3);
    CHECK(r.LogHas("TRIP encoder-fault", "on az"));
    CHECK(r.LogHas("encoder fault declared (no-monoflop) on az"));
}

// ------------------------------------------------------------ 3.3 the inhibit

TEST(zone_pointer_enters_zone) {
    ZRig r;
    r.Run();
    r.MoveTo(3.5, 2.5);                       // cell (3,2): in the ring, not entered
    CHECK(r.inhibit.level);
    CHECK(r.Cause() == ZoneCause::None);
    r.MoveTo(4.5, 2.5);                       // cell (4,2): inhibit
    CHECK(!r.inhibit.level);                  // low by the end of that cycle
    CHECK(r.Cause() == ZoneCause::Zone);
    CHECK(r.last.snapshot.inhibit);
    CHECK(!r.last.snapshot.tripped);          // the relay is not touched
    CHECK(r.relay.level);
    CHECK(r.LogHas("ZONE inhibit az=+4.5 el=+2.5 cell=4,2"));
}

TEST(zone_inhibit_not_latched) {
    ZRig r;
    r.Run();
    r.MoveTo(4.5, 2.5);
    CHECK(!r.inhibit.level);
    r.MoveTo(6.5, 2.5);                       // cell (6,2): outside the ring
    CHECK(r.inhibit.level);                   // clears with no ack
    CHECK(r.LogHas("ZONE clear az=+6.5 el=+2.5 cell=6,2"));
    CHECK_EQ(r.Count("ZONE inhibit"), 1);
    CHECK_EQ(r.Count("ZONE clear"), 1);
    CHECK_EQ(r.Count("ACK"), 1);              // only the start-up ack
}

TEST(zone_jitter_on_edge_one_switch) {
    ZRig r;
    r.Run();
    r.MoveTo(4.5, 2.5);
    size_t from = r.inhibitHistory.size();
    for (int i = 0; i < 1000; i++) {          // alternate between (4,2) and (5,2)
        r.az = AzRaw(i % 2 ? 4.5 : 5.5);
        r.Cycle();
    }
    bool allLow = true;
    for (size_t i = from; i < r.inhibitHistory.size(); i++) allLow &= !r.inhibitHistory[i];
    CHECK(allLow);
    CHECK_EQ(r.Count("ZONE inhibit"), 1);
    CHECK_EQ(r.Count("ZONE clear"), 0);
}

TEST(zone_leaving_through_ring) {
    ZRig r;
    r.Run();
    r.MoveTo(4.5, 2.5);
    r.MoveTo(5.5, 2.5);                       // ring: still low
    CHECK(!r.inhibit.level);
    r.MoveTo(6.5, 2.5);                       // two cells from the zone: high
    CHECK(r.inhibit.level);
}

TEST(zone_position_unknown) {
    ZRig r;
    r.Run();
    CHECK(r.inhibit.level);
    r.elConnected = false;                    // a single invalid elevation frame
    r.Cycle();
    CHECK(!r.inhibit.level);
    CHECK(r.Cause() == ZoneCause::Position);
    CHECK(!r.last.snapshot.cellInside);
    CHECK_EQ(r.Count("ZONE inhibit"), 0);     // not a zone event
}

TEST(zone_outside_map) {
    ZRig r;
    r.Run();
    r.MoveTo(12.0, 2.5);                      // inside the window (-5..15), outside the map
    CHECK(!r.last.snapshot.tripped);
    CHECK(!r.inhibit.level);
    CHECK(r.Cause() == ZoneCause::Outside);
}

TEST(zone_board_tripped) {
    ZRig r;
    r.Cycles(5);                              // power-up trip, allowed cell
    CHECK(r.last.snapshot.tripped);
    CHECK(!r.inhibit.level);
    CHECK(r.Cause() == ZoneCause::Tripped);
}

TEST(zone_inhibit_does_not_clear_trip) {
    ZRig r;
    r.Run();
    r.MoveTo(15.5, 0.5);                      // past the window: over-limit
    CHECK(r.last.snapshot.reason == TripReason::OverLimit);
    r.MoveTo(1.5, 0.5);                       // back in an allowed cell
    r.Cycles(5);
    CHECK(r.last.snapshot.tripped);
    CHECK(!r.relay.level);
    CHECK(!r.inhibit.level);
    r.Cycle(true);
    CHECK(!r.last.snapshot.tripped);
    CHECK(r.inhibit.level);
}

// ------------------------------------------------------------ 3.4 window and pitch

TEST(zone_az_window_degrees) {
    ZRig r;
    r.Run();
    r.MoveTo(14.9, 0.5);
    CHECK(!r.last.snapshot.tripped);
    r.MoveTo(15.1, 0.5);
    CHECK(r.last.snapshot.tripped);
    CHECK(r.last.snapshot.reason == TripReason::OverLimit);
    CHECK(!r.inhibit.level);
}

TEST(zone_pitch_discrepancy) {
    ZRig r;
    r.Run();
    r.pitchOffset = 0.15;                     // tolerance 0.1 rad
    int cycles = 0;
    while (!r.last.snapshot.tripped && cycles < 30) { r.Cycle(); cycles++; }
    CHECK(r.last.snapshot.reason == TripReason::Discrepancy);
    CHECK(cycles >= 21 && cycles <= 22);      // > 20 ms, at most one cycle late
    CHECK(r.LogHas("TRIP discrepancy", "on el"));
}

TEST(zone_pitch_brief_disagreement) {
    ZRig r;
    r.Run();
    r.pitchOffset = 0.15;
    r.Cycles(10);
    r.pitchOffset = 0.0;
    r.Cycles(30);
    CHECK(!r.last.snapshot.tripped);
}

TEST(zone_ack_needs_pitch_agreement) {
    ZRig r;
    r.pitchOffset = 0.15;
    r.Cycles(3);
    r.Cycle(true);
    CHECK(r.last.snapshot.tripped);
    CHECK(r.LogHas("ack rejected: discrepancy", "on el"));
}

// ------------------------------------------------------------ 3.5 readback and map hash

TEST(zone_inhibit_stuck_high) {
    ZRig r;
    r.Run();
    r.inhibit.stuckHigh = true;
    r.MoveTo(4.5, 2.5);                       // commanded low, reads high
    CHECK(r.last.snapshot.tripped);
    CHECK(r.last.snapshot.reason == TripReason::OutputMismatch);
    CHECK(r.LogHas("TRIP output-mismatch on inhibit output"));
    CHECK(!r.relay.level);
    CHECK(!r.last.inhibitHigh);
}

TEST(zone_corrupt_map_stays_tripped) {
    ZRig r(true);
    CHECK(!r.mon.ZoneMapOk());
    r.Run();
    CHECK(r.last.snapshot.tripped);
    CHECK(r.last.snapshot.reason == TripReason::PowerUp);
    CHECK(r.LogHas("ack rejected: power-up"));
    CHECK(!r.inhibit.level);
}

TEST(zone_firmware_map_hash_matches_python) {
    // firmware/zone_map.h carries the hash tools/zone_map.py computed; the
    // C++ check over the same bytes must agree.
    CHECK(se::ZoneMapHashOk(se::zonemap::Map()));
    char sha[17];
    se::ZoneMapSha16(se::zonemap::Map(), sha);
    CHECK_EQ(std::string(sha).size(), 16u);
}

TEST(zone_status_fields) {
    ZRig r;
    r.Run();
    r.MoveTo(4.5, 2.5);
    const se::StatusSnapshot &s = r.last.snapshot;
    CHECK(s.zoneEnabled);
    CHECK(s.inhibit);
    CHECK(s.cellInside);
    CHECK_EQ(s.cellC, 4);
    CHECK_EQ(s.cellR, 2);
    CHECK(s.azMdeg >= 4400 && s.azMdeg <= 4600);
    CHECK(s.elMdeg >= 2400 && s.elMdeg <= 2600);
    char sha[17];
    se::ZoneMapSha16(r.map.m, sha);
    CHECK(std::string(s.mapSha16) == sha);
}
