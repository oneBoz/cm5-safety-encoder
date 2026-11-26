// Task 4.1: ExtChannel - timeout bound, disconnect, first message after
// reconnect, pitch never affecting validity, yaw mapping.
#include "test.h"
#include "core/ext_channel.h"

using se::ExtChannel;
using se::ExtInput;
using se::ExtInvalid;

namespace {
ExtInput Connected(uint64_t rx, double yaw = 0.5, double pitch = 0.1) {
    ExtInput in{};
    in.connected = true;
    in.hasSample = true;
    in.rxTimeUs = rx;
    in.yaw = yaw;
    in.pitch = pitch;
    return in;
}
} // namespace

TEST(ext_channel_valid_when_fresh) {
    ExtChannel ch;
    se::ExtStatus s = ch.Update(Connected(1000000), 1000500);
    CHECK(s.valid);
    CHECK(s.reason == ExtInvalid::None);
    CHECK(s.yaw == 0.5);
    CHECK(s.pitch == 0.1);
}

TEST(ext_channel_timeout_51ms_bound) {
    // Publisher stalls after the last accepted message at t0; the safety
    // cycle runs every 1 ms. Valid up to and including t0 + 50 ms, invalid
    // with ext-timeout at the first cycle after that, i.e. <= t0 + 51 ms.
    ExtChannel ch;
    const uint64_t t0 = 5000000;
    ExtInput in = Connected(t0);
    uint64_t firstInvalid = 0;
    for (uint64_t t = t0; t <= t0 + 60000; t += 1000) {
        se::ExtStatus s = ch.Update(in, t);
        if (!s.valid) {
            CHECK(s.reason == ExtInvalid::Timeout);
            firstInvalid = t;
            break;
        }
    }
    CHECK_EQ(firstInvalid, t0 + 51000);
    CHECK(ch.Update(in, t0 + 50000).valid);
    CHECK(!ch.Update(in, t0 + 50001).valid);
    // Cycles phase-shifted against the message: still never later than 51 ms.
    for (uint64_t phase = 0; phase < 1000; phase += 100) {
        uint64_t first = 0;
        for (uint64_t t = t0 + phase; t <= t0 + 60000; t += 1000) {
            if (!ch.Update(in, t).valid) { first = t; break; }
        }
        CHECK(first > t0 + 50000 && first <= t0 + 51000);
    }
}

TEST(ext_channel_disconnect_next_cycle) {
    ExtChannel ch;
    ExtInput in = Connected(1000000);
    CHECK(ch.Update(in, 1001000).valid);
    in.connected = false;  // core 0 publishes the disconnect
    se::ExtStatus s = ch.Update(in, 1002000);
    CHECK(!s.valid);
    CHECK(s.reason == ExtInvalid::Disconnected);
    CHECK(s.yaw == 0.5);   // last values still reported
}

TEST(ext_channel_first_message_after_reconnect) {
    ExtChannel ch;
    ExtInput in = Connected(1000000);
    in.connected = true;
    in.hasSample = false;  // reconnected, nothing accepted yet
    se::ExtStatus s = ch.Update(in, 1000100);
    CHECK(!s.valid);
    CHECK(s.reason == ExtInvalid::NoData);
    // even though the old rx time would look fresh
    in.hasSample = true;
    in.rxTimeUs = 1000200;
    CHECK(ch.Update(in, 1000300).valid);
}

TEST(ext_channel_pitch_never_affects_validity) {
    ExtChannel ch;
    for (double p = -3.0; p <= 3.0; p += 0.25) {
        se::ExtStatus s = ch.Update(Connected(2000000, 0.5, p), 2001000);
        CHECK(s.valid);
        CHECK(s.pitch == p);
    }
    // and an invalid channel stays invalid whatever pitch is
    ExtInput in = Connected(2000000, 0.5, 0.0);
    in.connected = false;
    CHECK(!ch.Update(in, 2001000).valid);
}

TEST(ext_channel_future_timestamp_fails_safe) {
    ExtChannel ch;
    CHECK(ch.Update(Connected(1000500), 1000000).valid);   // small skew tolerated
    se::ExtStatus s = ch.Update(Connected(1100000), 1000000);
    CHECK(!s.valid);
    CHECK(s.reason == ExtInvalid::Timeout);
}

TEST(ext_channel_yaw_mapping) {
    CHECK_NEAR(se::MapYaw(1.5708, 1, 0.0), 1.5708, 1e-15);
    // Spec: YAW_SIGN = -1, YAW_OFFSET_RAD = 0.5, yaw 0.25 -> 0.25
    CHECK_NEAR(se::MapYaw(0.25, -1, 0.5), 0.25, 1e-15);
    se::ExtChannelParams p;
    p.yawSign = -1;
    p.yawOffsetRad = 0.5;
    ExtChannel ch(p);
    CHECK_NEAR(ch.Update(Connected(0, 0.25), 0).thetaExt, 0.25, 1e-15);
}
