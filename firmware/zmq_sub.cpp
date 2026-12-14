// firmware/zmq_sub.cpp
#include "firmware/zmq_sub.h"
#include "core/config.h"
#include "firmware/shared_state.h"
#include <circle/logger.h>
#include <circle/net/in.h>
#include <circle/net/ipaddress.h>
#include <circle/sched/scheduler.h>
#include <circle/timer.h>

namespace se {

static const char From[] = "zmq";
static constexpr unsigned HANDSHAKE_TIMEOUT_MS = 3000;

ZmqSubTask::ZmqSubTask(const ExtEndpoint &real, const ExtEndpoint &sim, uint8_t bootSource)
    : CTask(TASK_STACK_SIZE, TRUE), m_ep{real, sim}, m_source(bootSource > 1 ? 0 : bootSource), m_gen(0),
      m_noNetLogged(false), m_socket(nullptr), m_out{}, m_connected(false), m_connectStartMs(0) {
    SetName("zmqsub");
    Publish();  // disconnected
}

// Switchable build: follow core 1's selection. A new generation drops the
// current connection (not counted as a loss) and connects to the new endpoint
// at once; until then everything published still carries the old generation,
// which core 1 already ignores.
bool ZmqSubTask::FollowSelection() {
#if CFG_EXT_SWITCHABLE
    ExtSelectBox sel;
    if (!g_Shared.extSelect.Read(&sel, 4) || sel.gen == m_gen) return false;
    if (m_socket != nullptr) Disconnect("source switched", false);
    m_source = sel.source > 1 ? 0 : sel.source;
    m_gen = sel.gen;
    m_noNetLogged = false;
    m_out.gen = m_gen;
    Publish();   // disconnected, new generation
    const uint8_t *h = m_ep[m_source].host;
    CLogger::Get()->Write(From, LogNotice, "source switched to %s (%u.%u.%u.%u:%u), generation %u",
                          m_source == cfg::EXT_SOURCE_SIM ? "sim" : "real", h[0], h[1], h[2], h[3],
                          cfg::EXT_PORT, m_gen);
    return true;
#else
    return false;
#endif
}

void ZmqSubTask::Publish() {
    m_out.connected = m_connected && m_session.GetState() == ZmtpSubSession::State::Running;
    m_out.rejected = m_counters.Rejected();
    m_out.accepted = m_counters.accepted;
    g_Shared.ext.Write(m_out);
}

bool ZmqSubTask::Send(const uint8_t *data, size_t len) {
    while (len > 0) {
        int n = m_socket->Send(data, (unsigned)len, 0);
        if (n <= 0) return false;
        data += n;
        len -= (size_t)n;
    }
    return true;
}

void ZmqSubTask::OnMessage(const uint8_t *body, size_t stored, uint64_t fullLen) {
    ExtSample s{0, 0};
    ExtReject r = (fullLen > stored || fullLen > cfg::EXT_MAX_BODY_BYTES)
                      ? ExtReject::Size
                      : ParseExtMessage(body, stored, &s);
    m_counters.Count(r);
    if (r == ExtReject::None) {
        m_out.hasSample = true;
        m_out.rxTimeUs = CTimer::GetClockTicks64();
        m_out.yaw = s.yaw;
        m_out.pitch = s.pitch;
        Publish();
        return;
    }
    Publish();  // counters changed
    uint32_t rej = m_counters.Rejected();
    if (rej <= 10 || rej % 100 == 0) {
        CLogger::Get()->Write(From, LogWarning, "message rejected: %s (%u rejected in total)",
                              ExtRejectName(r), rej);
    }
}

bool ZmqSubTask::TryConnect() {
    const ExtEndpoint &ep = m_ep[m_source];
    if (ep.net == nullptr) {
        if (!m_noNetLogged) {
            CLogger::Get()->Write(From, LogWarning, "ext-disconnected: network for %u.%u.%u.%u not available",
                                  ep.host[0], ep.host[1], ep.host[2], ep.host[3]);
            m_noNetLogged = true;
        }
        return false;
    }
    CIPAddress host(ep.host);
    m_socket = new CSocket(ep.net, IPPROTO_TCP);
    if (m_socket == nullptr) return false;
    if (m_socket->Connect(host, cfg::EXT_PORT) != 0) {
        delete m_socket;
        m_socket = nullptr;
        return false;
    }
    m_connected = true;
    m_connectStartMs = CTimer::Get()->GetTicks() * (1000 / HZ);
    m_out.hasSample = false;   // nothing accepted on this connection yet
    if (!m_session.Start(*this)) {
        Disconnect("send greeting failed");
        return false;
    }
    CLogger::Get()->Write(From, LogNotice, "TCP connected to %u.%u.%u.%u:%u, ZMTP handshake",
                          ep.host[0], ep.host[1], ep.host[2], ep.host[3], cfg::EXT_PORT);
    return true;
}

void ZmqSubTask::Disconnect(const char *why, bool countLoss) {
    bool wasRunning = m_session.GetState() == ZmtpSubSession::State::Running;
    delete m_socket;
    m_socket = nullptr;
    m_connected = false;
    m_out.hasSample = false;
    m_session.Reset();
    if (wasRunning && countLoss) m_counters.connectionLosses++;
    Publish();
    CLogger::Get()->Write(From, LogWarning, "ext-disconnected: %s (losses %u)", why,
                          m_counters.connectionLosses);
}

void ZmqSubTask::Run() {
    unsigned lastAttemptMs = 0;
    bool firstAttempt = true;
    uint8_t buf[512];
    bool wasRunning = false;

    for (;;) {
        unsigned nowMs = CTimer::Get()->GetTicks() * (1000 / HZ);
        if (FollowSelection()) {
            firstAttempt = true;   // connect to the new endpoint at once
            wasRunning = false;
        }
        if (!m_connected) {
            if (firstAttempt || nowMs - lastAttemptMs >= cfg::EXT_RECONNECT_MS) {
                firstAttempt = false;
                lastAttemptMs = nowMs;
                TryConnect();
            }
            CScheduler::Get()->MsSleep(50);
            continue;
        }

        int n = m_socket->Receive(buf, sizeof buf, MSG_DONTWAIT);
        if (n < 0) {
            Disconnect("connection closed");
            wasRunning = false;
            continue;
        }
        if (n > 0 && !m_session.Feed(buf, (size_t)n, *this)) {
            Disconnect(m_session.Error());
            wasRunning = false;
            continue;
        }
        bool running = m_session.GetState() == ZmtpSubSession::State::Running;
        if (running && !wasRunning) {
            CLogger::Get()->Write(From, LogNotice, "subscribed (ZMTP SUB, all topics)");
            Publish();
        }
        wasRunning = running;
        if (!running && nowMs - m_connectStartMs > HANDSHAKE_TIMEOUT_MS) {
            Disconnect("handshake timeout");
            continue;
        }
        if (n > 0) CScheduler::Get()->Yield();
        else CScheduler::Get()->MsSleep(1);
    }
}

} // namespace se
