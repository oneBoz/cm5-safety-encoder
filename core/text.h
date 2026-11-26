// core/text.h - tiny bounded text builder (no printf, no allocation).
#ifndef SE_TEXT_H
#define SE_TEXT_H

#include <stddef.h>
#include <stdint.h>

namespace se {

class TextBuf {
public:
    TextBuf(char *buf, size_t cap) : m_buf(buf), m_cap(cap), m_len(0) {
        if (m_cap) m_buf[0] = '\0';
    }
    TextBuf &Str(const char *s);
    TextBuf &Ch(char c);
    TextBuf &U64(uint64_t v);
    TextBuf &I64(int64_t v);
    TextBuf &U32(uint32_t v) { return U64(v); }
    // Fixed-point with explicit sign, e.g. +0.500000.
    TextBuf &Fixed(double v, unsigned decimals, bool plusSign = true);
    // "[  12.345678]" from microseconds.
    TextBuf &Timestamp(uint64_t us);

    const char *CStr() const { return m_buf; }
    size_t Len() const { return m_len; }

private:
    char  *m_buf;
    size_t m_cap;
    size_t m_len;
};

} // namespace se

#endif
