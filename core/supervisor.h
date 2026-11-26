// core/supervisor.h - supervision of the monitor itself.
// Spec: safe-output (output readback, cycle supervision, core-0 liveness).
#ifndef SE_SUPERVISOR_H
#define SE_SUPERVISOR_H

#include <stdint.h>
#include "core/config.h"
#include "core/types.h"

namespace se {

struct SupervisorParams {
    uint32_t overrunGapUs = cfg::OVERRUN_GAP_US;
    uint32_t heartbeatTimeoutUs = cfg::HEARTBEAT_TIMEOUT_US;
};

class Supervisor {
public:
    explicit Supervisor(const SupervisorParams &p = SupervisorParams()) : m_p(p) {}

    // Called at the start of every cycle. Afterwards OverrunThisCycle() is
    // true if more than overrunGapUs passed since the previous cycle start,
    // and NetStale() is true if the core-0 heartbeat has not advanced for
    // more than heartbeatTimeoutUs.
    void CycleStart(uint64_t nowUs, uint32_t heartbeat);

    // Called after driving the output and reading it back.
    // Returns OutputMismatch if the levels differ, else None.
    TripReason CheckOutput(bool commanded, bool readback);

    bool OverrunThisCycle() const { return m_overrun; }
    bool NetStale() const { return m_netStale; }
    bool OutputMismatch() const { return m_mismatch; }   // from the last check
    uint32_t MaxGapUs() const { return m_maxGap; }
    uint32_t LastGapUs() const { return m_lastGap; }

private:
    SupervisorParams m_p;
    bool     m_started = false;
    uint64_t m_lastStart = 0;
    uint32_t m_lastHeartbeat = 0;
    uint64_t m_heartbeatChangeUs = 0;
    bool     m_overrun = false;
    bool     m_netStale = false;
    bool     m_mismatch = false;
    uint32_t m_maxGap = 0;
    uint32_t m_lastGap = 0;
};

} // namespace se

#endif
