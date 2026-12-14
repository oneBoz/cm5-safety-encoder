// Task 5.4 (and the logging part of 5.2): Monitor::Step end to end, driven
// cycle by cycle like core 1 does, with fakes for the relay.
#include "test.h"
#include "fakes.h"
#include "core/log_format.h"
#include "core/monitor.h"
#include "core/text.h"
#include <string>
#include <vector>

using se::TripReason;

namespace {

// Cycle-by-cycle harness around Monitor, mirroring firmware/safety_core.
struct Rig {
    se::Monitor mon;
    setest::FakeRelay relay;
    uint64_t now = 1000000;
    uint32_t heartbeat = 0;
    uint32_t pos = 100000;          // SSI position the encoder reports
    bool encoderConnected = true;
    // external channel as core 0 would publish it
    se::ExtInput ext{};
    bool publishing = false;        // simulator sends a message every cycle
    double yawOffset = 0.0;         // fault injection
    double pitch = 0.0;
    std::vector<std::string> log;
    std::vector<bool> relayHistory;
    se::MonitorOutputs last{};

    double YawForPos(uint32_t p) const { return se::SsiAngle(p) + yawOffset; }

    void Cycle(bool ack = false) {
        now += 1000;
        heartbeat++;
        if (publishing && ext.connected) {
            ext.hasSample = true;
            ext.rxTimeUs = now - 300;
            ext.yaw = YawForPos(pos);
            ext.pitch = pitch;
            ext.accepted++;
        }
        se::MonitorInputs in{};
        in.nowUs = now;
        in.ssi = encoderConnected ? setest::CleanFrame(pos) : setest::UnpluggedFrame();
        in.ext = ext;
        in.ackRequest = ack;
        in.heartbeat = heartbeat;
        last = mon.Step(in);
        relay.Write(last.relay);
        mon.CheckOutput(relay.ReadBack(), &last);
        relay.Write(last.relay);
        relayHistory.push_back(relay.level);
        char buf[160];
        for (size_t i = 0; i < last.nEvents; i++) {
            se::FormatEvent(last.events[i], buf, sizeof buf);
            log.emplace_back(buf);
        }
    }
    void Cycles(int n) { for (int i = 0; i < n; i++) Cycle(); }

    void Connect() { ext.connected = true; ext.hasSample = false; publishing = true; }
    void Disconnect() { ext.connected = false; ext.hasSample = false; publishing = false; }

    bool LogHas(const std::string &a, const std::string &b = "", const std::string &c = "") const {
        for (const std::string &l : log) {
            if (l.find(a) != std::string::npos && l.find(b) != std::string::npos &&
                l.find(c) != std::string::npos) return true;
        }
        return false;
    }
    std::string LastSnapshotReason() const { return se::TripReasonName(last.snapshot.reason); }
};

} // namespace

TEST(mon_end_to_end_sequence) {
    Rig r;
    // --- power-up: tripped, relay off, even with everything healthy later
    r.Cycles(5);
    CHECK(r.last.snapshot.tripped);
    CHECK(r.last.snapshot.reason == TripReason::PowerUp);
    CHECK(r.LogHas("TRIP power-up"));
    CHECK(!r.relay.level);

    // --- ack before the external channel is valid is rejected
    r.Cycle(true);
    CHECK(r.last.snapshot.tripped);
    CHECK(r.LogHas("ack rejected: ext-fault"));

    // --- external valid -> ack accepted -> run
    r.Connect();
    r.Cycles(3);
    CHECK(r.last.snapshot.extValid);
    CHECK(r.last.snapshot.tripped);
    size_t ackCycle = r.relayHistory.size();
    r.Cycle(true);
    CHECK(!r.last.snapshot.tripped);
    CHECK(r.LogHas("ACK accepted"));
    CHECK(r.relay.level);  // energised in the ack cycle's output
    // run, moving towards the upper limit at 150 counts/ms
    for (int i = 0; i < 2000 && r.pos + 150 <= 200000; i++) { r.pos += 150; r.Cycle(); }
    CHECK(!r.last.snapshot.tripped);
    CHECK(r.relay.level);

    // --- overtravel: trip in the same cycle as the violating frame
    r.pos = 200000;
    r.Cycle();
    CHECK(r.relay.level);
    r.pos = 200001;
    size_t tripCycle = r.relayHistory.size();
    r.Cycle();
    CHECK(r.last.snapshot.tripped);
    CHECK(r.last.snapshot.reason == TripReason::OverLimit);
    CHECK(!r.relay.level);
    CHECK(r.LogHas("TRIP over-limit", "200001"));

    // --- move back inside: stays latched with the first reason
    r.pos = 199900;
    r.Cycles(10);
    CHECK(r.last.snapshot.tripped);
    CHECK(r.last.snapshot.reason == TripReason::OverLimit);
    CHECK(!r.relay.level);

    // --- ack rejected while outside, accepted once inside
    r.pos = 199950; r.Cycle();
    r.pos = 200100; r.Cycle();
    r.Cycle(true);
    CHECK(r.last.snapshot.tripped);
    CHECK(r.LogHas("ack rejected: over-limit"));
    r.pos = 199950; r.Cycle();
    r.Cycle(true);
    CHECK(!r.last.snapshot.tripped);
    size_t runAgain = r.relayHistory.size() - 1;
    r.Cycles(10);

    // --- disconnect trip: ext-fault (ext-disconnected) in the next cycle
    r.Disconnect();
    size_t discCycle = r.relayHistory.size();
    r.Cycle();
    CHECK(r.last.snapshot.tripped);
    CHECK(r.last.snapshot.reason == TripReason::ExtFault);
    CHECK(r.LogHas("TRIP ext-fault", "ext-disconnected"));
    r.Connect();
    r.Cycles(3);
    r.Cycle(true);
    CHECK(!r.last.snapshot.tripped);
    size_t runThird = r.relayHistory.size() - 1;

    // --- discrepancy trip: yaw offset by 0.5 rad, declared after > 20 ms
    r.yawOffset = 0.5;
    size_t offsetCycle = r.relayHistory.size();
    int cycles = 0;
    while (!r.last.snapshot.tripped && cycles < 100) { r.Cycle(); cycles++; }
    CHECK_EQ(cycles, 22);  // offset seen at cycle 1 (t), tripped at t + 21 ms
    CHECK(r.last.snapshot.reason == TripReason::Discrepancy);
    CHECK(r.LogHas("TRIP discrepancy"));
    size_t discrepancyTrip = r.relayHistory.size() - 1;

    // --- valid external messages while tripped: stays tripped (network
    // cannot clear a trip), until a console ack is accepted
    r.yawOffset = 0.0;
    r.Cycles(500);
    CHECK(r.last.snapshot.tripped);
    CHECK(r.last.snapshot.reason == TripReason::Discrepancy);
    CHECK(!r.relay.level);

    // --- relay high exactly in the expected cycles
    for (size_t i = 0; i < r.relayHistory.size(); i++) {
        bool expectHigh = (i >= ackCycle && i < tripCycle) || (i >= runAgain && i < discCycle) ||
                          (i >= runThird && i < discrepancyTrip);
        if (r.relayHistory[i] != expectHigh) {
            std::printf("    relay mismatch at cycle %zu: %d\n", i, (int)r.relayHistory[i]);
            CHECK(false);
            break;
        }
    }
    (void)offsetCycle;
}

TEST(mon_encoder_fault_trip_and_ack) {
    Rig r;
    r.Connect();
    r.Cycles(3);
    r.Cycle(true);
    CHECK(!r.last.snapshot.tripped);
    r.encoderConnected = false;  // SSI connector unplugged
    r.Cycle();
    r.Cycle();
    CHECK(!r.last.snapshot.tripped);  // two glitches tolerated
    r.Cycle();                        // third consecutive invalid frame
    CHECK(r.last.snapshot.tripped);
    CHECK(r.last.snapshot.reason == TripReason::EncoderFault);
    CHECK(!r.last.snapshot.ssiTrusted);
    CHECK(r.LogHas("TRIP encoder-fault", "no-monoflop"));
    r.Cycle(true);
    CHECK(r.LogHas("ack rejected: encoder-fault"));
    CHECK(r.last.snapshot.tripped);
}

TEST(mon_ext_timeout_logged) {
    Rig r;
    r.Connect();
    r.Cycles(3);
    r.Cycle(true);
    r.publishing = false;  // publisher stalls, TCP stays open
    int n = 0;
    while (!r.last.snapshot.tripped && n < 100) { r.Cycle(); n++; }
    CHECK(n <= 51);
    CHECK(r.last.snapshot.reason == TripReason::ExtFault);
    CHECK(r.LogHas("TRIP ext-fault", "ext-timeout"));
}

TEST(mon_pitch_never_trips) {
    Rig r;
    r.Connect();
    r.Cycles(3);
    r.Cycle(true);
    for (int i = 0; i <= 6000; i++) {
        r.pitch = -3.0 + i * 0.001;
        r.Cycle();
    }
    CHECK(!r.last.snapshot.tripped);
    CHECK_NEAR(r.last.snapshot.pitch, 3.0, 1e-9);
}

TEST(mon_output_mismatch_trips_same_cycle) {
    Rig r;
    r.Connect();
    r.Cycles(3);
    r.Cycle(true);
    CHECK(r.relay.level);
    r.relay.stuckLow = true;  // commanded high, reads low
    r.Cycle();
    CHECK(r.last.snapshot.tripped);
    CHECK(r.last.snapshot.reason == TripReason::OutputMismatch);
    CHECK(!r.last.relay);
    CHECK(!r.last.healthy);
    // the output reads correctly again; a mismatch the previous cycle still
    // blocks the ack in the next one
    r.relay.stuckLow = false;
    r.relay.stuckHigh = true;   // now: commanded low, reads high
    r.Cycle();
    r.Cycle(true);
    CHECK(r.LogHas("ack rejected: output-mismatch"));
    CHECK(r.last.snapshot.tripped);
}

TEST(mon_overrun_and_net_stale) {
    Rig r;
    r.Connect();
    r.Cycles(3);
    r.Cycle(true);
    r.now += 1500;  // next cycle starts 2.5 ms after the previous one
    r.Cycle();
    CHECK(r.last.snapshot.reason == TripReason::Overrun);
    CHECK(!r.last.healthy);

    Rig s;
    s.Connect();
    s.Cycles(3);
    s.Cycle(true);
    int n = 0;
    while (!s.last.snapshot.tripped && n < 200) {
        s.heartbeat--;  // Cycle() increments it: net it stays frozen
        s.Cycle();
        n++;
    }
    CHECK(n <= 101);
    CHECK(s.last.snapshot.reason == TripReason::NetStale);
    CHECK(!s.last.healthy);  // watchdog would not be kicked
}

TEST(mon_snapshot_fields) {
    Rig r;
    r.Connect();
    r.pitch = 0.125;
    r.ext.rejected = 4;
    r.Cycles(5);
    const se::StatusSnapshot &s = r.last.snapshot;
    CHECK(s.ssiTrusted);
    CHECK_EQ(s.ssiPosition, 100000u);
    CHECK(s.extValid);
    CHECK_NEAR(s.yaw, se::SsiAngle(100000), 1e-12);
    CHECK(s.pitch == 0.125);
    CHECK_EQ(s.extRejected, 4u);
    CHECK_EQ(s.cycle, 5u);
    CHECK_EQ(s.uptimeMs, 4u);  // 5 cycles at 1 ms: uptime counts from the first
}

TEST(mon_status_line_format) {
    se::StatusSnapshot s{};
    s.tripped = false;
    s.ssiTrusted = true;
    s.ssiPosition = 150000;
    s.extValid = true;
    s.yaw = 0.5;
    s.pitch = -0.1;
    s.ssiInvalidFrames = 3;
    s.extRejected = 4;
    s.worstCycleUs = 142;
    s.activeTolUrad = 100000;
    char buf[200];
    se::FormatStatus(s, 5000000, buf, sizeof buf);
    std::string l(buf);
    CHECK(l == "[    5.000000] STATUS running pos=150000 yaw=+0.500000 pitch=-0.100000 "
               "ssi_bad=3 ext_rej=4 cyc_max=142us gap_max=0us tol=0.100000");
    s.tripped = true;
    s.reason = TripReason::ExtFault;
    s.ssiTrusted = false;
    s.extValid = false;
    s.extInvalid = se::ExtInvalid::Timeout;
    se::FormatStatus(s, 12345678, buf, sizeof buf);
    l = buf;
    CHECK(l.find("tripped: ext-fault") != std::string::npos);
    CHECK(l.find("pos=untrusted") != std::string::npos);
    CHECK(l.find("ext=ext-timeout") != std::string::npos);
    CHECK(l.find("[   12.345678]") == 0);
}

TEST(mon_trip_log_line_under_limit) {
    // Spec: trip on under-limit at 9999 -> timestamped line with TRIP,
    // under-limit and 9999.
    Rig r;
    r.Connect();
    r.pos = 10050;
    r.Cycles(3);
    r.Cycle(true);
    r.pos = 9999;
    r.Cycle();
    CHECK(r.LogHas("TRIP under-limit", "9999", "["));
}

TEST(text_formatting) {
    char b[64];
    se::TextBuf t(b, sizeof b);
    t.I64(-42).Ch(' ').Fixed(-0.0000004, 6).Ch(' ').Fixed(3.14159265, 3).Ch(' ').U64(0);
    CHECK(std::string(b) == "-42 +0.000000 +3.142 0");
    char tiny[5];
    se::TextBuf u(tiny, sizeof tiny);
    u.Str("overflowing");
    CHECK(std::string(tiny) == "over");
}

// ------------------------------------- add-runtime-cross-tolerance task 2.4
// Spec position-cross-check: "Active cross-check tolerance", "Tolerance
// bounds", "Tolerance change apply rule".

namespace {
void RunNormally(Rig &r) {
    r.Connect();
    r.Cycles(3);
    r.Cycle(true);
    CHECK(!r.last.snapshot.tripped);
    CHECK(r.relay.level);
}
} // namespace

TEST(tol_default_after_power_up) {
    Rig r;
    r.Cycle();
    CHECK_EQ(r.last.snapshot.activeTolUrad, 100000u);
    CHECK_EQ(r.last.snapshot.tolGeneration, 0u);
    CHECK_EQ(r.mon.ActiveToleranceUrad(), se::cfg::CROSS_TOL_URAD);
}

TEST(tol_changed_value_lost_on_restart) {
    se::TolChange c;
    {
        Rig r;
        r.Cycle();
        c = r.mon.SetTolerance(50000);
        CHECK(c.result == se::TolResult::Applied);
    }
    Rig restarted;   // a restart builds a fresh monitor from the build-time default
    restarted.Cycle();
    CHECK_EQ(restarted.last.snapshot.activeTolUrad, 100000u);
    CHECK_EQ(restarted.last.snapshot.tolGeneration, 0u);
}

TEST(tol_tighten_while_running) {
    Rig r;
    RunNormally(r);
    se::TolChange c = r.mon.SetTolerance(50000);
    CHECK(c.result == se::TolResult::Applied);
    CHECK_EQ(c.oldUrad, 100000u);
    CHECK_EQ(c.activeUrad, 50000u);
    CHECK_EQ(c.generation, 1u);
    r.Cycles(100);   // channels agree: keeps running
    CHECK(!r.last.snapshot.tripped);
    CHECK(r.relay.level);
    CHECK_EQ(r.last.snapshot.activeTolUrad, 50000u);
    CHECK_EQ(r.last.snapshot.tolGeneration, 1u);
}

TEST(tol_tightened_below_present_distance_trips) {
    // Running, 0.08 rad apart for 1 s; tightened to 0.05 at t: discrepancy
    // by t + 23 ms, relay de-energised in that cycle.
    Rig r;
    RunNormally(r);
    r.yawOffset = 0.08;
    r.Cycles(1000);
    CHECK(!r.last.snapshot.tripped);
    CHECK(r.mon.SetTolerance(50000).result == se::TolResult::Applied);  // at t (between cycles)
    int cycles = 0;
    while (!r.last.snapshot.tripped && cycles < 40) { r.Cycle(); cycles++; }
    CHECK(r.last.snapshot.tripped);
    CHECK(r.last.snapshot.reason == TripReason::Discrepancy);
    CHECK(cycles <= 23);
    CHECK(cycles >= 21);   // still needs > 20 ms of persistence
    CHECK(!r.relay.level);
}

TEST(tol_loosen_while_running_refused) {
    Rig r;
    RunNormally(r);
    se::TolChange c = r.mon.SetTolerance(200000);
    CHECK(c.result == se::TolResult::Running);
    CHECK_EQ(c.activeUrad, 100000u);
    CHECK_EQ(c.generation, 0u);
    r.Cycle();
    CHECK(!r.last.snapshot.tripped);
    CHECK(r.relay.level);
    CHECK_EQ(r.last.snapshot.activeTolUrad, 100000u);
}

TEST(tol_loosen_while_tripped_stays_tripped) {
    Rig r;
    RunNormally(r);
    r.yawOffset = 0.5;
    r.Cycles(30);
    CHECK(r.last.snapshot.tripped);
    CHECK(r.last.snapshot.reason == TripReason::Discrepancy);
    se::TolChange c = r.mon.SetTolerance(200000);
    CHECK(c.result == se::TolResult::Applied);
    CHECK_EQ(c.activeUrad, 200000u);
    r.yawOffset = 0.0;   // even with the channels agreeing again
    r.Cycles(50);
    CHECK(r.last.snapshot.tripped);
    CHECK(r.last.snapshot.reason == TripReason::Discrepancy);
    CHECK(!r.relay.level);
    CHECK_EQ(r.last.snapshot.activeTolUrad, 200000u);
}

TEST(tol_same_value_applied_generation_unchanged) {
    Rig r;
    r.Cycle();
    se::TolChange c = r.mon.SetTolerance(100000);
    CHECK(c.result == se::TolResult::Applied);
    CHECK_EQ(c.generation, 0u);
    CHECK(r.mon.SetTolerance(60000).result == se::TolResult::Applied);
    c = r.mon.SetTolerance(60000);
    CHECK(c.result == se::TolResult::Applied);
    CHECK_EQ(c.generation, 1u);
}

TEST(tol_bounds) {
    Rig r;
    r.Cycle();                      // tripped (power-up): loosening allowed
    CHECK(r.last.snapshot.tripped);
    se::TolChange c = r.mon.SetTolerance(600000);
    CHECK(c.result == se::TolResult::OutOfBounds);
    CHECK_EQ(c.activeUrad, 100000u);
    CHECK(r.mon.SetTolerance(5000).result == se::TolResult::OutOfBounds);
    CHECK(r.mon.SetTolerance(0).result == se::TolResult::OutOfBounds);
    CHECK(r.mon.SetTolerance(0xFFFFFFFFu).result == se::TolResult::OutOfBounds);
    CHECK_EQ(r.mon.ActiveToleranceUrad(), 100000u);
    CHECK_EQ(r.mon.ToleranceGeneration(), 0u);
    CHECK(r.mon.SetTolerance(500000).result == se::TolResult::Applied);  // inclusive
    CHECK(r.mon.SetTolerance(10000).result == se::TolResult::Applied);
    CHECK(r.mon.SetTolerance(9999).result == se::TolResult::OutOfBounds);
    CHECK(r.mon.SetTolerance(500001).result == se::TolResult::OutOfBounds);
}

TEST(tol_ack_uses_active_value) {
    // Tripped, channels 0.15 rad apart: ack rejected at 0.10, accepted after
    // loosening to 0.20.
    Rig r;
    r.Connect();
    r.yawOffset = 0.15;
    r.Cycles(5);
    r.Cycle(true);
    CHECK(r.last.snapshot.tripped);
    CHECK(r.LogHas("ack rejected: discrepancy"));
    CHECK(r.mon.SetTolerance(200000).result == se::TolResult::Applied);
    r.Cycle(true);
    CHECK(!r.last.snapshot.tripped);
    CHECK(r.relay.level);
    // and the snapshot reports the cross-check as evaluated
    CHECK(r.last.snapshot.crossEvaluated);
}

TEST(tol_snapshot_cross_not_evaluated) {
    Rig r;
    r.Cycle();   // external channel invalid
    CHECK(!r.last.snapshot.crossEvaluated);
}

// ------------------------------------- add-runtime-cross-tolerance task 2.7

TEST(tol_log_applied_change) {
    const uint8_t ip[4] = {192, 168, 2, 44};
    char buf[160];
    se::TolChange c{se::TolResult::Applied, 100000, 50000, 1};
    se::FormatTolChange(12345678, 50000, c, ip, buf, sizeof buf);
    CHECK(std::string(buf) == "[   12.345678] TOL 0.100000 -> 0.050000 rad (gen 1) from 192.168.2.44");
    se::TolChange same{se::TolResult::Applied, 50000, 50000, 1};
    se::FormatTolChange(1000000, 50000, same, ip, buf, sizeof buf);
    CHECK(std::string(buf) == "[    1.000000] TOL 0.050000 rad unchanged (gen 1) from 192.168.2.44");
}

TEST(tol_log_refused_loosening) {
    const uint8_t ip[4] = {192, 168, 2, 44};
    char buf[160];
    se::TolChange c{se::TolResult::Running, 100000, 100000, 0};
    se::FormatTolChange(2000000, 200000, c, ip, buf, sizeof buf);
    CHECK(std::string(buf) == "[    2.000000] TOL request 0.200000 rad from 192.168.2.44 "
                              "not applied: running (active 0.100000)");
    se::TolChange r{se::TolResult::Replay, 100000, 100000, 0};
    se::FormatTolChange(2000000, 50000, r, ip, buf, sizeof buf);
    CHECK(std::string(buf).find("not applied: replay") != std::string::npos);
}

TEST(tol_ack_log_shows_active_tolerance) {
    Rig r;
    r.Connect();
    r.Cycles(3);
    CHECK(r.mon.SetTolerance(200000).result == se::TolResult::Applied);
    r.Cycle(true);
    CHECK(r.LogHas("ACK accepted: running tol=0.200000"));
}

// Bench test position: notification only, with hysteresis, never trips.
TEST(mon_test_pos_notifies_without_tripping) {
    static_assert(se::cfg::TEST_POS == 2048 && se::cfg::TEST_POS_HYST == 16,
                  "this test assumes the default test position");
    Rig r;
    r.pos = 2000;
    r.Connect();
    r.Cycles(3);
    CHECK(!r.LogHas("POS"));
    // 2048 lies below the default LIMIT_MIN, so the board stays tripped here:
    // the notification must not depend on, or change, the trip state.
    TripReason before = r.last.snapshot.reason;
    r.pos = 2048; r.Cycle();               // at the threshold: not above
    CHECK(!r.LogHas("POS above"));
    r.pos = 2049; r.Cycle();
    CHECK(r.LogHas("POS above 2048 pos=2049"));
    size_t n = r.log.size();
    r.pos = 2040; r.Cycle();               // inside the hysteresis band: nothing
    r.pos = 2060; r.Cycle();
    CHECK(r.log.size() == n);
    r.pos = 2032; r.Cycle();
    CHECK(r.LogHas("POS back at or below 2032 pos=2032"));
    r.pos = 2100; r.Cycle();               // above again: a second notification
    int above = 0;
    for (const std::string &l : r.log) above += l.find("POS above") != std::string::npos;
    CHECK(above == 2);
    CHECK(r.last.snapshot.reason == before);
}

// Inside the travel window and running: the notification never trips.
TEST(mon_test_pos_while_running) {
    se::MonitorParams p;
    p.testPos = 100200;
    Rig r;
    r.mon = se::Monitor(p);
    r.Connect();
    r.Cycles(3);
    r.Cycle(true);
    CHECK(!r.last.snapshot.tripped);
    r.pos = 100250; r.Cycle();
    CHECK(r.LogHas("POS above 100200 pos=100250"));
    CHECK(!r.last.snapshot.tripped);
    CHECK(r.relay.level);
}

TEST(mon_test_pos_held_while_untrusted) {
    Rig r;
    r.pos = 3000;
    r.Cycles(3);
    CHECK(r.LogHas("POS above 2048 pos=3000"));   // also while tripped (power-up)
    r.encoderConnected = false;
    r.Cycles(5);                                   // untrusted: no "back below"
    CHECK(!r.LogHas("POS back"));
}

// ------------------------- add-switchable-ext-source (design D3, D4)

TEST(ext_source_switch_refused_while_running) {
    // Spec "Refused while running": nothing changes, the relay stays on.
    Rig r;
    RunNormally(r);
    se::ExtSourceChange c = r.mon.SetExtSource(se::cfg::EXT_SOURCE_SIM);
    CHECK(c.result == se::TolResult::Running);
    CHECK_EQ(c.source, se::cfg::EXT_SOURCE_REAL);
    CHECK_EQ(c.generation, 0u);
    r.Cycles(5);
    CHECK(!r.last.snapshot.tripped);
    CHECK(r.last.snapshot.extValid);
    CHECK(r.relay.level);
    CHECK(r.mon.SetExtSource(2).result == se::TolResult::OutOfBounds);
}

TEST(ext_source_switch_old_samples_ignored_then_ack_on_new_source) {
    // Spec "Switch while tripped", "Old samples ignored", "Ack after switching".
    Rig r;
    RunNormally(r);
    r.yawOffset = 0.5;
    r.Cycles(30);
    CHECK(r.last.snapshot.tripped);
    r.yawOffset = 0.0;
    se::ExtSourceChange c = r.mon.SetExtSource(se::cfg::EXT_SOURCE_SIM);
    CHECK(c.result == se::TolResult::Applied);
    CHECK_EQ(c.source, se::cfg::EXT_SOURCE_SIM);
    CHECK_EQ(c.generation, 1u);
    CHECK_EQ(r.mon.ExtGeneration(), 1u);
    // the old connection keeps delivering good samples (generation 0)
    r.Cycle();
    CHECK(!r.last.snapshot.extValid);                 // invalid in the first cycle
    r.Cycles(20);
    CHECK(!r.last.snapshot.extValid);
    CHECK(!r.relay.level);
    r.Cycle(true);                                    // ack refused: ext-fault
    CHECK(r.last.snapshot.tripped);
    CHECK(r.LogHas("ack rejected: ext-fault"));
    // core 0 reconnects to the new endpoint: generation 1
    r.ext.gen = 1;
    r.Connect();
    r.Cycles(3);
    CHECK(r.last.snapshot.extValid);
    r.Cycle(true);
    CHECK(!r.last.snapshot.tripped);
    CHECK(r.relay.level);
}

TEST(ext_source_switch_mismatched_new_source_refused_ack) {
    // Spec "Ack with a mismatched source".
    Rig r;
    RunNormally(r);
    r.Disconnect();
    r.Cycles(60);
    CHECK(r.last.snapshot.tripped);
    CHECK(r.mon.SetExtSource(se::cfg::EXT_SOURCE_SIM).result == se::TolResult::Applied);
    r.ext.gen = 1;
    r.yawOffset = 0.5;                                // the new source disagrees
    r.Connect();
    r.Cycles(30);
    r.Cycle(true);
    CHECK(r.last.snapshot.tripped);
    CHECK(r.LogHas("ack rejected: discrepancy"));
    CHECK(!r.relay.level);
}

TEST(ext_source_same_source_and_back) {
    // Same source: applied, generation unchanged. Switching back bumps it again.
    Rig r;
    r.Cycles(3);                                      // power-up trip
    se::ExtSourceChange c = r.mon.SetExtSource(se::cfg::EXT_SOURCE_REAL);
    CHECK(c.result == se::TolResult::Applied);
    CHECK_EQ(c.generation, 0u);
    CHECK_EQ(r.mon.SetExtSource(se::cfg::EXT_SOURCE_SIM).generation, 1u);
    c = r.mon.SetExtSource(se::cfg::EXT_SOURCE_REAL);
    CHECK_EQ(c.generation, 2u);
    CHECK_EQ(c.source, se::cfg::EXT_SOURCE_REAL);
    // a sample tagged with the in-between generation never counts
    r.ext.gen = 1;
    r.Connect();
    r.Cycles(5);
    CHECK(!r.last.snapshot.extValid);
    r.ext.gen = 2;
    r.Cycles(3);
    CHECK(r.last.snapshot.extValid);
}

TEST(ext_source_boot_source_param) {
    se::MonitorParams p;
    p.extBootSource = se::cfg::EXT_SOURCE_SIM;
    se::Monitor m(p);
    CHECK_EQ(m.ExtSource(), se::cfg::EXT_SOURCE_SIM);
    CHECK_EQ(se::Monitor().ExtSource(), se::cfg::EXT_BOOT_SOURCE);
}
