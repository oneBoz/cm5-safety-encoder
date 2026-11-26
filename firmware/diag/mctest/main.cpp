// Minimal multicore start test for this U-Boot + BL31 setup.
#include <circle/interrupt.h>
#include <circle/serial.h>
#include <circle/timer.h>
#include <circle/logger.h>
#include <circle/multicore.h>
#include <circle/memory.h>
#include <circle/bcmwatchdog.h>
#include <circle/usb/usbhcidevice.h>
#include <circle/sched/scheduler.h>
#include <circle/net/netsubsystem.h>
#include <circle/netdevice.h>
#include <circle/startup.h>
#include <circle/exceptionhandler.h>
#include <circle/devicenameservice.h>
#include <circle/koptions.h>

static volatile unsigned s_alive[4];

class CMC : public CMultiCoreSupport {
public:
    CMC() : CMultiCoreSupport(CMemorySystem::Get()) {}
    void Run(unsigned nCore) override { s_alive[nCore] = 1; while (nCore == 1) { asm volatile("wfe"); } }
};

static void Panic() { CBcmWatchdog wd; wd.Start(1); }

int main(void) {
    { CBcmWatchdog wd0; wd0.Start(15); }   // safety net: any hang -> restart into U-Boot
    CKernelOptions opts;
    CDeviceNameService dns;
    CExceptionHandler exc;
    CInterruptSystem irq;
    CSerialDevice serial(nullptr, FALSE, 10);
    CTimer timer(&irq);
    CLogger logger(LogDebug, &timer);
    irq.Initialize(); serial.Initialize(115200); logger.Initialize(&serial); timer.Initialize();
    logger.RegisterPanicHandler(Panic);
#if defined(MC_VARIANT_A)
    const char *v = "A: cores only";
#elif defined(MC_VARIANT_B)
    const char *v = "B: USB first";
#else
    const char *v = "C: USB + 2 net stacks first";
#endif
    logger.Write("mctest", LogNotice, "variant %s", v);
#if defined(MC_VARIANT_B) || defined(MC_VARIANT_C)
    CUSBHCIDevice usb(&irq, &timer);
    CScheduler sched;
    CNetDevice::InitializeOnBoardDevice();
    usb.Initialize();
    logger.Write("mctest", LogNotice, "USB up, %u net devices", CNetDevice::GetNumNetDevices());
#endif
#if defined(MC_VARIANT_C)
    static const u8 ip0[] = {192,168,3,49}, ip1[] = {192,168,2,49}, mask[] = {255,255,255,0};
    CNetSubSystem n0(ip0, mask, 0, 0, "a", NetDeviceTypeEthernet, 0);
    CNetSubSystem n1(ip1, mask, 0, 0, "b", NetDeviceTypeEthernet, 1);
    logger.Write("mctest", LogNotice, "net0 %d net1 %d", n0.Initialize(FALSE), n1.Initialize(FALSE));
#endif
    CMC mc;
    boolean ok = mc.Initialize();
    timer.MsDelay(100);
    logger.Write("mctest", LogNotice, "RESULT Initialize=%d alive: %u %u %u", ok, s_alive[1], s_alive[2], s_alive[3]);
    CBcmWatchdog wd; wd.Start(2);   // back to U-Boot for the next test
    for (;;) {}
    return 0;
}
