// Host fakes for core/hal.h and helpers to build raw SSI frames.
#ifndef SE_TEST_FAKES_H
#define SE_TEST_FAKES_H

#include "core/hal.h"

namespace setest {

// A clean 25-bit frame carrying 'position' with status bit S.
inline se::SsiRawFrame CleanFrame(uint32_t position, bool s = false) {
    se::SsiRawFrame f{};
    f.bits = ((position & 0xFFFFFFu) << 1) | (s ? 1u : 0u);
    f.nbits = 25;
    f.idleHigh = true;
    f.monoflopLow = true;
    f.durationUs = 130;
    return f;
}

// Encoder unplugged: fail-safe receiver reads the data line permanently high.
inline se::SsiRawFrame UnpluggedFrame() {
    se::SsiRawFrame f{};
    f.bits = 0x1FFFFFFu;
    f.nbits = 25;
    f.idleHigh = true;
    f.monoflopLow = false;
    return f;
}

struct FakeSsiPort : se::ISsiPort {
    se::SsiRawFrame next = CleanFrame(0);
    int reads = 0;
    void ReadFrame(se::SsiRawFrame *out) override { *out = next; reads++; }
};

struct FakeRelay : se::IRelayOutput {
    bool level = false;
    bool stuckHigh = false;
    bool stuckLow = false;
    void Write(bool e) override { level = e; }
    bool ReadBack() override { return stuckHigh ? true : (stuckLow ? false : level); }
};

struct FakeClock : se::IClock {
    uint64_t now = 0;
    uint64_t NowUs() override { return now; }
};

struct FakeWatchdog : se::IWatchdog {
    int kicks = 0;
    void Kick() override { kicks++; }
};

} // namespace setest

#endif
