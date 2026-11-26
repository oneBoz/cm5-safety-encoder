// Tasks 5.1 / 5.2: LimitMonitor - every scenario in
// specs/position-limit-monitoring, and acknowledgement gating.
#include "test.h"
#include "core/limit_monitor.h"

using se::Conditions;
using se::LimitMonitor;
using se::LimitResult;
using se::TripReason;

namespace {
// All conditions healthy at 'pos'.
Conditions Healthy(uint32_t pos = 100000) {
    Conditions c;
    c.ssiTrusted = true;
    c.ssiPosition = pos;
    c.extValid = true;
    c.crossWithinTol = true;
    return c;
}

// A monitor that has been acknowledged and is running.
LimitMonitor Running() {
    LimitMonitor m;
    LimitResult r = m.Update(Healthy(), true);
    CHECK(r.ackAccepted);
    CHECK(!r.tripped);
    return m;
}
} // namespace

// --- Configured travel window
TEST(lim_boundaries_inside) {
    se::LimitParams p;  // [10000, 200000]
    CHECK(se::CheckWindow(10000, p) == se::WindowResult::Inside);
    CHECK(se::CheckWindow(200000, p) == se::WindowResult::Inside);
    CHECK(se::CheckWindow(9999, p) == se::WindowResult::Under);
    CHECK(se::CheckWindow(200001, p) == se::WindowResult::Over);
    LimitMonitor m = Running();
    CHECK(!m.Update(Healthy(10000), false).tripped);
    CHECK(!m.Update(Healthy(200000), false).tripped);
}

// --- Power-up starts tripped
TEST(lim_power_up_tripped) {
    LimitMonitor m;
    CHECK(m.Tripped());
    CHECK(m.Reason() == TripReason::PowerUp);
    // healthy and inside the window: still tripped without ack
    for (int i = 0; i < 1000; i++) {
        LimitResult r = m.Update(Healthy(), false);
        CHECK(r.tripped);
        CHECK(r.reason == TripReason::PowerUp);
    }
}

// --- Trip on position outside window
TEST(lim_overtravel_upper) {
    LimitMonitor m = Running();
    LimitResult r = m.Update(Healthy(200001), false);
    CHECK(r.tripped);
    CHECK(r.newTrip);
    CHECK(r.reason == TripReason::OverLimit);
}

TEST(lim_overtravel_lower) {
    LimitMonitor m = Running();
    LimitResult r = m.Update(Healthy(9999), false);
    CHECK(r.tripped);
    CHECK(r.reason == TripReason::UnderLimit);
}

// --- Trip on untrusted position
TEST(lim_encoder_fault_while_running) {
    LimitMonitor m = Running();
    Conditions c = Healthy();
    c.ssiTrusted = false;
    LimitResult r = m.Update(c, false);
    CHECK(r.newTrip);
    CHECK(r.reason == TripReason::EncoderFault);
}

// --- Trip on external channel fault
TEST(lim_ext_fault_while_running) {
    LimitMonitor m = Running();
    Conditions c = Healthy();
    c.extValid = false;
    LimitResult r = m.Update(c, false);
    CHECK(r.newTrip);
    CHECK(r.reason == TripReason::ExtFault);
}

// --- Trip on channel discrepancy
TEST(lim_discrepancy_while_running) {
    LimitMonitor m = Running();
    Conditions c = Healthy();
    c.discrepancy = true;
    c.crossWithinTol = false;
    LimitResult r = m.Update(c, false);
    CHECK(r.newTrip);
    CHECK(r.reason == TripReason::Discrepancy);
}

// --- Trip on supervision fault
TEST(lim_supervision_faults) {
    {
        LimitMonitor m = Running();
        Conditions c = Healthy();
        c.overrun = true;
        CHECK(m.Update(c, false).reason == TripReason::Overrun);
    }
    {
        LimitMonitor m = Running();
        Conditions c = Healthy();
        c.outputMismatch = true;
        CHECK(m.Update(c, false).reason == TripReason::OutputMismatch);
    }
    {
        LimitMonitor m = Running();
        Conditions c = Healthy();
        c.netStale = true;
        CHECK(m.Update(c, false).reason == TripReason::NetStale);
    }
    {
        LimitMonitor m = Running();
        CHECK(m.TripNow(TripReason::OutputMismatch));
        CHECK(m.Reason() == TripReason::OutputMismatch);
        CHECK(!m.TripNow(TripReason::Overrun));  // already tripped: reason kept
        CHECK(m.Reason() == TripReason::OutputMismatch);
    }
}

// --- Latched trip: first reason kept, later ones only reported
TEST(lim_latched_position_returns) {
    LimitMonitor m = Running();
    m.Update(Healthy(200001), false);
    for (int i = 0; i < 100; i++) {
        LimitResult r = m.Update(Healthy(150000), false);
        CHECK(r.tripped);
        CHECK(r.reason == TripReason::OverLimit);
    }
}

TEST(lim_first_reason_kept) {
    LimitMonitor m = Running();
    Conditions c = Healthy();
    c.extValid = false;
    LimitResult r = m.Update(c, false);
    CHECK(r.reason == TripReason::ExtFault);
    c.ssiPosition = 300000;  // later also over the limit
    r = m.Update(c, false);
    CHECK(r.reason == TripReason::ExtFault);
    CHECK(r.newlyActiveMask & se::ReasonBit(TripReason::OverLimit));
    CHECK(!r.newTrip);
}

TEST(lim_priority_of_simultaneous_conditions) {
    LimitMonitor m = Running();
    Conditions c = Healthy(300000);
    c.extValid = false;
    c.netStale = true;
    CHECK(m.Update(c, false).reason == TripReason::NetStale);
    LimitMonitor m2 = Running();
    Conditions c2 = Healthy(300000);
    c2.extValid = false;
    CHECK(m2.Update(c2, false).reason == TripReason::OverLimit);
}

// --- Acknowledge to reset (task 5.2)
TEST(ack_successful) {
    LimitMonitor m;
    LimitResult r = m.Update(Healthy(), true);
    CHECK(r.ackAccepted);
    CHECK(!r.tripped);
    CHECK(r.reason == TripReason::None);
}

TEST(ack_rejected_over_limit) {
    LimitMonitor m = Running();
    m.Update(Healthy(200001), false);
    LimitResult r = m.Update(Healthy(200001), true);
    CHECK(r.ackRejected);
    CHECK(r.ackBlockedBy == TripReason::OverLimit);
    CHECK(r.tripped);
    CHECK(r.reason == TripReason::OverLimit);
}

TEST(ack_rejected_encoder_fault) {
    LimitMonitor m;
    Conditions c = Healthy();
    c.ssiTrusted = false;  // encoder disconnected
    c.crossWithinTol = false;
    LimitResult r = m.Update(c, true);
    CHECK(r.ackRejected);
    CHECK(r.ackBlockedBy == TripReason::EncoderFault);
    CHECK(r.tripped);
}

TEST(ack_rejected_ext_fault) {
    LimitMonitor m;
    Conditions c = Healthy();
    c.extValid = false;  // no external message accepted yet
    c.crossWithinTol = false;
    LimitResult r = m.Update(c, true);
    CHECK(r.ackRejected);
    CHECK(r.ackBlockedBy == TripReason::ExtFault);
}

TEST(ack_rejected_discrepancy) {
    // Both valid but differ by more than tolerance (not yet persisted).
    LimitMonitor m;
    Conditions c = Healthy();
    c.crossWithinTol = false;
    LimitResult r = m.Update(c, true);
    CHECK(r.ackRejected);
    CHECK(r.ackBlockedBy == TripReason::Discrepancy);
    // and with the persisted discrepancy too
    c.discrepancy = true;
    r = m.Update(c, true);
    CHECK(r.ackBlockedBy == TripReason::Discrepancy);
}

TEST(ack_rejected_supervision_fault) {
    LimitMonitor m;
    Conditions c = Healthy();
    c.outputMismatch = true;
    LimitResult r = m.Update(c, true);
    CHECK(r.ackRejected);
    CHECK(r.ackBlockedBy == TripReason::OutputMismatch);
}

TEST(ack_while_running_ignored) {
    LimitMonitor m = Running();
    LimitResult r = m.Update(Healthy(), true);
    CHECK(r.ackIgnored);
    CHECK(!r.tripped);
}

TEST(ack_after_condition_clears) {
    LimitMonitor m = Running();
    m.Update(Healthy(200001), false);
    CHECK(m.Update(Healthy(199000), false).tripped);  // back inside: still latched
    LimitResult r = m.Update(Healthy(199000), true);
    CHECK(r.ackAccepted);
    CHECK(!r.tripped);
}
