// firmware/boot_id.cpp
#include "firmware/boot_id.h"
#include <circle/bcm2711.h>
#include <circle/memio.h>

namespace se {

namespace {

// RNG200 registers, as in circle/lib/bcmrandom200.cpp.
constexpr uintptr_t RNG_CTRL = ARM_HW_RNG200_BASE + 0x00;
constexpr uint32_t  RNG_CTRL_RBGEN_MASK = 0x00001FFF;
constexpr unsigned  RNG_CTRL_DIV_SHIFT = 13;
constexpr uintptr_t RNG_TOTAL_BIT_COUNT = ARM_HW_RNG200_BASE + 0x0C;
constexpr uintptr_t RNG_TOTAL_BIT_COUNT_THRESHOLD = ARM_HW_RNG200_BASE + 0x10;
constexpr uintptr_t RNG_FIFO_DATA = ARM_HW_RNG200_BASE + 0x20;
constexpr uintptr_t RNG_FIFO_COUNT = ARM_HW_RNG200_BASE + 0x24;
constexpr uint32_t  RNG_FIFO_COUNT_MASK = 0xFF;
constexpr unsigned  RNG_FIFO_THRESHOLD_SHIFT = 8;

uint64_t Counter() {
    uint64_t v;
    asm volatile("isb; mrs %0, CNTPCT_EL0" : "=r"(v));
    return v;
}

uint64_t CounterHz() {
    uint64_t f;
    asm volatile("mrs %0, CNTFRQ_EL0" : "=r"(f));
    return f ? f : 54000000;
}

} // namespace

void BootIdCollector::AddCounterSample() {
    uint64_t c = Counter();
    m_hash.Update(&c, sizeof c);
    m_samples++;
}

unsigned BootIdCollector::AddHwRandom(unsigned words, unsigned timeoutUs) {
    const uint64_t deadline = Counter() + CounterHz() / 1000000 * timeoutUs;
    // Same set-up as Circle's driver, but every wait is bounded.
    if ((read32(RNG_CTRL) & RNG_CTRL_RBGEN_MASK) == 0) {
        write32(RNG_TOTAL_BIT_COUNT_THRESHOLD, 0x40000);
        write32(RNG_FIFO_COUNT, 2u << RNG_FIFO_THRESHOLD_SHIFT);
        write32(RNG_CTRL, (3u << RNG_CTRL_DIV_SHIFT) | RNG_CTRL_RBGEN_MASK);
    }
    while (read32(RNG_TOTAL_BIT_COUNT) <= 16) {
        if (Counter() > deadline) return 0;
    }
    unsigned got = 0;
    while (got < words) {
        if ((read32(RNG_FIFO_COUNT) & RNG_FIFO_COUNT_MASK) == 0) {
            if (Counter() > deadline) break;
            continue;
        }
        uint32_t w = read32(RNG_FIFO_DATA);
        m_hash.Update(&w, sizeof w);
        got++;
        m_samples++;
    }
    return got;
}

uint32_t BootIdCollector::Finish() {
    AddCounterSample();
    uint8_t d[Sha256::DIGEST_SIZE];
    m_hash.Final(d);
    uint32_t id = (uint32_t)d[0] << 24 | (uint32_t)d[1] << 16 | (uint32_t)d[2] << 8 | d[3];
    return id ? id : 1;
}

} // namespace se
