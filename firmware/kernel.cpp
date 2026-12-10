// firmware/kernel.cpp
#include "firmware/kernel.h"
#include "core/config.h"
#include "core/monitor.h"
#include "firmware/boot_id.h"
#include "firmware/shared_state.h"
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

static void CleanToPointOfCoherency(uintptr start, uintptr len) {
    u64 ctr;
    asm volatile("mrs %0, ctr_el0" : "=r"(ctr));
    uintptr line = 4u << ((ctr >> 16) & 0xF);   // DminLine, bytes
    for (uintptr a = start & ~(line - 1); a < start + len; a += line) {
        asm volatile("dc cvac, %0" : : "r"(a) : "memory");
    }
    asm volatile("dsb sy" ::: "memory");
}

#ifdef SE_DIAG_PSCI
#include <circle/synchronize.h>
extern "C" void se_diag_psci_entry(void);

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
static void ProbeCore1(CLogger &log) {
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
#endif

CKernel::CKernel()
#ifdef SE_DIAG_POLLED_SERIAL
    : m_Serial(nullptr, FALSE, 10),        // polled: bring-up diagnostics only
#else
    : m_Serial(&m_Interrupt, FALSE, 10),   // Pi 5 debug UART (uart10)
#endif
      m_Timer(&m_Interrupt),
      m_Logger(m_Options.GetLogLevel(), &m_Timer),
      m_USBHCI(&m_Interrupt, &m_Timer) {
    m_line[0] = '\0';
}

void CKernel::PanicHandler() {
    se::RelayForceLow();   // register level, before the system halts
    se::WatchdogArmRaw(se::cfg::WATCHDOG_TIMEOUT_S);  // then restart within 1 s
}

boolean CKernel::Initialize() {
    // The relay latch is forced low first thing, before anything can fail.
    se::GpioPreload();
    // Start-up guard: a hang before core 1 runs restarts the board. Core 1
    // takes the watchdog over with the 1 s timeout once its cycle runs.
    se::WatchdogArmRaw(15);

    if (!m_Interrupt.Initialize() || !m_Serial.Initialize(115200) || !m_Logger.Initialize(&m_Serial) ||
        !m_Timer.Initialize()) {
        return FALSE;
    }
    m_Logger.RegisterPanicHandler(PanicHandler);
    m_Logger.Write(From, LogNotice, "safety-encoder %s, built " __DATE__ " " __TIME__, se::cfg::BUILD_ID);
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
        m_Logger.Write(From, LogNotice,
                       "zone inhibit: el SSI data GPIO%u, clock GPIO%u%s; inhibit GPIO%u; az window [%d, %d] mdeg",
                       se::cfg::GPIO_EL_SSI_DATA,
                       se::cfg::EL_SSI_SHARED_CLOCK ? se::cfg::GPIO_SSI_CLOCK : se::cfg::GPIO_EL_SSI_CLOCK,
                       se::cfg::EL_SSI_SHARED_CLOCK ? " (shared with az)" : "",
                       se::cfg::GPIO_INHIBIT, (int)se::cfg::AZ_LIMIT_MIN_MDEG,
                       (int)se::cfg::AZ_LIMIT_MAX_MDEG);
    }
#endif
    se::BootIdCollector bootId;
    bootId.AddCounterSample();

    // Hardware owned by core 1: relay output-low, SSI clock idle high.
    m_pRelay = new se::GpioRelay();
#if CFG_ZONE_INHIBIT
    // Zone build: inhibit output-low; elevation on its own clock or sampled
    // on the azimuth clock (design D2).
    m_pInhibit = new se::GpioInhibit();
    if (se::cfg::EL_SSI_SHARED_CLOCK) {
        m_pSsi = new se::BitBangSsiPort(se::cfg::GPIO_SSI_CLOCK, se::cfg::GPIO_SSI_DATA,
                                        se::cfg::GPIO_EL_SSI_DATA);
    } else {
        m_pSsi = new se::BitBangSsiPort();
        m_pSsiEl = new se::BitBangSsiPort(se::cfg::GPIO_EL_SSI_CLOCK, se::cfg::GPIO_EL_SSI_DATA);
    }
#else
    m_pSsi = new se::BitBangSsiPort();
#endif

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
    bootId.AddCounterSample();   // after the network stacks
    unsigned rngWords = bootId.AddHwRandom(4, 500000);
    m_BootId = bootId.Finish();
    m_Logger.Write(From, LogNotice, "boot id %08X (%u hardware random words, %u samples)", m_BootId,
                   rngWords, bootId.Samples());

    CNetSubSystem *pZmqNet = se::cfg::EXT_ON_FRONTEND ? m_pNetFe : m_pNetEnc;
    if (se::cfg::EXT_ON_FRONTEND) {
        m_Logger.Write(From, LogWarning, "BENCH BUILD: external encoder expected on the frontend network");
    }
    if (pZmqNet) m_pZmq = new se::ZmqSubTask(pZmqNet);
    if (m_pNetFe) {
        const u8 *ip = se::cfg::SINGLE_NIC ? se::cfg::ENC_NET_IP : se::cfg::FE_NET_IP;
        m_Logger.Write(From, LogNotice, "frontend network: %u.%u.%u.%u on net device %u", ip[0], ip[1],
                       ip[2], ip[3], se::cfg::SINGLE_NIC ? 0 : 1);
        m_pStatus = new se::StatusServerTask(m_pNetFe, m_BootId);
    }

#ifdef SE_DIAG_PSCI
    ProbeCore1(m_Logger);
#endif
    // Core 1 starts with its MMU and caches off and reads Circle's shared
    // objects straight from DRAM. Circle's set/way CleanDataCache() misses
    // the BCM2712's L3 (its L3 loop encodes level 1, i.e. L2 again), so dirty
    // lines could still sit in L3: clean everything core 1 may read to the
    // point of coherency by address, which reaches DRAM through every level.
    CleanToPointOfCoherency(MEM_KERNEL_START, MEM_HEAP_START + 64 * MEGABYTE - MEM_KERNEL_START);

    // Core 1 last, after all core-0 initialisation.
    m_pSafety = new se::SafetyCore(m_pSsi, m_pRelay, m_pSsiEl, m_pInhibit);
    m_pRunner = new CSafetyCoreRunner(CMemorySystem::Get(), m_pSafety);
    if (!m_pRunner->Initialize()) {
        m_Logger.Write(From, LogPanic, "cannot start core 1");
        return FALSE;
    }
    return TRUE;
}

void CKernel::PollConsole() {
    char buf[16];
    int n = m_Serial.Read(buf, sizeof buf);
    for (int i = 0; i < n; i++) {
        char c = buf[i];
        if (c == '\r' || c == '\n') {
            m_line[m_lineLen] = '\0';
            if (m_lineLen > 0) {
                if (strcmp(m_line, "ack") == 0) {
                    se::AtomicInc(&se::g_Shared.ackRequests);
                    m_Logger.Write(From, LogNotice, "console: ack requested");
                } else {
                    m_Logger.Write(From, LogNotice, "console: unknown command \"%s\" (only \"ack\")", m_line);
                }
            }
            m_lineLen = 0;
        } else if (m_lineLen + 1 < sizeof m_line && c >= ' ' && c < 127) {
            m_line[m_lineLen++] = c;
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

TShutdownMode CKernel::Run() {
    // Tasks are created suspended and only start once core 0 is in its loop.
    if (m_pZmq) m_pZmq->Start();
    if (m_pStatus) m_pStatus->Start();

    bool core1Logged = false;
    unsigned lastStatus = m_Timer.GetTicks();
    unsigned seconds = 0;
    for (;;) {
        se::AtomicInc(&se::g_Shared.heartbeat);
        if (!core1Logged && se::AtomicGet(&se::g_Shared.core1Started)) {
            m_Logger.Write(From, LogNotice, "core1 alive: safety cycle running, watchdog %us",
                           se::cfg::WATCHDOG_TIMEOUT_S);
            core1Logged = true;
        }
        PollConsole();
        DrainEvents();
        if (m_Timer.GetTicks() - lastStatus >= HZ) {
            lastStatus += HZ;
            StatusLine();
            if (++seconds % 10 == 0) {
                m_Logger.Write(From, LogNotice,
                               "diag: events dropped %llu, ext mailbox retries-exhausted %u, "
                               "torn snapshots %u, status answered %u malformed %u limited %u, "
                               "ext accepted %u rejected %u (size %u format %u range %u) losses %u",
                               (unsigned long long)se::g_Shared.events.Dropped(),
                               se::AtomicGet(&se::g_Shared.extMailboxReadFailures),
                               m_pStatus ? m_pStatus->TornSnapshots() : 0,
                               m_pStatus ? m_pStatus->Responder().answered : 0,
                               m_pStatus ? m_pStatus->Responder().malformed : 0,
                               m_pStatus ? m_pStatus->Responder().rateLimited : 0,
                               m_pZmq ? m_pZmq->Counters().accepted : 0,
                               m_pZmq ? m_pZmq->Counters().Rejected() : 0,
                               m_pZmq ? m_pZmq->Counters().rejectedSize : 0,
                               m_pZmq ? m_pZmq->Counters().rejectedFormat : 0,
                               m_pZmq ? m_pZmq->Counters().rejectedRange : 0,
                               m_pZmq ? m_pZmq->Counters().connectionLosses : 0);
                if (m_pStatus) {
                    const se::SetGuard &g = m_pStatus->Guard();
                    m_Logger.Write(From, LogNotice,
                                   "diag: boot id %08X, XSET forwarded %u, not applied %u (bad HMAC %u, "
                                   "malformed %u, rate-limited %u, rejected %u), timeouts %u",
                                   m_BootId, g.forwarded, g.NotApplied(), g.authFailed, g.malformed,
                                   g.rateLimited, g.rejected, m_pStatus->SetTimeouts());
                }
            }
        }
#ifdef SE_FAULT_HANG_CORE0
        {   // Test build only: core 0 stops (no heartbeat, no scheduling).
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
        m_Scheduler.MsSleep(5);
    }
    return ShutdownHalt;
}
