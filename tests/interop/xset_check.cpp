// Host harness (add-runtime-cross-tolerance 4.1): parses an XSET given as hex
// with core/status_codec's ParseXset and prints the fields, so the Python
// encoder in tools/se_protocol.py is checked against the firmware parser.
//   xset_check KEYHEX XSETHEX   ->  "OK param boot counter value" or "FAIL <reason>"
#include "core/status_codec.h"
#include <cstdio>
#include <cstring>
#include <vector>

static std::vector<uint8_t> FromHex(const char *h) {
    std::vector<uint8_t> v;
    for (size_t i = 0; h[i] && h[i + 1]; i += 2) {
        unsigned b;
        std::sscanf(h + i, "%2x", &b);
        v.push_back((uint8_t)b);
    }
    return v;
}

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    std::vector<uint8_t> key = FromHex(argv[1]), msg = FromHex(argv[2]);
    se::XsetRequest r{};
    se::XsetParse p = se::ParseXset(msg.data(), msg.size(), key.data(), key.size(), &r);
    if (p != se::XsetParse::Ok) {
        std::printf("FAIL %d\n", (int)p);
        return 1;
    }
    std::printf("OK %u %u %llu %u\n", r.param, r.bootId, (unsigned long long)r.counter, r.valueUrad);
    return 0;
}
