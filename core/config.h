// core/config.h - build-time configuration of the safety monitor.
//
// Every value here is fixed at build time; nothing is editable at runtime.
// Values marked PLACEHOLDER must be confirmed on the real machine (see
// openspec/changes/add-ssi-position-limit-monitor/design.md, Open Questions).
//
// Each value can be overridden for test builds with -DCFG_<NAME>=..., which is
// how tests/config_check.sh proves that the static_asserts below fire.
#ifndef SE_CONFIG_H
#define SE_CONFIG_H

#include <stdint.h>

// ---------------------------------------------------------------- travel window
#ifndef CFG_LIMIT_MIN
#define CFG_LIMIT_MIN 10000            // PLACEHOLDER, encoder counts, inclusive
#endif
#ifndef CFG_LIMIT_MAX
#define CFG_LIMIT_MAX 200000           // PLACEHOLDER, encoder counts, inclusive
#endif

// ---------------------------------------------------------------- test position
// Bench notification only: the board logs "POS above <TEST_POS>" when the
// trusted SSI position rises above it, and "POS back at or below" once it falls
// to TEST_POS - TEST_POS_HYST or lower. Never trips, never touches the relay.
#ifndef CFG_TEST_POS
#define CFG_TEST_POS 2048              // encoder counts (4096 per turn)
#endif
#ifndef CFG_TEST_POS_HYST
#define CFG_TEST_POS_HYST 16           // counts, so a position on the edge does not chatter
#endif

// ---------------------------------------------------------------- yaw mapping
#ifndef CFG_YAW_SIGN
#define CFG_YAW_SIGN 1                 // PLACEHOLDER, +1 or -1
#endif
#ifndef CFG_YAW_OFFSET_RAD
#define CFG_YAW_OFFSET_RAD 0.0         // PLACEHOLDER, rad
#endif
#ifndef CFG_CROSS_TOL_RAD
#define CFG_CROSS_TOL_RAD 0.10         // PLACEHOLDER, rad, default at every start
#endif
#ifndef CFG_CROSS_TOL_MIN_RAD
#define CFG_CROSS_TOL_MIN_RAD 0.01     // PLACEHOLDER, rad, lowest runtime tolerance
#endif
#ifndef CFG_CROSS_TOL_MAX_RAD
#define CFG_CROSS_TOL_MAX_RAD 0.50     // PLACEHOLDER, rad, highest runtime tolerance
#endif

// ---------------------------------------------------------------- networking
#ifndef CFG_SINGLE_NIC
#define CFG_SINGLE_NIC 0               // 1: both roles on onboard eth0
#endif

namespace se {
namespace cfg {

// Travel window [LIMIT_MIN, LIMIT_MAX], inclusive, in encoder counts.
constexpr int64_t LIMIT_MIN = CFG_LIMIT_MIN;
constexpr int64_t LIMIT_MAX = CFG_LIMIT_MAX;

// Bench test position (notification only, see above).
constexpr uint32_t TEST_POS      = CFG_TEST_POS;
constexpr uint32_t TEST_POS_HYST = CFG_TEST_POS_HYST;

// SSI encoder: 12 bit multiturn + 12 bit singleturn, then status bit S.
constexpr unsigned SSI_DATA_BITS        = 24;
constexpr unsigned SSI_FRAME_BITS       = 25;          // 24 data + S
constexpr unsigned SSI_ST_BITS          = 12;
constexpr uint32_t SSI_POS_MODULO       = 1u << SSI_DATA_BITS;  // 2^24
constexpr uint32_t SSI_POS_MAX          = SSI_POS_MODULO - 1;   // 16777215
constexpr uint32_t SSI_ST_COUNTS        = 1u << SSI_ST_BITS;    // 4096 / rev
constexpr uint32_t SSI_JUMP_MAX_COUNTS  = 300;         // per 1 ms frame
constexpr unsigned SSI_TRUST_FRAMES     = 2;           // consecutive valid
constexpr unsigned SSI_FAULT_FRAMES     = 3;           // consecutive invalid
constexpr uint32_t SSI_CLOCK_HALF_NS    = 2500;        // 200 kHz clock
constexpr uint32_t SSI_MONOFLOP_SAMPLE_NS = 4000;      // 2..8 us window
constexpr uint32_t SSI_IDLE_MIN_US      = 40;          // clock high before frame

// External encoder (ZeroMQ PUB, JSON {"pitch","yaw"}).
constexpr uint32_t EXT_MAX_BODY_BYTES   = 256;
constexpr double   EXT_MAX_ABS_RAD      = 6.283185307179586;  // 2*pi
constexpr uint32_t EXT_TIMEOUT_US       = 50000;       // PLACEHOLDER (>= 100 Hz)
constexpr uint32_t EXT_RECONNECT_MS     = 1000;

// Cross-check of SSI single-turn angle vs. mapped yaw.
constexpr int      YAW_SIGN             = CFG_YAW_SIGN;
constexpr double   YAW_OFFSET_RAD       = CFG_YAW_OFFSET_RAD;
constexpr double   CROSS_TOL_RAD        = CFG_CROSS_TOL_RAD;     // active value at start-up
constexpr double   CROSS_TOL_MIN_RAD    = CFG_CROSS_TOL_MIN_RAD; // runtime bounds, inclusive
constexpr double   CROSS_TOL_MAX_RAD    = CFG_CROSS_TOL_MAX_RAD;
// The same in microradians, the unit of the wire format and of comparisons.
constexpr uint32_t RadToUrad(double r) { return (uint32_t)(r * 1e6 + 0.5); }
constexpr uint32_t CROSS_TOL_URAD       = RadToUrad(CROSS_TOL_RAD);
constexpr uint32_t CROSS_TOL_MIN_URAD   = RadToUrad(CROSS_TOL_MIN_RAD);
constexpr uint32_t CROSS_TOL_MAX_URAD   = RadToUrad(CROSS_TOL_MAX_RAD);
constexpr uint32_t CROSS_PERSIST_US     = 20000;       // > 20 ms -> discrepancy

// Monitoring cycle and supervision.
constexpr uint32_t CYCLE_US             = 1000;
constexpr uint32_t OVERRUN_GAP_US       = 2000;        // > 2 ms between starts
constexpr uint32_t HEARTBEAT_TIMEOUT_US = 100000;      // core 0 liveness
constexpr unsigned WATCHDOG_TIMEOUT_S   = 1;

// GPIO (BCM numbering on the CM5 40-pin header).
constexpr unsigned GPIO_SSI_CLOCK       = 11;          // pin 23, SPI0 SCLK
constexpr unsigned GPIO_SSI_DATA        = 9;           // pin 21, SPI0 MISO
constexpr unsigned GPIO_RELAY           = 17;          // pin 11, PLACEHOLDER

// Networks (all PLACEHOLDER). Net device 0 = onboard eth0 (encoder network),
// net device 1 = USB CDC-ECM adapter (frontend network) unless SINGLE_NIC.
constexpr bool     SINGLE_NIC           = CFG_SINGLE_NIC != 0;
constexpr uint8_t  ENC_NET_IP[4]        = {192, 168, 3, 49};
constexpr uint8_t  ENC_NET_MASK[4]      = {255, 255, 255, 0};
#ifdef CFG_BENCH_EXT_ON_FRONTEND
// Bench test only: external encoder simulated by the Mac on the frontend network.
constexpr uint8_t  EXT_HOST[4]          = {192, 168, 2, 44};
constexpr bool     EXT_ON_FRONTEND      = true;
#else
constexpr uint8_t  EXT_HOST[4]          = {192, 168, 3, 10};
constexpr bool     EXT_ON_FRONTEND      = false;
#endif
constexpr uint16_t EXT_PORT             = 5556;
constexpr uint8_t  FE_NET_IP[4]         = {192, 168, 2, 49};
constexpr uint8_t  FE_NET_MASK[4]       = {255, 255, 255, 0};
constexpr uint16_t STATUS_PORT          = 5002;
constexpr uint32_t STATUS_MAX_REPLIES_PER_S = 100;

// 8 ASCII bytes reported in every status response.
constexpr char BUILD_ID[9] = "SE-0.1.0";

// ---------------------------------------------------------------- checks
static_assert(LIMIT_MIN >= 0 && LIMIT_MIN <= 16777215,
              "LIMIT_MIN must be within the 24-bit range 0..16777215");
static_assert(LIMIT_MAX >= 0 && LIMIT_MAX <= 16777215,
              "LIMIT_MAX must be within the 24-bit range 0..16777215");
static_assert(LIMIT_MIN < LIMIT_MAX, "LIMIT_MIN must be less than LIMIT_MAX");
static_assert(TEST_POS <= 16777215, "TEST_POS must be within the 24-bit range 0..16777215");
static_assert(TEST_POS_HYST <= TEST_POS, "TEST_POS_HYST must not exceed TEST_POS");
static_assert(YAW_SIGN == 1 || YAW_SIGN == -1, "YAW_SIGN must be +1 or -1");
static_assert(CROSS_TOL_RAD > 0.0 && CROSS_TOL_RAD < 3.14159,
              "CROSS_TOL_RAD must be in (0, pi)");
static_assert(CROSS_TOL_MIN_RAD > 0.0 && CROSS_TOL_MIN_RAD < 3.14159,
              "CROSS_TOL_MIN_RAD must be in (0, pi)");
static_assert(CROSS_TOL_MAX_RAD > 0.0 && CROSS_TOL_MAX_RAD < 3.14159,
              "CROSS_TOL_MAX_RAD must be in (0, pi)");
static_assert(CROSS_TOL_MIN_RAD <= CROSS_TOL_MAX_RAD,
              "CROSS_TOL_MIN_RAD must not exceed the maximum tolerance");
static_assert(CROSS_TOL_RAD >= CROSS_TOL_MIN_RAD && CROSS_TOL_RAD <= CROSS_TOL_MAX_RAD,
              "CROSS_TOL_RAD (the default) must lie within the runtime tolerance bounds");
static_assert(YAW_OFFSET_RAD > -6.2832 && YAW_OFFSET_RAD < 6.2832,
              "YAW_OFFSET_RAD must be within +-2*pi");
static_assert(SSI_FRAME_BITS == SSI_DATA_BITS + 1, "SSI frame is data + S");
static_assert(sizeof(BUILD_ID) == 9, "BUILD_ID must be exactly 8 characters");

} // namespace cfg
} // namespace se

#endif
