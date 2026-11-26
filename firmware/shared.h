// firmware/shared.h - cross-core data exchange (design D5).
//
// - SeqlockMailbox<T>: one writer, any number of readers. The writer never
//   waits; a reader retries a bounded number of times and otherwise keeps
//   its previous copy, so core 1 never blocks on core 0.
// - EventRing<T, N>: single producer (core 1), single consumer (core 0).
//   The producer never waits: when the ring is full the oldest entries are
//   overwritten, and the consumer counts them as dropped.
//
// Only __atomic builtins are used, so this header compiles unchanged for the
// Circle target and for the host stress test. Payloads are copied as 64-bit
// words with relaxed atomic accesses ordered by fences (Boehm, "Can seqlocks
// get along with programming language memory models?", 2012), so there are
// no data races in the C++ memory model.
#ifndef SE_FIRMWARE_SHARED_H
#define SE_FIRMWARE_SHARED_H

#include <stddef.h>
#include <stdint.h>

namespace se {

namespace detail {

template <typename T>
struct Words {
    static constexpr size_t N = (sizeof(T) + 7) / 8;
};

template <typename T>
inline void StoreWords(uint64_t *dst, const T &v) {
    uint64_t tmp[Words<T>::N] = {};
    __builtin_memcpy(tmp, &v, sizeof(T));
    for (size_t i = 0; i < Words<T>::N; i++) __atomic_store_n(&dst[i], tmp[i], __ATOMIC_RELAXED);
}

template <typename T>
inline void LoadWords(const uint64_t *src, T *out) {
    uint64_t tmp[Words<T>::N];
    for (size_t i = 0; i < Words<T>::N; i++) tmp[i] = __atomic_load_n(&src[i], __ATOMIC_RELAXED);
    __builtin_memcpy(out, tmp, sizeof(T));
}

} // namespace detail

template <typename T>
class SeqlockMailbox {
    static_assert(__is_trivially_copyable(T), "mailbox payload must be trivially copyable");

public:
    SeqlockMailbox() : m_seq(0) {
        for (size_t i = 0; i < detail::Words<T>::N; i++) m_data[i] = 0;
    }

    // Single writer only.
    void Write(const T &v) {
        uint32_t s = __atomic_load_n(&m_seq, __ATOMIC_RELAXED);
        __atomic_store_n(&m_seq, s + 1, __ATOMIC_RELAXED);  // odd: write in progress
        __atomic_thread_fence(__ATOMIC_RELEASE);
        detail::StoreWords(m_data, v);
        __atomic_store_n(&m_seq, s + 2, __ATOMIC_RELEASE);  // even: stable
    }

    // Returns true and a consistent copy, or false after maxTries attempts
    // that all overlapped a write (*out is then left unchanged).
    bool Read(T *out, unsigned maxTries = 8) const {
        for (unsigned t = 0; t < maxTries; t++) {
            uint32_t s1 = __atomic_load_n(&m_seq, __ATOMIC_ACQUIRE);
            if (s1 & 1) continue;
            T tmp;
            detail::LoadWords(m_data, &tmp);
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            uint32_t s2 = __atomic_load_n(&m_seq, __ATOMIC_RELAXED);
            if (s1 == s2) {
                *out = tmp;
                return true;
            }
        }
        return false;
    }

    // Number of completed writes.
    uint32_t Version() const { return __atomic_load_n(&m_seq, __ATOMIC_ACQUIRE) / 2; }

private:
    uint32_t m_seq;
    uint64_t m_data[detail::Words<T>::N];
};

template <typename T, size_t N>
class EventRing {
    static_assert(__is_trivially_copyable(T), "event payload must be trivially copyable");
    static_assert(N >= 2, "ring too small");

public:
    EventRing() : m_head(0), m_tail(0), m_dropped(0) {
        for (size_t i = 0; i < N; i++) {
            m_slots[i].seq = 0;
            for (size_t w = 0; w < detail::Words<T>::N; w++) m_slots[i].words[w] = 0;
        }
    }

    // Producer only. Never waits.
    void Push(const T &v) {
        uint64_t idx = __atomic_load_n(&m_head, __ATOMIC_RELAXED);
        Slot &s = m_slots[idx % N];
        __atomic_store_n(&s.seq, 2 * idx + 1, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_RELEASE);
        detail::StoreWords(s.words, v);
        __atomic_store_n(&s.seq, 2 * idx + 2, __ATOMIC_RELEASE);
        __atomic_store_n(&m_head, idx + 1, __ATOMIC_RELEASE);
    }

    // Consumer only. Returns false when empty.
    bool Pop(T *out) {
        for (unsigned attempt = 0; attempt < 16; attempt++) {
            uint64_t head = __atomic_load_n(&m_head, __ATOMIC_ACQUIRE);
            if (m_tail == head) return false;
            if (head - m_tail > N) {
                m_dropped += head - N - m_tail;   // overwritten before read
                m_tail = head - N;
            }
            const Slot &s = m_slots[m_tail % N];
            uint64_t s1 = __atomic_load_n(&s.seq, __ATOMIC_ACQUIRE);
            if (s1 != 2 * m_tail + 2) continue;  // being overwritten: lapped
            T tmp;
            detail::LoadWords(s.words, &tmp);
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            uint64_t s2 = __atomic_load_n(&s.seq, __ATOMIC_RELAXED);
            if (s2 != s1) continue;              // overwritten while reading
            *out = tmp;
            m_tail++;
            return true;
        }
        return false;
    }

    uint64_t Dropped() const { return m_dropped; }
    uint64_t Pushed() const { return __atomic_load_n(&m_head, __ATOMIC_ACQUIRE); }

private:
    struct Slot {
        uint64_t seq;
        uint64_t words[detail::Words<T>::N];
    };
    Slot     m_slots[N];
    uint64_t m_head;     // written by producer
    uint64_t m_tail;     // consumer-private
    uint64_t m_dropped;  // consumer-private
};

} // namespace se

#endif
