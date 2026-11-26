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

ZmqSubTask::ZmqSubTask(CNetSubSystem *net)
    : CTask(TASK_STACK_SIZE, TRUE), m_net(net), m_socket(nullptr), m_out{}, m_connected(false), m_connectStartMs(0) {
    SetName("zmqsub");
    Publish();  // disconnected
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
    CIPAddress host(cfg::EXT_HOST);
    m_socket = new CSocket(m_net, IPPROTO_TCP);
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
                          cfg::EXT_HOST[0], cfg::EXT_HOST[1], cfg::EXT_HOST[2], cfg::EXT_HOST[3],
                          cfg::EXT_PORT);
    return true;
}

void ZmqSubTask::Disconnect(const char *why) {
    bool wasRunning = m_session.GetState() == ZmtpSubSession::State::Running;
    delete m_socket;
    m_socket = nullptr;
    m_connected = false;
    m_out.hasSample = false;
    m_session.Reset();
    if (wasRunning) m_counters.connectionLosses++;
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
