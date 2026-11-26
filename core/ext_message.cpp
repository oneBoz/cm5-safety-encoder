// core/ext_message.cpp
#include "core/ext_message.h"
#include "core/config.h"
#include "core/json_lite.h"

namespace se {

const char *ExtRejectName(ExtReject r) {
    switch (r) {
    case ExtReject::None:   return "none";
    case ExtReject::Size:   return "size";
    case ExtReject::Format: return "format";
    case ExtReject::Range:  return "range";
    }
    return "?";
}

namespace {
bool InRange(double v) {
    return __builtin_isfinite(v) && v <= cfg::EXT_MAX_ABS_RAD && v >= -cfg::EXT_MAX_ABS_RAD;
}
} // namespace

ExtReject ParseExtMessage(const uint8_t *body, size_t len, ExtSample *out) {
    if (len > cfg::EXT_MAX_BODY_BYTES) return ExtReject::Size;

    JsonNumberField f[2] = {{"pitch", false, false, 0.0}, {"yaw", false, false, 0.0}};
    if (!JsonParseFlat(reinterpret_cast<const char *>(body), len, f, 2)) return ExtReject::Format;
    if (!f[0].found || !f[0].isNumber || !f[1].found || !f[1].isNumber) return ExtReject::Format;
    if (!InRange(f[0].value) || !InRange(f[1].value)) return ExtReject::Range;

    out->pitch = f[0].value;
    out->yaw = f[1].value;
    return ExtReject::None;
}

void ExtCounters::Count(ExtReject r) {
    switch (r) {
    case ExtReject::None:   accepted++; break;
    case ExtReject::Size:   rejectedSize++; break;
    case ExtReject::Format: rejectedFormat++; break;
    case ExtReject::Range:  rejectedRange++; break;
    }
}

} // namespace se
