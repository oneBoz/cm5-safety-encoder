// Tasks 3.1 / 3.2: HAL interfaces compile with fakes; SSI frame decoding and
// per-frame checks.
#include "test.h"
#include "fakes.h"
#include "core/ssi_frame.h"

using se::SsiInvalid;

TEST(hal_fakes_compile_and_work) {
    setest::FakeSsiPort port;
    setest::FakeRelay relay;
    setest::FakeClock clock;
    setest::FakeWatchdog wd;
    se::ISsiPort &p = port;
    se::IRelayOutput &r = relay;
    se::IClock &c = clock;
    se::IWatchdog &w = wd;
    se::SsiRawFrame f{};
    port.next = setest::CleanFrame(1234);
    p.ReadFrame(&f);
    CHECK_EQ(f.nbits, 25);
    r.Write(true);
    CHECK(r.ReadBack());
    clock.now = 77;
    CHECK_EQ(c.NowUs(), 77u);
    w.Kick();
    CHECK_EQ(wd.kicks, 1);
}

TEST(ssi_known_position_decoded) {
    // Spec: bits 0x012ABC then S = 0 -> 76476 (MT 18, ST 2748).
    se::SsiFrameResult r = se::DecodeSsiFrame(setest::CleanFrame(0x012ABC));
    CHECK(r.valid);
    CHECK(r.reason == SsiInvalid::None);
    CHECK_EQ(r.position, 76476u);
    CHECK_EQ(r.multiturn, 18);
    CHECK_EQ(r.singleturn, 2748);
    CHECK(!r.statusBit);
}

TEST(ssi_bit_order_msb_first) {
    // The first received bit is the multiturn MSB.
    se::SsiRawFrame f = setest::CleanFrame(0);
    f.bits = 1u << 24;  // first of 25 bits set
    se::SsiFrameResult r = se::DecodeSsiFrame(f);
    CHECK(r.valid);
    CHECK_EQ(r.position, 0x800000u);
    CHECK_EQ(r.multiturn, 2048);
    se::SsiFrameResult max = se::DecodeSsiFrame(setest::CleanFrame(0xFFFFFF));
    CHECK_EQ(max.position, 16777215u);
    CHECK_EQ(max.multiturn, 4095);
    CHECK_EQ(max.singleturn, 4095);
}

TEST(ssi_truncated_frame_rejected) {
    for (uint8_t n = 0; n < 25; n++) {
        se::SsiRawFrame f = setest::CleanFrame(76476);
        f.nbits = n;
        se::SsiFrameResult r = se::DecodeSsiFrame(f);
        CHECK(!r.valid);
        CHECK(r.reason == SsiInvalid::Truncated);
    }
    se::SsiRawFrame f = setest::CleanFrame(76476);
    f.nbits = 26;
    CHECK(se::DecodeSsiFrame(f).reason == SsiInvalid::Truncated);
}

TEST(ssi_idle_low_rejected) {
    se::SsiRawFrame f = setest::CleanFrame(76476);
    f.idleHigh = false;  // stuck-low data line
    se::SsiFrameResult r = se::DecodeSsiFrame(f);
    CHECK(!r.valid);
    CHECK(r.reason == SsiInvalid::IdleLow);
}

TEST(ssi_no_monoflop_rejected) {
    se::SsiFrameResult r = se::DecodeSsiFrame(setest::UnpluggedFrame());
    CHECK(!r.valid);
    CHECK(r.reason == SsiInvalid::NoMonoflop);
}

TEST(ssi_status_bit_rejected) {
    se::SsiFrameResult r = se::DecodeSsiFrame(setest::CleanFrame(76476, true));
    CHECK(!r.valid);
    CHECK(r.reason == SsiInvalid::StatusBit);
    CHECK(r.statusBit);
}

TEST(ssi_clean_frame_passes) {
    se::SsiFrameResult r = se::DecodeSsiFrame(setest::CleanFrame(100000));
    CHECK(r.valid);
    CHECK(r.reason == SsiInvalid::None);
    CHECK_EQ(r.position, 100000u);
}
