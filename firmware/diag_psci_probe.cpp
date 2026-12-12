// firmware/diag_psci_probe.cpp - bring-up diagnostic only (make DIAG=psci).
// Compiled in every build (like diag_psci.S) and empty unless SE_DIAG_PSCI.
#include "firmware/diag_psci_probe.h"

#ifdef SE_DIAG_PSCI
#include <circle/synchronize.h>
#include <circle/timer.h>
#include <circle/types.h>

extern "C" void se_diag_psci_entry(void);

namespace se {

static const char From[] = "kernel";   // the log lines keep their "kernel" source

static s64 PsciCall(u64 fn, u64 a1, u64 a2, u64 a3) {
    register u64 x0 asm("x0") = fn;
    register u64 x1 asm("x1") = a1;
    register u64 x2 asm("x2") = a2;
    register u64 x3 asm("x3") = a3;
    asm volatile("smc #0"
                 : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3)
                 :
                 : "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15",
                   "x16", "x17", "memory");
    return (s64)x0;
}

// Starts core 1 on a probe stub that records its entry state, then turns
// itself off again. Logs what it found.
void DiagProbeCore1(CLogger &log) {
    static volatile u64 rec[8] __attribute__((aligned(64)));
    for (unsigned i = 0; i < 8; i++) rec[i] = 0;
    CleanAndInvalidateDataCacheRange((u64)(uintptr)rec, sizeof rec);
    s64 ver = PsciCall(0x84000000, 0, 0, 0);
    log.Write(From, LogNotice, "PSCI diag: version %u.%u", (unsigned)(ver >> 16), (unsigned)(ver & 0xFFFF));
    s64 aff = PsciCall(0xC4000004, 1 << 8, 0, 0);
    log.Write(From, LogNotice, "PSCI diag: core 1 AFFINITY_INFO before = %d (0 on, 1 off, 2 pending)", (int)aff);
    s64 rc = PsciCall(0xC4000003, 1 << 8, (u64)(uintptr)&se_diag_psci_entry, (u64)(uintptr)rec);
    log.Write(From, LogNotice, "PSCI diag: CPU_ON(core 1, probe) = %d", (int)rc);
    CTimer::SimpleMsDelay(50);
    InvalidateDataCacheRange((u64)(uintptr)rec, sizeof rec);
    log.Write(From, LogNotice,
              "PSCI diag: magic %llx CurrentEL %llx (EL%u) CPACR_EL1 %llx SCTLR_EL1 %llx SPSel %llx DAIF %llx",
              (unsigned long long)rec[5], (unsigned long long)rec[0], (unsigned)((rec[0] >> 2) & 3),
              (unsigned long long)rec[1], (unsigned long long)rec[2], (unsigned long long)rec[3],
              (unsigned long long)rec[4]);
    for (unsigned i = 0; i < 20; i++) {
        aff = PsciCall(0xC4000004, 1 << 8, 0, 0);
        if (aff == 1) break;
        CTimer::SimpleMsDelay(5);
    }
    log.Write(From, LogNotice, "PSCI diag: core 1 AFFINITY_INFO after probe = %d", (int)aff);
}

} // namespace se
#endif
