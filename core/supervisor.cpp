// core/supervisor.cpp
#include "core/supervisor.h"

namespace se {

void Supervisor::CycleStart(uint64_t nowUs, uint32_t heartbeat) {
    m_overrun = false;
    if (!m_started) {
        m_started = true;
        m_lastHeartbeat = heartbeat;
        m_heartbeatChangeUs = nowUs;
    } else {
        uint64_t gap = nowUs >= m_lastStart ? nowUs - m_lastStart : 0xFFFFFFFFu;
        m_lastGap = gap > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)gap;
        if (m_lastGap > m_maxGap) m_maxGap = m_lastGap;
        m_overrun = gap > m_p.overrunGapUs;
    }
    m_lastStart = nowUs;

    if (heartbeat != m_lastHeartbeat) {
        m_lastHeartbeat = heartbeat;
        m_heartbeatChangeUs = nowUs;
    }
    m_netStale = nowUs - m_heartbeatChangeUs > m_p.heartbeatTimeoutUs;
}

TripReason Supervisor::CheckOutput(bool commanded, bool readback) {
    m_mismatch = commanded != readback;
    return m_mismatch ? TripReason::OutputMismatch : TripReason::None;
}

} // namespace se
