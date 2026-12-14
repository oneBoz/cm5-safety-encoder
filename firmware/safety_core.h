// firmware/safety_core.h - the 1 ms safety cycle on core 1 (design D4).
// No interrupts, no networking, no direct logging: results leave core 1
// only through g_Shared (snapshot mailbox and event ring).
#ifndef SE_SAFETY_CORE_H
#define SE_SAFETY_CORE_H

#include "core/monitor.h"
#include "firmware/hal_circle.h"
#include "firmware/tol_exchange.h"

namespace se {

// Core 1's GPIO objects: created on core 0, used only by core 1 afterwards.
struct Core1Hardware {
    BitBangSsiPort *ssi = nullptr;      // azimuth; with a shared clock also elevation
    ISsiPort       *ssiEl = nullptr;    // elevation on its own clock, or the manual source (zone build)
    GpioRelay      *relay = nullptr;
    GpioInhibit    *inhibit = nullptr;  // zone build only
};

class SafetyCore {
public:
    explicit SafetyCore(const Core1Hardware &hw);
    void Run();  // never returns

private:
    void Start();
    uint64_t WaitNextTick();
    MonitorInputs ReadInputs(uint64_t now);
    void ReadFrames(MonitorInputs *in);
    void ApplyTolRequest();
    void ApplyExtSourceRequest();
    void DriveOutputs(MonitorOutputs *out);
    void Publish(MonitorOutputs *out, uint64_t now);
#ifdef SE_FAULT_HANG_CORE1
    void FaultTestHangCore1(const MonitorOutputs &out, uint64_t now);
#else
    void FaultTestHangCore1(const MonitorOutputs &, uint64_t) {}
#endif

    BitBangSsiPort *m_ssi;
    GpioRelay      *m_relay;
    ISsiPort       *m_ssiEl;
    GpioInhibit    *m_inhibit;
    CircleClock     m_clock;
    CircleWatchdog  m_watchdog;
    Monitor         m_monitor;

    // Cycle state, set by Start().
    ExtInput   m_ext{};        // last good mailbox copy
    TolApplier m_tol;
#if CFG_EXT_SWITCHABLE
    TolApplier m_extSrc;
#endif
    uint32_t   m_lastAck = 0;  // ackRequests seen last cycle
    uint32_t   m_worstUs = 0;  // longest cycle so far
    uint64_t   m_next = 0;     // start of the next cycle
#ifdef SE_FAULT_HANG_CORE1
    uint64_t   m_runSince = 0;
#endif
};

} // namespace se

#endif
