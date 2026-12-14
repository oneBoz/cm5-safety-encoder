// core/status_codec.h - frontend protocol: status (XREQ / XRSP v1 and v2)
// and tolerance set requests (XSET / XSAK). Spec: frontend-status-interface.
// All integers big-endian.
#ifndef SE_STATUS_CODEC_H
#define SE_STATUS_CODEC_H

#include <stddef.h>
#include <stdint.h>
#include "core/config.h"
#include "core/types.h"

namespace se {

// ------------------------------------------------------------ status
constexpr size_t XREQ_SIZE = 12;
constexpr size_t XRSP_SIZE = 76;            // version 1
constexpr size_t XRSP_HASHED_BYTES = 44;    // v1: SHA-256 covers bytes 0..43
constexpr size_t XRSP_V2_SIZE = 96;         // version 2
constexpr size_t XRSP_V2_HASHED_BYTES = 64; // v2: SHA-256 covers bytes 0..63
constexpr size_t XRSP_V3_SIZE = 112;        // version 3
constexpr size_t XRSP_V3_HASHED_BYTES = 80; // v3: SHA-256 covers bytes 0..79
constexpr size_t XRSP_V4_SIZE = 156;        // version 4 (zone inhibit)
constexpr size_t XRSP_V4_HASHED_BYTES = 124;// v4: SHA-256 covers bytes 0..123
constexpr size_t XRSP_MAX_SIZE = XRSP_V4_SIZE;
constexpr uint8_t STATUS_PROTOCOL_VERSION = 1;
constexpr uint8_t STATUS_PROTOCOL_VERSION_2 = 2;
constexpr uint8_t STATUS_PROTOCOL_VERSION_3 = 3;
constexpr uint8_t STATUS_PROTOCOL_VERSION_4 = 4;

enum class XreqResult { Ok, BadLength, BadMagic, BadVersion };

// Parses a request datagram (version 1, 2 or 3). Anything but Ok must be
// ignored (no reply) and counted by the caller.
XreqResult ParseXreq(const uint8_t *data, size_t len, uint32_t *requestId,
                     uint8_t *version = nullptr);

// Builds the 76-byte version 1 response for the given snapshot and request id.
void BuildXrsp(const StatusSnapshot &s, uint32_t requestId, const char buildId[8],
               uint8_t out[XRSP_SIZE]);

// Values of a version 2 response that do not come from the safety cycle.
struct StatusExtras {
    uint32_t bootId;
    uint32_t setNotApplied;   // XSET datagrams that did not change the tolerance
    bool     elManual = false;  // EL_SOURCE=manual build: v4 zone flag 0x10
    bool     extSwitchable = false;  // EXT_SWITCH=1 build: v4 flag 0x20
    bool     extSim = false;         // simulator selected: v4 flag 0x40
};

// Builds the 96-byte version 2 response.
void BuildXrspV2(const StatusSnapshot &s, uint32_t requestId, const char buildId[8],
                 const StatusExtras &x, uint8_t out[XRSP_V2_SIZE]);

// Build-time values reported by a version 3 response (bytes 64..79).
struct StatusLimits {
    uint32_t limitMin = (uint32_t)cfg::LIMIT_MIN;
    uint32_t limitMax = (uint32_t)cfg::LIMIT_MAX;
    uint32_t tolMinUrad = cfg::CROSS_TOL_MIN_URAD;
    uint32_t tolMaxUrad = cfg::CROSS_TOL_MAX_URAD;
    int32_t  azLimitMinMdeg = cfg::AZ_LIMIT_MIN_MDEG;   // version 4 only
    int32_t  azLimitMaxMdeg = cfg::AZ_LIMIT_MAX_MDEG;
};

// Builds the 112-byte version 3 response: v2 bytes 0..63 (version 3), the
// limits, SHA-256 over bytes 0..79.
void BuildXrspV3(const StatusSnapshot &s, uint32_t requestId, const char buildId[8],
                 const StatusExtras &x, const StatusLimits &lim, uint8_t out[XRSP_V3_SIZE]);

// Builds the 156-byte version 4 response (add-az-el-zone-inhibit, design D8):
// v3 bytes 0..79 (version 4), then the zone block, SHA-256 over bytes 0..123.
//   80  u8  flags: 0x01 zone enabled, 0x02 elevation trusted,
//               0x04 cell inside the map, 0x08 inhibit (output low),
//               0x10 manual elevation (EL_SOURCE=manual test build),
//               0x20 external encoder switchable (EXT_SWITCH=1 bench build),
//               0x40 external encoder source is the simulator
//   81  u8  cause (ZoneCause: 0 none, 1 zone, 2 position, 3 outside, 4 tripped)
//   82  u16 cell column      84  u16 cell row      86  u16 reserved (0)
//   88  i32 azimuth, mdeg    92  i32 elevation, mdeg
//   96  u32 elevation raw position (last trusted)
//   100 16 ASCII hex digits: the map hash (first 16 of its SHA-256)
//   116 i32 azimuth window minimum, mdeg     120 i32 maximum, mdeg
// A single-axis build answers version 4 too, with the zone block zero
// except the window and flags 0x20/0x40.
void BuildXrspV4(const StatusSnapshot &s, uint32_t requestId, const char buildId[8],
                 const StatusExtras &x, const StatusLimits &lim, uint8_t out[XRSP_V4_SIZE]);

// Verifies bytes 44..75 == SHA-256(bytes 0..43) (what a frontend does).
bool XrspHashValid(const uint8_t rsp[XRSP_SIZE]);
// Verifies bytes 64..95 == SHA-256(bytes 0..63).
bool XrspV2HashValid(const uint8_t rsp[XRSP_V2_SIZE]);
// Verifies bytes 80..111 == SHA-256(bytes 0..79).
bool XrspV3HashValid(const uint8_t rsp[XRSP_V3_SIZE]);
// Verifies bytes 124..155 == SHA-256(bytes 0..123).
bool XrspV4HashValid(const uint8_t rsp[XRSP_V4_SIZE]);

// rad -> i32 micro-radians, rounded half away from zero, saturating.
int32_t RadToMicroRad(double rad);

// Builds the 12-byte request (used by tests and host tools).
void BuildXreq(uint32_t requestId, uint8_t out[XREQ_SIZE], uint8_t version = STATUS_PROTOCOL_VERSION);

// At most maxEvents accepted in any windowUs interval (sliding window).
class RateWindow {
public:
    static constexpr uint32_t MAX_EVENTS = 256;
    RateWindow(uint32_t maxEvents, uint64_t windowUs);
    bool Allow(uint64_t nowUs);   // true: counted as one event
private:
    uint32_t m_max;
    uint64_t m_windowUs;
    uint64_t m_times[MAX_EVENTS];  // ring of the last m_max event times
    uint32_t m_head = 0;
    uint32_t m_count = 0;
};

// Request handling as the status server performs it: parse, count malformed
// requests, enforce the reply rate limit, build the response. Never touches
// monitor state (it only gets a const snapshot).
class StatusResponder {
public:
    static constexpr uint32_t WINDOW_US = 1000000;

    explicit StatusResponder(uint32_t maxRepliesPerWindow, const StatusLimits &limits = StatusLimits());

    // Returns the length of the reply in out[] (76, 96, 112 or 156), or 0 for no reply.
    size_t Handle(const uint8_t *req, size_t len, const StatusSnapshot &snap, const char buildId[8],
                  const StatusExtras &extras, uint64_t nowUs, uint8_t out[XRSP_MAX_SIZE]);

    uint32_t answered = 0;
    uint32_t malformed = 0;
    uint32_t rateLimited = 0;

private:
    RateWindow   m_rate;
    StatusLimits m_limits;
};

// ------------------------------------------------------------ tolerance set
constexpr size_t XSET_SIZE = 56;
constexpr size_t XSET_SIGNED_BYTES = 24;    // HMAC over bytes 0..23
constexpr size_t XSAK_SIZE = 60;
constexpr size_t XSAK_SIGNED_BYTES = 28;    // HMAC over bytes 0..27
constexpr uint8_t XSET_PROTOCOL_VERSION = 1;
constexpr uint8_t XSET_PARAM_CROSS_TOL = 1;
constexpr uint8_t XSET_PARAM_TEST_EL = 2;   // manual elevation target, int32 mdeg
constexpr uint8_t XSET_PARAM_EXT_SOURCE = 3;  // external encoder source: 0 real, 1 simulator
constexpr size_t TOL_KEY_SIZE = 32;

struct XsetRequest {
    uint8_t  param;
    uint32_t bootId;
    uint64_t counter;
    uint32_t valueUrad;
};

enum class XsetParse { Ok, BadLength, BadMagic, BadVersion, BadHmac };

// Checks length, magic, version and the HMAC (constant-time compare).
XsetParse ParseXset(const uint8_t *data, size_t len, const uint8_t *key, size_t keyLen,
                    XsetRequest *out);
// Builds a signed request (tests and host tools).
void BuildXset(const XsetRequest &r, const uint8_t *key, size_t keyLen, uint8_t out[XSET_SIZE]);

struct XsakReply {
    TolResult result;
    uint32_t  bootId;
    uint64_t  counter;
    uint32_t  activeUrad;
    uint32_t  generation;
};
void BuildXsak(const XsakReply &r, const uint8_t *key, size_t keyLen, uint8_t out[XSAK_SIZE]);
// Checks length, magic, version and the HMAC; fills *out if valid.
bool ParseXsak(const uint8_t *data, size_t len, const uint8_t *key, size_t keyLen, XsakReply *out);

// Core-0 side of a tolerance set request (spec: authentication, replay
// protection, rate limit, bounds). The apply rule is decided on core 1.
class SetGuard {
public:
    static constexpr uint32_t WINDOW_US = 1000000;

    enum class Action {
        Ignore,    // no reply (rate-limited, malformed, bad HMAC)
        Reply,     // reply at once with 'result'
        Forward,   // hand req to the safety core; reply with its result
        ApplyLocal,  // test elevation target (in bounds): core 0 applies and replies
        ForwardExtSource,  // external encoder source (0/1): the safety core decides
    };
    struct Decision {
        Action      action;
        TolResult   result;   // for Reply
        XsetRequest req;      // valid for Reply (authenticated) and Forward
    };

    SetGuard(uint32_t bootId, const uint8_t *key, size_t keyLen,
             uint32_t maxPerWindow = 10,
             uint32_t minUrad = cfg::CROSS_TOL_MIN_URAD, uint32_t maxUrad = cfg::CROSS_TOL_MAX_URAD,
             bool testEl = cfg::EL_SOURCE_MANUAL, int32_t elMinMdeg = cfg::EL_TRAVEL_MIN_MDEG,
             int32_t elMaxMdeg = cfg::EL_TRAVEL_MAX_MDEG, bool extSwitch = cfg::EXT_SWITCHABLE);

    Decision Check(const uint8_t *data, size_t len, uint64_t nowUs);

    // Final outcome of a forwarded request (for the not-applied counter).
    void CountResult(TolResult r) { if (r != TolResult::Applied) rejected++; }

    uint32_t BootId() const { return m_bootId; }
    uint64_t HighestCounter() const { return m_highest; }
    uint32_t NotApplied() const { return rateLimited + malformed + authFailed + rejected; }

    uint32_t rateLimited = 0;
    uint32_t malformed = 0;
    uint32_t authFailed = 0;
    uint32_t rejected = 0;     // authenticated but not applied
    uint32_t forwarded = 0;

private:
    uint32_t       m_bootId;
    const uint8_t *m_key;
    size_t         m_keyLen;
    uint32_t       m_min, m_max;
    bool           m_testEl;
    int32_t        m_elMin, m_elMax;
    bool           m_extSwitch;
    uint64_t       m_highest = 0;
    RateWindow     m_rate;
};

} // namespace se

#endif
