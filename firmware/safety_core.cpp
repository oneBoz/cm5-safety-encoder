// firmware/safety_core.cpp
#include "firmware/safety_core.h"
#include "core/config.h"
#include "firmware/shared_state.h"
#if CFG_ZONE_INHIBIT
#include "firmware/zone_map.h"
#endif

namespace se {

namespace {
MonitorParams CoreParams() {
    MonitorParams p;
#if CFG_ZONE_INHIBIT
    p.zoneMap = &zonemap::Map();
#endif
    return p;
}
} // namespace

SafetyCore::SafetyCore(BitBangSsiPort *ssi, GpioRelay *relay, BitBangSsiPort *ssiEl,
                       GpioInhibit *inhibit)
    : m_ssi(ssi), m_relay(relay), m_ssiEl(ssiEl), m_inhibit(inhibit),
      m_watchdog(cfg::WATCHDOG_TIMEOUT_S), m_monitor(CoreParams()) {}

void SafetyCore::Run() {
    m_relay->Write(false);
#if CFG_ZONE_INHIBIT
    m_inhibit->Write(false);
#endif
    m_watchdog.Kick();  // starts the 1 s watchdog; from now on only core 1 kicks it
    AtomicSet(&g_Shared.core1Started, 1);

    ExtInput ext{};     // disconnected until core 0 publishes something
    TolApplier tol;
    uint32_t lastAck = AtomicGet(&g_Shared.ackRequests);
    uint32_t worstUs = 0;
    uint64_t next = m_clock.NowUs() + cfg::CYCLE_US;

    for (;;) {
        // 1. wait for the next 1 ms tick
        uint64_t now;
        do {
            now = m_clock.NowUs();
        } while (now < next);
        next += cfg::CYCLE_US;
        if (next <= now) next = now + cfg::CYCLE_US;  // resync after a late cycle

        // 2. read the SSI frame, 3. the external mailbox, ack and heartbeat
        MonitorInputs in{};
        in.nowUs = now;
#if CFG_ZONE_INHIBIT
        if (m_ssiEl == nullptr) {
            m_ssi->ReadFramePair(&in.ssi, &in.ssiEl);     // shared clock (design D2)
        } else {
            m_ssi->ReadFrame(&in.ssi);
            m_ssiEl->ReadFrame(&in.ssiEl);
        }
#else
        m_ssi->ReadFrame(&in.ssi);
#endif
        if (!g_Shared.ext.Read(&ext, 4)) {
            // keep the previous copy: it only ages, so the channel times out
            AtomicInc(&g_Shared.extMailboxReadFailures);
        }
        in.ext = ext;
        uint32_t ack = AtomicGet(&g_Shared.ackRequests);
        in.ackRequest = ack != lastAck;
        lastAck = ack;
        in.heartbeat = AtomicGet(&g_Shared.heartbeat);

        // 3b. tolerance set request: decided here, before Step, so the rule
        //     sees the latched state and this cycle already uses the value
        tol.Step(g_Shared.tolRequest, g_Shared.tolResult,
                 [this](uint32_t urad) { return m_monitor.SetTolerance(urad); });

        // 4. decide, 5. drive the relay (and inhibit) and read back
        MonitorOutputs out = m_monitor.Step(in);
#if CFG_ZONE_INHIBIT
        m_relay->Write(out.relay);
        m_inhibit->Write(out.inhibitHigh);
        m_monitor.CheckOutputs(m_relay->ReadBack(), m_inhibit->ReadBack(), &out);
        m_relay->Write(out.relay);
        m_inhibit->Write(out.inhibitHigh);
#else
        m_relay->Write(out.relay);
        m_monitor.CheckOutput(m_relay->ReadBack(), &out);
        m_relay->Write(out.relay);
#endif

        // 6. publish the snapshot and events
        uint32_t used = (uint32_t)(m_clock.NowUs() - now);
        if (used > worstUs) worstUs = used;
        out.snapshot.worstCycleUs = worstUs;
        SnapshotBox box;
        box.s = out.snapshot;
        box.cycleCopy = out.snapshot.cycle;
        g_Shared.snapshot.Write(box);
        for (size_t i = 0; i < out.nEvents; i++) g_Shared.events.Push(out.events[i]);

        // 7. retrigger the watchdog only when healthy
        if (out.healthy) m_watchdog.Kick();

#ifdef SE_FAULT_HANG_CORE1
        // Test build only: the monitoring loop stops while the relay is energised.
        static uint64_t runSince = 0;
        if (out.relay && runSince == 0) runSince = now;
        if (runSince != 0 && now - runSince > 3000000) {
            for (;;) {}
        }
#endif
    }
}

} // namespace se
