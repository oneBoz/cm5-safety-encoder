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

// ---------------------------------------------------------------- zone inhibit
// Two-axis keep-out zones (openspec add-az-el-zone-inhibit). Off by default:
// with 0 the firmware is the single-axis monitor. `make ZONE=1` turns it on.
// Angles are millidegrees (mdeg). Azimuth = the AHM58N above (multiturn,
// absolute across turns); elevation = a second, singleturn SSI encoder with
// the same 25-bit frame. Both: 4096 counts per encoder turn.
#ifndef CFG_ZONE_INHIBIT
#define CFG_ZONE_INHIBIT 0
#endif
#ifndef CFG_AZ_ZERO_RAW
#define CFG_AZ_ZERO_RAW 16300000       // PLACEHOLDER, raw count at azimuth 0
#endif
#ifndef CFG_AZ_RATIO
#define CFG_AZ_RATIO 1                 // PLACEHOLDER, encoder turns per azimuth turn
#endif
#ifndef CFG_EL_ZERO_RAW
#define CFG_EL_ZERO_RAW 0              // PLACEHOLDER, raw count at elevation 0
#endif
#ifndef CFG_EL_RATIO
#define CFG_EL_RATIO 1                 // PLACEHOLDER, encoder turns per elevation turn
#endif
#ifndef CFG_AZ_TRAVEL_MIN_MDEG
#define CFG_AZ_TRAVEL_MIN_MDEG -270000 // PLACEHOLDER, the map's azimuth range
#endif
#ifndef CFG_AZ_TRAVEL_MAX_MDEG
#define CFG_AZ_TRAVEL_MAX_MDEG 270000
#endif
#ifndef CFG_EL_TRAVEL_MIN_MDEG
#define CFG_EL_TRAVEL_MIN_MDEG 0       // PLACEHOLDER, the map's elevation range
#endif
#ifndef CFG_EL_TRAVEL_MAX_MDEG
#define CFG_EL_TRAVEL_MAX_MDEG 90000
#endif
#ifndef CFG_AZ_LIMIT_MIN_MDEG
#define CFG_AZ_LIMIT_MIN_MDEG -300000  // PLACEHOLDER, relay window (hard stop)
#endif
#ifndef CFG_AZ_LIMIT_MAX_MDEG
#define CFG_AZ_LIMIT_MAX_MDEG 300000
#endif
#ifndef CFG_ZONE_CELL_MDEG
#define CFG_ZONE_CELL_MDEG 1000        // map cell size (square)
#endif
#ifndef CFG_EL_SSI_SHARED_CLOCK
#define CFG_EL_SSI_SHARED_CLOCK 0      // 1: elevation read on the azimuth clock
#endif
#ifndef CFG_PITCH_SIGN
#define CFG_PITCH_SIGN 1               // PLACEHOLDER, +1 or -1
#endif
#ifndef CFG_PITCH_OFFSET_RAD
#define CFG_PITCH_OFFSET_RAD 0.0       // PLACEHOLDER, rad
#endif
#ifndef CFG_GPIO_EL_SSI_DATA
#define CFG_GPIO_EL_SSI_DATA 10        // pin 19
#endif
#ifndef CFG_GPIO_EL_SSI_CLOCK
#define CFG_GPIO_EL_SSI_CLOCK 5        // pin 29, only without a shared clock
#endif
#ifndef CFG_GPIO_INHIBIT
#define CFG_GPIO_INHIBIT 27            // pin 13, PLACEHOLDER, high = allowed
#endif
// Bench test build only (openspec add-manual-elevation-test-input):
// `make ZONE=1 EL_SOURCE=manual` replaces the elevation encoder with a target
// set over signed XSET. Never for a real mount.
#ifndef CFG_EL_SOURCE_MANUAL
#define CFG_EL_SOURCE_MANUAL 0
#endif
#ifndef CFG_EL_MANUAL_START_MDEG
#define CFG_EL_MANUAL_START_MDEG 45000 // manual elevation at boot
#endif
#ifndef CFG_EL_MANUAL_SLEW_MDEG_PER_MS
#define CFG_EL_MANUAL_SLEW_MDEG_PER_MS 30  // 30 deg/s
#endif

// ---------------------------------------------------------------- networking
#ifndef CFG_SINGLE_NIC
#define CFG_SINGLE_NIC 0               // 1: both roles on onboard eth0
#endif
// Bench build only (openspec add-switchable-ext-source): both external encoder
// endpoints compiled in, selected at runtime by XSET parameter 3 while tripped.
//   make EXT_SWITCH=1 [DIAG=extfe]
#ifndef CFG_EXT_SWITCHABLE
#define CFG_EXT_SWITCHABLE 0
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

// Zone inhibit (see the CFG_ block above).
constexpr bool     ZONE_INHIBIT         = CFG_ZONE_INHIBIT != 0;
constexpr int64_t  AZ_ZERO_RAW          = CFG_AZ_ZERO_RAW;
constexpr int64_t  AZ_RATIO             = CFG_AZ_RATIO;
constexpr int64_t  EL_ZERO_RAW          = CFG_EL_ZERO_RAW;
constexpr int64_t  EL_RATIO             = CFG_EL_RATIO;
constexpr int32_t  AZ_TRAVEL_MIN_MDEG   = CFG_AZ_TRAVEL_MIN_MDEG;
constexpr int32_t  AZ_TRAVEL_MAX_MDEG   = CFG_AZ_TRAVEL_MAX_MDEG;
constexpr int32_t  EL_TRAVEL_MIN_MDEG   = CFG_EL_TRAVEL_MIN_MDEG;
constexpr int32_t  EL_TRAVEL_MAX_MDEG   = CFG_EL_TRAVEL_MAX_MDEG;
constexpr int32_t  AZ_LIMIT_MIN_MDEG    = CFG_AZ_LIMIT_MIN_MDEG;
constexpr int32_t  AZ_LIMIT_MAX_MDEG    = CFG_AZ_LIMIT_MAX_MDEG;
constexpr int32_t  ZONE_CELL_MDEG       = CFG_ZONE_CELL_MDEG;
constexpr bool     EL_SSI_SHARED_CLOCK  = CFG_EL_SSI_SHARED_CLOCK != 0;
constexpr int      PITCH_SIGN           = CFG_PITCH_SIGN;
constexpr double   PITCH_OFFSET_RAD     = CFG_PITCH_OFFSET_RAD;
constexpr unsigned GPIO_EL_SSI_DATA     = CFG_GPIO_EL_SSI_DATA;
constexpr unsigned GPIO_EL_SSI_CLOCK    = CFG_GPIO_EL_SSI_CLOCK;
constexpr unsigned GPIO_INHIBIT         = CFG_GPIO_INHIBIT;
constexpr bool     EL_SOURCE_MANUAL     = CFG_EL_SOURCE_MANUAL != 0;
constexpr int32_t  EL_MANUAL_START_MDEG = CFG_EL_MANUAL_START_MDEG;
constexpr int32_t  EL_MANUAL_SLEW_MDEG_PER_MS = CFG_EL_MANUAL_SLEW_MDEG_PER_MS;

// Raw count offset of an angle: mdeg * 4096 * ratio / 360000 (rounded away
// from zero, so the wrap checks below err on the safe side).
constexpr int64_t MdegToCounts(int64_t mdeg, int64_t ratio) {
    return mdeg >= 0 ? (mdeg * 4096 * ratio + 359999) / 360000
                     : -((-mdeg * 4096 * ratio + 359999) / 360000);
}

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
// Switchable bench build (EXT_SWITCH=1): the real encoder on eth0 (net 0) and
// the simulator on the Mac over the frontend network (net 1); boots on the
// simulator with DIAG=extfe, else on the real encoder.
constexpr bool     EXT_SWITCHABLE       = CFG_EXT_SWITCHABLE != 0;
constexpr uint8_t  EXT_REAL_HOST[4]     = {192, 168, 3, 10};
constexpr uint8_t  EXT_SIM_HOST[4]      = {192, 168, 2, 44};
constexpr uint8_t  EXT_SOURCE_REAL      = 0;   // XSET parameter 3 values
constexpr uint8_t  EXT_SOURCE_SIM       = 1;
constexpr uint8_t  EXT_BOOT_SOURCE      = EXT_ON_FRONTEND ? EXT_SOURCE_SIM : EXT_SOURCE_REAL;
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
static_assert(!(EXT_SWITCHABLE && SINGLE_NIC),
              "EXT_SWITCH=1 needs the frontend network: it cannot be combined with SINGLE_NIC=1");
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

// Zone inhibit (checked whether or not it is enabled, so a bad value never waits).
static_assert(AZ_RATIO >= 1 && AZ_RATIO <= 64, "AZ_RATIO must be 1..64");
static_assert(EL_RATIO >= 1 && EL_RATIO <= 64, "EL_RATIO must be 1..64");
static_assert(ZONE_CELL_MDEG >= 100 && ZONE_CELL_MDEG <= 10000,
              "ZONE_CELL_MDEG must be 100..10000 (0.1 to 10 degrees)");
static_assert(AZ_TRAVEL_MIN_MDEG < AZ_TRAVEL_MAX_MDEG &&
              EL_TRAVEL_MIN_MDEG < EL_TRAVEL_MAX_MDEG,
              "AZ_TRAVEL/EL_TRAVEL: minimum must be below maximum");
static_assert(AZ_ZERO_RAW >= 0 && AZ_ZERO_RAW <= 16777215 &&
              AZ_ZERO_RAW + MdegToCounts(AZ_TRAVEL_MIN_MDEG, AZ_RATIO) >= 0 &&
              AZ_ZERO_RAW + MdegToCounts(AZ_TRAVEL_MAX_MDEG, AZ_RATIO) <= 16777215,
              "AZ_TRAVEL would contain the azimuth encoder's wrap point (0 / 16777215)");
static_assert(EL_ZERO_RAW >= 0 && EL_ZERO_RAW <= 4095 &&
              EL_ZERO_RAW + MdegToCounts(EL_TRAVEL_MIN_MDEG, EL_RATIO) >= 0 &&
              EL_ZERO_RAW + MdegToCounts(EL_TRAVEL_MAX_MDEG, EL_RATIO) <= 4095,
              "EL_TRAVEL would contain the elevation encoder's wrap point (0 / 4095)");
static_assert(AZ_LIMIT_MIN_MDEG <= AZ_TRAVEL_MIN_MDEG && AZ_LIMIT_MAX_MDEG >= AZ_TRAVEL_MAX_MDEG,
              "AZ_LIMIT window must contain the map's azimuth travel");
static_assert(AZ_ZERO_RAW + MdegToCounts(AZ_LIMIT_MIN_MDEG, AZ_RATIO) >= 0 &&
              AZ_ZERO_RAW + MdegToCounts(AZ_LIMIT_MAX_MDEG, AZ_RATIO) <= 16777215,
              "AZ_LIMIT window would contain the azimuth encoder's wrap point");
static_assert(PITCH_SIGN == 1 || PITCH_SIGN == -1, "PITCH_SIGN must be +1 or -1");
// Manual elevation (bench test build).
static_assert(!EL_SOURCE_MANUAL || ZONE_INHIBIT,
              "EL_SOURCE_MANUAL needs the zone build (make ZONE=1)");
static_assert(!EL_SOURCE_MANUAL || !EL_SSI_SHARED_CLOCK,
              "EL_SOURCE_MANUAL cannot use EL_SSI_SHARED_CLOCK (no elevation encoder is read)");
static_assert(EL_MANUAL_START_MDEG >= EL_TRAVEL_MIN_MDEG && EL_MANUAL_START_MDEG <= EL_TRAVEL_MAX_MDEG,
              "EL_MANUAL_START_MDEG must lie within the elevation travel");
static_assert(EL_MANUAL_SLEW_MDEG_PER_MS >= 1 &&
              MdegToCounts(EL_MANUAL_SLEW_MDEG_PER_MS, EL_RATIO) <= (int64_t)SSI_JUMP_MAX_COUNTS,
              "EL_MANUAL_SLEW_MDEG_PER_MS must be at least 1 and within the SSI jump limit");
static_assert(PITCH_OFFSET_RAD > -6.2832 && PITCH_OFFSET_RAD < 6.2832,
              "PITCH_OFFSET_RAD must be within +-2*pi");
static_assert(GPIO_EL_SSI_DATA != GPIO_SSI_CLOCK && GPIO_EL_SSI_DATA != GPIO_SSI_DATA &&
              GPIO_EL_SSI_DATA != GPIO_RELAY && GPIO_EL_SSI_DATA != GPIO_INHIBIT &&
              GPIO_INHIBIT != GPIO_SSI_CLOCK && GPIO_INHIBIT != GPIO_SSI_DATA &&
              GPIO_INHIBIT != GPIO_RELAY &&
              (EL_SSI_SHARED_CLOCK ||
               (GPIO_EL_SSI_CLOCK != GPIO_SSI_CLOCK && GPIO_EL_SSI_CLOCK != GPIO_SSI_DATA &&
                GPIO_EL_SSI_CLOCK != GPIO_RELAY && GPIO_EL_SSI_CLOCK != GPIO_INHIBIT &&
                GPIO_EL_SSI_CLOCK != GPIO_EL_SSI_DATA)),
              "GPIO_INHIBIT/GPIO_EL_SSI_*: every zone pin must be distinct from the others");
static_assert(GPIO_EL_SSI_DATA <= 27 && GPIO_EL_SSI_CLOCK <= 27 && GPIO_INHIBIT <= 27,
              "GPIO_INHIBIT/GPIO_EL_SSI_*: header GPIOs are 0..27");

} // namespace cfg
} // namespace se

#endif
