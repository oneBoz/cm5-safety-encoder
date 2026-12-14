// core/status_codec.cpp
#include "core/status_codec.h"
#include "core/hmac_sha256.h"
#include "core/sha256.h"

namespace se {

namespace {

void Put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

void Put64(uint8_t *p, uint64_t v) {
    Put32(p, (uint32_t)(v >> 32));
    Put32(p + 4, (uint32_t)v);
}

uint32_t Get32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

uint64_t Get64(const uint8_t *p) { return (uint64_t)Get32(p) << 32 | Get32(p + 4); }

bool Magic(const uint8_t *p, const char *m) {
    return p[0] == m[0] && p[1] == m[1] && p[2] == m[2] && p[3] == m[3];
}

void PutMagic(uint8_t *p, const char *m) {
    p[0] = (uint8_t)m[0]; p[1] = (uint8_t)m[1]; p[2] = (uint8_t)m[2]; p[3] = (uint8_t)m[3];
}

bool HashValid(const uint8_t *msg, size_t n) {
    uint8_t d[32];
    Sha256::Hash(msg, n, d);
    return ConstantTimeEqual(d, msg + n, 32);
}

// Bytes 0..43, common to versions 1 and 2.
void BuildXrspBody(const StatusSnapshot &s, uint32_t requestId, const char buildId[8],
                   uint8_t version, uint8_t flags, uint8_t *out) {
    PutMagic(out, "XRSP");
    out[4] = version;
    out[5] = s.tripped ? 1 : 0;
    out[6] = s.tripped ? (uint8_t)s.reason : (uint8_t)TripReason::None;
    out[7] = flags;
    Put32(&out[8], requestId);
    Put32(&out[12], s.uptimeMs);
    Put32(&out[16], s.ssiPosition);
    Put32(&out[20], (uint32_t)RadToMicroRad(s.yaw));
    Put32(&out[24], (uint32_t)RadToMicroRad(s.pitch));
    Put32(&out[28], s.ssiInvalidFrames);
    Put32(&out[32], s.extRejected);
    for (unsigned i = 0; i < 8; i++) out[36 + i] = (uint8_t)buildId[i];
}

} // namespace

int32_t RadToMicroRad(double rad) {
    if (!__builtin_isfinite(rad)) return 0;
    double u = rad * 1e6;
    if (u >= 2147483647.0) return 2147483647;
    if (u <= -2147483648.0) return -2147483647 - 1;
    return (int32_t)(u >= 0 ? u + 0.5 : u - 0.5);
}

void BuildXreq(uint32_t requestId, uint8_t out[XREQ_SIZE], uint8_t version) {
    PutMagic(out, "XREQ");
    out[4] = version;
    out[5] = out[6] = out[7] = 0;
    Put32(&out[8], requestId);
}

XreqResult ParseXreq(const uint8_t *data, size_t len, uint32_t *requestId, uint8_t *version) {
    if (len != XREQ_SIZE) return XreqResult::BadLength;
    if (!Magic(data, "XREQ")) return XreqResult::BadMagic;
    if (data[4] != STATUS_PROTOCOL_VERSION && data[4] != STATUS_PROTOCOL_VERSION_2 &&
        data[4] != STATUS_PROTOCOL_VERSION_3 && data[4] != STATUS_PROTOCOL_VERSION_4) {
        return XreqResult::BadVersion;
    }
    // bytes 5..7 are reserved (sent as 0) and not checked
    *requestId = Get32(&data[8]);
    if (version) *version = data[4];
    return XreqResult::Ok;
}

void BuildXrsp(const StatusSnapshot &s, uint32_t requestId, const char buildId[8],
               uint8_t out[XRSP_SIZE]) {
    uint8_t flags = (uint8_t)((s.ssiTrusted ? 0x01 : 0) | (s.extValid ? 0x02 : 0));
    BuildXrspBody(s, requestId, buildId, STATUS_PROTOCOL_VERSION, flags, out);
    Sha256::Hash(out, XRSP_HASHED_BYTES, &out[XRSP_HASHED_BYTES]);
}

namespace {
// Bytes 0..63, common to versions 2 and 3.
void BuildV2Fields(const StatusSnapshot &s, uint32_t requestId, const char buildId[8],
                   const StatusExtras &x, uint8_t version, uint8_t *out) {
    uint8_t flags = (uint8_t)((s.ssiTrusted ? 0x01 : 0) | (s.extValid ? 0x02 : 0) |
                              (s.crossEvaluated ? 0x04 : 0));
    BuildXrspBody(s, requestId, buildId, version, flags, out);
    Put32(&out[44], s.activeTolUrad);
    Put32(&out[48], s.tolGeneration);
    Put32(&out[52], x.bootId);
    int32_t dist = s.crossEvaluated ? RadToMicroRad(s.crossDistance) : 0;
    Put32(&out[56], dist < 0 ? 0u : (uint32_t)dist);
    Put32(&out[60], x.setNotApplied);
}
} // namespace

void BuildXrspV2(const StatusSnapshot &s, uint32_t requestId, const char buildId[8],
                 const StatusExtras &x, uint8_t out[XRSP_V2_SIZE]) {
    BuildV2Fields(s, requestId, buildId, x, STATUS_PROTOCOL_VERSION_2, out);
    Sha256::Hash(out, XRSP_V2_HASHED_BYTES, &out[XRSP_V2_HASHED_BYTES]);
}

namespace {
void PutV3Limits(const StatusLimits &lim, uint8_t *out) {
    Put32(&out[64], lim.limitMin);
    Put32(&out[68], lim.limitMax);
    Put32(&out[72], lim.tolMinUrad);
    Put32(&out[76], lim.tolMaxUrad);
}
} // namespace

void BuildXrspV3(const StatusSnapshot &s, uint32_t requestId, const char buildId[8],
                 const StatusExtras &x, const StatusLimits &lim, uint8_t out[XRSP_V3_SIZE]) {
    BuildV2Fields(s, requestId, buildId, x, STATUS_PROTOCOL_VERSION_3, out);
    PutV3Limits(lim, out);
    Sha256::Hash(out, XRSP_V3_HASHED_BYTES, &out[XRSP_V3_HASHED_BYTES]);
}

void BuildXrspV4(const StatusSnapshot &s, uint32_t requestId, const char buildId[8],
                 const StatusExtras &x, const StatusLimits &lim, uint8_t out[XRSP_V4_SIZE]) {
    BuildV2Fields(s, requestId, buildId, x, STATUS_PROTOCOL_VERSION_4, out);
    PutV3Limits(lim, out);
    for (size_t i = 80; i < XRSP_V4_HASHED_BYTES; i++) out[i] = 0;
    if (s.zoneEnabled) {
        out[80] = (uint8_t)(0x01 | (s.elTrusted ? 0x02 : 0) | (s.cellInside ? 0x04 : 0) |
                            (s.inhibit ? 0x08 : 0) | (x.elManual ? 0x10 : 0));
        out[81] = s.zoneCause;
        out[82] = (uint8_t)(s.cellC >> 8); out[83] = (uint8_t)s.cellC;
        out[84] = (uint8_t)(s.cellR >> 8); out[85] = (uint8_t)s.cellR;
        Put32(&out[88], (uint32_t)s.azMdeg);
        Put32(&out[92], (uint32_t)s.elMdeg);
        Put32(&out[96], s.elPosition);
        for (unsigned i = 0; i < 16; i++) out[100 + i] = (uint8_t)s.mapSha16[i];
    }
    // External encoder source (add-switchable-ext-source): any build kind.
    out[80] |= (uint8_t)((x.extSwitchable ? 0x20 : 0) | (x.extSwitchable && x.extSim ? 0x40 : 0));
    Put32(&out[116], (uint32_t)lim.azLimitMinMdeg);
    Put32(&out[120], (uint32_t)lim.azLimitMaxMdeg);
    Sha256::Hash(out, XRSP_V4_HASHED_BYTES, &out[XRSP_V4_HASHED_BYTES]);
}

bool XrspHashValid(const uint8_t rsp[XRSP_SIZE]) { return HashValid(rsp, XRSP_HASHED_BYTES); }
bool XrspV2HashValid(const uint8_t rsp[XRSP_V2_SIZE]) { return HashValid(rsp, XRSP_V2_HASHED_BYTES); }
bool XrspV3HashValid(const uint8_t rsp[XRSP_V3_SIZE]) { return HashValid(rsp, XRSP_V3_HASHED_BYTES); }
bool XrspV4HashValid(const uint8_t rsp[XRSP_V4_SIZE]) { return HashValid(rsp, XRSP_V4_HASHED_BYTES); }

// ------------------------------------------------------------ rate window

RateWindow::RateWindow(uint32_t maxEvents, uint64_t windowUs)
    : m_max(maxEvents == 0 ? 1 : (maxEvents > MAX_EVENTS ? MAX_EVENTS : maxEvents)),
      m_windowUs(windowUs) {
    for (uint32_t i = 0; i < MAX_EVENTS; i++) m_times[i] = 0;
}

bool RateWindow::Allow(uint64_t nowUs) {
    if (m_count == m_max) {
        uint64_t oldest = m_times[m_head];  // ring is full: head is oldest
        if (nowUs - oldest < m_windowUs) return false;
    }
    m_times[m_head] = nowUs;
    m_head = (m_head + 1) % m_max;
    if (m_count < m_max) m_count++;
    return true;
}

StatusResponder::StatusResponder(uint32_t maxRepliesPerWindow, const StatusLimits &limits)
    : m_rate(maxRepliesPerWindow, WINDOW_US), m_limits(limits) {}

size_t StatusResponder::Handle(const uint8_t *req, size_t len, const StatusSnapshot &snap,
                               const char buildId[8], const StatusExtras &extras, uint64_t nowUs,
                               uint8_t out[XRSP_MAX_SIZE]) {
    uint32_t id;
    uint8_t version;
    if (ParseXreq(req, len, &id, &version) != XreqResult::Ok) {
        malformed++;
        return 0;
    }
    if (!m_rate.Allow(nowUs)) {
        rateLimited++;
        return 0;
    }
    answered++;
    if (version == STATUS_PROTOCOL_VERSION_4) {
        BuildXrspV4(snap, id, buildId, extras, m_limits, out);
        return XRSP_V4_SIZE;
    }
    if (version == STATUS_PROTOCOL_VERSION_3) {
        BuildXrspV3(snap, id, buildId, extras, m_limits, out);
        return XRSP_V3_SIZE;
    }
    if (version == STATUS_PROTOCOL_VERSION_2) {
        BuildXrspV2(snap, id, buildId, extras, out);
        return XRSP_V2_SIZE;
    }
    BuildXrsp(snap, id, buildId, out);
    return XRSP_SIZE;
}

// ------------------------------------------------------------ XSET / XSAK

XsetParse ParseXset(const uint8_t *data, size_t len, const uint8_t *key, size_t keyLen,
                    XsetRequest *out) {
    if (len != XSET_SIZE) return XsetParse::BadLength;
    if (!Magic(data, "XSET")) return XsetParse::BadMagic;
    if (data[4] != XSET_PROTOCOL_VERSION) return XsetParse::BadVersion;
    uint8_t tag[HMAC_SHA256_SIZE];
    HmacSha256(key, keyLen, data, XSET_SIGNED_BYTES, tag);
    if (!ConstantTimeEqual(tag, data + XSET_SIGNED_BYTES, HMAC_SHA256_SIZE)) return XsetParse::BadHmac;
    // bytes 6..7 are reserved (sent as 0), covered by the HMAC, not checked
    out->param = data[5];
    out->bootId = Get32(&data[8]);
    out->counter = Get64(&data[12]);
    out->valueUrad = Get32(&data[20]);
    return XsetParse::Ok;
}

void BuildXset(const XsetRequest &r, const uint8_t *key, size_t keyLen, uint8_t out[XSET_SIZE]) {
    PutMagic(out, "XSET");
    out[4] = XSET_PROTOCOL_VERSION;
    out[5] = r.param;
    out[6] = out[7] = 0;
    Put32(&out[8], r.bootId);
    Put64(&out[12], r.counter);
    Put32(&out[20], r.valueUrad);
    HmacSha256(key, keyLen, out, XSET_SIGNED_BYTES, &out[XSET_SIGNED_BYTES]);
}

void BuildXsak(const XsakReply &r, const uint8_t *key, size_t keyLen, uint8_t out[XSAK_SIZE]) {
    PutMagic(out, "XSAK");
    out[4] = XSET_PROTOCOL_VERSION;
    out[5] = (uint8_t)r.result;
    out[6] = out[7] = 0;
    Put32(&out[8], r.bootId);
    Put64(&out[12], r.counter);
    Put32(&out[20], r.activeUrad);
    Put32(&out[24], r.generation);
    HmacSha256(key, keyLen, out, XSAK_SIGNED_BYTES, &out[XSAK_SIGNED_BYTES]);
}

bool ParseXsak(const uint8_t *data, size_t len, const uint8_t *key, size_t keyLen, XsakReply *out) {
    if (len != XSAK_SIZE || !Magic(data, "XSAK") || data[4] != XSET_PROTOCOL_VERSION) return false;
    uint8_t tag[HMAC_SHA256_SIZE];
    HmacSha256(key, keyLen, data, XSAK_SIGNED_BYTES, tag);
    if (!ConstantTimeEqual(tag, data + XSAK_SIGNED_BYTES, HMAC_SHA256_SIZE)) return false;
    out->result = (TolResult)data[5];
    out->bootId = Get32(&data[8]);
    out->counter = Get64(&data[12]);
    out->activeUrad = Get32(&data[20]);
    out->generation = Get32(&data[24]);
    return true;
}

SetGuard::SetGuard(uint32_t bootId, const uint8_t *key, size_t keyLen, uint32_t maxPerWindow,
                   uint32_t minUrad, uint32_t maxUrad, bool testEl, int32_t elMinMdeg,
                   int32_t elMaxMdeg, bool extSwitch)
    : m_bootId(bootId), m_key(key), m_keyLen(keyLen), m_min(minUrad), m_max(maxUrad),
      m_testEl(testEl), m_elMin(elMinMdeg), m_elMax(elMaxMdeg), m_extSwitch(extSwitch),
      m_rate(maxPerWindow, WINDOW_US) {}

SetGuard::Decision SetGuard::Check(const uint8_t *data, size_t len, uint64_t nowUs) {
    Decision d{Action::Ignore, TolResult::Applied, XsetRequest{0, 0, 0, 0}};
    // The rate limit comes first, so a flood cannot cost more than 10 HMACs/s.
    if (!m_rate.Allow(nowUs)) {
        rateLimited++;
        return d;
    }
    XsetParse p = ParseXset(data, len, m_key, m_keyLen, &d.req);
    if (p == XsetParse::BadHmac) {
        authFailed++;
        return d;
    }
    if (p != XsetParse::Ok) {
        malformed++;
        return d;
    }
    d.action = Action::Reply;
    if (d.req.bootId != m_bootId) {
        d.result = TolResult::BadBootId;
    } else if (d.req.counter <= m_highest) {
        d.result = TolResult::Replay;
    } else {
        // Authenticated, current boot, fresh counter: the counter is consumed
        // whatever happens next, so this datagram can never be used again.
        m_highest = d.req.counter;
        if (d.req.param == XSET_PARAM_TEST_EL && m_testEl) {
            int32_t mdeg = (int32_t)d.req.valueUrad;   // two's complement
            if (mdeg >= m_elMin && mdeg <= m_elMax) {
                d.action = Action::ApplyLocal;
                return d;
            }
            d.result = TolResult::OutOfBounds;
        } else if (d.req.param == XSET_PARAM_EXT_SOURCE && m_extSwitch) {
            if (d.req.valueUrad <= 1) {
                d.action = Action::ForwardExtSource;
                forwarded++;
                return d;
            }
            d.result = TolResult::OutOfBounds;
        } else if (d.req.param != XSET_PARAM_CROSS_TOL) {
            d.result = TolResult::BadParameter;
        } else if (d.req.valueUrad < m_min || d.req.valueUrad > m_max) {
            d.result = TolResult::OutOfBounds;
        } else {
            d.action = Action::Forward;
            forwarded++;
            return d;
        }
    }
    rejected++;
    return d;
}

} // namespace se
