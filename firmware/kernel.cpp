// firmware/kernel.cpp
#include "firmware/kernel.h"
#include "core/config.h"
#include "core/log_format.h"
#include "core/monitor.h"
#include "firmware/boot_id.h"
#include "firmware/diag_psci_probe.h"
#include "firmware/shared_state.h"
#if CFG_EL_SOURCE_MANUAL
#include "firmware/manual_el_port.h"
#endif
#if CFG_ZONE_INHIBIT
#include "firmware/zone_map.h"
#endif
#include <circle/memory.h>
#include <circle/memorymap.h>
#include <circle/netdevice.h>
#include <circle/string.h>
#include <circle/macaddress.h>
#include <circle/util.h>

static const char From[] = "kernel";

CKernel::CKernel()
#ifdef SE_DIAG_POLLED_SERIAL
    : m_Serial(nullptr, FALSE, 10),        // polled: bring-up diagnostics only
#else
    : m_Serial(&m_Interrupt, FALSE, 10),   // Pi 5 debug UART (uart10)
#endif
      m_Timer(&m_Interrupt),
      m_Logger(m_Options.GetLogLevel(), &m_Timer),
      m_USBHCI(&m_Interrupt, &m_Timer) {}

void CKernel::PanicHandler() {
    se::RelayForceLow();   // register level, before the system halts
    se::WatchdogArmRaw(se::cfg::WATCHDOG_TIMEOUT_S);  // then restart within 1 s
}

// Start-up, in this order (refactor-kernel-structure D1):
//   1. outputs safe and the start-up watchdog, before anything can fail or hang
//   2. Circle services (interrupts, serial, logger, timer), then the boot log
//   3. the GPIO objects core 1 will own, then the networks and the tasks
//   4. core 1 last, once everything it reads exists and is cleaned to DRAM
// A FALSE return makes main() force the relay low and halt.
boolean CKernel::Initialize() {
    ForceOutputsSafe();
    if (!StartCircleServices()) return FALSE;
    LogBuildInfo();
    se::BootIdCollector bootId;   // samples start-up timing between the steps below
    bootId.AddCounterSample();
    CreateCore1Hardware();
    if (!StartNetworks(bootId)) return FALSE;
    FinishBootId(bootId);
    CreateTasks();
    return StartCore1();
}

void CKernel::ForceOutputsSafe() {
    // The relay latch is forced low first thing, before anything can fail.
    se::GpioPreload();
    // Start-up guard: a hang before core 1 runs restarts the board. Core 1
    // takes the watchdog over with the 1 s timeout once its cycle runs.
    se::WatchdogArmRaw(15);
}

boolean CKernel::StartCircleServices() {
    if (!m_Interrupt.Initialize() || !m_Serial.Initialize(115200) || !m_Logger.Initialize(&m_Serial) ||
        !m_Timer.Initialize()) {
        return FALSE;
    }
    m_Logger.RegisterPanicHandler(PanicHandler);
    return TRUE;
}

void CKernel::LogBuildInfo() {
#if CFG_EL_SOURCE_MANUAL
    m_Logger.Write(From, LogNotice, "safety-encoder %s+manual-el, built " __DATE__ " " __TIME__,
                   se::cfg::BUILD_ID);
#else
    m_Logger.Write(From, LogNotice, "safety-encoder %s, built " __DATE__ " " __TIME__, se::cfg::BUILD_ID);
#endif
    m_Logger.Write(From, LogNotice,
                   "window [%u, %u] counts, cross tolerance %u urad (runtime bounds [%u, %u]), single NIC: %s",
                   (unsigned)se::cfg::LIMIT_MIN, (unsigned)se::cfg::LIMIT_MAX, se::cfg::CROSS_TOL_URAD,
                   se::cfg::CROSS_TOL_MIN_URAD, se::cfg::CROSS_TOL_MAX_URAD,
                   se::cfg::SINGLE_NIC ? "yes" : "no");
#if CFG_ZONE_INHIBIT
    {
        const se::ZoneMap &zm = se::zonemap::Map();
        char line[120];
        se::FormatZoneMapLine(&zm, se::ZoneMapHashOk(zm), line, sizeof line);
        m_Logger.Write(From, LogNotice, "%s", line);
#if CFG_EL_SOURCE_MANUAL
        m_Logger.Write(From, LogNotice,
                       "zone inhibit: el from the console (no SSI); inhibit GPIO%u; az window [%d, %d] mdeg",
                       se::cfg::GPIO_INHIBIT, (int)se::cfg::AZ_LIMIT_MIN_MDEG,
                       (int)se::cfg::AZ_LIMIT_MAX_MDEG);
        se::FormatTestBuildLine(se::cfg::EL_MANUAL_START_MDEG, se::cfg::EL_MANUAL_SLEW_MDEG_PER_MS, line,
                                sizeof line);
        m_Logger.Write(From, LogWarning, "%s", line);
#else
        m_Logger.Write(From, LogNotice,
                       "zone inhibit: el SSI data GPIO%u, clock GPIO%u%s; inhibit GPIO%u; az window [%d, %d] mdeg",
                       se::cfg::GPIO_EL_SSI_DATA,
                       se::cfg::EL_SSI_SHARED_CLOCK ? se::cfg::GPIO_SSI_CLOCK : se::cfg::GPIO_EL_SSI_CLOCK,
                       se::cfg::EL_SSI_SHARED_CLOCK ? " (shared with az)" : "",
                       se::cfg::GPIO_INHIBIT, (int)se::cfg::AZ_LIMIT_MIN_MDEG,
                       (int)se::cfg::AZ_LIMIT_MAX_MDEG);
#endif
    }
#endif
}

void CKernel::CreateCore1Hardware() {
    // Hardware owned by core 1: relay output-low, SSI clock idle high.
    m_Core1Hw.relay = new se::GpioRelay();
#if CFG_ZONE_INHIBIT
    // Zone build: inhibit output-low; elevation on its own clock or sampled
    // on the azimuth clock (design D2).
    m_Core1Hw.inhibit = new se::GpioInhibit();
#if CFG_EL_SOURCE_MANUAL
    // Bench test build: elevation from the console; GPIO10/5 are left alone.
    m_Core1Hw.ssi = new se::BitBangSsiPort();
    m_Core1Hw.ssiEl = new se::ManualElPort();
#else
    if (se::cfg::EL_SSI_SHARED_CLOCK) {
        m_Core1Hw.ssi = new se::BitBangSsiPort(se::cfg::GPIO_SSI_CLOCK, se::cfg::GPIO_SSI_DATA,
                                               se::cfg::GPIO_EL_SSI_DATA);
    } else {
        m_Core1Hw.ssi = new se::BitBangSsiPort();
        m_Core1Hw.ssiEl = new se::BitBangSsiPort(se::cfg::GPIO_EL_SSI_CLOCK, se::cfg::GPIO_EL_SSI_DATA);
    }
#endif
#else
    m_Core1Hw.ssi = new se::BitBangSsiPort();
#endif
}

// Fatal only if the on-board Ethernet or USB cannot be initialised. A missing
// network stack just leaves its pointer null (a safe, reported state).
boolean CKernel::StartNetworks(se::BootIdCollector &bootId) {
    // Onboard eth0 first so it becomes net device 0, then USB (adapter = 1).
    if (!CNetDevice::InitializeOnBoardDevice()) {
        m_Logger.Write(From, LogError, "net/USB initialisation failed");
        return FALSE;
    }
    bootId.AddCounterSample();
    if (!m_USBHCI.Initialize()) {
        m_Logger.Write(From, LogError, "net/USB initialisation failed");
        return FALSE;
    }
    bootId.AddCounterSample();   // after USB enumeration: varies from boot to boot
    unsigned nDev = CNetDevice::GetNumNetDevices();
    m_Logger.Write(From, LogNotice, "%u net device(s) registered", nDev);
    for (unsigned i = 0; i < nDev; i++) {
        CNetDevice *d = CNetDevice::GetNetDevice(i);
        CString mac("?");
        if (d && d->GetMACAddress()) d->GetMACAddress()->Format(&mac);
        m_Logger.Write(From, LogNotice, "  net device %u: MAC %s", i, (const char *)mac);
    }

    // Encoder stack on net device 0. Failure only means the external channel
    // stays invalid (ext-disconnected): safe, so it is not fatal.
    m_pNetEnc = new CNetSubSystem(se::cfg::ENC_NET_IP, se::cfg::ENC_NET_MASK, 0, 0, "se-enc",
                                  NetDeviceTypeEthernet, 0);
    if (CNetDevice::GetNetDevice(NetDeviceTypeEthernet, 0) == 0 || !m_pNetEnc->Initialize(FALSE)) {
        m_Logger.Write(From, LogError, "encoder network (eth0) not available");
        m_pNetEnc = nullptr;
    }
    if (se::cfg::SINGLE_NIC) {
        m_pNetFe = m_pNetEnc;
    } else {
        m_pNetFe = new CNetSubSystem(se::cfg::FE_NET_IP, se::cfg::FE_NET_MASK, 0, 0, "se-fe",
                                     NetDeviceTypeEthernet, 1);
        if (CNetDevice::GetNetDevice(NetDeviceTypeEthernet, 1) == 0 || !m_pNetFe->Initialize(FALSE)) {
            m_Logger.Write(From, LogError,
                           "frontend network (USB CDC-ECM adapter, net device 1) not available");
            m_pNetFe = nullptr;
        }
    }
    if (m_pNetEnc) {
        m_Logger.Write(From, LogNotice, "encoder network: %u.%u.%u.%u on net device 0",
                       se::cfg::ENC_NET_IP[0], se::cfg::ENC_NET_IP[1], se::cfg::ENC_NET_IP[2],
                       se::cfg::ENC_NET_IP[3]);
    }
    return TRUE;
}

void CKernel::FinishBootId(se::BootIdCollector &bootId) {
    bootId.AddCounterSample();   // after the network stacks
    unsigned rngWords = bootId.AddHwRandom(4, 500000);
    m_BootId = bootId.Finish();
    m_Logger.Write(From, LogNotice, "boot id %08X (%u hardware random words, %u samples)", m_BootId,
                   rngWords, bootId.Samples());
}

// Created suspended; Run() starts them once core 0 is in its loop.
void CKernel::CreateTasks() {
#if CFG_EXT_SWITCHABLE
    // Bench build (add-switchable-ext-source): both endpoints; core 1 selects.
    char line[96];
    se::FormatExtSwitchBootLine(se::cfg::EXT_BOOT_SOURCE, line, sizeof line);
    m_Logger.Write(From, LogWarning, "%s", line);
    m_pZmq = new se::ZmqSubTask(se::ExtEndpoint{m_pNetEnc, se::cfg::EXT_REAL_HOST},
                                se::ExtEndpoint{m_pNetFe, se::cfg::EXT_SIM_HOST}, se::cfg::EXT_BOOT_SOURCE);
#else
    CNetSubSystem *pZmqNet = se::cfg::EXT_ON_FRONTEND ? m_pNetFe : m_pNetEnc;
    if (se::cfg::EXT_ON_FRONTEND) {
        m_Logger.Write(From, LogWarning, "BENCH BUILD: external encoder expected on the frontend network");
    }
    if (pZmqNet) {
        se::ExtEndpoint ep{pZmqNet, se::cfg::EXT_HOST};
        m_pZmq = new se::ZmqSubTask(ep, ep, se::cfg::EXT_BOOT_SOURCE);
    }
#endif
    if (m_pNetFe) {
        const u8 *ip = se::cfg::SINGLE_NIC ? se::cfg::ENC_NET_IP : se::cfg::FE_NET_IP;
        m_Logger.Write(From, LogNotice, "frontend network: %u.%u.%u.%u on net device %u", ip[0], ip[1],
                       ip[2], ip[3], se::cfg::SINGLE_NIC ? 0 : 1);
        m_pStatus = new se::StatusServerTask(m_pNetFe, m_BootId);
    }
}

static void CleanToPointOfCoherency(uintptr start, uintptr len) {
    u64 ctr;
    asm volatile("mrs %0, ctr_el0" : "=r"(ctr));
    uintptr line = 4u << ((ctr >> 16) & 0xF);   // DminLine, bytes
    for (uintptr a = start & ~(line - 1); a < start + len; a += line) {
        asm volatile("dc cvac, %0" : : "r"(a) : "memory");
    }
    asm volatile("dsb sy" ::: "memory");
}

boolean CKernel::StartCore1() {
    se::DiagProbeCore1(m_Logger);   // empty unless make DIAG=psci
    // Core 1 starts with its MMU and caches off and reads Circle's shared
    // objects straight from DRAM. Circle's set/way CleanDataCache() misses
    // the BCM2712's L3 (its L3 loop encodes level 1, i.e. L2 again), so dirty
    // lines could still sit in L3: clean everything core 1 may read to the
    // point of coherency by address, which reaches DRAM through every level.
    CleanToPointOfCoherency(MEM_KERNEL_START, MEM_HEAP_START + 64 * MEGABYTE - MEM_KERNEL_START);

    // Core 1 last, after all core-0 initialisation.
    m_pSafety = new se::SafetyCore(m_Core1Hw);
    m_pRunner = new CSafetyCoreRunner(CMemorySystem::Get(), m_pSafety);
    if (!m_pRunner->Initialize()) {
        m_Logger.Write(From, LogPanic, "cannot start core 1");
        return FALSE;
    }
    return TRUE;
}

// Serial console: the only command is "ack" (request to clear a latched trip;
// core 1 decides whether it is accepted).
void CKernel::PollConsole() {
    char buf[16];
    int n = m_Serial.Read(buf, sizeof buf);
    for (int i = 0; i < n; i++) {
        const char *line = m_Console.Feed(buf[i]);
        if (line == nullptr) continue;
        if (strcmp(line, "ack") == 0) {
            se::AtomicInc(&se::g_Shared.ackRequests);
            m_Logger.Write(From, LogNotice, "console: ack requested");
        } else {
            m_Logger.Write(From, LogNotice, "console: unknown command \"%s\" (only \"ack\")", line);
        }
    }
}

void CKernel::DrainEvents() {
    se::MonitorEvent e;
    char buf[160];
    while (se::g_Shared.events.Pop(&e)) {
        se::FormatEvent(e, buf, sizeof buf);
        TLogSeverity sev = e.type == se::EventType::Trip ? LogWarning : LogNotice;
        m_Logger.Write("safety", sev, "%s", buf);
    }
}

void CKernel::StatusLine() {
    se::SnapshotBox box;
    if (!se::g_Shared.snapshot.Read(&box, 16)) return;
    char buf[320];      // the zone build's STATUS line is about 270 characters
    se::FormatStatus(box.s, (u64)box.s.uptimeMs * 1000, buf, sizeof buf);
    m_Logger.Write("safety", LogNotice, "%s", buf);
}

// The core-0 loop: about every 5 ms. Everything here is logging and console
// input; the safety decisions run on core 1 and reach core 0 only through
// g_Shared.
TShutdownMode CKernel::Run() {
    StartTasks();
    m_LastStatusTicks = m_Timer.GetTicks();
    for (;;) {
        Heartbeat();
        PollConsole();
        DrainEvents();
        EverySecond();
        FaultTestHangCore0();
        m_Scheduler.MsSleep(5);   // lets the ZMQ, status and TCP/IP tasks run
    }
    return ShutdownHalt;
}

// Tasks are created suspended and only start once core 0 is in its loop.
void CKernel::StartTasks() {
    if (m_pZmq) m_pZmq->Start();
    if (m_pStatus) m_pStatus->Start();
}

// Core 1 watches this counter; if it stops, core 1 trips (net-stale).
void CKernel::Heartbeat() {
    se::AtomicInc(&se::g_Shared.heartbeat);
    if (!m_Core1Logged && se::AtomicGet(&se::g_Shared.core1Started)) {
        m_Logger.Write(From, LogNotice, "core1 alive: safety cycle running, watchdog %us",
                       se::cfg::WATCHDOG_TIMEOUT_S);
        m_Core1Logged = true;
    }
}

// Called every pass; does something once per second: the STATUS line, and
// every 10th second the diag lines.
void CKernel::EverySecond() {
    if (m_Timer.GetTicks() - m_LastStatusTicks < HZ) return;
    m_LastStatusTicks += HZ;
    StatusLine();
    if (++m_Seconds % 10 == 0) LogDiagnostics();
}

// Zero counters for a task that is not running.
static const se::ExtCounters kNoExt{};
static const se::StatusResponder kNoStatus(0);

void CKernel::LogDiagnostics() {
    const se::ExtCounters &zc = m_pZmq ? m_pZmq->Counters() : kNoExt;
    const se::StatusResponder &sr = m_pStatus ? m_pStatus->Responder() : kNoStatus;
    m_Logger.Write(From, LogNotice,
                   "diag: events dropped %llu, ext mailbox retries-exhausted %u, "
                   "torn snapshots %u, status answered %u malformed %u limited %u, "
                   "ext accepted %u rejected %u (size %u format %u range %u) losses %u",
                   (unsigned long long)se::g_Shared.events.Dropped(),
                   se::AtomicGet(&se::g_Shared.extMailboxReadFailures),
                   m_pStatus ? m_pStatus->TornSnapshots() : 0,
                   sr.answered, sr.malformed, sr.rateLimited,
                   zc.accepted, zc.Rejected(), zc.rejectedSize, zc.rejectedFormat,
                   zc.rejectedRange, zc.connectionLosses);
    if (m_pStatus) {
        const se::SetGuard &g = m_pStatus->Guard();
        m_Logger.Write(From, LogNotice,
                       "diag: boot id %08X, XSET forwarded %u, not applied %u (bad HMAC %u, "
                       "malformed %u, rate-limited %u, rejected %u), timeouts %u",
                       m_BootId, g.forwarded, g.NotApplied(), g.authFailed, g.malformed,
                       g.rateLimited, g.rejected, m_pStatus->SetTimeouts());
    }
}

#ifdef SE_FAULT_HANG_CORE0
// Test build only (make FAULT=hang-core0): 3 s after the first running cycle,
// core 0 stops (no heartbeat, no scheduling), so core 1 must trip and the
// watchdog must restart the board.
void CKernel::FaultTestHangCore0() {
    static unsigned runSinceTicks = 0;
    se::SnapshotBox b;
    if (runSinceTicks == 0 && se::g_Shared.snapshot.Read(&b, 16) && !b.s.tripped) {
        runSinceTicks = m_Timer.GetTicks();
        m_Logger.Write(From, LogWarning, "FAULT TEST: core 0 hangs in 3 s");
    }
    if (runSinceTicks != 0 && m_Timer.GetTicks() - runSinceTicks > 3 * HZ) {
        for (;;) {}
    }
}
#endif
