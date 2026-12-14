// add-az-el-zone-inhibit 3.6: status response version 4 (design D8), the zone
// fields of the STATUS line and the ZONE boot line.
#include "test.h"
#include "core/log_format.h"
#include "core/monitor.h"
#include "core/status_codec.h"
#include <cstring>
#include <string>

namespace {

const char kBuild[8] = {'S', 'E', '-', '0', '.', '1', '.', '0'};

uint32_t Get32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

se::StatusSnapshot ZoneSnap() {
    se::StatusSnapshot s{};
    s.tripped = false;
    s.ssiTrusted = true;
    s.extValid = true;
    s.uptimeMs = 5000;
    s.ssiPosition = 16301404;
    s.activeTolUrad = 100000;
    s.zoneEnabled = true;
    s.elTrusted = true;
    s.elPosition = 1398;
    s.azMdeg = 123400;
    s.elMdeg = 35000;
    s.cellInside = true;
    s.cellC = 393;
    s.cellR = 35;
    s.inhibit = true;
    s.zoneCause = (uint8_t)se::ZoneCause::Zone;
    std::memcpy(s.mapSha16, "3f9c0a12b7d4e855", 17);
    return s;
}

}  // namespace

TEST(status_v4_layout) {
    se::StatusExtras x{0x01020304, 0};
    se::StatusLimits lim;
    lim.azLimitMinMdeg = -300000;
    lim.azLimitMaxMdeg = 300000;
    uint8_t out[se::XRSP_V4_SIZE];
    se::BuildXrspV4(ZoneSnap(), 77, kBuild, x, lim, out);
    CHECK(std::memcmp(out, "XRSP", 4) == 0);
    CHECK_EQ(out[4], 4);
    CHECK_EQ(Get32(&out[8]), 77u);
    CHECK_EQ(Get32(&out[16]), 16301404u);
    CHECK_EQ(out[80], 0x0f);                          // enabled, el trusted, inside, inhibit
    CHECK_EQ(out[81], 1);                             // cause zone
    CHECK_EQ(out[82] << 8 | out[83], 393);
    CHECK_EQ(out[84] << 8 | out[85], 35);
    CHECK_EQ((int32_t)Get32(&out[88]), 123400);
    CHECK_EQ((int32_t)Get32(&out[92]), 35000);
    CHECK_EQ(Get32(&out[96]), 1398u);
    CHECK(std::string((const char *)&out[100], 16) == "3f9c0a12b7d4e855");
    CHECK_EQ((int32_t)Get32(&out[116]), -300000);
    CHECK_EQ((int32_t)Get32(&out[120]), 300000);
    CHECK(se::XrspV4HashValid(out));
    out[90] ^= 1;
    CHECK(!se::XrspV4HashValid(out));                 // corruption is detectable
}

TEST(status_v4_manual_el_flag) {
    // Spec "Markers present" / "Markers absent": flag 0x10 only from a manual build.
    uint8_t out[se::XRSP_V4_SIZE];
    se::StatusExtras x{1, 0};
    se::BuildXrspV4(ZoneSnap(), 1, kBuild, x, se::StatusLimits(), out);
    CHECK_EQ(out[80] & 0x10, 0);
    x.elManual = true;
    se::BuildXrspV4(ZoneSnap(), 1, kBuild, x, se::StatusLimits(), out);
    CHECK_EQ(out[80], 0x1f);
    se::StatusSnapshot s = ZoneSnap();
    s.zoneEnabled = false;   // never set outside the zone block
    se::BuildXrspV4(s, 1, kBuild, x, se::StatusLimits(), out);
    CHECK_EQ(out[80], 0);
}

TEST(status_v4_single_axis_block_zero) {
    se::StatusSnapshot s = ZoneSnap();
    s.zoneEnabled = false;
    uint8_t out[se::XRSP_V4_SIZE];
    se::BuildXrspV4(s, 1, kBuild, se::StatusExtras{1, 0}, se::StatusLimits(), out);
    bool zero = true;
    for (int i = 80; i < 116; i++) zero &= out[i] == 0;
    CHECK(zero);
    CHECK(se::XrspV4HashValid(out));
}

TEST(status_v4_responder) {
    se::StatusResponder r(100);
    uint8_t req[se::XREQ_SIZE], out[se::XRSP_MAX_SIZE];
    se::BuildXreq(9, req, se::STATUS_PROTOCOL_VERSION_4);
    CHECK_EQ(r.Handle(req, sizeof req, ZoneSnap(), kBuild, {1, 0}, 0, out), se::XRSP_V4_SIZE);
    se::BuildXreq(9, req, se::STATUS_PROTOCOL_VERSION_3);    // older clients unchanged
    CHECK_EQ(r.Handle(req, sizeof req, ZoneSnap(), kBuild, {1, 0}, 0, out), se::XRSP_V3_SIZE);
    se::BuildXreq(9, req, 5);
    CHECK_EQ(r.Handle(req, sizeof req, ZoneSnap(), kBuild, {1, 0}, 0, out), 0u);
}

TEST(status_line_zone_fields) {
    char buf[320];
    se::FormatStatus(ZoneSnap(), 5000000, buf, sizeof buf);
    std::string l(buf);
    CHECK(l.find(" az=+123.4 el=+35.0 cell=393,35 inhibit=1 cause=zone map=3f9c0a12b7d4e855")
          != std::string::npos);
}

TEST(status_line_el_src_manual) {
    // add-manual-elevation-test-input: "Markers present" / "Markers absent".
    char buf[320];
    se::FormatStatus(ZoneSnap(), 5000000, buf, sizeof buf, true);
    std::string l(buf);
    CHECK(l.size() > 14 && l.compare(l.size() - 14, 14, " el_src=manual") == 0);
    se::FormatStatus(ZoneSnap(), 5000000, buf, sizeof buf, false);
    CHECK(std::string(buf).find("el_src=") == std::string::npos);
    se::StatusSnapshot s = ZoneSnap();
    s.zoneEnabled = false;
    se::FormatStatus(s, 5000000, buf, sizeof buf, true);
    CHECK(std::string(buf).find("el_src=") == std::string::npos);
}

TEST(test_el_log_lines) {
    char buf[200];
    const uint8_t ip[4] = {192, 168, 2, 44};
    se::FormatTestBuildLine(45000, 30, buf, sizeof buf);
    CHECK(std::string(buf) == "TEST BUILD: elevation is manual (start +45.000 deg, slew 30.000 deg/s)");
    se::FormatTestEl(12345678, se::TolResult::Applied, 30000, 30000, 1, ip, buf, sizeof buf);
    CHECK(std::string(buf) == "[   12.345678] TESTEL target=+30.000 gen=1 from 192.168.2.44");
    se::FormatTestEl(12345678, se::TolResult::OutOfBounds, 95000, 30000, 1, ip, buf, sizeof buf);
    CHECK(std::string(buf) == "[   12.345678] TESTEL request +95.000 from 192.168.2.44 "
                              "not applied: out-of-bounds (target +30.000)");
    se::FormatTestEl(1000000, se::TolResult::Applied, -2500, -2500, 7, ip, buf, sizeof buf);
    CHECK(std::string(buf).find("TESTEL target=-2.500 gen=7") != std::string::npos);
}

TEST(status_line_el_untrusted) {
    // Spec "Status with elevation untrusted".
    se::StatusSnapshot s = ZoneSnap();
    s.elTrusted = false;
    s.cellInside = false;
    s.zoneCause = (uint8_t)se::ZoneCause::Position;
    char buf[320];
    se::FormatStatus(s, 5000000, buf, sizeof buf);
    CHECK(std::string(buf).find(" el=untrusted cell=none inhibit=1 cause=position") != std::string::npos);
}

TEST(status_line_single_axis_unchanged) {
    se::StatusSnapshot s = ZoneSnap();
    s.zoneEnabled = false;
    char buf[320];
    se::FormatStatus(s, 5000000, buf, sizeof buf);
    CHECK(std::string(buf).find(" az=") == std::string::npos);
    CHECK(std::string(buf).find(" map=") == std::string::npos);
}

TEST(zone_boot_line) {
    uint8_t enter[1] = {0}, exit_[1] = {0};
    uint8_t sha[32] = {0x3f, 0x9c, 0x0a, 0x12, 0xb7, 0xd4, 0xe8, 0x55};
    se::ZoneMap m{-270000, 0, 1000, 540, 90, enter, exit_, sha};
    char buf[120];
    se::FormatZoneMapLine(&m, true, buf, sizeof buf);
    CHECK(std::string(buf) == "ZONE map 540x90 @1.0deg sha=3f9c0a12b7d4e855");
    se::FormatZoneMapLine(&m, false, buf, sizeof buf);
    CHECK(std::string(buf).find("HASH MISMATCH") != std::string::npos);
    se::FormatZoneMapLine(nullptr, false, buf, sizeof buf);
    CHECK(std::string(buf).find("missing") != std::string::npos);
}

TEST(status_v4_ext_source_flags) {
    // add-switchable-ext-source, spec "Flags follow the switch" / "Normal build":
    // 0x20 switchable, 0x40 simulator selected, in zone and single-axis builds.
    uint8_t out[se::XRSP_V4_SIZE];
    se::StatusExtras x{1, 0};
    se::BuildXrspV4(ZoneSnap(), 1, kBuild, x, se::StatusLimits(), out);
    CHECK_EQ(out[80] & 0x60, 0);                     // normal build: both clear
    x.extSim = true;                                 // sim without switchable: never reported
    se::BuildXrspV4(ZoneSnap(), 1, kBuild, x, se::StatusLimits(), out);
    CHECK_EQ(out[80] & 0x60, 0);
    x.extSwitchable = true;
    x.extSim = false;
    se::BuildXrspV4(ZoneSnap(), 1, kBuild, x, se::StatusLimits(), out);
    CHECK_EQ(out[80], 0x2f);                         // zone flags kept, real encoder
    x.extSim = true;
    se::BuildXrspV4(ZoneSnap(), 1, kBuild, x, se::StatusLimits(), out);
    CHECK_EQ(out[80], 0x6f);
    CHECK(se::XrspV4HashValid(out));
    se::StatusSnapshot s = ZoneSnap();
    s.zoneEnabled = false;                           // single-axis: only these two bits
    se::BuildXrspV4(s, 1, kBuild, x, se::StatusLimits(), out);
    CHECK_EQ(out[80], 0x60);
    bool zero = true;
    for (int i = 81; i < 116; i++) zero &= out[i] == 0;
    CHECK(zero);
}

static bool EndsWith(const std::string &l, const std::string &tail) {
    return l.size() >= tail.size() && l.compare(l.size() - tail.size(), tail.size(), tail) == 0;
}

TEST(status_line_ext_src) {
    // add-switchable-ext-source, spec "Flags follow the switch" / "Normal build".
    char buf[320];
    se::StatusSnapshot s = ZoneSnap();
    se::FormatStatus(s, 5000000, buf, sizeof buf, true, true);
    std::string l(buf);
    CHECK(EndsWith(l, " el_src=manual ext_src=real"));
    s.extSim = true;
    se::FormatStatus(s, 5000000, buf, sizeof buf, false, true);
    l = buf;
    CHECK(EndsWith(l, " ext_src=sim"));
    s.zoneEnabled = false;                            // single-axis builds too
    se::FormatStatus(s, 5000000, buf, sizeof buf, false, true);
    l = buf;
    CHECK(EndsWith(l, " ext_src=sim"));
    se::FormatStatus(s, 5000000, buf, sizeof buf, false, false);
    CHECK(std::string(buf).find("ext_src=") == std::string::npos);
    se::FormatStatus(s, 5000000, buf, sizeof buf);   // this (normal) build's defaults
    CHECK(std::string(buf).find("ext_src=") == std::string::npos);
}

TEST(ext_source_log_lines) {
    char buf[200];
    const uint8_t ip[4] = {192, 168, 2, 44};
    se::FormatExtSwitchBootLine(se::cfg::EXT_SOURCE_SIM, buf, sizeof buf);
    CHECK(std::string(buf) == "BENCH BUILD: external encoder switchable (boot source sim)");
    se::FormatExtSwitchBootLine(se::cfg::EXT_SOURCE_REAL, buf, sizeof buf);
    CHECK(std::string(buf) == "BENCH BUILD: external encoder switchable (boot source real)");
    se::FormatExtSource(12345678, se::TolResult::Applied, se::cfg::EXT_SOURCE_SIM, 1, ip, buf, sizeof buf);
    CHECK(std::string(buf) == "[   12.345678] EXTSRC source=sim gen=1 from 192.168.2.44");
    se::FormatExtSource(12345678, se::TolResult::Running, se::cfg::EXT_SOURCE_REAL, 0, ip, buf, sizeof buf);
    CHECK(std::string(buf) == "[   12.345678] EXTSRC refused: running source=real from 192.168.2.44");
    se::FormatExtSource(1000000, se::TolResult::OutOfBounds, se::cfg::EXT_SOURCE_SIM, 2, ip, buf, sizeof buf);
    CHECK(std::string(buf) == "[    1.000000] EXTSRC refused: out-of-bounds source=sim from 192.168.2.44");
}
