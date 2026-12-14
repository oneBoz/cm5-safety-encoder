// Fake board (add-runtime-cross-tolerance 4.2): the real core/ Monitor and
// status/tolerance codecs, the real firmware/tol_exchange.h, driven by a
// simulated SSI encoder and external channel, answering XREQ and XSET on a
// UDP port. Lets the Mac tools be tested end to end without the encoder.
//
//   fake_board [--port 15002] [--key FILE] [--boot-id HEX]
//              [--distance RAD] [--mode running|tripped] [--pos COUNTS]
//              [--limits MIN MAX] [--log FILE] [--zone AZ_DEG EL_DEG]
//
// --mode running acknowledges automatically once both channels are valid;
// tripped stays in power-up. --log appends serial-console lines in the
// firmware's format (boot-id line, safety events, TOL lines, a STATUS line
// per second, a diag line every 10 s), like tools/serialmon.py writes them.
// Commands on stdin, one per line:
//   distance RAD    set the yaw offset between the channels
//   ack             operator acknowledgement
//   stop / start    stop / resume answering UDP (board "not responding")
//   quit
// --zone (add-az-el-zone-inhibit 5.2) runs the monitor in zone mode with the
// built-in map (firmware/zone_map.h) and the core/config.h calibration, the
// mount starting at AZ_DEG, EL_DEG; status replies then carry the v4 zone
// block and STATUS lines the zone tail. Extra stdin commands:
//   az DEG / el DEG  slew there at 50 deg/s (the external channel follows)
//   elbad 1|0        elevation encoder unplugged / plugged back in
// --el-source manual (with --zone; add-manual-elevation-test-input) acts as the
// `make ZONE=1 EL_SOURCE=manual` build: elevation comes from core/manual_el,
// set by signed XSET parameter 2; flag 0x10, el_src=manual and the TEST BUILD
// and TESTEL lines as the firmware writes them. `el DEG` is then ignored.
// --ext-switch sim|real (add-switchable-ext-source) acts as an `EXT_SWITCH=1`
// build booting on that source: XSET parameter 3 switches it while tripped
// (decided on the safety thread, as on core 1), flag 0x20/0x40, ext_src= on
// STATUS lines, the BENCH BUILD and EXTSRC lines. After a switch the channel
// is disconnected for 200 ms (the reconnect), then valid on the new source.
// Extra stdin command:
//   absent sim|real|none   that endpoint never answers (stays ext-disconnected)
// Safety-cycle time is virtual (exactly 1 ms per cycle, paced by the wall
// clock), so the Mac's scheduler cannot cause overrun trips. Log lines match
// the firmware's.
#include "core/log_format.h"
#include "core/manual_el.h"
#include "core/ssi_frame.h"
#include "core/monitor.h"
#include "core/status_codec.h"
#include "core/text.h"
#include "firmware/shared.h"
#include "firmware/shared_state.h"
#include "firmware/tol_exchange.h"
#include "firmware/zone_map.h"
#include "../fakes.h"

#include <arpa/inet.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <mutex>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

namespace {

std::mutex g_logMutex;
FILE *g_logFile = nullptr;
const auto g_start = std::chrono::steady_clock::now();

// One console line: stdout as before, and the serial-log file with the
// Circle logger prefix "HH:MM:SS.cc source: ".
void LogFrom(const char *source, const char *line) {
    std::lock_guard<std::mutex> lk(g_logMutex);
    std::printf("%s\n", line);
    std::fflush(stdout);
    if (g_logFile) {
        long long cs = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - g_start).count() / 10;
        std::fprintf(g_logFile, "%02lld:%02lld:%02lld.%02lld %s: %s\n", cs / 360000, cs / 6000 % 60,
                     cs / 100 % 60, cs % 100, source, line);
        std::fflush(g_logFile);
    }
}
void Log(const char *line) { LogFrom("safety", line); }

struct Shared {
    se::SeqlockMailbox<se::StatusSnapshot> snapshot;
    se::SeqlockMailbox<se::TolRequestBox> tolRequest;
    se::SeqlockMailbox<se::TolResultBox> tolResult;
    std::atomic<uint32_t> ackRequests{0};
    std::atomic<double> distance{0.0};
    std::atomic<bool> stop{false};
    std::atomic<bool> answering{true};
    std::atomic<double> azTarget{0.0}, elTarget{0.0};   // --zone: pointing, deg
    std::atomic<bool> elBad{false};
    se::SeqlockMailbox<se::TestElBox> testElTarget;     // --el-source manual
    se::SeqlockMailbox<se::TolRequestBox> extSrcRequest;  // --ext-switch
    se::SeqlockMailbox<se::ExtSrcResultBox> extSrcResult;
    std::atomic<int> absent{-1};                          // endpoint that never answers
};

// --zone: raw encoder count for an angle, with the core/config.h calibration.
uint32_t RawAt(double deg, int64_t zero, int64_t ratio) {
    double c = (double)zero + deg * 4096.0 * (double)ratio / 360.0;
    return (uint32_t)(int64_t)(c < 0 ? c - 0.5 : c + 0.5);
}

void SafetyLoop(Shared &sh, bool autoAck, uint32_t pos, se::LimitParams limits, bool zone, bool manualEl,
                int extSwitch) {
    se::MonitorParams mp;
    mp.limits = limits;
    if (extSwitch >= 0) mp.extBootSource = (uint8_t)extSwitch;
    mp.zoneEnabled = zone;
    if (zone) mp.zoneMap = &se::zonemap::Map();
    se::Monitor mon(mp);
    double az = sh.azTarget.load(), el = sh.elTarget.load();
    const double SLEW = 0.05;     // deg per 1 ms cycle: 50 deg/s
    se::TolApplier tol;
    se::TolApplier extSrc;
    uint32_t subGen = 0;            // generation the simulated subscriber publishes
    uint64_t reconnectAt = 0;       // after a switch: when the new connection is up
    se::ManualElSource manual;
    uint32_t manualGen = 0;
    uint32_t cycles = 0;
    uint64_t now = 1000000;
    uint32_t heartbeat = 0, lastAck = 0;
    uint64_t accepted = 0;
    bool autoAcked = !autoAck;
    auto next = std::chrono::steady_clock::now();
    while (!sh.stop.load()) {
        next += std::chrono::milliseconds(1);
        std::this_thread::sleep_until(next);
        if (std::chrono::steady_clock::now() - next > std::chrono::milliseconds(50)) {
            next = std::chrono::steady_clock::now();   // resync after a long stall
        }
        now += 1000;   // virtual time: exactly one cycle
        se::MonitorInputs in{};
        in.nowUs = now;
        in.ssi = setest::CleanFrame(pos);
        in.ext.connected = true;
        in.ext.hasSample = true;
        in.ext.rxTimeUs = now - 300;
        in.ext.yaw = se::SsiAngle(pos) + sh.distance.load();
        in.ext.pitch = 0.0;
        if (zone) {
            double ta = sh.azTarget.load(), te = sh.elTarget.load();
            az += ta > az ? std::min(SLEW, ta - az) : -std::min(SLEW, az - ta);
            el += te > el ? std::min(SLEW, te - el) : -std::min(SLEW, el - te);
            uint32_t azRaw = RawAt(az, mp.azZeroRaw, mp.azRatio), elRaw = RawAt(el, mp.elZeroRaw, mp.elRatio);
            in.ssi = setest::CleanFrame(azRaw);
            in.ssiEl = sh.elBad.load() ? setest::UnpluggedFrame() : setest::CleanFrame(elRaw);
            if (manualEl) {   // as firmware/manual_el_port.h
                se::TestElBox b;
                if (sh.testElTarget.Read(&b, 3) && b.generation != manualGen) {
                    manualGen = b.generation;
                    manual.SetTarget(b.mdeg);
                }
                manual.Step();
                manual.Frame(&in.ssiEl);
                elRaw = se::DecodeSsiFrame(in.ssiEl).position;
            }
            in.ext.yaw = se::SsiAngle(azRaw) + sh.distance.load();
            in.ext.pitch = se::SsiAngle(elRaw);
        }
        in.ext.accepted = ++accepted;
        if (extSwitch >= 0) {        // as zmq_sub following extSelect, with a 200 ms reconnect
            if (subGen != mon.ExtGeneration() && reconnectAt == 0) reconnectAt = now + 200000;
            if (reconnectAt != 0 && now >= reconnectAt) {
                subGen = mon.ExtGeneration();
                reconnectAt = 0;
            }
            in.ext.gen = subGen;
            if (reconnectAt != 0 || sh.absent.load() == (int)mon.ExtSource()) {
                in.ext.connected = false;
                in.ext.hasSample = false;
            }
        }
        uint32_t ack = sh.ackRequests.load();
        in.ackRequest = ack != lastAck;
        lastAck = ack;
        if (!autoAcked && mon.Tripped() && now > 1000000 + 10000) {
            in.ackRequest = true;      // --mode running: acknowledge once at 10 ms
            autoAcked = true;
        }
        in.heartbeat = ++heartbeat;

        tol.Step(sh.tolRequest, sh.tolResult, [&mon](uint32_t urad) { return mon.SetTolerance(urad); });
        if (extSwitch >= 0) {
            extSrc.Step(sh.extSrcRequest, sh.extSrcResult,
                        [&mon](uint32_t v) { return mon.SetExtSource(v > 0xFF ? 0xFF : (uint8_t)v); });
        }
        se::MonitorOutputs out = mon.Step(in);
        if (zone) mon.CheckOutputs(out.relay, out.inhibitHigh, &out);   // ideal outputs
        else mon.CheckOutput(out.relay, &out);     // ideal relay: readback = command
        out.snapshot.worstCycleUs = 40;
        sh.snapshot.Write(out.snapshot);
        char buf[320];
        for (size_t i = 0; i < out.nEvents; i++) {
            se::FormatEvent(out.events[i], buf, sizeof buf);
            Log(buf);
        }
        if (++cycles % 1000 == 0) {           // once per second, like the firmware
            se::FormatStatus(out.snapshot, (uint64_t)out.snapshot.uptimeMs * 1000, buf, sizeof buf, manualEl,
                             extSwitch >= 0);
            Log(buf);
        }
    }
}

bool ReadKey(const char *path, uint8_t key[32]) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    f.read((char *)key, 32);
    return f.gcount() == 32;
}

} // namespace

int main(int argc, char **argv) {
    int port = 15002;
    const char *keyPath = "secrets/tol_key.bin";
    uint32_t bootId = 0xFA4EB007u;
    double distance = 0.0;
    bool running = true;
    uint32_t pos = 100000;                 // inside the default window
    se::LimitParams limits;
    const char *logPath = nullptr;
    bool zone = false, manualEl = false;
    int extSwitch = -1;                    // --ext-switch: boot source (0 real, 1 sim)
    double az0 = 0.0, el0 = 0.0;
    for (int i = 1; i + 1 < argc; i += 2) {
        std::string a = argv[i];
        if (a == "--port") port = std::atoi(argv[i + 1]);
        else if (a == "--key") keyPath = argv[i + 1];
        else if (a == "--boot-id") bootId = (uint32_t)std::strtoul(argv[i + 1], nullptr, 16);
        else if (a == "--distance") distance = std::atof(argv[i + 1]);
        else if (a == "--mode") running = std::string(argv[i + 1]) == "running";
        else if (a == "--pos") pos = (uint32_t)std::strtoul(argv[i + 1], nullptr, 10);
        else if (a == "--log") logPath = argv[i + 1];
        else if (a == "--limits" && i + 2 < argc) {
            limits.limitMin = std::atoll(argv[i + 1]);
            limits.limitMax = std::atoll(argv[i + 2]);
            i++;
        }
        else if (a == "--zone" && i + 2 < argc) {
            zone = true;
            az0 = std::atof(argv[i + 1]);
            el0 = std::atof(argv[i + 2]);
            i++;
        }
        else if (a == "--el-source") {
            if (std::string(argv[i + 1]) != "manual") {
                std::fprintf(stderr, "--el-source must be 'manual'\n");
                return 2;
            }
            manualEl = true;
        }
        else if (a == "--ext-switch") {
            std::string v = argv[i + 1];
            if (v != "sim" && v != "real") {
                std::fprintf(stderr, "--ext-switch must be 'sim' or 'real'\n");
                return 2;
            }
            extSwitch = v == "sim" ? se::cfg::EXT_SOURCE_SIM : se::cfg::EXT_SOURCE_REAL;
        }
        else { std::fprintf(stderr, "unknown option %s\n", argv[i]); return 2; }
    }
    if (manualEl && !zone) {
        std::fprintf(stderr, "--el-source manual needs --zone\n");
        return 2;
    }
    if (logPath && !(g_logFile = std::fopen(logPath, "a"))) {
        std::perror(logPath);
        return 2;
    }
    uint8_t key[32];
    if (!ReadKey(keyPath, key)) {
        std::fprintf(stderr, "fake_board: cannot read 32-byte key from %s\n", keyPath);
        return 2;
    }

    char line[220];
    if (zone) {     // the firmware logs these before the boot id line
        const se::ZoneMap &zm = se::zonemap::Map();
        se::FormatZoneMapLine(&zm, se::ZoneMapHashOk(zm), line, sizeof line);
        LogFrom("kernel", line);
        if (manualEl) {
            std::snprintf(line, sizeof line, "zone inhibit: el from the console (no SSI); inhibit GPIO%u; "
                          "az window [%d, %d] mdeg (fake board)", se::cfg::GPIO_INHIBIT,
                          (int)se::cfg::AZ_LIMIT_MIN_MDEG, (int)se::cfg::AZ_LIMIT_MAX_MDEG);
            LogFrom("kernel", line);
            se::FormatTestBuildLine(se::cfg::EL_MANUAL_START_MDEG, se::cfg::EL_MANUAL_SLEW_MDEG_PER_MS, line,
                                    sizeof line);
        } else {
            std::snprintf(line, sizeof line, "zone inhibit: el SSI data GPIO%u, clock GPIO%u; inhibit GPIO%u; "
                          "az window [%d, %d] mdeg (fake board)", se::cfg::GPIO_EL_SSI_DATA,
                          se::cfg::GPIO_EL_SSI_CLOCK, se::cfg::GPIO_INHIBIT, (int)se::cfg::AZ_LIMIT_MIN_MDEG,
                          (int)se::cfg::AZ_LIMIT_MAX_MDEG);
        }
        LogFrom("kernel", line);
    }
    std::snprintf(line, sizeof line, "boot id %08X (fake board, 0 hardware random words, 0 samples)", bootId);
    LogFrom("kernel", line);
    if (extSwitch >= 0) {   // the firmware logs it when it creates the tasks, after the boot id
        se::FormatExtSwitchBootLine((uint8_t)extSwitch, line, sizeof line);
        LogFrom("kernel", line);
    }

    static Shared sh;
    sh.distance = distance;
    sh.azTarget = az0;
    sh.elTarget = el0;
    std::thread safety(SafetyLoop, std::ref(sh), running, pos, limits, zone, manualEl, extSwitch);
    std::thread input([] {
        std::string cmd;
        while (std::cin >> cmd) {
            if (cmd == "distance") { double d; std::cin >> d; sh.distance = d; }
            else if (cmd == "ack") { sh.ackRequests++; LogFrom("kernel", "console: ack requested"); }
            else if (cmd == "az") { double d; std::cin >> d; sh.azTarget = d; }
            else if (cmd == "el") { double d; std::cin >> d; sh.elTarget = d; }
            else if (cmd == "elbad") { int b; std::cin >> b; sh.elBad = b != 0; }
            else if (cmd == "absent") {
                std::string v;
                std::cin >> v;
                sh.absent = v == "sim" ? 1 : v == "real" ? 0 : -1;
            }
            else if (cmd == "stop") sh.answering = false;
            else if (cmd == "start") sh.answering = true;
            else if (cmd == "quit") break;
        }
        sh.stop = true;
    });

    int s = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, (sockaddr *)&addr, sizeof addr) != 0) {
        std::perror("bind");
        return 1;
    }
    timeval tv{0, 100000};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    std::snprintf(line, sizeof line, "fake_board: UDP 127.0.0.1:%d, boot id %08X, mode %s, distance %.6f%s",
                  port, bootId, running ? "running" : "tripped", distance,
                  manualEl ? ", zone, manual el" : zone ? ", zone" : "");
    if (extSwitch >= 0) {
        size_t l = std::strlen(line);
        std::snprintf(line + l, sizeof line - l, ", ext switch (boot %s)", extSwitch ? "sim" : "real");
    }
    {   // banner on stdout only (tests wait for it), not in the serial log
        std::lock_guard<std::mutex> lk(g_logMutex);
        std::printf("%s\n", line);
        std::fflush(stdout);
    }

    se::StatusLimits statusLimits;
    statusLimits.limitMin = (uint32_t)limits.limitMin;
    statusLimits.limitMax = (uint32_t)limits.limitMax;
    se::StatusResponder responder(100, statusLimits);
    auto lastDiag = std::chrono::steady_clock::now();
    se::SetGuard guard(bootId, key, 32, 10, se::cfg::CROSS_TOL_MIN_URAD, se::cfg::CROSS_TOL_MAX_URAD, manualEl,
                       se::cfg::EL_TRAVEL_MIN_MDEG, se::cfg::EL_TRAVEL_MAX_MDEG, extSwitch >= 0);
    se::TolRequester extRequester;
    uint32_t extGen = 0;
    int32_t testElMdeg = se::cfg::EL_MANUAL_START_MDEG;
    uint32_t testElGen = 0;
    se::TolRequester requester;
    const char build[8] = {'F', 'A', 'K', 'E', 'B', 'R', 'D', '1'};
    auto start = std::chrono::steady_clock::now();
    auto nowUs = [&] {
        return (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(
                   std::chrono::steady_clock::now() - start).count() + 1000000;
    };
    while (!sh.stop.load()) {
        uint8_t req[128], rsp[se::XRSP_MAX_SIZE];
        sockaddr_in from{};
        socklen_t fl = sizeof from;
        ssize_t n = recvfrom(s, req, sizeof req, 0, (sockaddr *)&from, &fl);
        if (std::chrono::steady_clock::now() - lastDiag >= std::chrono::seconds(10)) {
            lastDiag += std::chrono::seconds(10);
            std::snprintf(line, sizeof line, "diag: boot id %08X, XSET forwarded %u, not applied %u", bootId,
                          guard.forwarded, guard.NotApplied());
            LogFrom("kernel", line);
        }
        if (n < 0 || !sh.answering.load()) continue;
        se::StatusSnapshot snap{};
        snap.tripped = true;
        snap.reason = se::TripReason::PowerUp;
        snap.activeTolUrad = se::cfg::CROSS_TOL_URAD;
        sh.snapshot.Read(&snap, 16);
        uint8_t ip[4];
        std::memcpy(ip, &from.sin_addr.s_addr, 4);
        if (n >= 4 && std::memcmp(req, "XSET", 4) == 0) {
            se::SetGuard::Decision d = guard.Check(req, (size_t)n, nowUs());
            if (d.action == se::SetGuard::Action::Ignore) {
                std::snprintf(line, sizeof line, "XSET ignored, no reply (bad HMAC %u, malformed %u, rate-limited %u)",
                              guard.authFailed, guard.malformed, guard.rateLimited);
                LogFrom("status", line);
                continue;
            }
            if (manualEl && d.req.param == se::XSET_PARAM_TEST_EL) {   // as StatusServerTask::HandleTestEl
                se::TolResult r = d.result;
                if (d.action == se::SetGuard::Action::ApplyLocal) {
                    r = se::TolResult::Applied;
                    testElMdeg = (int32_t)d.req.valueUrad;
                    sh.testElTarget.Write(se::TestElBox{testElMdeg, ++testElGen});
                }
                uint8_t ack[se::XSAK_SIZE];
                se::BuildXsak(se::XsakReply{r, bootId, d.req.counter, (uint32_t)testElMdeg, testElGen}, key, 32,
                              ack);
                sendto(s, ack, sizeof ack, 0, (sockaddr *)&from, fl);
                se::FormatTestEl((uint64_t)snap.uptimeMs * 1000, r, (int32_t)d.req.valueUrad, testElMdeg, testElGen,
                                 ip, line, sizeof line);
                Log(line);
                continue;
            }
            if (extSwitch >= 0 && d.req.param == se::XSET_PARAM_EXT_SOURCE) {   // as HandleExtSource
                se::ExtSourceChange c{d.result, snap.extSim ? se::cfg::EXT_SOURCE_SIM : se::cfg::EXT_SOURCE_REAL,
                                      extGen};
                if (d.action == se::SetGuard::Action::ForwardExtSource) {
                    uint32_t seq = extRequester.Post(sh.extSrcRequest, d.req.valueUrad);
                    bool answered = false;
                    for (int w = 0; w <= 50 && !answered; w++) {
                        answered = se::TolRequester::Poll(sh.extSrcResult, seq, &c);
                        if (!answered) std::this_thread::sleep_for(std::chrono::microseconds(100));
                    }
                    if (!answered) c.result = se::TolResult::Timeout;
                    else extGen = c.generation;
                    guard.CountResult(c.result);
                }
                uint8_t ack[se::XSAK_SIZE];
                se::BuildXsak(se::XsakReply{c.result, bootId, d.req.counter, c.source, c.generation}, key, 32, ack);
                sendto(s, ack, sizeof ack, 0, (sockaddr *)&from, fl);
                se::FormatExtSource((uint64_t)snap.uptimeMs * 1000, c.result, c.source, c.generation, ip, line,
                                    sizeof line);
                Log(line);
                continue;
            }
            se::TolChange c{d.result, snap.activeTolUrad, snap.activeTolUrad, snap.tolGeneration};
            if (d.action == se::SetGuard::Action::Forward) {
                uint32_t seq = requester.Post(sh.tolRequest, d.req.valueUrad);
                bool answered = false;
                for (int w = 0; w <= 50 && !answered; w++) {
                    answered = se::TolRequester::Poll(sh.tolResult, seq, &c);
                    if (!answered) std::this_thread::sleep_for(std::chrono::microseconds(100));
                }
                if (!answered) c = se::TolChange{se::TolResult::Timeout, snap.activeTolUrad, snap.activeTolUrad,
                                                 snap.tolGeneration};
                guard.CountResult(c.result);
            }
            uint8_t ack[se::XSAK_SIZE];
            se::BuildXsak(se::XsakReply{c.result, bootId, d.req.counter, c.activeUrad, c.generation}, key, 32, ack);
            sendto(s, ack, sizeof ack, 0, (sockaddr *)&from, fl);
            se::FormatTolChange((uint64_t)snap.uptimeMs * 1000, d.req.valueUrad, c, ip, line, sizeof line);
            Log(line);
            continue;
        }
        size_t len = responder.Handle(req, (size_t)n, snap, build, se::StatusExtras{bootId, guard.NotApplied(), manualEl,
                                                                                extSwitch >= 0, snap.extSim},
                                      nowUs(), rsp);
        if (len) sendto(s, rsp, len, 0, (sockaddr *)&from, fl);
    }
    safety.join();
    input.detach();
    close(s);
    return 0;
}
