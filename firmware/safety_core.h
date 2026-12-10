// firmware/safety_core.h - the 1 ms safety cycle on core 1 (design D4).
// No interrupts, no networking, no direct logging: results leave core 1
// only through g_Shared (snapshot mailbox and event ring).
#ifndef SE_SAFETY_CORE_H
#define SE_SAFETY_CORE_H

#include "core/monitor.h"
#include "firmware/hal_circle.h"

namespace se {

class SafetyCore {
public:
    // Zone build: ssiEl is the elevation port (nullptr with a shared clock:
    // ssi then reads both data lines), inhibit the inhibit output.
    SafetyCore(BitBangSsiPort *ssi, GpioRelay *relay, BitBangSsiPort *ssiEl = nullptr,
               GpioInhibit *inhibit = nullptr);
    void Run();  // never returns

private:
    BitBangSsiPort *m_ssi;
    GpioRelay      *m_relay;
    BitBangSsiPort *m_ssiEl;
    GpioInhibit    *m_inhibit;
    CircleClock     m_clock;
    CircleWatchdog  m_watchdog;
    Monitor         m_monitor;
};

} // namespace se

#endif
