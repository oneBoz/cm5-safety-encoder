// core/ext_channel.h - validity of the external encoder channel, judged on
// the safety core from time and connection state (design D6).
// Spec: external-encoder-input ("External channel timeout", "Pitch is
// reported only"), position-cross-check ("Angle representation").
#ifndef SE_EXT_CHANNEL_H
#define SE_EXT_CHANNEL_H

#include <stdint.h>
#include "core/config.h"
#include "core/types.h"

namespace se {

// What core 0 publishes for core 1 (via a seqlock mailbox).
struct ExtInput {
    bool     connected;     // TCP + ZMTP session up
    bool     hasSample;     // a message was accepted since this connection began
    uint64_t rxTimeUs;      // receive time of the last accepted message
    double   yaw;           // last accepted values (kept across reconnects)
    double   pitch;
    uint32_t rejected;      // total rejected messages (size + format + range)
    uint32_t accepted;      // total accepted messages
    // Source generation this state belongs to (add-switchable-ext-source, D4).
    // The safety core counts it as disconnected unless it equals its own.
    uint32_t gen = 0;
};

struct ExtStatus {
    bool       valid;
    ExtInvalid reason;      // None if valid
    double     yaw;         // last accepted, rad (reported even if invalid)
    double     pitch;       // last accepted, rad (report only)
    double     thetaExt;    // YAW_SIGN * yaw + YAW_OFFSET_RAD
};

struct ExtChannelParams {
    uint32_t timeoutUs = cfg::EXT_TIMEOUT_US;
    int      yawSign = cfg::YAW_SIGN;
    double   yawOffsetRad = cfg::YAW_OFFSET_RAD;
};

double MapYaw(double yaw, int sign, double offsetRad);

class ExtChannel {
public:
    explicit ExtChannel(const ExtChannelParams &p = ExtChannelParams()) : m_p(p) {}

    // Evaluates the channel for the cycle starting at nowUs. Pitch never
    // influences validity.
    ExtStatus Update(const ExtInput &in, uint64_t nowUs) const;

private:
    ExtChannelParams m_p;
};

} // namespace se

#endif
