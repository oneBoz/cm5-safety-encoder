// core/ext_channel.cpp
#include "core/ext_channel.h"

namespace se {

// Receive timestamps more than this far in the future indicate inconsistent
// clocks between the cores; the channel is then treated as timed out.
static constexpr uint64_t FUTURE_SLACK_US = 1000;

double MapYaw(double yaw, int sign, double offsetRad) {
    return (sign < 0 ? -yaw : yaw) + offsetRad;
}

ExtStatus ExtChannel::Update(const ExtInput &in, uint64_t nowUs) const {
    ExtStatus s{};
    s.yaw = in.yaw;
    s.pitch = in.pitch;
    s.thetaExt = MapYaw(in.yaw, m_p.yawSign, m_p.yawOffsetRad);

    if (!in.connected) {
        s.reason = ExtInvalid::Disconnected;
    } else if (!in.hasSample) {
        s.reason = ExtInvalid::NoData;
    } else if (in.rxTimeUs > nowUs + FUTURE_SLACK_US) {
        s.reason = ExtInvalid::Timeout;
    } else if (in.rxTimeUs < nowUs && nowUs - in.rxTimeUs > m_p.timeoutUs) {
        s.reason = ExtInvalid::Timeout;   // strictly more than 50 ms
    } else {
        s.reason = ExtInvalid::None;
    }
    s.valid = s.reason == ExtInvalid::None;
    return s;
}

} // namespace se
