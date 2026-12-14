// firmware/zmq_sub.h - ZeroMQ SUB client task on the encoder network (core 0).
// Uses core/zmtp_codec for the protocol and core/ext_message for validation
// (design D6, D7). Publishes accepted samples and the connection state to
// the safety core via g_Shared.ext; it never decides channel validity.
// A switchable build (EXT_SWITCH=1) holds two endpoints and connects to the
// one core 1 selects in g_Shared.extSelect; everything it publishes carries
// that selection's generation (add-switchable-ext-source, design D4).
#ifndef SE_ZMQ_SUB_H
#define SE_ZMQ_SUB_H

#include "core/ext_channel.h"
#include "core/ext_message.h"
#include "core/zmtp_codec.h"
#include <circle/net/netsubsystem.h>
#include <circle/net/socket.h>
#include <circle/sched/task.h>

namespace se {

// One external encoder endpoint: the network stack it is reached through.
struct ExtEndpoint {
    CNetSubSystem *net;       // nullptr: that network is not available
    const uint8_t *host;      // 4 bytes
};

class ZmqSubTask : public CTask, private ZmtpSubSession::Sink {
public:
    // endpoints[source] for cfg::EXT_SOURCE_REAL / _SIM; a fixed build passes
    // the same endpoint twice.
    ZmqSubTask(const ExtEndpoint &real, const ExtEndpoint &sim, uint8_t bootSource);
    void Run() override;

    const ExtCounters &Counters() const { return m_counters; }
    bool Connected() const { return m_connected; }

private:
    bool TryConnect();
    void Disconnect(const char *why, bool countLoss = true);
    bool FollowSelection();   // true if the source changed
    void Publish();

    // ZmtpSubSession::Sink
    bool Send(const uint8_t *data, size_t len) override;
    void OnMessage(const uint8_t *body, size_t stored, uint64_t fullLen) override;

    ExtEndpoint     m_ep[2];
    uint8_t         m_source;
    uint32_t        m_gen;
    bool            m_noNetLogged;
    CSocket        *m_socket;
    ZmtpSubSession  m_session;
    ExtCounters     m_counters;
    ExtInput        m_out;            // what core 1 sees
    bool            m_connected;
    unsigned        m_connectStartMs;
};

} // namespace se

#endif
