// firmware/main.cpp
#include "firmware/kernel.h"
#include "firmware/shared_state.h"
#include <circle/startup.h>
#include "core/config.h"

namespace se {
SharedState g_Shared;
}

int main(void) {
    CKernel Kernel;
    if (!Kernel.Initialize()) {
        se::RelayForceLow();
        se::WatchdogArmRaw(se::cfg::WATCHDOG_TIMEOUT_S);
        halt();
        return EXIT_HALT;
    }
    Kernel.Run();
    se::RelayForceLow();
    halt();  // never reboot by itself: the relay stays de-energised
    return EXIT_HALT;
}
