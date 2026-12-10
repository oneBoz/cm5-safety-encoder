// add-az-el-zone-inhibit: axis angles, cells and the zone inhibit (core/zone).
#include "test.h"
#include "core/zone.h"
#include <cstring>

namespace {

// A 10 x 5 map, 1 deg cells, az 0..10, el 0..5; enter: cell (4,2); exit: the
// 3 x 3 block around it.
struct SmallMap {
    uint8_t enter[7] = {};
    uint8_t exit[7] = {};
    uint8_t sha[32] = {};
    se::ZoneMap m{0, 0, 1000, 10, 5, enter, exit, sha};
    void Set(uint8_t *b, int c, int r) { int i = r * 10 + c; b[i >> 3] |= (uint8_t)(1u << (i & 7)); }
    SmallMap() {
        Set(enter, 4, 2);
        for (int r = 1; r <= 3; r++)
            for (int c = 3; c <= 5; c++) Set(exit, c, r);
    }
};

}  // namespace

TEST(zone_axis_beyond_one_turn) {
    // Spec "Azimuth beyond one turn": zero 16 300 000, ratio 1, +5120 counts.
    CHECK_EQ(se::AxisMdeg(16300000 + 5120, 16300000, 1), 450000);
    CHECK_EQ(se::AxisMdeg(16300000 + 1024, 16300000, 1), 90000);
}

TEST(zone_axis_negative_and_ratio) {
    CHECK_EQ(se::AxisMdeg(16300000 - 3072, 16300000, 1), -270000);
    CHECK_EQ(se::AxisMdeg(1000 - 1, 1000, 1), -87);            // -87.89 truncated toward 0
    CHECK_EQ(se::AxisMdeg(4096 * 4, 0, 4), 360000);            // 4 encoder turns = 1 axis turn
    CHECK_EQ(se::AxisMdeg(0, 16300000, 1), -1432617187);       // past the wrap: far outside
}

TEST(zone_cell_edges) {
    SmallMap s;
    se::ZoneCell z = se::CellOf(s.m, 3999, 2000);
    CHECK(z.inside); CHECK_EQ(z.c, 3); CHECK_EQ(z.r, 2);
    z = se::CellOf(s.m, 4000, 2000);                           // on a boundary: higher cell
    CHECK(z.inside); CHECK_EQ(z.c, 4); CHECK_EQ(z.r, 2);
    z = se::CellOf(s.m, 0, 0);
    CHECK(z.inside); CHECK_EQ(z.c, 0); CHECK_EQ(z.r, 0);
    z = se::CellOf(s.m, 9999, 4999);
    CHECK(z.inside); CHECK_EQ(z.c, 9); CHECK_EQ(z.r, 4);
}

TEST(zone_cell_outside) {
    SmallMap s;
    CHECK(!se::CellOf(s.m, -1, 2000).inside);
    CHECK(!se::CellOf(s.m, 10000, 2000).inside);               // max edge is outside
    CHECK(!se::CellOf(s.m, 5000, -1).inside);
    CHECK(!se::CellOf(s.m, 5000, 5000).inside);
    CHECK(!se::CellOf(s.m, INT32_MIN, INT32_MAX).inside);
}

TEST(zone_cell_bits) {
    SmallMap s;
    CHECK(se::CellBit(s.m, s.enter, se::CellOf(s.m, 4500, 2500)));
    CHECK(!se::CellBit(s.m, s.enter, se::CellOf(s.m, 3500, 2500)));
    CHECK(se::CellBit(s.m, s.exit, se::CellOf(s.m, 3500, 2500)));
    CHECK(se::CellBit(s.m, s.enter, se::CellOf(s.m, -1, 0)));  // outside reads inhibit
}
