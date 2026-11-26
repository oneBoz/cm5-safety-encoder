// Task 3.3: EncoderMonitor - every scenario in specs/encoder-acquisition.
#include "test.h"
#include "fakes.h"
#include "core/encoder_monitor.h"

using se::EncoderMonitor;
using se::EncoderStatus;
using se::SsiInvalid;
using setest::CleanFrame;

namespace {
// Brings a monitor to trusted at 'pos' (two agreeing frames).
void Establish(EncoderMonitor &m, uint32_t pos) {
    m.Update(CleanFrame(pos));
    m.Update(CleanFrame(pos));
}
} // namespace

TEST(enc_mod_distance) {
    CHECK_EQ(se::SsiModDistance(100000, 165536), 65536u);
    CHECK_EQ(se::SsiModDistance(16777200, 20), 36u);
    CHECK_EQ(se::SsiModDistance(20, 16777200), 36u);
    CHECK_EQ(se::SsiModDistance(0, 8388608), 8388608u);
    CHECK_EQ(se::SsiModDistance(5, 5), 0u);
}

TEST(enc_startup_needs_two_frames) {
    EncoderMonitor m;
    EncoderStatus s = m.Update(CleanFrame(100000));
    CHECK(!s.trusted);
    CHECK(s.frameValid);
    s = m.Update(CleanFrame(100100));  // second agrees within 300
    CHECK(s.trusted);
    CHECK_EQ(s.position, 100100u);
}

TEST(enc_startup_disagreeing_pair_restarts) {
    EncoderMonitor m;
    m.Update(CleanFrame(100000));
    EncoderStatus s = m.Update(CleanFrame(100301));  // 301 > 300
    CHECK(!s.trusted);
    s = m.Update(CleanFrame(100302));
    CHECK(s.trusted);
    CHECK_EQ(s.position, 100302u);
}

TEST(enc_startup_needs_consecutive_frames) {
    EncoderMonitor m;
    m.Update(CleanFrame(100000));
    m.Update(setest::UnpluggedFrame());  // breaks the pair
    EncoderStatus s = m.Update(CleanFrame(100000));
    CHECK(!s.trusted);
    s = m.Update(CleanFrame(100000));
    CHECK(s.trusted);
}

TEST(enc_corrupted_large_jump) {
    EncoderMonitor m;
    Establish(m, 100000);
    EncoderStatus s = m.Update(CleanFrame(165536));
    CHECK(!s.frameValid);
    CHECK(s.frameReason == SsiInvalid::Jump);
    CHECK(s.trusted);                // single glitch: still trusted
    CHECK_EQ(s.position, 100000u);   // trusted position stays
    CHECK_EQ(m.Counters().jump, 1u);
}

TEST(enc_normal_motion_accepted) {
    EncoderMonitor m;
    Establish(m, 100000);
    EncoderStatus s = m.Update(CleanFrame(100150));
    CHECK(s.frameValid);
    CHECK(s.trusted);
    CHECK_EQ(s.position, 100150u);
    s = m.Update(CleanFrame(100450));  // exactly 300: still plausible
    CHECK(s.frameValid);
    s = m.Update(CleanFrame(100751));  // 301: jump
    CHECK(!s.frameValid);
    CHECK(s.frameReason == SsiInvalid::Jump);
}

TEST(enc_movement_across_wrap) {
    EncoderMonitor m;
    Establish(m, 16777200);
    EncoderStatus s = m.Update(CleanFrame(20));
    CHECK(s.frameValid);
    CHECK(s.trusted);
    CHECK_EQ(s.position, 20u);
    s = m.Update(CleanFrame(16777200));  // and back
    CHECK(s.frameValid);
}

TEST(enc_single_glitch_tolerated) {
    EncoderMonitor m;
    Establish(m, 50000);
    EncoderStatus s = m.Update(setest::UnpluggedFrame());
    CHECK(!s.frameValid);
    CHECK(!s.faultDeclared);
    CHECK(s.trusted);
    CHECK_EQ(s.position, 50000u);
    s = m.Update(CleanFrame(50010));
    CHECK(s.frameValid);
    CHECK(!s.faultDeclared);
    CHECK(s.trusted);
    CHECK_EQ(m.Counters().invalidFrames, 1u);
    CHECK_EQ(m.Counters().noMonoflop, 1u);
    // two glitches in a row, then good: still no fault
    m.Update(setest::UnpluggedFrame());
    m.Update(setest::UnpluggedFrame());
    s = m.Update(CleanFrame(50020));
    CHECK(!s.faultDeclared);
    CHECK(s.trusted);
    CHECK_EQ(m.Counters().faultsDeclared, 0u);
}

TEST(enc_cable_cut_fault_on_third_frame) {
    EncoderMonitor m;
    Establish(m, 50000);
    EncoderStatus s1 = m.Update(setest::UnpluggedFrame());  // t
    EncoderStatus s2 = m.Update(setest::UnpluggedFrame());  // t+1 ms
    EncoderStatus s3 = m.Update(setest::UnpluggedFrame());  // t+2 ms
    CHECK(!s1.faultDeclared && s1.trusted);
    CHECK(!s2.faultDeclared && s2.trusted);
    CHECK(s3.faultDeclared);
    CHECK(s3.newFault);
    CHECK(!s3.trusted);
    EncoderStatus s4 = m.Update(setest::UnpluggedFrame());
    CHECK(s4.faultDeclared && !s4.newFault && !s4.trusted);
    CHECK_EQ(m.Counters().faultsDeclared, 1u);
    CHECK_EQ(m.Counters().invalidFrames, 4u);
}

TEST(enc_recovery_after_fault_needs_two_frames) {
    EncoderMonitor m;
    Establish(m, 50000);
    for (int i = 0; i < 5; i++) m.Update(setest::UnpluggedFrame());
    EncoderStatus s = m.Update(CleanFrame(70000));
    CHECK(!s.trusted);
    s = m.Update(CleanFrame(70001));
    CHECK(s.trusted);
    CHECK(!s.faultDeclared);
    CHECK_EQ(s.position, 70001u);
}

TEST(enc_each_reason_counted) {
    EncoderMonitor m;
    Establish(m, 1000);
    se::SsiRawFrame f = CleanFrame(1000);
    f.nbits = 10;
    CHECK(m.Update(f).frameReason == SsiInvalid::Truncated);
    m.Update(CleanFrame(1000));
    f = CleanFrame(1000);
    f.idleHigh = false;
    CHECK(m.Update(f).frameReason == SsiInvalid::IdleLow);
    m.Update(CleanFrame(1000));
    CHECK(m.Update(CleanFrame(1000, true)).frameReason == SsiInvalid::StatusBit);
    m.Update(CleanFrame(1000));
    const se::EncoderCounters &c = m.Counters();
    CHECK_EQ(c.truncated, 1u);
    CHECK_EQ(c.idleLow, 1u);
    CHECK_EQ(c.statusBit, 1u);
    CHECK_EQ(c.invalidFrames, 3u);
    CHECK(m.Trusted());
}

TEST(enc_untrusted_from_start_with_no_encoder) {
    EncoderMonitor m;
    EncoderStatus s{};
    for (int i = 0; i < 3; i++) s = m.Update(setest::UnpluggedFrame());
    CHECK(!s.trusted);
    CHECK(s.faultDeclared);
}
