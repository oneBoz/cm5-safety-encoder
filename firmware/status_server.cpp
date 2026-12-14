// firmware/status_server.cpp
#include "firmware/status_server.h"
#include "firmware/tol_key.h"
#include "core/config.h"
#include "core/log_format.h"
#include "core/monitor.h"
#include <circle/logger.h>
#include <circle/net/in.h>
#include <circle/sched/scheduler.h>
#include <circle/timer.h>

namespace se {

static const char From[] = "status";
static constexpr unsigned RESULT_WAIT_US = 5000;   // design D2
static constexpr unsigned RESULT_POLL_US = 100;

StatusServerTask::StatusServerTask(CNetSubSystem *net, uint32_t bootId)
    : CTask(TASK_STACK_SIZE, TRUE), m_net(net), m_responder(cfg::STATUS_MAX_REPLIES_PER_S),
      m_guard(bootId, kTolKey, sizeof kTolKey), m_torn(0), m_setTimeouts(0), m_ignoredLogged(0) {
    SetName("status");
}

// Posts the request to core 1 and waits up to RESULT_WAIT_US for its answer.
TolChange StatusServerTask::ForwardAndWait(uint32_t valueUrad, const StatusSnapshot &snap) {
    uint32_t seq = m_requester.Post(g_Shared.tolRequest, valueUrad);
    TolChange c{};
    for (unsigned waited = 0; waited <= RESULT_WAIT_US; waited += RESULT_POLL_US) {
        if (TolRequester::Poll(g_Shared.tolResult, seq, &c)) return c;
        CScheduler::Get()->usSleep(RESULT_POLL_US);
    }
    // Outcome unknown: the request is not withdrawn (design D2).
    m_setTimeouts++;
    return TolChange{TolResult::Timeout, snap.activeTolUrad, snap.activeTolUrad, snap.tolGeneration};
}

void StatusServerTask::HandleSet(CSocket &sock, const uint8_t *req, size_t len, const CIPAddress &from,
                                 u16 port, const StatusSnapshot &snap) {
    uint8_t ip[4];
    from.CopyTo(ip);
    uint32_t ignoredBefore = m_guard.rateLimited + m_guard.malformed + m_guard.authFailed;
    SetGuard::Decision d = m_guard.Check(req, len, CTimer::GetClockTicks64());

    if (d.action == SetGuard::Action::Ignore) {
        // No reply. Log the first 10, then every 100th.
        uint32_t ignored = ignoredBefore + 1;
        if (ignored <= 10 || ignored % 100 == 0) {
            CLogger::Get()->Write(From, LogWarning,
                                  "XSET from %u.%u.%u.%u ignored, no reply (bad HMAC %u, malformed %u, "
                                  "rate-limited %u)",
                                  ip[0], ip[1], ip[2], ip[3], m_guard.authFailed, m_guard.malformed,
                                  m_guard.rateLimited);
        }
        return;
    }

#if CFG_EXT_SWITCHABLE
    if (d.req.param == XSET_PARAM_EXT_SOURCE) {
        HandleExtSource(sock, d, from, port, ip, snap);
        return;
    }
#endif
#if CFG_EL_SOURCE_MANUAL
    if (d.req.param == XSET_PARAM_TEST_EL) {
        HandleTestEl(sock, d, from, port, ip, snap);
        return;
    }
#endif
    TolChange c{d.result, snap.activeTolUrad, snap.activeTolUrad, snap.tolGeneration};
    if (d.action == SetGuard::Action::Forward) {
        c = ForwardAndWait(d.req.valueUrad, snap);
        m_guard.CountResult(c.result);
    }

    uint8_t ack[XSAK_SIZE];
    BuildXsak(XsakReply{c.result, m_guard.BootId(), d.req.counter, c.activeUrad, c.generation}, kTolKey,
              sizeof kTolKey, ack);
    sock.SendTo(ack, sizeof ack, 0, from, port);

    char line[160];
    FormatTolChange((uint64_t)snap.uptimeMs * 1000, d.req.valueUrad, c, ip, line, sizeof line);
    CLogger::Get()->Write("safety", c.result == TolResult::Applied ? LogNotice : LogWarning, "%s", line);
}

#if CFG_EXT_SWITCHABLE
// External encoder source (add-switchable-ext-source, design D2/D3): core 1
// decides (only while tripped); core 0 forwards, waits up to 5 ms and replies.
// The XSAK carries the source in force (0 real, 1 sim) and the switch count.
void StatusServerTask::HandleExtSource(CSocket &sock, const SetGuard::Decision &d, const CIPAddress &from,
                                       u16 port, const uint8_t ip[4], const StatusSnapshot &snap) {
    ExtSourceChange c{d.result, snap.extSim ? cfg::EXT_SOURCE_SIM : cfg::EXT_SOURCE_REAL, m_extGen};
    if (d.action == SetGuard::Action::ForwardExtSource) {
        uint32_t seq = m_extSrcRequester.Post(g_Shared.extSrcRequest, d.req.valueUrad);
        bool answered = false;
        for (unsigned waited = 0; waited <= RESULT_WAIT_US && !answered; waited += RESULT_POLL_US) {
            answered = TolRequester::Poll(g_Shared.extSrcResult, seq, &c);
            if (!answered) CScheduler::Get()->usSleep(RESULT_POLL_US);
        }
        if (!answered) {
            m_setTimeouts++;
            c.result = TolResult::Timeout;
        } else {
            m_extGen = c.generation;
        }
        m_guard.CountResult(c.result);
    }
    uint8_t ack[XSAK_SIZE];
    BuildXsak(XsakReply{c.result, m_guard.BootId(), d.req.counter, c.source, c.generation}, kTolKey,
              sizeof kTolKey, ack);
    sock.SendTo(ack, sizeof ack, 0, from, port);

    char line[160];
    FormatExtSource((uint64_t)snap.uptimeMs * 1000, c.result, c.source, c.generation, ip, line, sizeof line);
    CLogger::Get()->Write("safety", c.result == TolResult::Applied ? LogNotice : LogWarning, "%s", line);
}
#endif

#if CFG_EL_SOURCE_MANUAL
// Manual elevation target (design D3): no core-1 apply rule, so core 0 applies
// it and replies at once. The XSAK carries the target (int32 mdeg) and generation.
void StatusServerTask::HandleTestEl(CSocket &sock, const SetGuard::Decision &d, const CIPAddress &from,
                                    u16 port, const uint8_t ip[4], const StatusSnapshot &snap) {
    TolResult r = d.result;
    if (d.action == SetGuard::Action::ApplyLocal) {
        r = TolResult::Applied;
        m_testElMdeg = (int32_t)d.req.valueUrad;
        g_Shared.testElTarget.Write(TestElBox{m_testElMdeg, ++m_testElGen});
    }
    uint8_t ack[XSAK_SIZE];
    BuildXsak(XsakReply{r, m_guard.BootId(), d.req.counter, (uint32_t)m_testElMdeg, m_testElGen}, kTolKey,
              sizeof kTolKey, ack);
    sock.SendTo(ack, sizeof ack, 0, from, port);

    char line[160];
    FormatTestEl((uint64_t)snap.uptimeMs * 1000, r, (int32_t)d.req.valueUrad, m_testElMdeg, m_testElGen, ip,
                 line, sizeof line);
    CLogger::Get()->Write("safety", r == TolResult::Applied ? LogNotice : LogWarning, "%s", line);
}
#endif

void StatusServerTask::Run() {
    CSocket sock(m_net, IPPROTO_UDP);
    if (sock.Bind(cfg::STATUS_PORT) != 0) {
        CLogger::Get()->Write(From, LogError, "cannot bind UDP port %u", cfg::STATUS_PORT);
        return;
    }
    CLogger::Get()->Write(From, LogNotice, "status interface on UDP port %u (XREQ v1/v2, XSET)",
                          cfg::STATUS_PORT);

    SnapshotBox box{};
    box.s.tripped = true;                 // until core 1 has published a cycle
    box.s.reason = TripReason::PowerUp;
    box.s.activeTolUrad = cfg::CROSS_TOL_URAD;
    uint8_t req[128];
    uint8_t rsp[XRSP_MAX_SIZE];
    for (;;) {
        CIPAddress from;
        u16 port = 0;
        int n = sock.ReceiveFrom(req, sizeof req, 0, &from, &port);  // blocks this task only
        if (n < 0) continue;
        SnapshotBox fresh;
        if (g_Shared.snapshot.Read(&fresh, 16)) {
            if (fresh.cycleCopy != fresh.s.cycle) m_torn++;  // must never happen
            else box = fresh;
        }
        if (n >= 4 && req[0] == 'X' && req[1] == 'S' && req[2] == 'E' && req[3] == 'T') {
            HandleSet(sock, req, (size_t)n, from, port, box.s);
            continue;
        }
        StatusExtras extras{m_guard.BootId(), m_guard.NotApplied(), cfg::EL_SOURCE_MANUAL,
                            cfg::EXT_SWITCHABLE, box.s.extSim};
        size_t len = m_responder.Handle(req, (size_t)n, box.s, cfg::BUILD_ID, extras,
                                        CTimer::GetClockTicks64(), rsp);
        if (len) sock.SendTo(rsp, (unsigned)len, 0, from, port);
    }
}

} // namespace se
