// firmware/hal_circle.cpp
#include "firmware/hal_circle.h"
#include "core/config.h"
#include <circle/bcm2712.h>
#include <circle/bcm2835.h>
#include <circle/memio.h>
#include <circle/synchronize.h>
#include <circle/timer.h>

namespace se {

// RP1 RIO registers for GPIO bank 0 (pins 0..27), as in circle/lib/gpiopin2712.cpp.
static constexpr uintptr RIO_OUT_SET = ARM_GPIO0_RIO_BASE + 0x2000;
static constexpr uintptr RIO_OUT_CLR = ARM_GPIO0_RIO_BASE + 0x3000;
static constexpr uintptr RIO_IN      = ARM_GPIO0_RIO_BASE + 0x0008;

static_assert(cfg::GPIO_RELAY < 28 && cfg::GPIO_SSI_CLOCK < 28 && cfg::GPIO_SSI_DATA < 28,
              "raw GPIO access assumes bank 0");

void GpioRawSet(unsigned pin) { write32(RIO_OUT_SET, 1u << pin); }
void GpioRawClear(unsigned pin) { write32(RIO_OUT_CLR, 1u << pin); }
unsigned GpioRawRead(unsigned pin) { return (read32(RIO_IN) >> pin) & 1u; }

void RelayForceLow() {
    GpioRawClear(cfg::GPIO_RELAY);
    DataSyncBarrier();
}

void WatchdogArmRaw(unsigned seconds) {
    write32(ARM_PM_WDOG, ARM_PM_PASSWD | ((seconds << 16) & ARM_PM_WDOG_TIME));
    write32(ARM_PM_RSTC, ARM_PM_PASSWD | ARM_PM_RSTC_REBOOT | (read32(ARM_PM_RSTC) & ARM_PM_RSTC_CLEAR));
    DataSyncBarrier();
}

void GpioPreload() {
    GpioRawClear(cfg::GPIO_RELAY);       // relay latch low before OE is enabled
    GpioRawSet(cfg::GPIO_SSI_CLOCK);     // SSI clock idles high
    DataSyncBarrier();
}

void BusyWaitNs(unsigned ns) {
    u64 freq, start, now;
    asm volatile("mrs %0, CNTFRQ_EL0" : "=r"(freq));
    asm volatile("isb; mrs %0, CNTPCT_EL0" : "=r"(start));
    u64 ticks = ((u64)ns * freq + 999999999u) / 1000000000u;
    do {
        asm volatile("isb; mrs %0, CNTPCT_EL0" : "=r"(now));
    } while (now - start < ticks);
}

uint64_t CircleClock::NowUs() { return CTimer::GetClockTicks64(); }

// ------------------------------------------------------------ SSI

BitBangSsiPort::BitBangSsiPort()
    : m_clock(cfg::GPIO_SSI_CLOCK, GPIOModeOutput),
      m_data(cfg::GPIO_SSI_DATA, GPIOModeInput) {
    m_clock.Write(HIGH);
}

void BitBangSsiPort::ReadFrame(SsiRawFrame *out) {
    const unsigned half = cfg::SSI_CLOCK_HALF_NS;
    const unsigned clk = cfg::GPIO_SSI_CLOCK;
    const unsigned dat = cfg::GPIO_SSI_DATA;
    u64 t0 = CTimer::GetClockTicks64();

    out->idleHigh = GpioRawRead(dat) != 0;      // 1. line idle check
    uint32_t bits = 0;
    unsigned n = 0;
    for (; n < cfg::SSI_FRAME_BITS; n++) {      // 2. exactly 25 clock pulses
        GpioRawClear(clk);
        BusyWaitNs(half);
        GpioRawSet(clk);
        BusyWaitNs(half);
        bits = (bits << 1) | GpioRawRead(dat);
    }
    BusyWaitNs(cfg::SSI_MONOFLOP_SAMPLE_NS);    // 3. monoflop window (2..8 us)
    out->monoflopLow = GpioRawRead(dat) == 0;

    out->bits = bits;
    out->nbits = (uint8_t)n;
    out->durationUs = (uint32_t)(CTimer::GetClockTicks64() - t0);
}

// ------------------------------------------------------------ relay

GpioRelay::GpioRelay() : m_pin(cfg::GPIO_RELAY, GPIOModeOutput) {
    m_pin.Write(LOW);
}

void GpioRelay::Write(bool energise) {
    if (energise) GpioRawSet(cfg::GPIO_RELAY);
    else GpioRawClear(cfg::GPIO_RELAY);
    DataSyncBarrier();
}

bool GpioRelay::ReadBack() {
    BusyWaitNs(2000);  // let the pad input synchroniser follow the new level
    return GpioRawRead(cfg::GPIO_RELAY) != 0;
}

} // namespace se
