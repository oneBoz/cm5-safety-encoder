// firmware/manual_el_port.h - elevation "encoder" for the bench test build
// (make ZONE=1 EL_SOURCE=manual; openspec add-manual-elevation-test-input D2).
// Reads the target that StatusServerTask writes, then produces the frames a
// real elevation encoder would send. Touches no GPIO. Never for a real mount.
#ifndef SE_MANUAL_EL_PORT_H
#define SE_MANUAL_EL_PORT_H

#include "core/manual_el.h"
#include "firmware/shared_state.h"

namespace se {

class ManualElPort : public ISsiPort {
public:
    void ReadFrame(SsiRawFrame *out) override {
        TestElBox b;
        // A torn read (3 tries) keeps the previous target; generation 0 = none sent yet.
        if (g_Shared.testElTarget.Read(&b, 3) && b.generation != m_generation) {
            m_generation = b.generation;
            m_source.SetTarget(b.mdeg);
        }
        m_source.Step();
        m_source.Frame(out);
    }

private:
    ManualElSource m_source;
    uint32_t       m_generation = 0;
};

} // namespace se

#endif
