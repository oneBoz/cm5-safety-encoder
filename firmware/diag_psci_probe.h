// firmware/diag_psci_probe.h - bring-up diagnostic only (make DIAG=psci).
// Before core 1 is started for real, starts it once on a probe stub
// (diag_psci.S) that records its entry state, and logs what it found.
// In normal builds DiagProbeCore1 is an empty inline function.
#ifndef SE_DIAG_PSCI_PROBE_H
#define SE_DIAG_PSCI_PROBE_H

#include <circle/logger.h>

namespace se {

#ifdef SE_DIAG_PSCI
void DiagProbeCore1(CLogger &log);
#else
inline void DiagProbeCore1(CLogger &) {}
#endif

} // namespace se

#endif
