// core/zone.cpp
#include "core/zone.h"
#include "core/sha256.h"

namespace se {

int32_t AxisMdeg(uint32_t raw, int64_t zeroRaw, int64_t ratio) {
    int64_t v = ((int64_t)raw - zeroRaw) * 360000 / (4096 * ratio);
    if (v > INT32_MAX) return INT32_MAX;
    if (v < INT32_MIN) return INT32_MIN;
    return (int32_t)v;
}

ZoneCell CellOf(const ZoneMap &m, int32_t azMdeg, int32_t elMdeg) {
    ZoneCell z{false, 0, 0};
    int64_t da = (int64_t)azMdeg - m.azMinMdeg;
    int64_t de = (int64_t)elMdeg - m.elMinMdeg;
    if (da < 0 || de < 0 || m.cellMdeg <= 0) return z;
    int64_t c = da / m.cellMdeg, r = de / m.cellMdeg;
    if (c >= m.cols || r >= m.rows) return z;
    z.inside = true;
    z.c = (uint16_t)c;
    z.r = (uint16_t)r;
    return z;
}

bool CellBit(const ZoneMap &m, const uint8_t *bits, const ZoneCell &cell) {
    if (!cell.inside || bits == nullptr) return true;
    uint32_t i = (uint32_t)cell.r * m.cols + cell.c;
    return (bits[i >> 3] >> (i & 7)) & 1u;
}

namespace {
void PutLe(uint8_t *p, uint32_t v, int n) {
    for (int i = 0; i < n; i++) p[i] = (uint8_t)(v >> (8 * i));
}
void Digest(const ZoneMap &m, uint8_t out[Sha256::DIGEST_SIZE]) {
    uint8_t head[16];
    PutLe(head, (uint32_t)m.azMinMdeg, 4);
    PutLe(head + 4, (uint32_t)m.elMinMdeg, 4);
    PutLe(head + 8, (uint32_t)m.cellMdeg, 4);
    PutLe(head + 12, m.cols, 2);
    PutLe(head + 14, m.rows, 2);
    size_t n = ((size_t)m.cols * m.rows + 7) / 8;
    Sha256 h;
    h.Update(head, sizeof head);
    if (m.enter) h.Update(m.enter, n);
    if (m.exit) h.Update(m.exit, n);
    h.Final(out);
}
}  // namespace

bool ZoneMapHashOk(const ZoneMap &m) {
    if (!m.enter || !m.exit || !m.sha256 || m.cols == 0 || m.rows == 0) return false;
    uint8_t d[Sha256::DIGEST_SIZE];
    Digest(m, d);
    uint8_t diff = 0;
    for (size_t i = 0; i < sizeof d; i++) diff |= (uint8_t)(d[i] ^ m.sha256[i]);
    return diff == 0;
}

void ZoneMapSha16(const ZoneMap &m, char out[17]) {
    static const char kHex[] = "0123456789abcdef";
    for (int i = 0; i < 8; i++) {
        uint8_t b = m.sha256 ? m.sha256[i] : 0;
        out[2 * i] = kHex[b >> 4];
        out[2 * i + 1] = kHex[b & 15];
    }
    out[16] = '\0';
}

const char *ZoneCauseName(ZoneCause c) {
    switch (c) {
    case ZoneCause::None: return "none";
    case ZoneCause::Zone: return "zone";
    case ZoneCause::Position: return "position";
    case ZoneCause::Outside: return "outside";
    case ZoneCause::Tripped: return "tripped";
    }
    return "?";
}

ZoneStep ZoneInhibit::Step(const ZoneMap *m, bool running, bool azTrusted, bool elTrusted,
                           int32_t azMdeg, int32_t elMdeg) {
    ZoneStep s{false, ZoneCause::Position, {false, 0, 0}, false, false};
    if (!azTrusted || !elTrusted) return s;              // zone state held
    if (m == nullptr) {
        s.cause = ZoneCause::Outside;
        return s;
    }
    s.cell = CellOf(*m, azMdeg, elMdeg);
    if (!s.cell.inside) {
        s.cause = ZoneCause::Outside;                    // zone state held
        return s;
    }
    if (!m_inZone && CellBit(*m, m->enter, s.cell)) {
        m_inZone = true;
        s.entered = true;
    } else if (m_inZone && !CellBit(*m, m->exit, s.cell)) {
        m_inZone = false;
        s.cleared = true;
    }
    if (!running) s.cause = ZoneCause::Tripped;
    else if (m_inZone) s.cause = ZoneCause::Zone;
    else s.cause = ZoneCause::None;
    s.pinHigh = s.cause == ZoneCause::None;
    return s;
}

}  // namespace se
