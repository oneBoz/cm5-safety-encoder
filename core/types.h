// core/types.h - shared enums and the per-cycle status snapshot.
#ifndef SE_TYPES_H
#define SE_TYPES_H

#include <stdint.h>

namespace se {

// Trip reasons. The numeric values are the wire codes of the status
// interface (spec frontend-status-interface, "Trip reason codes").
enum class TripReason : uint8_t {
    None = 0,
    PowerUp = 1,
    UnderLimit = 2,
    OverLimit = 3,
    EncoderFault = 4,
    ExtFault = 5,
    Discrepancy = 6,
    Overrun = 7,
    OutputMismatch = 8,
    NetStale = 9,
};

const char *TripReasonName(TripReason r);

// Result of a tolerance set request; values are the XSAK wire codes.
enum class TolResult : uint8_t {
    Applied      = 0,
    OutOfBounds  = 1,
    Running      = 2,   // loosening refused while running
    BadBootId    = 3,
    Replay       = 4,
    BadParameter = 5,
    Timeout      = 6,   // safety core did not answer; outcome unknown
};
const char *TolResultName(TolResult r);

// Why the external channel is invalid (sub-reason of TripReason::ExtFault).
enum class ExtInvalid : uint8_t {
    None = 0,
    Disconnected,   // "ext-disconnected"
    NoData,         // "ext-no-data": connected, nothing accepted since connect
    Timeout,        // "ext-timeout": > EXT_TIMEOUT_US since last accepted
};

const char *ExtInvalidName(ExtInvalid r);

// Why an SSI frame was classified invalid.
enum class SsiInvalid : uint8_t {
    None = 0,
    Truncated,    // "truncated"
    IdleLow,      // "idle-low"
    NoMonoflop,   // "no-monoflop"
    StatusBit,    // "status-bit"
    Jump,         // "jump"
};

const char *SsiInvalidName(SsiInvalid r);

// Everything the safety cycle publishes about one completed cycle. Written
// only by core 1; core 0 reads it as a whole (seqlock) for the status line
// and the status interface, so a response never mixes two cycles.
struct StatusSnapshot {
    uint32_t   cycle;            // completed cycle counter
    uint32_t   uptimeMs;
    bool       tripped;
    TripReason reason;           // latched first reason (None while running)
    bool       ssiTrusted;
    uint32_t   ssiPosition;      // last trusted position (held while untrusted)
    bool       extValid;
    bool       extSim;           // external encoder source is the simulator (EXT_SWITCH=1)
    ExtInvalid extInvalid;
    double     yaw;              // last accepted, rad
    double     pitch;            // last accepted, rad
    double     crossDistance;    // rad, last evaluated (0 if not evaluated)
    uint32_t   ssiInvalidFrames; // total invalid frames since start
    uint32_t   extRejected;      // total rejected external messages
    uint32_t   worstCycleUs;     // longest cycle execution time seen
    uint32_t   overrunGapUs;     // largest gap between cycle starts seen
    bool       crossEvaluated;   // cross-check evaluated in this cycle
    uint32_t   activeTolUrad;    // active cross-check tolerance, urad
    uint32_t   tolGeneration;    // applied tolerance changes since start
    // Zone inhibit (openspec add-az-el-zone-inhibit); all zero when it is off.
    bool       zoneEnabled;
    bool       elTrusted;
    uint32_t   elPosition;       // last trusted elevation raw position
    int32_t    azMdeg;           // azimuth / elevation of the last trusted positions
    int32_t    elMdeg;
    bool       cellInside;       // false: a position untrusted, or outside the map
    uint16_t   cellC;
    uint16_t   cellR;
    bool       inhibit;          // true = inhibit output low
    uint8_t    zoneCause;        // ZoneCause wire code
    char       mapSha16[17];     // first 16 hex digits of the map's SHA-256
};

// Which part of the machine an event is about (log text and status).
enum class Subject : uint8_t {
    None = 0,      // single-axis build: no subject printed
    Az = 1,
    El = 2,
    Inhibit = 3,   // the inhibit output
};
const char *SubjectName(Subject s);

} // namespace se

#endif
