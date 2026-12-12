// firmware/core1_runner.h - starts the safety cycle on core 1 (design D4).
// Circle's CMultiCoreSupport powers on cores 1-3 and calls Run(nCore) on
// each; core 1 runs SafetyCore::Run() and never returns, cores 2 and 3 return
// and halt.
#ifndef SE_CORE1_RUNNER_H
#define SE_CORE1_RUNNER_H

#include <circle/multicore.h>

#include "firmware/safety_core.h"

#ifndef ARM_ALLOW_MULTI_CORE
#error The safety monitor needs Circle built with ARM_ALLOW_MULTI_CORE (see docs/bringup.md).
#endif

class CSafetyCoreRunner : public CMultiCoreSupport {
public:
    CSafetyCoreRunner(CMemorySystem *mem, se::SafetyCore *core)
        : CMultiCoreSupport(mem), m_core(core) {}
    void Run(unsigned nCore) override {
#ifdef SE_DIAG_IDLE_CORE1
        if (nCore == 1) { for (;;) asm volatile("wfe"); }
#endif
        if (nCore == 1) m_core->Run();  // never returns; cores 2, 3 idle
    }

private:
    se::SafetyCore *m_core;
};

#endif
