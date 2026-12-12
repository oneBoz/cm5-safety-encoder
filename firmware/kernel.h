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

#include "firmware/console_reader.h"
#include "firmware/core1_runner.h"
#include "firmware/hal_circle.h"
#include "firmware/safety_core.h"
#include "firmware/status_server.h"
#include "firmware/zmq_sub.h"

namespace se { class BootIdCollector; }

enum TShutdownMode { ShutdownNone, ShutdownHalt, ShutdownReboot };

class CKernel {
public:
    CKernel();
    boolean Initialize();
    TShutdownMode Run();

private:
    static void PanicHandler();

    // Initialize() steps, in the order they run (see kernel.cpp).
    void ForceOutputsSafe();
    boolean StartCircleServices();
    void LogBuildInfo();
    void CreateCore1Hardware();
    boolean StartNetworks(se::BootIdCollector &bootId);
    void FinishBootId(se::BootIdCollector &bootId);
    void CreateTasks();
    boolean StartCore1();

    // Run() loop steps.
    void StartTasks();
    void Heartbeat();
    void PollConsole();
    void DrainEvents();
    void EverySecond();
    void StatusLine();
    void LogDiagnostics();
#ifdef SE_FAULT_HANG_CORE0
    void FaultTestHangCore0();
#else
    void FaultTestHangCore0() {}
#endif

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
    se::ConsoleReader m_Console;

    // Run() loop state.
    bool     m_Core1Logged = false;
    unsigned m_LastStatusTicks = 0;
    unsigned m_Seconds = 0;
};

#endif
