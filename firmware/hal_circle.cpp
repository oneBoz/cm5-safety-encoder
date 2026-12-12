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
static_assert(!cfg::ZONE_INHIBIT || (cfg::GPIO_INHIBIT < 28 && cfg::GPIO_EL_SSI_DATA < 28 &&
                                     cfg::GPIO_EL_SSI_CLOCK < 28),
              "raw GPIO access assumes bank 0 (zone pins)");

void GpioRawSet(unsigned pin) { write32(RIO_OUT_SET, 1u << pin); }
void GpioRawClear(unsigned pin) { write32(RIO_OUT_CLR, 1u << pin); }
unsigned GpioRawRead(unsigned pin) { return (read32(RIO_IN) >> pin) & 1u; }

void RelayForceLow() {
    GpioRawClear(cfg::GPIO_RELAY);
    if (cfg::ZONE_INHIBIT) GpioRawClear(cfg::GPIO_INHIBIT);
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
    if (cfg::ZONE_INHIBIT) {
        GpioRawClear(cfg::GPIO_INHIBIT); // inhibit latch low (= inhibit) before OE
        if (!cfg::EL_SSI_SHARED_CLOCK) GpioRawSet(cfg::GPIO_EL_SSI_CLOCK);
    }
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

BitBangSsiPort::BitBangSsiPort(unsigned clockPin, unsigned dataPin, unsigned dataPin2)
    : m_clk(clockPin), m_dat(dataPin), m_dat2(dataPin2),
      m_clock(clockPin, GPIOModeOutput), m_data(dataPin, GPIOModeInput) {
    if (m_dat2 != NO_PIN) {
        m_data2.AssignPin(m_dat2);
        m_data2.SetMode(GPIOModeInput);
    }
    m_clock.Write(HIGH);
}

void BitBangSsiPort::ReadFrame(SsiRawFrame *out) { ReadFramePair(out, nullptr); }

void BitBangSsiPort::ReadFramePair(SsiRawFrame *out, SsiRawFrame *out2) {
    const unsigned half = cfg::SSI_CLOCK_HALF_NS;
    const unsigned clk = m_clk, dat = m_dat;
    const bool two = out2 != nullptr && m_dat2 != NO_PIN;
    const unsigned dat2 = two ? m_dat2 : dat;
    u64 t0 = CTimer::GetClockTicks64();

    unsigned in = read32(RIO_IN);
    out->idleHigh = ((in >> dat) & 1u) != 0;    // 1. line idle check
    bool idle2 = ((in >> dat2) & 1u) != 0;
    uint32_t bits = 0, bits2 = 0;
    unsigned n = 0;
    for (; n < cfg::SSI_FRAME_BITS; n++) {      // 2. exactly 25 clock pulses
        GpioRawClear(clk);
        BusyWaitNs(half);
        GpioRawSet(clk);
        BusyWaitNs(half);
        in = read32(RIO_IN);                    // both data lines on the same edge
        bits = (bits << 1) | ((in >> dat) & 1u);
        bits2 = (bits2 << 1) | ((in >> dat2) & 1u);
    }
    BusyWaitNs(cfg::SSI_MONOFLOP_SAMPLE_NS);    // 3. monoflop window (2..8 us)
    in = read32(RIO_IN);
    out->monoflopLow = ((in >> dat) & 1u) == 0;

    out->bits = bits;
    out->nbits = (uint8_t)n;
    out->durationUs = (uint32_t)(CTimer::GetClockTicks64() - t0);
    if (two) {
        out2->idleHigh = idle2;
        out2->monoflopLow = ((in >> dat2) & 1u) == 0;
        out2->bits = bits2;
        out2->nbits = (uint8_t)n;
        out2->durationUs = out->durationUs;
    }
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

// ------------------------------------------------------------ inhibit

GpioInhibit::GpioInhibit() : m_pin(cfg::GPIO_INHIBIT, GPIOModeOutput) {
    m_pin.Write(LOW);
    // Circle turns the pad pull off for outputs. Keep the internal pull-down on
    // as well as the external 10 kOhm one, so the pin reads low (inhibit)
    // whenever it is not actively driven high (spec "passive safe state").
    m_pin.SetPullMode(GPIOPullModeDown);
}

void GpioInhibit::Write(bool allowed) {
    if (allowed) GpioRawSet(cfg::GPIO_INHIBIT);
    else GpioRawClear(cfg::GPIO_INHIBIT);
    DataSyncBarrier();
}

bool GpioInhibit::ReadBack() {
    BusyWaitNs(2000);  // let the pad input synchroniser follow the new level
    return GpioRawRead(cfg::GPIO_INHIBIT) != 0;
}

} // namespace se
