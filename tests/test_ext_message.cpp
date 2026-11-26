// Task 2.2: json_lite + ext_message.
// One test per scenario in specs/external-encoder-input "Message format" and
// "Message validation", plus strictness cases and a mutation fuzz.
#include "test.h"
#include "core/ext_message.h"
#include "core/json_lite.h"
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>

using se::ExtReject;
using se::ExtSample;

namespace {

ExtReject Parse(const std::string &body, ExtSample *out) {
    return se::ParseExtMessage(reinterpret_cast<const uint8_t *>(body.data()), body.size(), out);
}

ExtReject Parse(const std::string &body) {
    ExtSample s{0, 0};
    return Parse(body, &s);
}

} // namespace

// --- Message format scenarios
TEST(ext_valid_message) {
    ExtSample s{9, 9};
    CHECK(Parse(R"({"pitch": 0.125, "yaw": -1.5708})", &s) == ExtReject::None);
    CHECK(s.pitch == 0.125);
    CHECK_NEAR(s.yaw, -1.5708, 1e-15);
}

TEST(ext_extra_members_ignored) {
    ExtSample s{9, 9};
    CHECK(Parse(R"({"t": 1712, "yaw": 0.5, "pitch": 0.1, "src": "imu"})", &s) == ExtReject::None);
    CHECK(s.yaw == 0.5);
    CHECK_NEAR(s.pitch, 0.1, 1e-16);
}

// --- Message validation scenarios
TEST(ext_missing_yaw_format) {
    se::ExtCounters c;
    ExtReject r = Parse(R"({"pitch": 0.1})");
    CHECK(r == ExtReject::Format);
    c.Count(r);
    CHECK_EQ(c.rejectedFormat, 1u);
    CHECK_EQ(c.Rejected(), 1u);
}

TEST(ext_garbage_body_format) { CHECK(Parse("hello") == ExtReject::Format); }

TEST(ext_out_of_range) { CHECK(Parse(R"({"pitch": 0.0, "yaw": 7.0})") == ExtReject::Range); }

TEST(ext_oversized_body_size) {
    std::string body = R"({"pitch": 0.0, "yaw": 0.0, "pad": ")";
    body += std::string(300 - body.size() - 2, 'x') + "\"}";
    CHECK_EQ(body.size(), 300u);
    CHECK(Parse(body) == ExtReject::Size);
    // 256 bytes exactly is still allowed.
    std::string ok = R"({"pitch": 0.0, "yaw": 0.0, "pad": ")";
    ok += std::string(256 - ok.size() - 2, 'x') + "\"}";
    CHECK_EQ(ok.size(), 256u);
    CHECK(Parse(ok) == ExtReject::None);
}

TEST(ext_rejection_keeps_last_values) {
    ExtSample s{0.3, 0.4};
    CHECK(Parse(R"({"pitch": 0.0, "yaw": 7.0})", &s) == ExtReject::Range);
    CHECK(s.pitch == 0.3 && s.yaw == 0.4);
    CHECK(Parse("nope", &s) == ExtReject::Format);
    CHECK(s.pitch == 0.3 && s.yaw == 0.4);
}

TEST(ext_counters_exposed) {
    se::ExtCounters c;
    for (int i = 0; i < 3; i++) c.Count(ExtReject::Format);
    c.Count(ExtReject::Range);
    c.Count(ExtReject::None);
    CHECK_EQ(c.Rejected(), 4u);
    CHECK_EQ(c.accepted, 1u);
}

// --- Strictness: format rejections
TEST(ext_strict_format_cases) {
    const char *bad[] = {
        R"({"pitch": "0.1", "yaw": 0.2})",          // string value
        R"({"pitch": null, "yaw": 0.2})",           // null value
        R"({"pitch": true, "yaw": 0.2})",
        R"({"pitch": 0.1, "yaw": 0.2, "pitch": 0.3})",  // duplicate key
        R"({"pitch": 0.1, "yaw": 0.2, "x": 1, "x": 2})",// any duplicate
        R"({"pitch": 0.1, "yaw": {"v": 0.2}})",     // nesting
        R"({"pitch": 0.1, "yaw": [0.2]})",
        R"({"pitch": NaN, "yaw": 0.2})",
        R"({"pitch": Infinity, "yaw": 0.2})",
        R"({"pitch": -Infinity, "yaw": 0.2})",
        R"({"pitch": 0.1, "yaw": 0.2} x)",          // trailing garbage
        R"({"pitch": 0.1, "yaw": 0.2}{})",
        R"({"pitch": 0.1, "yaw": 0.2,})",           // trailing comma
        R"({"pitch": +0.1, "yaw": 0.2})",           // leading plus
        R"({"pitch": 01, "yaw": 0.2})",             // leading zero
        R"({"pitch": .1, "yaw": 0.2})",
        R"({"pitch": 1., "yaw": 0.2})",
        R"({"pitch": 0x1, "yaw": 0.2})",
        R"({"pitch": 1e, "yaw": 0.2})",
        R"({"p\u0069tch": 0.1, "yaw": 0.2})",       // escaped key
        R"({'pitch': 0.1, "yaw": 0.2})",
        R"({"pitch" 0.1, "yaw": 0.2})",
        R"({"pitch": 0.1 "yaw": 0.2})",
        R"([{"pitch": 0.1, "yaw": 0.2}])",
        R"("pitch")",
        R"(0.5)",
        R"({"pitch": 0.1, "yaw": 0.2)",             // unterminated
        R"({"pitch": 0.1, "yaw": 0.2, "s": "a\qb"})", // bad escape
        "",
        "   ",
        "{}",
    };
    for (const char *b : bad) {
        ExtReject r = Parse(b);
        if (r != ExtReject::Format) std::printf("    body: %s\n", b);
        CHECK(r == ExtReject::Format);
    }
    // control character inside a string
    std::string ctl = "{\"pitch\": 0.1, \"yaw\": 0.2, \"s\": \"a\x01" "b\"}";
    CHECK(Parse(ctl) == ExtReject::Format);
    // embedded NUL
    std::string nul("{\"pitch\": 0.1, \"yaw\": 0.2}\0", 27);
    CHECK(Parse(nul) == ExtReject::Format);
}

TEST(ext_strict_accept_cases) {
    const char *good[] = {
        "{\"pitch\":0,\"yaw\":0}",
        " \t\r\n{ \"yaw\" : -0.0 , \"pitch\" : 1E-3 } \n",
        R"({"pitch": 6.283185307179586, "yaw": -6.283185307179586})",
        R"({"pitch": 1, "yaw": 2, "s": "esc \" \\ \/ \b \f \n \r \t \u00e9", "b": false, "n": null})",
        R"({"pitch": 0.1, "yaw": 0.2, "unicode": "héllo"})",
        R"({"pitch": 2.5e-1, "yaw": -3.0E+0})",
    };
    for (const char *b : good) {
        ExtReject r = Parse(b);
        if (r != ExtReject::None) std::printf("    body: %s\n", b);
        CHECK(r == ExtReject::None);
    }
}

TEST(ext_range_cases) {
    CHECK(Parse(R"({"pitch": 0.0, "yaw": 6.2832})") == ExtReject::Range);
    CHECK(Parse(R"({"pitch": -6.2832, "yaw": 0.0})") == ExtReject::Range);
    CHECK(Parse(R"({"pitch": 1e999, "yaw": 0.0})") == ExtReject::Range);   // overflows to inf
    CHECK(Parse(R"({"pitch": 0.0, "yaw": -1e400})") == ExtReject::Range);
    // pitch range is also enforced (it is reported, so it must be sane)
    CHECK(Parse(R"({"pitch": 100, "yaw": 0.0})") == ExtReject::Range);
}

TEST(json_number_accuracy) {
    std::mt19937_64 rng(12345);
    std::uniform_real_distribution<double> d(-7.0, 7.0);
    char buf[64];
    for (int i = 0; i < 20000; i++) {
        double v = d(rng);
        int prec = 1 + (int)(rng() % 17);
        std::snprintf(buf, sizeof buf, (rng() & 1) ? "%.*g" : "%.*e", prec, v);
        double ref = std::strtod(buf, nullptr);
        double got = 0;
        bool ok = se::JsonParseNumber(buf, std::strlen(buf), &got);
        CHECK(ok);
        double tol = std::fabs(ref) * 4e-16 + 1e-300;
        if (!(std::fabs(got - ref) <= tol)) {
            std::printf("    %s -> %.17g vs %.17g\n", buf, got, ref);
            CHECK(false);
            break;
        }
    }
    double v;
    const char *tiny = "0.000000000000000000000000001234";
    CHECK(se::JsonParseNumber(tiny, std::strlen(tiny), &v));
    CHECK_NEAR(v, 1.234e-27, 1e-40);
    const char *big = "123456789012345678901234";
    CHECK(se::JsonParseNumber(big, std::strlen(big), &v));
    CHECK_NEAR(v / 1.23456789012345678901234e23, 1.0, 1e-15);
}

// --- Fuzz: 10,000 mutated bodies never crash and never accept a body that
// lacks both numeric keys.
TEST(ext_fuzz_mutations) {
    const std::string seeds[] = {
        R"({"pitch": 0.125, "yaw": -1.5708})",
        R"({"t": 1712, "yaw": 0.5, "pitch": 0.1, "src": "imu"})",
        R"({"pitch":1e-3,"yaw":2.5E0,"ok":true,"n":null})",
    };
    const char alphabet[] = "{}[]\":,.-+eE0123456789 \\uabtnfrlsyawpitchNI\x01\xff";
    std::mt19937 rng(2026);
    int accepted = 0;
    for (int iter = 0; iter < 10000; iter++) {
        std::string b = seeds[iter % 3];
        int nmut = 1 + (int)(rng() % 4);
        for (int m = 0; m < nmut; m++) {
            if (b.empty()) b = "{";
            size_t pos = rng() % b.size();
            char ch = alphabet[rng() % (sizeof alphabet - 1)];
            switch (rng() % 4) {
            case 0: b[pos] = ch; break;                       // replace
            case 1: b.insert(b.begin() + (long)pos, ch); break;// insert
            case 2: b.erase(pos, 1); break;                    // delete
            case 3: b.resize(pos); break;                      // truncate
            }
        }
        // Parse from an exact-size heap copy so ASan catches any overread.
        uint8_t *copy = static_cast<uint8_t *>(std::malloc(b.size() ? b.size() : 1));
        std::memcpy(copy, b.data(), b.size());
        ExtSample s{0, 0};
        ExtReject r = se::ParseExtMessage(copy, b.size(), &s);
        std::free(copy);
        if (r == ExtReject::None) {
            accepted++;
            bool hasKeys = b.find("\"pitch\"") != std::string::npos &&
                           b.find("\"yaw\"") != std::string::npos;
            CHECK(hasKeys);
            CHECK(std::isfinite(s.pitch) && std::isfinite(s.yaw));
            CHECK(std::fabs(s.pitch) <= 6.283185307179586 && std::fabs(s.yaw) <= 6.283185307179586);
        }
    }
    std::printf("    fuzz: %d of 10000 mutated bodies accepted\n", accepted);
}
