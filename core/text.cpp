// core/text.cpp
#include "core/text.h"

namespace se {

TextBuf &TextBuf::Ch(char c) {
    if (m_len + 1 < m_cap) {
        m_buf[m_len++] = c;
        m_buf[m_len] = '\0';
    }
    return *this;
}

TextBuf &TextBuf::Str(const char *s) {
    while (*s) Ch(*s++);
    return *this;
}

TextBuf &TextBuf::U64(uint64_t v) {
    char tmp[24];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    while (n) Ch(tmp[--n]);
    return *this;
}

TextBuf &TextBuf::I64(int64_t v) {
    if (v < 0) {
        Ch('-');
        return U64((uint64_t)(-(v + 1)) + 1);
    }
    return U64((uint64_t)v);
}

TextBuf &TextBuf::Fixed(double v, unsigned decimals, bool plusSign) {
    if (!__builtin_isfinite(v)) return Str(v != v ? "nan" : (v > 0 ? "+inf" : "-inf"));
    if (decimals > 9) decimals = 9;
    uint64_t scale = 1;
    for (unsigned i = 0; i < decimals; i++) scale *= 10;
    bool neg = v < 0;
    double a = neg ? -v : v;
    if (a > 1e12) a = 1e12;
    uint64_t q = (uint64_t)(a * (double)scale + 0.5);
    if (neg && q != 0) Ch('-');
    else if (plusSign) Ch('+');
    U64(q / scale);
    if (decimals) {
        Ch('.');
        uint64_t frac = q % scale;
        char tmp[10];
        for (unsigned i = 0; i < decimals; i++) {
            tmp[decimals - 1 - i] = (char)('0' + frac % 10);
            frac /= 10;
        }
        for (unsigned i = 0; i < decimals; i++) Ch(tmp[i]);
    }
    return *this;
}

TextBuf &TextBuf::Timestamp(uint64_t us) {
    uint64_t s = us / 1000000;
    uint64_t frac = us % 1000000;
    Ch('[');
    uint64_t width = 1;
    for (uint64_t t = s; t >= 10; t /= 10) width++;
    for (uint64_t i = width; i < 5; i++) Ch(' ');
    U64(s).Ch('.');
    char tmp[6];
    for (int i = 5; i >= 0; i--) { tmp[i] = (char)('0' + frac % 10); frac /= 10; }
    for (int i = 0; i < 6; i++) Ch(tmp[i]);
    return Ch(']');
}

} // namespace se
