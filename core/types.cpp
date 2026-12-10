// core/types.cpp
#include "core/types.h"

namespace se {

const char *TolResultName(TolResult r) {
    switch (r) {
    case TolResult::Applied:      return "applied";
    case TolResult::OutOfBounds:  return "out-of-bounds";
    case TolResult::Running:      return "running";
    case TolResult::BadBootId:    return "bad-boot-id";
    case TolResult::Replay:       return "replay";
    case TolResult::BadParameter: return "bad-parameter";
    case TolResult::Timeout:      return "timeout";
    }
    return "?";
}

const char *TripReasonName(TripReason r) {
    switch (r) {
    case TripReason::None:           return "none";
    case TripReason::PowerUp:        return "power-up";
    case TripReason::UnderLimit:     return "under-limit";
    case TripReason::OverLimit:      return "over-limit";
    case TripReason::EncoderFault:   return "encoder-fault";
    case TripReason::ExtFault:       return "ext-fault";
    case TripReason::Discrepancy:    return "discrepancy";
    case TripReason::Overrun:        return "overrun";
    case TripReason::OutputMismatch: return "output-mismatch";
    case TripReason::NetStale:       return "net-stale";
    }
    return "?";
}

const char *ExtInvalidName(ExtInvalid r) {
    switch (r) {
    case ExtInvalid::None:         return "none";
    case ExtInvalid::Disconnected: return "ext-disconnected";
    case ExtInvalid::NoData:       return "ext-no-data";
    case ExtInvalid::Timeout:      return "ext-timeout";
    }
    return "?";
}

const char *SsiInvalidName(SsiInvalid r) {
    switch (r) {
    case SsiInvalid::None:       return "none";
    case SsiInvalid::Truncated:  return "truncated";
    case SsiInvalid::IdleLow:    return "idle-low";
    case SsiInvalid::NoMonoflop: return "no-monoflop";
    case SsiInvalid::StatusBit:  return "status-bit";
    case SsiInvalid::Jump:       return "jump";
    }
    return "?";
}

const char *SubjectName(Subject s) {
    switch (s) {
    case Subject::None:    return "";
    case Subject::Az:      return "az";
    case Subject::El:      return "el";
    case Subject::Inhibit: return "inhibit output";
    }
    return "?";
}

} // namespace se
