// firmware/tol_exchange.h - tolerance set requests between the cores
// (add-runtime-cross-tolerance, design D1/D2).
//
//   tolRequest  core 0 -> core 1   {seq, value}; one slot, the latest wins
//   tolResult   core 1 -> core 0   {seq, TolChange} for the last applied seq
//
// The external encoder source request (add-switchable-ext-source, design D3)
// uses the same two-slot pattern with ExtSourceChange as the result.
//
// Core 1 polls the request slot at the start of every cycle, before Step, and
// handles each new seq exactly once. Core 0 posts one request, then polls the
// result slot for that seq (at most 5 ms in the firmware). Each slot has a
// single writer, so the seqlock mailboxes need no locks. Header-only so the
// host stress test uses exactly this code.
#ifndef SE_TOL_EXCHANGE_H
#define SE_TOL_EXCHANGE_H

#include <stdint.h>
#include "core/monitor.h"
#include "firmware/shared.h"

namespace se {

struct TolRequestBox {
    uint32_t seq;          // 0 = no request yet
    uint32_t valueUrad;
};

template <typename Change>
struct ResultBox {
    uint32_t seq;
    Change   change;
};
using TolResultBox = ResultBox<TolChange>;
using ExtSrcResultBox = ResultBox<ExtSourceChange>;

// Core 0 side.
class TolRequester {
public:
    uint32_t Post(SeqlockMailbox<TolRequestBox> &box, uint32_t valueUrad) {
        if (++m_seq == 0) m_seq = 1;
        box.Write(TolRequestBox{m_seq, valueUrad});
        return m_seq;
    }
    // True (and *c filled) once core 1 has answered request 'seq'.
    template <typename Change>
    static bool Poll(const SeqlockMailbox<ResultBox<Change>> &box, uint32_t seq, Change *c) {
        ResultBox<Change> r;
        if (!box.Read(&r, 4) || r.seq != seq) return false;
        *c = r.change;
        return true;
    }

private:
    uint32_t m_seq = 0;
};

// Core 1 side. apply(valueUrad) -> TolChange is Monitor::SetTolerance
// (or -> ExtSourceChange, Monitor::SetExtSource).
class TolApplier {
public:
    template <typename Change, typename Apply>
    bool Step(const SeqlockMailbox<TolRequestBox> &req, SeqlockMailbox<ResultBox<Change>> &res, Apply apply) {
        TolRequestBox r;
        if (!req.Read(&r, 4)) return false;   // mid-write: try again next cycle
        if (r.seq == 0 || r.seq == m_last) return false;
        m_last = r.seq;
        res.Write(ResultBox<Change>{r.seq, apply(r.valueUrad)});
        return true;
    }

private:
    uint32_t m_last = 0;
};

} // namespace se

#endif
