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
    SafetyCore(BitBangSsiPort *ssi, GpioRelay *relay);
    void Run();  // never returns

private:
    BitBangSsiPort *m_ssi;
    GpioRelay      *m_relay;
    CircleClock     m_clock;
    CircleWatchdog  m_watchdog;
    Monitor         m_monitor;
};

} // namespace se

#endif
