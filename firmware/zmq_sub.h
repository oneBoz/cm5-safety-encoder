// firmware/zmq_sub.h - ZeroMQ SUB client task on the encoder network (core 0).
// Uses core/zmtp_codec for the protocol and core/ext_message for validation
// (design D6, D7). Publishes accepted samples and the connection state to
// the safety core via g_Shared.ext; it never decides channel validity.
#ifndef SE_ZMQ_SUB_H
#define SE_ZMQ_SUB_H

#include "core/ext_channel.h"
#include "core/ext_message.h"
#include "core/zmtp_codec.h"
#include <circle/net/netsubsystem.h>
#include <circle/net/socket.h>
#include <circle/sched/task.h>

namespace se {

class ZmqSubTask : public CTask, private ZmtpSubSession::Sink {
public:
    explicit ZmqSubTask(CNetSubSystem *net);
    void Run() override;

    const ExtCounters &Counters() const { return m_counters; }
    bool Connected() const { return m_connected; }

private:
    bool TryConnect();
    void Disconnect(const char *why);
    void Publish();

    // ZmtpSubSession::Sink
    bool Send(const uint8_t *data, size_t len) override;
    void OnMessage(const uint8_t *body, size_t stored, uint64_t fullLen) override;

    CNetSubSystem  *m_net;
    CSocket        *m_socket;
    ZmtpSubSession  m_session;
    ExtCounters     m_counters;
    ExtInput        m_out;            // what core 1 sees
    bool            m_connected;
    unsigned        m_connectStartMs;
};

} // namespace se

#endif
