// add-runtime-cross-tolerance task 2.5: XREQ v2 / XRSP v2, XSET / XSAK and
// the core-0 SetGuard (spec frontend-status-interface).
#include "test.h"
#include "core/hmac_sha256.h"
#include "core/sha256.h"
#include "core/status_codec.h"
#include <cstring>

using se::SetGuard;
using se::TolResult;

namespace {

const char kBuild[8] = {'S', 'E', '-', '0', '.', '1', '.', '0'};
const uint8_t kKey[32] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb,
                          0xcc, 0xdd, 0xee, 0xff, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                          0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x20};
const uint8_t kOtherKey[32] = {0x42};
constexpr uint32_t kBoot = 0xA1B2C3D4u;

uint32_t Get32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

se::StatusSnapshot Snap() {
    se::StatusSnapshot s{};
    s.cycle = 1234;
    s.uptimeMs = 5000;
    s.tripped = false;
    s.ssiTrusted = true;
    s.ssiPosition = 150000;
    s.extValid = true;
    s.yaw = 0.5;
    s.pitch = 0.125;
    s.crossDistance = 0.0244;
    s.crossEvaluated = true;
    s.activeTolUrad = 50000;
    s.tolGeneration = 3;
    return s;
}

void Xset(uint8_t out[se::XSET_SIZE], uint64_t counter, uint32_t urad, uint32_t boot = kBoot,
          uint8_t param = se::XSET_PARAM_CROSS_TOL, const uint8_t *key = kKey) {
    se::BuildXset(se::XsetRequest{param, boot, counter, urad}, key, 32, out);
}

} // namespace

// ------------------------------------------------------------ status v2

TEST(xreq_v2_accepted_v9_rejected) {
    uint8_t req[12];
    uint32_t id = 0;
    uint8_t ver = 0;
    se::BuildXreq(43, req, 2);
    CHECK(se::ParseXreq(req, 12, &id, &ver) == se::XreqResult::Ok);
    CHECK_EQ(id, 43u);
    CHECK_EQ(ver, 2);
    req[4] = 9;
    CHECK(se::ParseXreq(req, 12, &id, &ver) == se::XreqResult::BadVersion);
    req[4] = 5;   // versions 1..4 exist (add-az-el-zone-inhibit added 4)
    CHECK(se::ParseXreq(req, 12, &id, &ver) == se::XreqResult::BadVersion);
}

TEST(xrsp_v2_offsets) {
    uint8_t v1[se::XRSP_SIZE], v2[se::XRSP_V2_SIZE];
    se::StatusSnapshot s = Snap();
    se::BuildXrsp(s, 43, kBuild, v1);
    se::BuildXrspV2(s, 43, kBuild, se::StatusExtras{kBoot, 7}, v2);
    CHECK(std::memcmp(v2, "XRSP", 4) == 0);
    CHECK_EQ(v2[4], 2);
    CHECK_EQ(v1[4], 1);
    CHECK_EQ(v2[7], 0x07);   // SSI trusted | ext valid | cross evaluated
    CHECK_EQ(v1[7], 0x03);   // version 1 flags unchanged
    // bytes 0..43 identical apart from the version and the flags
    for (int i = 0; i < 44; i++) {
        if (i == 4 || i == 7) continue;
        CHECK_EQ(v1[i], v2[i]);
    }
    CHECK_EQ(Get32(&v2[8]), 43u);
    CHECK_EQ(Get32(&v2[44]), 50000u);
    CHECK_EQ(Get32(&v2[48]), 3u);
    CHECK_EQ(Get32(&v2[52]), kBoot);
    CHECK_EQ(Get32(&v2[56]), 24400u);
    CHECK_EQ(Get32(&v2[60]), 7u);
    uint8_t d[32];
    se::Sha256::Hash(v2, 64, d);
    CHECK(std::memcmp(d, &v2[64], 32) == 0);
    CHECK(se::XrspV2HashValid(v2));
}

TEST(xrsp_v2_cross_not_evaluated) {
    se::StatusSnapshot s = Snap();
    s.crossEvaluated = false;
    s.extValid = false;
    uint8_t v2[se::XRSP_V2_SIZE];
    se::BuildXrspV2(s, 1, kBuild, se::StatusExtras{kBoot, 0}, v2);
    CHECK_EQ(v2[7] & 0x04, 0);
    CHECK_EQ(Get32(&v2[56]), 0u);
}

TEST(xrsp_v2_every_bit_flip_detected) {
    uint8_t v2[se::XRSP_V2_SIZE];
    se::BuildXrspV2(Snap(), 9, kBuild, se::StatusExtras{kBoot, 0}, v2);
    for (int byte = 0; byte < 64; byte++) {
        for (int bit = 0; bit < 8; bit++) {
            v2[byte] ^= (uint8_t)(1u << bit);
            CHECK(!se::XrspV2HashValid(v2));
            v2[byte] ^= (uint8_t)(1u << bit);
        }
    }
    CHECK(se::XrspV2HashValid(v2));
}

TEST(responder_answers_both_versions) {
    se::StatusResponder resp(100);
    uint8_t req[12], out[se::XRSP_MAX_SIZE];
    se::BuildXreq(42, req, 1);
    CHECK_EQ(resp.Handle(req, 12, Snap(), kBuild, se::StatusExtras{kBoot, 0}, 0, out), se::XRSP_SIZE);
    CHECK(se::XrspHashValid(out));
    CHECK_EQ(out[4], 1);
    se::BuildXreq(43, req, 2);
    CHECK_EQ(resp.Handle(req, 12, Snap(), kBuild, se::StatusExtras{kBoot, 0}, 1000, out), se::XRSP_V2_SIZE);
    CHECK(se::XrspV2HashValid(out));
    CHECK_EQ(Get32(&out[8]), 43u);
}

// ------------------------------------------------------------ XSET / XSAK

TEST(xset_roundtrip_and_layout) {
    uint8_t m[se::XSET_SIZE];
    Xset(m, 0x0102030405060708ull, 50000);
    CHECK(std::memcmp(m, "XSET", 4) == 0);
    CHECK_EQ(m[4], 1);
    CHECK_EQ(m[5], 1);
    CHECK_EQ(Get32(&m[8]), kBoot);
    CHECK_EQ(Get32(&m[12]), 0x01020304u);
    CHECK_EQ(Get32(&m[16]), 0x05060708u);
    CHECK_EQ(Get32(&m[20]), 50000u);
    uint8_t tag[32];
    se::HmacSha256(kKey, 32, m, 24, tag);
    CHECK(std::memcmp(tag, &m[24], 32) == 0);
    se::XsetRequest r{};
    CHECK(se::ParseXset(m, 56, kKey, 32, &r) == se::XsetParse::Ok);
    CHECK_EQ(r.counter, 0x0102030405060708ull);
    CHECK_EQ(r.valueUrad, 50000u);
    CHECK_EQ(r.bootId, kBoot);
}

TEST(xset_rejections) {
    uint8_t m[se::XSET_SIZE];
    se::XsetRequest r{};
    Xset(m, 1, 50000);
    CHECK(se::ParseXset(m, 55, kKey, 32, &r) == se::XsetParse::BadLength);
    CHECK(se::ParseXset(m, 56, kOtherKey, 32, &r) == se::XsetParse::BadHmac);
    for (int byte = 0; byte < 56; byte++) {
        for (int bit = 0; bit < 8; bit++) {
            m[byte] ^= (uint8_t)(1u << bit);
            CHECK(se::ParseXset(m, 56, kKey, 32, &r) != se::XsetParse::Ok);
            m[byte] ^= (uint8_t)(1u << bit);
        }
    }
    CHECK(se::ParseXset(m, 56, kKey, 32, &r) == se::XsetParse::Ok);
}

TEST(xsak_roundtrip_and_tamper) {
    uint8_t m[se::XSAK_SIZE];
    se::BuildXsak(se::XsakReply{TolResult::Running, kBoot, 12, 100000, 0}, kKey, 32, m);
    CHECK(std::memcmp(m, "XSAK", 4) == 0);
    CHECK_EQ(m[5], 2);
    uint8_t tag[32];
    se::HmacSha256(kKey, 32, m, 28, tag);
    CHECK(std::memcmp(tag, &m[28], 32) == 0);
    se::XsakReply r{};
    CHECK(se::ParseXsak(m, 60, kKey, 32, &r));
    CHECK(r.result == TolResult::Running);
    CHECK_EQ(r.counter, 12u);
    CHECK_EQ(r.activeUrad, 100000u);
    CHECK(!se::ParseXsak(m, 60, kOtherKey, 32, &r));
    m[21] ^= 1;
    CHECK(!se::ParseXsak(m, 60, kKey, 32, &r));
}

// ------------------------------------------------------------ SetGuard

TEST(guard_forwards_valid_request) {
    SetGuard g(kBoot, kKey, 32);
    uint8_t m[56];
    Xset(m, 5, 50000);
    SetGuard::Decision d = g.Check(m, 56, 0);
    CHECK(d.action == SetGuard::Action::Forward);
    CHECK_EQ(d.req.valueUrad, 50000u);
    CHECK_EQ(g.HighestCounter(), 5u);
    g.CountResult(TolResult::Applied);
    CHECK_EQ(g.NotApplied(), 0u);
}

TEST(guard_identical_request_twice_is_replay) {
    SetGuard g(kBoot, kKey, 32);
    uint8_t m[56];
    Xset(m, 5, 50000);
    CHECK(g.Check(m, 56, 0).action == SetGuard::Action::Forward);
    SetGuard::Decision d = g.Check(m, 56, 200000);
    CHECK(d.action == SetGuard::Action::Reply);
    CHECK(d.result == TolResult::Replay);
    Xset(m, 4, 50000);   // older counter
    CHECK(g.Check(m, 56, 400000).result == TolResult::Replay);
    CHECK_EQ(g.NotApplied(), 2u);
}

TEST(guard_request_from_before_restart) {
    SetGuard before(0x11111111u, kKey, 32);
    uint8_t m[56];
    Xset(m, 77, 50000, 0x11111111u);
    CHECK(before.Check(m, 56, 0).action == SetGuard::Action::Forward);
    SetGuard after(0x22222222u, kKey, 32);   // new boot id, highest counter 0
    CHECK_EQ(after.HighestCounter(), 0u);
    SetGuard::Decision d = after.Check(m, 56, 0);
    CHECK(d.action == SetGuard::Action::Reply);
    CHECK(d.result == TolResult::BadBootId);
    CHECK_EQ(after.HighestCounter(), 0u);   // not consumed
}

TEST(guard_rejected_loosening_cannot_be_replayed_later) {
    SetGuard g(kBoot, kKey, 32);
    uint8_t m[56];
    Xset(m, 9, 200000);
    CHECK(g.Check(m, 56, 0).action == SetGuard::Action::Forward);
    g.CountResult(TolResult::Running);       // core 1 refused it while running
    // ... the system trips later, and the same datagram is sent again:
    SetGuard::Decision d = g.Check(m, 56, 5000000);
    CHECK(d.action == SetGuard::Action::Reply);
    CHECK(d.result == TolResult::Replay);
    CHECK_EQ(g.NotApplied(), 2u);
}

TEST(guard_ignores_unauthenticated_and_malformed) {
    SetGuard g(kBoot, kKey, 32);
    uint8_t m[56];
    Xset(m, 5, 50000, kBoot, 1, kOtherKey);
    CHECK(g.Check(m, 56, 0).action == SetGuard::Action::Ignore);
    CHECK_EQ(g.authFailed, 1u);
    CHECK_EQ(g.HighestCounter(), 0u);
    Xset(m, 5, 50000);
    CHECK(g.Check(m, 55, 200000).action == SetGuard::Action::Ignore);
    m[4] = 2;
    CHECK(g.Check(m, 56, 400000).action == SetGuard::Action::Ignore);
    CHECK_EQ(g.malformed, 2u);
    CHECK_EQ(g.NotApplied(), 3u);
}

TEST(guard_bad_parameter_and_bounds_consume_counter) {
    SetGuard g(kBoot, kKey, 32);
    uint8_t m[56];
    Xset(m, 10, 50000, kBoot, 2);
    SetGuard::Decision d = g.Check(m, 56, 0);
    CHECK(d.action == SetGuard::Action::Reply);
    CHECK(d.result == TolResult::BadParameter);
    CHECK_EQ(g.HighestCounter(), 10u);
    Xset(m, 11, 600000);
    CHECK(g.Check(m, 56, 200000).result == TolResult::OutOfBounds);
    Xset(m, 12, 5000);
    CHECK(g.Check(m, 56, 400000).result == TolResult::OutOfBounds);
    Xset(m, 13, 0);   // the signed read of design D8
    CHECK(g.Check(m, 56, 600000).result == TolResult::OutOfBounds);
    CHECK_EQ(g.HighestCounter(), 13u);
    Xset(m, 14, 10000);
    CHECK(g.Check(m, 56, 800000).action == SetGuard::Action::Forward);
    Xset(m, 15, 500000);
    CHECK(g.Check(m, 56, 1000000).action == SetGuard::Action::Forward);
}

TEST(guard_rate_limit_ten_per_second) {
    SetGuard g(kBoot, kKey, 32);
    uint8_t m[56];
    int processed = 0;
    for (int i = 0; i < 11; i++) {
        Xset(m, (uint64_t)(100 + i), 50000);
        if (g.Check(m, 56, 1000000 + (uint64_t)i * 1000).action != SetGuard::Action::Ignore) processed++;
    }
    CHECK_EQ(processed, 10);   // the 11th within 1 s is ignored
    CHECK_EQ(g.rateLimited, 1u);
    // after the window has moved on, requests are processed again
    Xset(m, 200, 50000);
    CHECK(g.Check(m, 56, 2000000).action == SetGuard::Action::Forward);
    // flood: 1000 in one second -> at most 10 processed
    SetGuard f(kBoot, kKey, 32);
    processed = 0;
    for (int i = 0; i < 1000; i++) {
        Xset(m, (uint64_t)(1000 + i), 50000);
        if (f.Check(m, 56, 5000000 + (uint64_t)i * 1000).action != SetGuard::Action::Ignore) processed++;
    }
    CHECK_EQ(processed, 10);
    CHECK_EQ(f.rateLimited, 990u);
    CHECK_EQ(f.NotApplied(), 990u);
}

// ------------------------- add-manual-elevation-test-input: XSET parameter 2

namespace {
// A guard as the EL_SOURCE=manual build makes it: elevation travel 0..90 deg.
SetGuard ManualGuard() {
    return SetGuard(kBoot, kKey, 32, 10, se::cfg::CROSS_TOL_MIN_URAD, se::cfg::CROSS_TOL_MAX_URAD,
                    true, 0, 90000);
}
void XsetEl(uint8_t out[se::XSET_SIZE], uint64_t counter, int32_t mdeg) {
    Xset(out, counter, (uint32_t)mdeg, kBoot, se::XSET_PARAM_TEST_EL);
}
} // namespace

TEST(guard_test_el_accepted_in_manual_build) {
    // Spec "Target accepted".
    SetGuard g = ManualGuard();
    uint8_t m[56];
    XsetEl(m, 1, 30000);
    SetGuard::Decision d = g.Check(m, 56, 0);
    CHECK(d.action == SetGuard::Action::ApplyLocal);
    CHECK_EQ((int32_t)d.req.valueUrad, 30000);
    CHECK_EQ(g.HighestCounter(), 1u);
    CHECK_EQ(g.NotApplied(), 0u);
    XsetEl(m, 2, 0);
    CHECK(g.Check(m, 56, 200000).action == SetGuard::Action::ApplyLocal);
    XsetEl(m, 3, 90000);
    CHECK(g.Check(m, 56, 400000).action == SetGuard::Action::ApplyLocal);
}

TEST(guard_test_el_out_of_travel) {
    // Spec "Target out of travel", including a negative value.
    SetGuard g = ManualGuard();
    uint8_t m[56];
    XsetEl(m, 1, 95000);
    SetGuard::Decision d = g.Check(m, 56, 0);
    CHECK(d.action == SetGuard::Action::Reply);
    CHECK(d.result == TolResult::OutOfBounds);
    XsetEl(m, 2, -1);
    CHECK(g.Check(m, 56, 200000).result == TolResult::OutOfBounds);
    CHECK_EQ(g.HighestCounter(), 2u);   // consumed, cannot be replayed
    CHECK_EQ(g.rejected, 2u);
}

TEST(guard_test_el_replay_and_bad_signature) {
    // Spec "Replayed request" and "Bad signature".
    SetGuard g = ManualGuard();
    uint8_t m[56];
    XsetEl(m, 5, 30000);
    CHECK(g.Check(m, 56, 0).action == SetGuard::Action::ApplyLocal);
    XsetEl(m, 5, 10000);
    SetGuard::Decision d = g.Check(m, 56, 200000);
    CHECK(d.action == SetGuard::Action::Reply);
    CHECK(d.result == TolResult::Replay);
    Xset(m, 6, 10000, kBoot, se::XSET_PARAM_TEST_EL, kOtherKey);
    CHECK(g.Check(m, 56, 400000).action == SetGuard::Action::Ignore);
    CHECK_EQ(g.authFailed, 1u);
    CHECK_EQ(g.HighestCounter(), 5u);
}

TEST(guard_test_el_rate_limited) {
    // Spec "Rate limited": the 11th within 1 s gets no reply.
    SetGuard g = ManualGuard();
    uint8_t m[56];
    int applied = 0;
    for (int i = 0; i < 11; i++) {
        XsetEl(m, (uint64_t)(10 + i), 1000 * i);
        if (g.Check(m, 56, 1000000 + (uint64_t)i * 1000).action == SetGuard::Action::ApplyLocal) applied++;
    }
    CHECK_EQ(applied, 10);
    CHECK_EQ(g.rateLimited, 1u);
}

TEST(guard_test_el_shares_counter_with_tolerance) {
    SetGuard g = ManualGuard();
    uint8_t m[56];
    Xset(m, 7, 50000);
    CHECK(g.Check(m, 56, 0).action == SetGuard::Action::Forward);
    XsetEl(m, 7, 30000);
    CHECK(g.Check(m, 56, 200000).result == TolResult::Replay);
}

TEST(guard_test_el_rejected_in_other_builds) {
    // Spec "Normal zone build": the default guard (no manual source).
    SetGuard g(kBoot, kKey, 32);
    uint8_t m[56];
    XsetEl(m, 1, 30000);
    SetGuard::Decision d = g.Check(m, 56, 0);
    CHECK(d.action == SetGuard::Action::Reply);
    CHECK(d.result == TolResult::BadParameter);
    Xset(m, 2, 30000, kBoot, 3);   // still unknown in the manual build
    SetGuard mg = ManualGuard();
    CHECK(mg.Check(m, 56, 0).result == TolResult::BadParameter);
}

// ------------------------------------------- task 2.6: golden vectors (Python)
#include <fstream>
#include <string>

namespace {
std::string HexOf(const uint8_t *d, size_t n) {
    static const char *x = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; i++) { s += x[d[i] >> 4]; s += x[d[i] & 15]; }
    return s;
}
std::string ReadGolden(const char *path) {
    std::ifstream f(path);
    std::string g;
    f >> g;
    return g;
}
} // namespace

TEST(xrsp_v2_golden_matches_python) {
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
    uint8_t r[se::XRSP_V2_SIZE];
    se::BuildXrspV2(s, 42, kBuild, se::StatusExtras{0xA1B2C3D4u, 7}, r);
    std::string g = ReadGolden("golden/xrsp_v2_golden.hex");
    CHECK(!g.empty());
    CHECK(HexOf(r, sizeof r) == g);
}

TEST(xsak_golden_matches_python) {
    uint8_t key[32];
    for (int i = 0; i < 32; i++) key[i] = (uint8_t)i;
    uint8_t r[se::XSAK_SIZE];
    se::BuildXsak(se::XsakReply{TolResult::Running, 0xA1B2C3D4u, 0x0102030405060708ull, 100000, 3},
                  key, 32, r);
    std::string g = ReadGolden("golden/xsak_golden.hex");
    CHECK(!g.empty());
    CHECK(HexOf(r, sizeof r) == g);
}

// ------------------------- add-switchable-ext-source: XSET parameter 3

namespace {
// A guard as the EXT_SWITCH=1 build makes it.
SetGuard SwitchGuard() {
    return SetGuard(kBoot, kKey, 32, 10, se::cfg::CROSS_TOL_MIN_URAD, se::cfg::CROSS_TOL_MAX_URAD,
                    false, 0, 90000, true);
}
void XsetSrc(uint8_t out[se::XSET_SIZE], uint64_t counter, uint32_t v) {
    Xset(out, counter, v, kBoot, se::XSET_PARAM_EXT_SOURCE);
}
} // namespace

TEST(guard_ext_source_forwarded_in_switchable_build) {
    // Spec "Switch while tripped" (core 0 part): both values go to the safety core.
    SetGuard g = SwitchGuard();
    uint8_t m[56];
    XsetSrc(m, 1, 1);
    SetGuard::Decision d = g.Check(m, 56, 0);
    CHECK(d.action == SetGuard::Action::ForwardExtSource);
    CHECK_EQ(d.req.valueUrad, 1u);
    CHECK_EQ(g.HighestCounter(), 1u);        // consumed before forwarding
    CHECK_EQ(g.forwarded, 1u);
    XsetSrc(m, 2, 0);
    CHECK(g.Check(m, 56, 200000).action == SetGuard::Action::ForwardExtSource);
    CHECK_EQ(g.NotApplied(), 0u);
}

TEST(guard_ext_source_bad_value_replay_signature) {
    // Spec "Bad value or signature".
    SetGuard g = SwitchGuard();
    uint8_t m[56];
    XsetSrc(m, 1, 2);
    SetGuard::Decision d = g.Check(m, 56, 0);
    CHECK(d.action == SetGuard::Action::Reply);
    CHECK(d.result == TolResult::OutOfBounds);
    XsetSrc(m, 2, 0xFFFFFFFFu);
    CHECK(g.Check(m, 56, 200000).result == TolResult::OutOfBounds);
    XsetSrc(m, 2, 1);                         // replayed counter
    d = g.Check(m, 56, 400000);
    CHECK(d.action == SetGuard::Action::Reply);
    CHECK(d.result == TolResult::Replay);
    Xset(m, 3, 1, kBoot, se::XSET_PARAM_EXT_SOURCE, kOtherKey);
    CHECK(g.Check(m, 56, 600000).action == SetGuard::Action::Ignore);
    CHECK_EQ(g.authFailed, 1u);
    CHECK_EQ(g.forwarded, 0u);
}

TEST(guard_ext_source_refused_in_normal_build) {
    // Spec "Production build refuses the parameter": the default guard (as every
    // build without EXT_SWITCH=1 makes it) answers bad-parameter.
    SetGuard g(kBoot, kKey, 32);
    uint8_t m[56];
    XsetSrc(m, 1, 1);
    SetGuard::Decision d = g.Check(m, 56, 0);
    CHECK(d.action == SetGuard::Action::Reply);
    CHECK(d.result == TolResult::BadParameter);
    CHECK_EQ(g.forwarded, 0u);
    CHECK_EQ(g.HighestCounter(), 1u);
    // and the manual elevation build too
    SetGuard m2 = SetGuard(kBoot, kKey, 32, 10, se::cfg::CROSS_TOL_MIN_URAD, se::cfg::CROSS_TOL_MAX_URAD,
                           true, 0, 90000);
    XsetSrc(m, 2, 0);
    CHECK(m2.Check(m, 56, 0).result == TolResult::BadParameter);
}
