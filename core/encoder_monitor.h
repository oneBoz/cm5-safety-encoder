// core/encoder_monitor.h - trust and fault state of the SSI channel.
// Spec: encoder-acquisition (plausibility, trusted position establishment,
// encoder fault declaration).
#ifndef SE_ENCODER_MONITOR_H
#define SE_ENCODER_MONITOR_H

#include <stdint.h>
#include "core/hal.h"
#include "core/ssi_frame.h"
#include "core/types.h"

namespace se {

// Shortest modulo-2^24 distance between two positions (0..2^23).
uint32_t SsiModDistance(uint32_t a, uint32_t b);

struct EncoderCounters {
    uint32_t invalidFrames = 0;     // all invalid frames (diagnostics counter)
    uint32_t truncated = 0;
    uint32_t idleLow = 0;
    uint32_t noMonoflop = 0;
    uint32_t statusBit = 0;
    uint32_t jump = 0;
    uint32_t faultsDeclared = 0;
};

struct EncoderStatus {
    bool       trusted;          // position may be used
    uint32_t   position;         // last trusted position (held on glitches)
    bool       faultDeclared;    // >= 3 consecutive invalid frames
    bool       frameValid;       // this cycle's frame
    SsiInvalid frameReason;      // this cycle's reason if invalid
    SsiFrameResult frame;        // this cycle's decoded frame
    bool       newFault;         // fault declared in this cycle
};

class EncoderMonitor {
public:
    EncoderMonitor() { Reset(); }
    void Reset();

    // Processes one frame (one monitoring cycle).
    EncoderStatus Update(const SsiRawFrame &raw);

    const EncoderCounters &Counters() const { return m_counters; }
    bool Trusted() const { return m_trusted; }
    uint32_t Position() const { return m_position; }

private:
    void CountInvalid(SsiInvalid r);

    bool     m_trusted;
    uint32_t m_position;
    bool     m_haveCandidate;    // previous frame was valid (establishing)
    uint32_t m_candidate;
    unsigned m_consecutiveInvalid;
    bool     m_faultDeclared;
    EncoderCounters m_counters;
};

} // namespace se

#endif
