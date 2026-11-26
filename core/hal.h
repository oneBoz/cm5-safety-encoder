// core/hal.h - thin hardware interface between the pure safety logic and the
// Circle firmware (design D3). Host tests implement these with fakes.
#ifndef SE_HAL_H
#define SE_HAL_H

#include <stdint.h>

namespace se {

// One SSI acquisition as captured by the port (design D2):
//   1. sample the data line before the first clock      -> idleHigh
//   2. 25 x (clock low, wait, clock high, wait, sample)  -> bits / nbits
//   3. wait ~4 us after the last clock, sample           -> monoflopLow
struct SsiRawFrame {
    uint32_t bits;        // captured bits, first bit received is the MSB of
                          // the nbits-wide value (24 position bits, then S)
    uint8_t  nbits;       // number of bits actually captured (25 expected)
    bool     idleHigh;    // data line high immediately before the frame
    bool     monoflopLow; // data line low in the 2..8 us monoflop window
    uint32_t durationUs;  // acquisition time, diagnostics only
};

class ISsiPort {
public:
    // Acquires one frame. Always fills *out; an interrupted acquisition
    // reports nbits < 25.
    virtual void ReadFrame(SsiRawFrame *out) = 0;
protected:
    ~ISsiPort() = default;
};

class IRelayOutput {
public:
    virtual void Write(bool energise) = 0;  // true = GPIO high = relay energised
    virtual bool ReadBack() = 0;            // actual GPIO level
protected:
    ~IRelayOutput() = default;
};

class IClock {
public:
    virtual uint64_t NowUs() = 0;           // monotonic, 1 MHz
protected:
    ~IClock() = default;
};

class IWatchdog {
public:
    virtual void Kick() = 0;
protected:
    ~IWatchdog() = default;
};

} // namespace se

#endif
