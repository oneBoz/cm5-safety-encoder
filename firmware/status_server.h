// firmware/status_server.h - UDP interface on the frontend network, port 5002
// (spec frontend-status-interface):
//   XREQ v1/v2 -> XRSP v1/v2   read-only status
//   XSET       -> XSAK         authenticated tolerance set request; the
//                              apply decision is made on core 1
#ifndef SE_STATUS_SERVER_H
#define SE_STATUS_SERVER_H

#include "core/status_codec.h"
#include "firmware/shared_state.h"
#include <circle/net/ipaddress.h>
#include <circle/net/netsubsystem.h>
#include <circle/net/socket.h>
#include <circle/sched/task.h>

namespace se {

class StatusServerTask : public CTask {
public:
    StatusServerTask(CNetSubSystem *net, uint32_t bootId);
    void Run() override;

    const StatusResponder &Responder() const { return m_responder; }
    const SetGuard &Guard() const { return m_guard; }
    uint32_t TornSnapshots() const { return m_torn; }
    uint32_t SetTimeouts() const { return m_setTimeouts; }

private:
    void HandleSet(CSocket &sock, const uint8_t *req, size_t len, const CIPAddress &from, u16 port,
                   const StatusSnapshot &snap);
    TolChange ForwardAndWait(uint32_t valueUrad, const StatusSnapshot &snap);

    CNetSubSystem  *m_net;
    StatusResponder m_responder;
    SetGuard        m_guard;
    TolRequester    m_requester;
    uint32_t        m_torn;
    uint32_t        m_setTimeouts;
    uint32_t        m_ignoredLogged;
};

} // namespace se

#endif
