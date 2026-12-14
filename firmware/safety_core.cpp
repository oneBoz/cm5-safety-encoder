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

SafetyCore::SafetyCore(const Core1Hardware &hw)
    : m_ssi(hw.ssi), m_relay(hw.relay), m_ssiEl(hw.ssiEl), m_inhibit(hw.inhibit),
      m_watchdog(cfg::WATCHDOG_TIMEOUT_S), m_monitor(CoreParams()) {}

// The cycle order is part of the safety argument: inputs, tolerance, decide,
// drive and read back, publish, then kick the watchdog only if healthy.
void SafetyCore::Run() {
    Start();
    for (;;) {
        uint64_t now = WaitNextTick();
        MonitorInputs in = ReadInputs(now);
        ApplyTolRequest();
        ApplyExtSourceRequest();
        MonitorOutputs out = m_monitor.Step(in);
        DriveOutputs(&out);
        Publish(&out, now);
        if (out.healthy) m_watchdog.Kick();
        FaultTestHangCore1(out, now);
    }
}

// Outputs low before the first kick; from then on only core 1 kicks the 1 s watchdog.
void SafetyCore::Start() {
    m_relay->Write(false);
#if CFG_ZONE_INHIBIT
    m_inhibit->Write(false);
#endif
    m_watchdog.Kick();
    AtomicSet(&g_Shared.core1Started, 1);
    m_ext = ExtInput{};   // disconnected until core 0 publishes something
    m_lastAck = AtomicGet(&g_Shared.ackRequests);
    m_worstUs = 0;
    m_next = m_clock.NowUs() + cfg::CYCLE_US;
}

uint64_t SafetyCore::WaitNextTick() {
    uint64_t now;
    do {
        now = m_clock.NowUs();
    } while (now < m_next);
    m_next += cfg::CYCLE_US;
    if (m_next <= now) m_next = now + cfg::CYCLE_US;  // resync after a late cycle
    return now;
}

MonitorInputs SafetyCore::ReadInputs(uint64_t now) {
    MonitorInputs in{};
    in.nowUs = now;
    ReadFrames(&in);
    if (!g_Shared.ext.Read(&m_ext, 4)) {
        // keep the previous copy: it only ages, so the channel times out
        AtomicInc(&g_Shared.extMailboxReadFailures);
    }
    in.ext = m_ext;
    uint32_t ack = AtomicGet(&g_Shared.ackRequests);
    in.ackRequest = ack != m_lastAck;
    m_lastAck = ack;
    in.heartbeat = AtomicGet(&g_Shared.heartbeat);
    return in;
}

void SafetyCore::ReadFrames(MonitorInputs *in) {
#if CFG_ZONE_INHIBIT
    if (cfg::EL_SSI_SHARED_CLOCK) {
        m_ssi->ReadFramePair(&in->ssi, &in->ssiEl);   // design D2
    } else {
        m_ssi->ReadFrame(&in->ssi);
        m_ssiEl->ReadFrame(&in->ssiEl);
    }
#else
    m_ssi->ReadFrame(&in->ssi);
#endif
}

// Before Step, so the rule sees the latched state and this cycle uses the value.
void SafetyCore::ApplyTolRequest() {
    m_tol.Step(g_Shared.tolRequest, g_Shared.tolResult,
               [this](uint32_t urad) { return m_monitor.SetTolerance(urad); });
}

// External encoder source (add-switchable-ext-source, design D3): decided here
// against the latched state, before Step, so an applied switch makes this
// very cycle's channel invalid (the subscriber still publishes the old
// generation). The subscriber learns the new source from extSelect.
void SafetyCore::ApplyExtSourceRequest() {
#if CFG_EXT_SWITCHABLE
    m_extSrc.Step(g_Shared.extSrcRequest, g_Shared.extSrcResult, [this](uint32_t v) {
        ExtSourceChange c = m_monitor.SetExtSource(v > 0xFF ? 0xFF : (uint8_t)v);
        if (c.result == TolResult::Applied) g_Shared.extSelect.Write(ExtSelectBox{c.source, c.generation});
        return c;
    });
#endif
}

// Write, read back, write again (low if the readback tripped).
void SafetyCore::DriveOutputs(MonitorOutputs *out) {
#if CFG_ZONE_INHIBIT
    m_relay->Write(out->relay);
    m_inhibit->Write(out->inhibitHigh);
    m_monitor.CheckOutputs(m_relay->ReadBack(), m_inhibit->ReadBack(), out);
    m_relay->Write(out->relay);
    m_inhibit->Write(out->inhibitHigh);
#else
    m_relay->Write(out->relay);
    m_monitor.CheckOutput(m_relay->ReadBack(), out);
    m_relay->Write(out->relay);
#endif
}

void SafetyCore::Publish(MonitorOutputs *out, uint64_t now) {
    uint32_t used = (uint32_t)(m_clock.NowUs() - now);
    if (used > m_worstUs) m_worstUs = used;
    out->snapshot.worstCycleUs = m_worstUs;
    SnapshotBox box;
    box.s = out->snapshot;
    box.cycleCopy = out->snapshot.cycle;
    g_Shared.snapshot.Write(box);
    for (size_t i = 0; i < out->nEvents; i++) g_Shared.events.Push(out->events[i]);
}

#ifdef SE_FAULT_HANG_CORE1
// Test build only: the monitoring loop stops 3 s after the relay is energised.
void SafetyCore::FaultTestHangCore1(const MonitorOutputs &out, uint64_t now) {
    if (out.relay && m_runSince == 0) m_runSince = now;
    if (m_runSince != 0 && now - m_runSince > 3000000) {
        for (;;) {}
    }
}
#endif

} // namespace se
