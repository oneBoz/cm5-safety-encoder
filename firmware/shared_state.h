// firmware/shared_state.h - the one instance of all cross-core data (design D5).
//
//   ext       core 0 (zmq_sub)   -> core 1   latest external sample + connection
//   snapshot  core 1             -> core 0   completed-cycle status
//   events    core 1             -> core 0   trip/ack/... log events
//   tolRequest core 0 (status)   -> core 1   tolerance set request
//   tolResult  core 1            -> core 0   its result (firmware/tol_exchange.h)
//   ackRequests, heartbeat: counters written by core 0 only (atomic)
//   core1State: written by core 1 only
//   testElTarget core 0 (status) -> core 1   manual elevation (EL_SOURCE=manual only)
//   extSrcRequest core 0 (status) -> core 1  external encoder source (EXT_SWITCH=1 only)
//   extSrcResult  core 1 -> core 0 (status)  its result
//   extSelect     core 1 -> core 0 (zmq_sub) source and generation to connect to
#ifndef SE_SHARED_STATE_H
#define SE_SHARED_STATE_H

#include "core/ext_channel.h"
#include "core/monitor.h"
#include "core/types.h"
#include "firmware/shared.h"
#include "firmware/tol_exchange.h"

namespace se {

struct SnapshotBox {
    StatusSnapshot s;
    uint32_t       cycleCopy;   // == s.cycle; checked by readers (torn detection)
};

// Manual elevation target; generation 0 means none sent yet (keep the start angle).
struct TestElBox {
    int32_t  mdeg;
    uint32_t generation;
};

// Source the subscriber must connect to; gen 0 = the boot source (no switch yet).
struct ExtSelectBox {
    uint8_t  source;
    uint32_t gen;
};

struct SharedState {
    SeqlockMailbox<ExtInput>    ext;
    SeqlockMailbox<SnapshotBox> snapshot;
    EventRing<MonitorEvent, 128> events;
    SeqlockMailbox<TolRequestBox> tolRequest;
    SeqlockMailbox<TolResultBox>  tolResult;
#if CFG_EL_SOURCE_MANUAL
    SeqlockMailbox<TestElBox>     testElTarget;
#endif
#if CFG_EXT_SWITCHABLE
    SeqlockMailbox<TolRequestBox>   extSrcRequest;
    SeqlockMailbox<ExtSrcResultBox> extSrcResult;
    SeqlockMailbox<ExtSelectBox>    extSelect;
#endif
    uint32_t ackRequests = 0;
    uint32_t heartbeat = 0;
    uint32_t core1Started = 0;
    uint32_t extMailboxReadFailures = 0;   // written by core 1
};

extern SharedState g_Shared;

inline void AtomicInc(uint32_t *p) { __atomic_add_fetch(p, 1, __ATOMIC_RELEASE); }
inline uint32_t AtomicGet(const uint32_t *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
inline void AtomicSet(uint32_t *p, uint32_t v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }

} // namespace se

#endif
