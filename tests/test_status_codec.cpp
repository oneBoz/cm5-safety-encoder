// Task 2.4: XREQ/XRSP codec - offsets, request-id echo, single-bit flips,
// golden response (generated independently by Python struct + hashlib, see
// tests/golden/xrsp_golden.hex), rate limit, malformed counting.
#include "test.h"
#include "core/status_codec.h"
#include <cstring>
#include <fstream>
#include <string>

namespace {

se::StatusSnapshot GoldenSnap() {
    se::StatusSnapshot s{};
    s.tripped = true;
    s.reason = se::TripReason::OverLimit;
    s.ssiTrusted = true;
    s.extValid = false;
    s.uptimeMs = 123456;
    s.ssiPosition = 200001;
    s.yaw = -1.5708;
    s.pitch = 0.125;
    s.ssiInvalidFrames = 7;
    s.extRejected = 4;
    return s;
}

const char kBuild[8] = {'S', 'E', '-', '0', '.', '1', '.', '0'};
const se::StatusExtras kExtras{0x01020304u, 0};

uint32_t Get32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

std::string Hex(const uint8_t *d, size_t n) {
    static const char *x = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; i++) { s += x[d[i] >> 4]; s += x[d[i] & 15]; }
    return s;
}

} // namespace

TEST(xreq_valid_and_malformed) {
    uint8_t req[12];
    se::BuildXreq(42, req);
    uint32_t id = 0;
    CHECK(se::ParseXreq(req, 12, &id) == se::XreqResult::Ok);
    CHECK_EQ(id, 42u);
    CHECK(se::ParseXreq(req, 11, &id) == se::XreqResult::BadLength);
    uint8_t big[13] = {};
    std::memcpy(big, req, 12);
    CHECK(se::ParseXreq(big, 13, &id) == se::XreqResult::BadLength);
    uint8_t v9[12];
    std::memcpy(v9, req, 12);
    v9[4] = 9;  // spec scenario: version 9
    CHECK(se::ParseXreq(v9, 12, &id) == se::XreqResult::BadVersion);
    uint8_t mg[12];
    std::memcpy(mg, req, 12);
    mg[0] = 'Y';
    CHECK(se::ParseXreq(mg, 12, &id) == se::XreqResult::BadMagic);
}

TEST(xrsp_offsets_and_echo) {
    se::StatusSnapshot s = GoldenSnap();
    uint8_t r[76];
    se::BuildXrsp(s, 7, kBuild, r);
    CHECK(std::memcmp(r, "XRSP", 4) == 0);
    CHECK_EQ(r[4], 1);
    CHECK_EQ(r[5], 1);          // tripped
    CHECK_EQ(r[6], 3);          // over-limit
    CHECK_EQ(r[7], 0x01);       // SSI trusted, ext invalid
    CHECK_EQ(Get32(&r[8]), 7u); // request id
    CHECK_EQ(Get32(&r[12]), 123456u);
    CHECK_EQ(Get32(&r[16]), 200001u);
    CHECK_EQ((int32_t)Get32(&r[20]), -1570800);
    CHECK_EQ((int32_t)Get32(&r[24]), 125000);
    CHECK_EQ(Get32(&r[28]), 7u);
    CHECK_EQ(Get32(&r[32]), 4u);
    CHECK(std::memcmp(&r[36], "SE-0.1.0", 8) == 0);
    CHECK(se::XrspHashValid(r));
}

TEST(xrsp_running_and_discrepancy_codes) {
    se::StatusSnapshot s = GoldenSnap();
    uint8_t r[76];
    s.tripped = false;
    s.reason = se::TripReason::None;
    s.extValid = true;
    se::BuildXrsp(s, 1, kBuild, r);
    CHECK_EQ(r[5], 0);
    CHECK_EQ(r[6], 0);
    CHECK_EQ(r[7], 0x03);
    s.tripped = true;
    s.reason = se::TripReason::Discrepancy;
    se::BuildXrsp(s, 1, kBuild, r);
    CHECK_EQ(r[5], 1);
    CHECK_EQ(r[6], 6);
    // wire codes are fixed
    CHECK_EQ((int)se::TripReason::PowerUp, 1);
    CHECK_EQ((int)se::TripReason::UnderLimit, 2);
    CHECK_EQ((int)se::TripReason::EncoderFault, 4);
    CHECK_EQ((int)se::TripReason::ExtFault, 5);
    CHECK_EQ((int)se::TripReason::Overrun, 7);
    CHECK_EQ((int)se::TripReason::OutputMismatch, 8);
    CHECK_EQ((int)se::TripReason::NetStale, 9);
}

TEST(xrsp_every_bit_flip_detected) {
    uint8_t r[76];
    se::BuildXrsp(GoldenSnap(), 99, kBuild, r);
    CHECK(se::XrspHashValid(r));
    int undetected = 0;
    for (unsigned byte = 0; byte < 44; byte++) {
        for (unsigned bit = 0; bit < 8; bit++) {
            r[byte] ^= (uint8_t)(1u << bit);
            if (se::XrspHashValid(r)) undetected++;
            r[byte] ^= (uint8_t)(1u << bit);
        }
    }
    CHECK_EQ(undetected, 0);
    CHECK(se::XrspHashValid(r));
}

TEST(xrsp_golden_matches_python) {
    uint8_t r[76];
    se::BuildXrsp(GoldenSnap(), 42, kBuild, r);
    std::ifstream f("golden/xrsp_golden.hex");
    std::string golden;
    f >> golden;
    CHECK(!golden.empty());
    CHECK(Hex(r, 76) == golden);
}

TEST(microrad_conversion) {
    CHECK_EQ(se::RadToMicroRad(0.0), 0);
    CHECK_EQ(se::RadToMicroRad(-1.5708), -1570800);
    CHECK_EQ(se::RadToMicroRad(6.283185307179586), 6283185);
    CHECK_EQ(se::RadToMicroRad(0.0000005), 1);
    CHECK_EQ(se::RadToMicroRad(-0.0000005), -1);
    CHECK_EQ(se::RadToMicroRad(1e10), 2147483647);
    CHECK_EQ(se::RadToMicroRad(__builtin_nan("")), 0);
}

TEST(status_responder_rate_limit) {
    se::StatusResponder resp(100);
    se::StatusSnapshot snap = GoldenSnap();
    uint8_t req[12], out[se::XRSP_MAX_SIZE];
    // Spec scenario: 1000 valid requests within one second -> at most 100 answered.
    int answered = 0;
    for (int i = 0; i < 1000; i++) {
        se::BuildXreq((uint32_t)i, req);
        if (resp.Handle(req, 12, snap, kBuild, kExtras, 5000000 + (uint64_t)i * 1000, out)) answered++;
    }
    CHECK_EQ(answered, 100);
    CHECK_EQ(resp.rateLimited, 900u);
    // Sliding window: no 1 s interval ever holds more than 100 replies.
    se::StatusResponder r2(100);
    std::vector<uint64_t> times;
    for (uint64_t t = 0; t < 5000000; t += 700) {  // ~1430 req/s for 5 s
        se::BuildXreq(1, req);
        if (r2.Handle(req, 12, snap, kBuild, kExtras, t, out)) times.push_back(t);
    }
    size_t lo = 0;
    size_t worst = 0;
    for (size_t hi = 0; hi < times.size(); hi++) {
        while (times[hi] - times[lo] >= 1000000) lo++;
        worst = std::max(worst, hi - lo + 1);
    }
    CHECK(worst <= 100);
    CHECK(times.size() >= 450);  // still serves ~100/s
    // Normal polling at 10/s: every request answered.
    se::StatusResponder r3(100);
    int ok = 0;
    for (int i = 0; i < 50; i++) {
        se::BuildXreq((uint32_t)i, req);
        if (r3.Handle(req, 12, snap, kBuild, kExtras, (uint64_t)i * 100000, out)) ok++;
        CHECK_EQ(Get32(&out[8]), (uint32_t)i);
    }
    CHECK_EQ(ok, 50);
}

TEST(status_responder_malformed_counted) {
    se::StatusResponder resp(100);
    se::StatusSnapshot snap = GoldenSnap();
    uint8_t req[12], out[se::XRSP_MAX_SIZE];
    se::BuildXreq(5, req);
    req[4] = 9;
    CHECK(!resp.Handle(req, 12, snap, kBuild, kExtras, 0, out));
    CHECK(!resp.Handle(req, 3, snap, kBuild, kExtras, 0, out));
    CHECK_EQ(resp.malformed, 2u);
    CHECK_EQ(resp.answered, 0u);
}
