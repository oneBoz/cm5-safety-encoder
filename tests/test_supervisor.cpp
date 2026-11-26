// Task 5.3: Supervisor - cycle gap, output readback, core-0 heartbeat.
#include "test.h"
#include "core/supervisor.h"
#include <random>

using se::Supervisor;
using se::TripReason;

TEST(sup_cycle_delayed_2500us) {
    Supervisor s;
    s.CycleStart(1000000, 0);
    CHECK(!s.OverrunThisCycle());
    s.CycleStart(1001000, 0);
    CHECK(!s.OverrunThisCycle());
    s.CycleStart(1003500, 0);  // 2.5 ms after the previous start
    CHECK(s.OverrunThisCycle());
    CHECK_EQ(s.LastGapUs(), 2500u);
    s.CycleStart(1004500, 0);
    CHECK(!s.OverrunThisCycle());  // event, reported in that cycle
    // exactly 2000 us is not "more than 2 ms"
    s.CycleStart(1006500, 0);
    CHECK(!s.OverrunThisCycle());
    s.CycleStart(1008501, 0);
    CHECK(s.OverrunThisCycle());
}

TEST(sup_normal_timing_60000_cycles) {
    // 60 s of cycles at 1 ms +-0.2 ms: no overrun.
    Supervisor s;
    std::mt19937 rng(1);
    std::uniform_int_distribution<int> jitter(-200, 200);
    uint64_t nominal = 0;
    uint32_t hb = 0;
    int overruns = 0;
    for (int i = 0; i < 60000; i++) {
        nominal += 1000;
        if (i % 7 == 0) hb++;
        s.CycleStart(nominal + (uint64_t)(jitter(rng) + 200), hb);
        if (s.OverrunThisCycle()) overruns++;
        CHECK(!s.NetStale());
    }
    CHECK_EQ(overruns, 0);
    CHECK(s.MaxGapUs() <= 1400);
}

TEST(sup_output_mismatch_both_directions) {
    Supervisor s;
    CHECK(s.CheckOutput(false, false) == TripReason::None);
    CHECK(s.CheckOutput(true, true) == TripReason::None);
    CHECK(s.CheckOutput(false, true) == TripReason::OutputMismatch);  // shorted high
    CHECK(s.OutputMismatch());
    CHECK(s.CheckOutput(true, false) == TripReason::OutputMismatch);  // stuck low
    CHECK(s.CheckOutput(false, false) == TripReason::None);
    CHECK(!s.OutputMismatch());
}

TEST(sup_heartbeat_101ms_bound) {
    // Core 0 stops at t0 (last heartbeat change). net-stale must be reported
    // no later than 101 ms after, and not at or before 100 ms.
    Supervisor s;
    const uint64_t t0 = 2000000;
    uint32_t hb = 0;
    for (uint64_t t = t0 - 50000; t <= t0; t += 1000) s.CycleStart(t, ++hb);
    uint64_t stale = 0;
    for (uint64_t t = t0 + 1000; t <= t0 + 200000; t += 1000) {
        s.CycleStart(t, hb);  // frozen
        if (s.NetStale()) { stale = t; break; }
    }
    CHECK_EQ(stale, t0 + 101000);
    // resumes: no longer stale
    s.CycleStart(stale + 1000, hb + 1);
    CHECK(!s.NetStale());
}
