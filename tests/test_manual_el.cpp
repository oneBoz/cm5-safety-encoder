// add-manual-elevation-test-input: core/manual_el (spec manual-elevation-test-source).
#include "test.h"
#include "core/manual_el.h"
#include "core/encoder_monitor.h"
#include "core/ssi_frame.h"
#include "core/zone.h"

using se::ManualElSource;

namespace {
constexpr int32_t ONE_COUNT_MDEG = 88;   // 360000 / 4096 = 87.9 at ratio 1

// Reported elevation for the source's current frame (decode, then AxisMdeg).
int32_t Reported(const ManualElSource &s, int64_t zero, int64_t ratio) {
    se::SsiRawFrame f{};
    s.Frame(&f);
    se::SsiFrameResult r = se::DecodeSsiFrame(f);
    CHECK(r.valid);
    return se::AxisMdeg(r.position, zero, ratio);
}

int32_t Abs(int32_t v) { return v < 0 ? -v : v; }
}  // namespace

TEST(manual_el_frame_round_trip) {
    // Travel ends, zero, the start angle, and an off-zero encoder.
    const int32_t angles[] = {0, 45000, 90000, 12345, 89999};
    for (int32_t a : angles) {
        ManualElSource s(a, 30, 0, 90000, 0, 1);
        CHECK(Abs(Reported(s, 0, 1) - a) <= ONE_COUNT_MDEG);
        ManualElSource z(a, 30, 0, 90000, 1000, 1);
        CHECK(Abs(Reported(z, 1000, 1) - a) <= ONE_COUNT_MDEG);
    }
    // Below zero with a ratio: within 1 count of the finer scale.
    ManualElSource n(-20000, 30, -30000, 30000, 2048, 4);
    CHECK(Abs(Reported(n, 2048, 4) + 20000) <= ONE_COUNT_MDEG / 4 + 1);
}

TEST(manual_el_frame_is_valid) {
    ManualElSource s;
    se::SsiRawFrame f{};
    s.Frame(&f);
    CHECK_EQ(f.nbits, (uint8_t)25);
    CHECK(f.idleHigh);
    CHECK(f.monoflopLow);
    CHECK_EQ(f.bits & 1u, 0u);   // status bit S
}

TEST(manual_el_starts_at_start_angle) {
    ManualElSource s;
    CHECK_EQ(s.Output(), se::cfg::EL_MANUAL_START_MDEG);
    CHECK_EQ(s.Target(), se::cfg::EL_MANUAL_START_MDEG);
}

TEST(manual_el_slew_45_to_15) {
    // Spec "Slew to a new target": 1000 steps, none above 30 mdeg.
    ManualElSource s(45000, 30, 0, 90000, 0, 1);
    CHECK(s.SetTarget(15000));
    int steps = 0;
    while (s.Output() != 15000 && steps < 5000) {
        int32_t before = s.Output();
        s.Step();
        CHECK(Abs(s.Output() - before) <= 30);
        steps++;
    }
    CHECK_EQ(steps, 1000);
    s.Step();
    CHECK_EQ(s.Output(), 15000);   // stops exactly on the target
}

TEST(manual_el_target_outside_travel_kept) {
    ManualElSource s(45000, 30, 0, 90000, 0, 1);
    CHECK(s.SetTarget(30000));
    CHECK(!s.SetTarget(95000));
    CHECK(!s.SetTarget(-1));
    CHECK_EQ(s.Target(), 30000);
    CHECK(s.SetTarget(90000));
    CHECK(s.SetTarget(0));
}

TEST(manual_el_trusted_and_no_fault_over_10_minutes) {
    // Spec "Trusted at boot" and "No fault from the manual source": 600 000
    // cycles, 100 in-travel targets, frames through the real EncoderMonitor.
    ManualElSource s;
    se::EncoderMonitor m;
    se::SsiRawFrame f{};
    s.Frame(&f);
    CHECK(!m.Update(f).trusted);
    s.Step();
    s.Frame(&f);
    CHECK(m.Update(f).trusted);   // trusted after 2 frames

    uint32_t seed = 12345;
    const int32_t span = se::cfg::EL_TRAVEL_MAX_MDEG - se::cfg::EL_TRAVEL_MIN_MDEG;
    for (int cycle = 0; cycle < 600000; cycle++) {
        if (cycle % 6000 == 0) {
            seed = seed * 1103515245u + 12345u;
            CHECK(s.SetTarget(se::cfg::EL_TRAVEL_MIN_MDEG + (int32_t)((seed >> 8) % (uint32_t)(span + 1))));
        }
        s.Step();
        s.Frame(&f);
        se::EncoderStatus st = m.Update(f);
        if (!st.trusted || st.faultDeclared) { CHECK(st.trusted && !st.faultDeclared); break; }
    }
    CHECK_EQ(m.Counters().invalidFrames, 0u);
    CHECK_EQ(m.Counters().jump, 0u);
    CHECK_EQ(m.Counters().faultsDeclared, 0u);
}
