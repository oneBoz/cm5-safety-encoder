// core/json_lite.cpp - strict flat-object JSON parser, see json_lite.h.
#include "core/json_lite.h"

namespace se {

namespace {

struct Cursor {
    const char *s;
    size_t n;
    size_t i;

    bool AtEnd() const { return i >= n; }
    char Peek() const { return i < n ? s[i] : '\0'; }
    void SkipWs() {
        while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) i++;
    }
};

bool IsDigit(char c) { return c >= '0' && c <= '9'; }
bool IsHex(char c) {
    return IsDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

// Scans a string starting at the opening quote. Sets [start,len) to the raw
// contents and hasEscape if a backslash appeared. Validates escapes and
// rejects control characters.
bool ScanString(Cursor &c, size_t *start, size_t *len, bool *hasEscape) {
    if (c.Peek() != '"') return false;
    c.i++;
    *start = c.i;
    *hasEscape = false;
    while (!c.AtEnd()) {
        unsigned char ch = (unsigned char)c.s[c.i];
        if (ch == '"') {
            *len = c.i - *start;
            c.i++;
            return true;
        }
        if (ch < 0x20) return false;
        if (ch == '\\') {
            *hasEscape = true;
            c.i++;
            if (c.AtEnd()) return false;
            char e = c.s[c.i];
            if (e == 'u') {
                if (c.n - c.i < 5) return false;
                for (unsigned k = 1; k <= 4; k++) {
                    if (!IsHex(c.s[c.i + k])) return false;
                }
                c.i += 5;
                continue;
            }
            if (e != '"' && e != '\\' && e != '/' && e != 'b' && e != 'f' && e != 'n' &&
                e != 'r' && e != 't') {
                return false;
            }
        }
        c.i++;
    }
    return false;  // unterminated
}

// Scans the extent of a JSON number token per RFC 8259 grammar.
bool ScanNumber(Cursor &c, size_t *start, size_t *len) {
    *start = c.i;
    if (c.Peek() == '-') c.i++;
    if (c.Peek() == '0') {
        c.i++;
    } else if (IsDigit(c.Peek())) {
        while (IsDigit(c.Peek())) c.i++;
    } else {
        return false;
    }
    if (c.Peek() == '.') {
        c.i++;
        if (!IsDigit(c.Peek())) return false;
        while (IsDigit(c.Peek())) c.i++;
    }
    if (c.Peek() == 'e' || c.Peek() == 'E') {
        c.i++;
        if (c.Peek() == '+' || c.Peek() == '-') c.i++;
        if (!IsDigit(c.Peek())) return false;
        while (IsDigit(c.Peek())) c.i++;
    }
    *len = c.i - *start;
    return true;
}

bool ScanLiteral(Cursor &c, const char *lit) {
    size_t k = 0;
    while (lit[k]) {
        if (c.i + k >= c.n || c.s[c.i + k] != lit[k]) return false;
        k++;
    }
    c.i += k;
    return true;
}

bool KeyEquals(const char *s, size_t len, const char *key) {
    size_t k = 0;
    while (key[k]) {
        if (k >= len || s[k] != key[k]) return false;
        k++;
    }
    return k == len;
}

bool SpanEquals(const char *a, size_t alen, const char *b, size_t blen) {
    if (alen != blen) return false;
    for (size_t k = 0; k < alen; k++) {
        if (a[k] != b[k]) return false;
    }
    return true;
}

// 10^e for e >= 0 by binary powers; returns +inf past the double range.
double Pow10(int e) {
    static const double kPow[] = {1e1, 1e2, 1e4, 1e8, 1e16, 1e32, 1e64, 1e128, 1e256};
    if (e > 400) return __builtin_inf();
    double r = 1.0;
    for (unsigned b = 0; b < 9 && e != 0; b++, e >>= 1) {
        if (e & 1) r *= kPow[b];
    }
    return r;
}

} // namespace

bool JsonParseNumber(const char *s, size_t n, double *out) {
    Cursor c{s, n, 0};
    size_t start, len;
    if (!ScanNumber(c, &start, &len) || c.i != n) return false;

    size_t i = 0;
    bool neg = false;
    if (s[i] == '-') { neg = true; i++; }

    uint64_t mant = 0;
    int digits = 0;       // significant digits kept in mant
    long exp10 = 0;       // decimal exponent adjustment
    bool seenNonZero = false;
    for (; i < n && IsDigit(s[i]); i++) {
        if (s[i] != '0') seenNonZero = true;
        if (!seenNonZero) continue;
        if (digits < 19) { mant = mant * 10 + (uint64_t)(s[i] - '0'); digits++; }
        else exp10++;
    }
    if (i < n && s[i] == '.') {
        for (i++; i < n && IsDigit(s[i]); i++) {
            if (s[i] != '0') seenNonZero = true;
            if (!seenNonZero) { exp10--; continue; }
            if (digits < 19) { mant = mant * 10 + (uint64_t)(s[i] - '0'); digits++; exp10--; }
        }
    }
    if (i < n && (s[i] == 'e' || s[i] == 'E')) {
        i++;
        bool eneg = false;
        if (s[i] == '+') i++;
        else if (s[i] == '-') { eneg = true; i++; }
        long e = 0;
        for (; i < n && IsDigit(s[i]); i++) {
            if (e < 100000) e = e * 10 + (s[i] - '0');
        }
        exp10 += eneg ? -e : e;
    }

    double v = (double)mant;
    if (mant == 0) {
        v = 0.0;
    } else if (exp10 > 0) {
        v = exp10 > 400 ? __builtin_inf() : v * Pow10((int)exp10);
    } else if (exp10 < 0) {
        long e = -exp10;
        if (e > 400) {
            v = 0.0;
        } else {
            // Divide in two steps so e.g. 1e-320 does not lose everything to
            // an infinite intermediate power.
            int first = e > 300 ? 300 : (int)e;
            v /= Pow10(first);
            if (e > first) v /= Pow10((int)(e - first));
        }
    }
    *out = neg ? -v : v;
    return true;
}

bool JsonParseFlat(const char *s, size_t n, JsonNumberField *fields, size_t nFields) {
    for (size_t f = 0; f < nFields; f++) {
        fields[f].found = false;
        fields[f].isNumber = false;
        fields[f].value = 0.0;
    }

    size_t keyStart[JSON_MAX_MEMBERS];
    size_t keyLen[JSON_MAX_MEMBERS];
    size_t members = 0;

    Cursor c{s, n, 0};
    c.SkipWs();
    if (c.Peek() != '{') return false;
    c.i++;
    c.SkipWs();
    if (c.Peek() == '}') {
        c.i++;
    } else {
        for (;;) {
            size_t ks, kl;
            bool esc;
            if (!ScanString(c, &ks, &kl, &esc) || esc) return false;
            if (members >= JSON_MAX_MEMBERS) return false;
            for (size_t m = 0; m < members; m++) {
                if (SpanEquals(s + keyStart[m], keyLen[m], s + ks, kl)) return false;
            }
            keyStart[members] = ks;
            keyLen[members] = kl;
            members++;

            c.SkipWs();
            if (c.Peek() != ':') return false;
            c.i++;
            c.SkipWs();

            JsonNumberField *target = nullptr;
            for (size_t f = 0; f < nFields; f++) {
                if (KeyEquals(s + ks, kl, fields[f].key)) target = &fields[f];
            }
            if (target) target->found = true;

            char p = c.Peek();
            if (p == '"') {
                size_t vs, vl;
                bool vesc;
                if (!ScanString(c, &vs, &vl, &vesc)) return false;
            } else if (p == '-' || IsDigit(p)) {
                size_t vs, vl;
                if (!ScanNumber(c, &vs, &vl)) return false;
                if (target) {
                    target->isNumber = true;
                    if (!JsonParseNumber(s + vs, vl, &target->value)) return false;
                }
            } else if (p == 't') {
                if (!ScanLiteral(c, "true")) return false;
            } else if (p == 'f') {
                if (!ScanLiteral(c, "false")) return false;
            } else if (p == 'n') {
                if (!ScanLiteral(c, "null")) return false;
            } else {
                return false;  // nesting, NaN, Infinity, garbage
            }

            c.SkipWs();
            if (c.Peek() == ',') {
                c.i++;
                c.SkipWs();
                continue;
            }
            if (c.Peek() == '}') {
                c.i++;
                break;
            }
            return false;
        }
    }
    c.SkipWs();
    return c.AtEnd();
}

} // namespace se
