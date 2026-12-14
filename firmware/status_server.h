// firmware/status_server.h - UDP interface on the frontend network, port 5002
// (spec frontend-status-interface):
//   XREQ v1/v2 -> XRSP v1/v2   read-only status
//   XSET       -> XSAK         authenticated tolerance set request; the
//                              apply decision is made on core 1
//   XSET param 2 -> XSAK       manual elevation target (EL_SOURCE=manual only)
//   XSET param 3 -> XSAK       external encoder source (EXT_SWITCH=1 only); core 1 decides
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
#if CFG_EXT_SWITCHABLE
    void HandleExtSource(CSocket &sock, const SetGuard::Decision &d, const CIPAddress &from, u16 port,
                         const uint8_t ip[4], const StatusSnapshot &snap);
#endif
#if CFG_EL_SOURCE_MANUAL
    void HandleTestEl(CSocket &sock, const SetGuard::Decision &d, const CIPAddress &from, u16 port,
                      const uint8_t ip[4], const StatusSnapshot &snap);
#endif

    CNetSubSystem  *m_net;
    StatusResponder m_responder;
    SetGuard        m_guard;
    TolRequester    m_requester;
#if CFG_EXT_SWITCHABLE
    TolRequester    m_extSrcRequester;
    uint32_t        m_extGen = 0;                               // last known switch count
#endif
    uint32_t        m_torn;
    uint32_t        m_setTimeouts;
    uint32_t        m_ignoredLogged;
#if CFG_EL_SOURCE_MANUAL
    int32_t         m_testElMdeg = cfg::EL_MANUAL_START_MDEG;   // current target
    uint32_t        m_testElGen = 0;                            // accepted targets
#endif
};

} // namespace se

#endif
