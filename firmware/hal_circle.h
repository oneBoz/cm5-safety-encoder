// firmware/hal_circle.h - Circle implementations of core/hal.h (design D1, D2, D12).
#ifndef SE_HAL_CIRCLE_H
#define SE_HAL_CIRCLE_H

#include "core/hal.h"
#include <circle/bcmwatchdog.h>
#include <circle/gpiopin.h>
#include <circle/types.h>

namespace se {

// Register-level GPIO access (RP1 RIO block, bank 0). Lock-free and usable
// from any core and from the panic handler.
void GpioRawSet(unsigned pin);
void GpioRawClear(unsigned pin);
unsigned GpioRawRead(unsigned pin);

// Drives the relay GPIO low without any Circle object (panic handler).
void RelayForceLow();

// Arms the BCM watchdog with raw register writes (no locks), so the board
// restarts after a fatal error. Used by the panic handler.
void WatchdogArmRaw(unsigned seconds);

// Preloads the output latches before the pins are switched to output, so
// the relay pin never becomes an output-high and the SSI clock starts idle
// high. Call before constructing the port and relay objects.
void GpioPreload();

// Busy-wait using the ARM generic counter (CNTPCT_EL0).
void BusyWaitNs(unsigned ns);

class CircleClock : public IClock {
public:
    uint64_t NowUs() override;
};

// Bit-banged SSI master: clock out on GPIO11, data in on GPIO9, 200 kHz,
// exactly 25 clock pulses per frame.
class BitBangSsiPort : public ISsiPort {
public:
    BitBangSsiPort();
    void ReadFrame(SsiRawFrame *out) override;

private:
    CGPIOPin m_clock;
    CGPIOPin m_data;
};

// Relay output on GPIO17 (energised = high), output-low at start.
class GpioRelay : public IRelayOutput {
public:
    GpioRelay();
    void Write(bool energise) override;
    bool ReadBack() override;

private:
    CGPIOPin m_pin;
};

// BCM watchdog, started and retriggered only from core 1.
class CircleWatchdog : public IWatchdog {
public:
    explicit CircleWatchdog(unsigned timeoutSeconds) : m_timeout(timeoutSeconds) {}
    void Kick() override {
#ifndef SE_DIAG_NO_WATCHDOG
        m_wd.Start(m_timeout);
#endif
    }

private:
    CBcmWatchdog m_wd;
    unsigned m_timeout;
};

} // namespace se

#endif
