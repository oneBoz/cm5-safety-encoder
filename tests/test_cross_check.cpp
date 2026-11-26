// Task 4.2: CrossCheck - every scenario in specs/position-cross-check.
#include "test.h"
#include "core/cross_check.h"
#include "core/ext_channel.h"

using se::CrossCheck;
using se::CrossCheckParams;

namespace {
// SSI position whose single-turn angle is 'theta' (rad), in turn 'turn'.
uint32_t PosForAngle(double theta, uint32_t turn = 10) {
    double st = theta / se::TWO_PI * 4096.0;
    while (st < 0) st += 4096.0;
    uint32_t s = (uint32_t)(st + 0.5) % 4096;
    return turn * 4096 + s;
}

CrossCheckParams Tol(double tol) {
    CrossCheckParams p;
    p.tolRad = tol;
    p.persistUs = 20000;
    return p;
}
} // namespace

TEST(cc_angle_representation_aligned) {
    // ST 1024 -> pi/2; yaw 1.5708 with sign +1, offset 0
    CHECK_NEAR(se::SsiAngle(1024), se::PI / 2, 1e-15);
    CHECK_NEAR(se::SsiAngle(5 * 4096 + 1024), se::PI / 2, 1e-15);  // multiturn ignored
    double d = se::AngularDistance(se::SsiAngle(1024), se::MapYaw(1.5708, 1, 0.0));
    CHECK(d < 0.0001);
}

TEST(cc_distance_across_pi) {
    double d = se::AngularDistance(3.13, -3.13);
    CHECK_NEAR(d, 2 * se::PI - 6.26, 1e-12);
    CHECK(d < 0.024 && d > 0.022);
    CHECK_NEAR(se::AngularDistance(0.1, 0.1 + 2 * se::TWO_PI), 0.0, 1e-12);
    CHECK_NEAR(se::AngularDistance(0.0, se::PI), se::PI, 1e-12);
    CHECK_NEAR(se::AngularDistance(6.2, 0.0), se::TWO_PI - 6.2, 1e-12);
    CHECK(se::AngularDistance(0.0, __builtin_nan("")) == se::PI);
    CHECK(se::AngularDistance(0.0, __builtin_inf()) == se::PI);
}

TEST(cc_distance_across_pi_in_check) {
    CrossCheck cc(Tol(0.10));
    uint32_t pos = PosForAngle(3.13);
    double ext = -3.13;
    for (uint64_t t = 0; t < 100000; t += 1000) {
        se::CrossCheckResult r = cc.Update(true, pos, true, ext, t);
        CHECK(r.evaluated);
        CHECK(!r.exceeded);
        CHECK(!r.discrepancy);
    }
}

TEST(cc_channels_agree) {
    // 0.06 rad apart for 1 s, tolerance 0.10 -> no discrepancy
    CrossCheck cc(Tol(0.10));
    uint32_t pos = PosForAngle(1.0);
    double ext = se::SsiAngle(pos) + 0.06;
    for (uint64_t t = 0; t <= 1000000; t += 1000) {
        se::CrossCheckResult r = cc.Update(true, pos, true, ext, t);
        CHECK(!r.exceeded);
        CHECK(!r.discrepancy);
    }
}

TEST(cc_coupling_slips_bounds) {
    // 0.5 rad apart from t on: declared at t+21 ms at the latest, not before t+20 ms.
    CrossCheck cc(Tol(0.10));
    uint32_t pos = PosForAngle(1.0);
    const uint64_t t = 3000000;
    for (uint64_t k = 0; k < 100; k++) cc.Update(true, pos, true, se::SsiAngle(pos), t - 100000 + k * 1000);
    uint64_t declared = 0;
    for (uint64_t now = t; now <= t + 30000; now += 1000) {
        se::CrossCheckResult r = cc.Update(true, pos, true, se::SsiAngle(pos) + 0.5, now);
        CHECK(r.exceeded);
        if (r.discrepancy) { declared = now; break; }
    }
    CHECK(declared >= t + 20000);
    CHECK(declared <= t + 21000);
    CHECK_EQ(declared, t + 21000);
}

TEST(cc_brief_disagreement_tolerated) {
    // 0.15 rad for 10 ms, then back within 0.10 -> no discrepancy; and a
    // single good cycle resets the timer.
    CrossCheck cc(Tol(0.10));
    uint32_t pos = PosForAngle(2.0);
    double base = se::SsiAngle(pos);
    uint64_t now = 0;
    for (int rep = 0; rep < 20; rep++) {
        for (int k = 0; k < 10; k++, now += 1000) {
            CHECK(!cc.Update(true, pos, true, base + 0.15, now).discrepancy);
        }
        CHECK(!cc.Update(true, pos, true, base + 0.05, now).discrepancy);
        now += 1000;
    }
    // 19 bad + 1 good + 19 bad: never more than 20 ms continuously
    for (int k = 0; k < 19; k++, now += 1000) CHECK(!cc.Update(true, pos, true, base + 0.15, now).discrepancy);
    CHECK(!cc.Update(true, pos, true, base, now).discrepancy);
    now += 1000;
    for (int k = 0; k < 19; k++, now += 1000) CHECK(!cc.Update(true, pos, true, base + 0.15, now).discrepancy);
}

TEST(cc_tolerance_is_strict) {
    CrossCheck cc(Tol(0.10));
    // exactly at tolerance is not "more than"
    CHECK(!cc.Update(true, 0, true, 0.10, 0).exceeded);
    CHECK(cc.Update(true, 0, true, 0.1000001, 1000).exceeded);
    CHECK(cc.WithinTolerance(0, 0.10));
    CHECK(!cc.WithinTolerance(0, 0.1000001));
    CHECK(!cc.WithinTolerance(0, __builtin_nan("")));
}

TEST(cc_suspended_while_channel_invalid) {
    // Channels 0.5 rad apart for 15 ms, then the external channel becomes
    // invalid: no discrepancy for that episode.
    CrossCheck cc(Tol(0.10));
    uint32_t pos = PosForAngle(1.0);
    double bad = se::SsiAngle(pos) + 0.5;
    uint64_t now = 0;
    for (int k = 0; k < 15; k++, now += 1000) CHECK(!cc.Update(true, pos, true, bad, now).discrepancy);
    for (int k = 0; k < 100; k++, now += 1000) {
        se::CrossCheckResult r = cc.Update(true, pos, false, bad, now);
        CHECK(!r.evaluated);
        CHECK(!r.discrepancy);
    }
    // Both valid again: the timer restarts from zero (needs > 20 ms again).
    uint64_t start = now;
    uint64_t declared = 0;
    for (int k = 0; k < 40; k++, now += 1000) {
        if (cc.Update(true, pos, true, bad, now).discrepancy) { declared = now; break; }
    }
    CHECK_EQ(declared - start, 21000u);
    // SSI invalid also suspends
    CrossCheck cc2(Tol(0.10));
    CHECK(!cc2.Update(false, pos, true, bad, 0).evaluated);
}

TEST(cc_reversed_direction_with_offset) {
    se::CrossCheckParams p = Tol(0.10);
    CrossCheck cc(p);
    // YAW_SIGN -1, offset 0.5, yaw 0.25 -> theta_ext 0.25 matches SSI at 0.25 rad
    double ext = se::MapYaw(0.25, -1, 0.5);
    uint32_t pos = PosForAngle(0.25);
    CHECK(!cc.Update(true, pos, true, ext, 0).exceeded);
}

TEST(cc_whole_turn_blind_spot) {
    // Documented limitation: an SSI position exactly one turn (4096 counts)
    // away from where yaw places it is NOT detected.
    CrossCheck cc(Tol(0.10));
    uint32_t pos = PosForAngle(1.0, 10);
    uint32_t oneTurnOff = pos + 4096;
    double ext = se::SsiAngle(pos);
    for (uint64_t t = 0; t < 100000; t += 1000) {
        se::CrossCheckResult r = cc.Update(true, oneTurnOff, true, ext, t);
        CHECK(!r.exceeded);
        CHECK(!r.discrepancy);
    }
}

// ------------------------------------------- add-runtime-cross-tolerance 2.3

TEST(cc_tightened_below_present_distance) {
    // Running, channels 0.08 rad apart for 1 s at tolerance 0.10; tightened to
    // 0.05 at t: discrepancy at t + 21 ms at the latest (CrossCheck alone; the
    // monitor adds at most 2 ms of apply latency).
    CrossCheck cc(Tol(0.10));
    uint32_t pos = PosForAngle(1.0);
    double ext = se::SsiAngle(pos) + 0.08;
    uint64_t now = 0;
    for (; now <= 1000000; now += 1000) CHECK(!cc.Update(true, pos, true, ext, now).exceeded);
    const uint64_t t = now;
    cc.SetTolerance(0.05);
    CHECK(cc.Tolerance() == 0.05);
    uint64_t declared = 0;
    for (; now <= t + 30000; now += 1000) {
        se::CrossCheckResult r = cc.Update(true, pos, true, ext, now);
        CHECK(r.exceeded);
        if (r.discrepancy) { declared = now; break; }
    }
    CHECK(declared > t + 20000);
    CHECK(declared <= t + 21000);
}

TEST(cc_tolerance_change_does_not_reset_timer) {
    // 0.15 rad apart; exceeded at 0.10 for 15 ms, then tightened to 0.12: the
    // timer keeps running from the first exceeded cycle.
    CrossCheck cc(Tol(0.10));
    uint32_t pos = PosForAngle(1.0);
    double ext = se::SsiAngle(pos) + 0.15;
    const uint64_t start = 500000;
    uint64_t now = start;
    for (int k = 0; k < 15; k++, now += 1000) CHECK(!cc.Update(true, pos, true, ext, now).discrepancy);
    cc.SetTolerance(0.12);
    uint64_t declared = 0;
    for (int k = 0; k < 30; k++, now += 1000) {
        if (cc.Update(true, pos, true, ext, now).discrepancy) { declared = now; break; }
    }
    CHECK_EQ(declared, start + 21000);
}

TEST(cc_loosened_above_distance_is_within_tolerance) {
    // Loosening to above the present distance makes the next cycle "within
    // tolerance", which (as for any good cycle) resets the timer.
    CrossCheck cc(Tol(0.10));
    uint32_t pos = PosForAngle(1.0);
    double ext = se::SsiAngle(pos) + 0.15;
    uint64_t now = 0;
    for (int k = 0; k < 10; k++, now += 1000) CHECK(cc.Update(true, pos, true, ext, now).exceeded);
    cc.SetTolerance(0.20);
    CHECK(!cc.Update(true, pos, true, ext, now).exceeded);
    CHECK(cc.WithinTolerance(pos, ext));
}
