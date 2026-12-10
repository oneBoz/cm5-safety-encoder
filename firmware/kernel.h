// firmware/kernel.h - core 0: console, logging, two TCP/IP stacks, the ZMQ
// SUB task and the UDP status task; starts the safety cycle on core 1.
#ifndef SE_KERNEL_H
#define SE_KERNEL_H

#include <circle/actled.h>
#include <circle/devicenameservice.h>
#include <circle/exceptionhandler.h>
#include <circle/interrupt.h>
#include <circle/koptions.h>
#include <circle/logger.h>
#include <circle/multicore.h>
#include <circle/net/netsubsystem.h>
#include <circle/sched/scheduler.h>
#include <circle/serial.h>
#include <circle/timer.h>
#include <circle/types.h>
#include <circle/usb/usbhcidevice.h>

#include "firmware/hal_circle.h"
#include "firmware/safety_core.h"
#include "firmware/status_server.h"
#include "firmware/zmq_sub.h"

#ifndef ARM_ALLOW_MULTI_CORE
#error The safety monitor needs Circle built with ARM_ALLOW_MULTI_CORE (see docs/bringup.md).
#endif

enum TShutdownMode { ShutdownNone, ShutdownHalt, ShutdownReboot };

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

class CKernel {
public:
    CKernel();
    boolean Initialize();
    TShutdownMode Run();

private:
    static void PanicHandler();
    void PollConsole();
    void DrainEvents();
    void StatusLine();

    // do not change this order
    CActLED            m_ActLED;
    CKernelOptions     m_Options;
    CDeviceNameService m_DeviceNameService;
    CExceptionHandler  m_ExceptionHandler;
    CInterruptSystem   m_Interrupt;
    CSerialDevice      m_Serial;
    CTimer             m_Timer;
    CLogger            m_Logger;
    CUSBHCIDevice      m_USBHCI;
    CScheduler         m_Scheduler;

    CNetSubSystem     *m_pNetEnc = nullptr;   // net device 0, onboard eth0
    CNetSubSystem     *m_pNetFe = nullptr;    // net device 1, USB adapter
    se::ZmqSubTask    *m_pZmq = nullptr;
    se::StatusServerTask *m_pStatus = nullptr;
    se::BitBangSsiPort *m_pSsi = nullptr;
    se::GpioRelay     *m_pRelay = nullptr;
    se::BitBangSsiPort *m_pSsiEl = nullptr;   // zone build, separate elevation clock
    se::GpioInhibit   *m_pInhibit = nullptr;  // zone build
    se::SafetyCore    *m_pSafety = nullptr;
    CSafetyCoreRunner *m_pRunner = nullptr;

    uint32_t m_BootId = 0;
    char     m_line[32];
    unsigned m_lineLen = 0;
};

#endif
