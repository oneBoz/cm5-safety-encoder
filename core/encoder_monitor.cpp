// core/encoder_monitor.cpp
#include "core/encoder_monitor.h"
#include "core/config.h"

namespace se {

uint32_t SsiModDistance(uint32_t a, uint32_t b) {
    uint32_t d = (a - b) & cfg::SSI_POS_MAX;
    uint32_t e = (b - a) & cfg::SSI_POS_MAX;
    return d < e ? d : e;
}

void EncoderMonitor::Reset() {
    m_trusted = false;
    m_position = 0;
    m_haveCandidate = false;
    m_candidate = 0;
    m_consecutiveInvalid = 0;
    m_faultDeclared = false;
    m_counters = EncoderCounters();
}

void EncoderMonitor::CountInvalid(SsiInvalid r) {
    m_counters.invalidFrames++;
    switch (r) {
    case SsiInvalid::Truncated:  m_counters.truncated++; break;
    case SsiInvalid::IdleLow:    m_counters.idleLow++; break;
    case SsiInvalid::NoMonoflop: m_counters.noMonoflop++; break;
    case SsiInvalid::StatusBit:  m_counters.statusBit++; break;
    case SsiInvalid::Jump:       m_counters.jump++; break;
    case SsiInvalid::None:       break;
    }
}

EncoderStatus EncoderMonitor::Update(const SsiRawFrame &raw) {
    EncoderStatus st{};
    st.frame = DecodeSsiFrame(raw);
    SsiInvalid reason = st.frame.reason;
    bool valid = st.frame.valid;

    if (valid && m_trusted &&
        SsiModDistance(st.frame.position, m_position) > cfg::SSI_JUMP_MAX_COUNTS) {
        valid = false;
        reason = SsiInvalid::Jump;
    }

    if (valid) {
        m_consecutiveInvalid = 0;
        if (m_trusted) {
            m_position = st.frame.position;
        } else if (m_haveCandidate &&
                   SsiModDistance(st.frame.position, m_candidate) <= cfg::SSI_JUMP_MAX_COUNTS) {
            // SSI_TRUST_FRAMES (2) consecutive valid, agreeing frames.
            m_trusted = true;
            m_faultDeclared = false;
            m_position = st.frame.position;
            m_haveCandidate = false;
        } else {
            // First valid frame, or disagreeing pair: restart establishment.
            m_haveCandidate = true;
            m_candidate = st.frame.position;
        }
    } else {
        CountInvalid(reason);
        m_haveCandidate = false;
        if (m_consecutiveInvalid < cfg::SSI_FAULT_FRAMES) m_consecutiveInvalid++;
        if (m_consecutiveInvalid >= cfg::SSI_FAULT_FRAMES && !m_faultDeclared) {
            m_faultDeclared = true;
            m_trusted = false;
            m_counters.faultsDeclared++;
            st.newFault = true;
        }
        // An isolated invalid frame keeps the last trusted position.
    }

    st.trusted = m_trusted;
    st.position = m_position;
    st.faultDeclared = m_faultDeclared;
    st.frameValid = valid;
    st.frameReason = valid ? SsiInvalid::None : reason;
    return st;
}

} // namespace se
