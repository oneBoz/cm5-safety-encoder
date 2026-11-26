// core/ext_message.h - validation of one external-encoder message body.
// Spec: external-encoder-input, "Message format" and "Message validation".
#ifndef SE_EXT_MESSAGE_H
#define SE_EXT_MESSAGE_H

#include <stddef.h>
#include <stdint.h>

namespace se {

enum class ExtReject : uint8_t {
    None = 0,
    Size,     // body over EXT_MAX_BODY_BYTES
    Format,   // not a flat JSON object, or pitch/yaw missing or not numeric
    Range,    // pitch/yaw not finite or |value| > 2*pi
};

const char *ExtRejectName(ExtReject r);

struct ExtSample {
    double pitch;  // rad
    double yaw;    // rad
};

// Validates body[0..len). On ExtReject::None, *out holds the sample;
// otherwise *out is left unchanged.
ExtReject ParseExtMessage(const uint8_t *body, size_t len, ExtSample *out);

struct ExtCounters {
    uint32_t accepted = 0;
    uint32_t rejectedSize = 0;
    uint32_t rejectedFormat = 0;
    uint32_t rejectedRange = 0;
    uint32_t connectionLosses = 0;

    void Count(ExtReject r);
    uint32_t Rejected() const { return rejectedSize + rejectedFormat + rejectedRange; }
};

} // namespace se

#endif
