// core/json_lite.h - strict parser for one flat JSON object (design D8).
//
// Accepts exactly one object whose members are string keys with number,
// string, true, false or null values. Rejects (returns false):
//   - anything that is not a single object (arrays, bare values, garbage)
//   - nested objects/arrays
//   - duplicate keys, and keys containing backslash escapes (so a key cannot
//     be spelled two ways, e.g. "yaw" and "yaw")
//   - NaN / Infinity literals, leading '+', leading zeros, hex, etc.
//   - control characters inside strings, invalid escapes
//   - trailing non-whitespace after the closing brace
//   - more than JSON_MAX_MEMBERS members
// Never allocates; runs in O(n * members) on the given buffer only.
#ifndef SE_JSON_LITE_H
#define SE_JSON_LITE_H

#include <stddef.h>
#include <stdint.h>

namespace se {

constexpr size_t JSON_MAX_MEMBERS = 64;

// A member the caller wants extracted as a number.
struct JsonNumberField {
    const char *key;     // NUL-terminated ASCII key to look for
    bool        found;   // key present
    bool        isNumber;// value was a JSON number
    double      value;   // parsed value (may be +-inf on overflow)
};

// Parses s[0..n). On success fills the requested fields and returns true.
bool JsonParseFlat(const char *s, size_t n, JsonNumberField *fields, size_t nFields);

// Parses one JSON number token at s[0..n) exactly (used by tests).
bool JsonParseNumber(const char *s, size_t n, double *out);

} // namespace se

#endif
