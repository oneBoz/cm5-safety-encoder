// add-operator-console 1.1 / 1.2: status response version 3 (spec
// frontend-status-interface "Status response version 3").
#include "test.h"
#include "core/sha256.h"
#include "core/status_codec.h"
#include <cstring>
#include <fstream>
#include <string>

namespace {

const char kBuild[8] = {'S', 'E', '-', '0', '.', '1', '.', '0'};

uint32_t Get32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

std::string HexOf(const uint8_t *d, size_t n) {
    static const char *x = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; i++) { s += x[d[i] >> 4]; s += x[d[i] & 15]; }
    return s;
}

// The same snapshot as the v2 golden vector.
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
    s.crossEvaluated = true;
    s.crossDistance = 0.0244;
    s.activeTolUrad = 50000;
    s.tolGeneration = 3;
    return s;
}

const se::StatusExtras kExtras{0xA1B2C3D4u, 7};

} // namespace

TEST(xrsp_v3_limits_reported) {
    se::StatusLimits lim;   // build defaults: 10000 / 200000 / 0.01 / 0.50
    uint8_t r[se::XRSP_V3_SIZE];
    se::BuildXrspV3(GoldenSnap(), 44, kBuild, kExtras, lim, r);
    CHECK(std::memcmp(r, "XRSP", 4) == 0);
    CHECK_EQ(r[4], 3);
    CHECK_EQ(Get32(&r[8]), 44u);
    CHECK_EQ(Get32(&r[64]), 10000u);
    CHECK_EQ(Get32(&r[68]), 200000u);
    CHECK_EQ(Get32(&r[72]), 10000u);
    CHECK_EQ(Get32(&r[76]), 500000u);
    uint8_t d[32];
    se::Sha256::Hash(r, 80, d);
    CHECK(std::memcmp(d, &r[80], 32) == 0);
    CHECK(se::XrspV3HashValid(r));
}

TEST(xrsp_v3_custom_limits) {
    se::StatusLimits lim{1, 2, 3, 4};
    uint8_t r[se::XRSP_V3_SIZE];
    se::BuildXrspV3(GoldenSnap(), 1, kBuild, kExtras, lim, r);
    CHECK_EQ(Get32(&r[64]), 1u);
    CHECK_EQ(Get32(&r[68]), 2u);
    CHECK_EQ(Get32(&r[72]), 3u);
    CHECK_EQ(Get32(&r[76]), 4u);
}

TEST(xrsp_v3_bytes_0_63_equal_v2_except_version) {
    uint8_t v2[se::XRSP_V2_SIZE], v3[se::XRSP_V3_SIZE];
    se::BuildXrspV2(GoldenSnap(), 42, kBuild, kExtras, v2);
    se::BuildXrspV3(GoldenSnap(), 42, kBuild, kExtras, se::StatusLimits(), v3);
    for (int i = 0; i < 64; i++) {
        if (i == 4) continue;
        CHECK_EQ(v2[i], v3[i]);
    }
    CHECK_EQ(v2[4], 2);
    CHECK_EQ(v3[4], 3);
}

TEST(xrsp_v3_every_bit_flip_detected) {
    uint8_t r[se::XRSP_V3_SIZE];
    se::BuildXrspV3(GoldenSnap(), 9, kBuild, kExtras, se::StatusLimits(), r);
    for (int byte = 0; byte < 80; byte++) {
        for (int bit = 0; bit < 8; bit++) {
            r[byte] ^= (uint8_t)(1u << bit);
            CHECK(!se::XrspV3HashValid(r));
            r[byte] ^= (uint8_t)(1u << bit);
        }
    }
    CHECK(se::XrspV3HashValid(r));
}

TEST(xrsp_v2_still_matches_golden) {
    uint8_t r[se::XRSP_V2_SIZE];
    se::BuildXrspV2(GoldenSnap(), 42, kBuild, kExtras, r);
    std::ifstream f("golden/xrsp_v2_golden.hex");
    std::string g;
    f >> g;
    CHECK(!g.empty());
    CHECK(HexOf(r, sizeof r) == g);
}

TEST(responder_versions_1_2_3_and_5_rejected) {
    se::StatusResponder resp(100);
    uint8_t req[12], out[se::XRSP_MAX_SIZE];
    for (uint8_t v = 1; v <= 3; v++) {
        se::BuildXreq(100 + v, req, v);
        size_t want = v == 1 ? se::XRSP_SIZE : v == 2 ? se::XRSP_V2_SIZE : se::XRSP_V3_SIZE;
        CHECK_EQ(resp.Handle(req, 12, GoldenSnap(), kBuild, kExtras, v * 1000, out), want);
        CHECK_EQ(out[4], v);
        CHECK_EQ(Get32(&out[8]), 100u + v);
    }
    CHECK(se::XrspV3HashValid(out));
    se::BuildXreq(7, req, 5);     // version 4 exists since add-az-el-zone-inhibit
    CHECK_EQ(resp.Handle(req, 12, GoldenSnap(), kBuild, kExtras, 9000, out), 0u);
    CHECK_EQ(resp.malformed, 1u);
}

TEST(xrsp_v3_golden_matches_python) {
    uint8_t r[se::XRSP_V3_SIZE];
    se::BuildXrspV3(GoldenSnap(), 42, kBuild, kExtras, se::StatusLimits{10000, 200000, 10000, 500000}, r);
    std::ifstream f("golden/xrsp_v3_golden.hex");
    std::string g;
    f >> g;
    CHECK(!g.empty());
    CHECK(HexOf(r, sizeof r) == g);
}
