// core/zmtp_codec.cpp - see zmtp_codec.h for origin and attribution.
//
// This program is free software: you can redistribute it and/or modify it
// under the terms of the GNU General Public License as published by the Free
// Software Foundation, either version 3 of the License, or (at your option)
// any later version.
#include "core/zmtp_codec.h"

namespace se {

namespace {

const uint8_t kSignature[10] = {0xFF, 0, 0, 0, 0, 0, 0, 0, 1, 0x7F};

bool BytesEqual(const uint8_t *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a[i] != (uint8_t)b[i]) return false;
    }
    return true;
}

size_t StrLen(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

bool CaseEqual(const uint8_t *a, size_t alen, const char *b) {
    size_t blen = StrLen(b);
    if (alen != blen) return false;
    for (size_t i = 0; i < alen; i++) {
        uint8_t x = a[i], y = (uint8_t)b[i];
        if (x >= 'A' && x <= 'Z') x = (uint8_t)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (uint8_t)(y + 32);
        if (x != y) return false;
    }
    return true;
}

} // namespace

void ZmtpBuildGreeting(uint8_t out[ZMTP_GREETING_SIZE]) {
    for (size_t i = 0; i < ZMTP_GREETING_SIZE; i++) out[i] = 0;
    for (size_t i = 0; i < sizeof kSignature; i++) out[i] = kSignature[i];
    out[10] = 3;  // version-major
    out[11] = 0;  // version-minor
    out[12] = 'N'; out[13] = 'U'; out[14] = 'L'; out[15] = 'L';  // mechanism[20]
    out[32] = 0;  // as-server = 0 (client); 33..63 filler
}

ZmtpGreetingResult ZmtpCheckGreeting(const uint8_t in[ZMTP_GREETING_SIZE]) {
    if (in[0] != 0xFF || (in[9] & 0x01) != 0x01) return ZmtpGreetingResult::BadSignature;
    if (in[10] < 3) return ZmtpGreetingResult::OldVersion;
    if (!BytesEqual(&in[12], "NULL", 4)) return ZmtpGreetingResult::BadMechanism;
    for (size_t i = 16; i < 32; i++) {
        if (in[i] != 0) return ZmtpGreetingResult::BadMechanism;
    }
    return ZmtpGreetingResult::Ok;
}

size_t ZmtpEncodeFrame(uint8_t *out, size_t cap, const uint8_t *body, size_t len,
                       bool more, bool command) {
    uint8_t flags = (uint8_t)((more ? ZMTP_FLAG_MORE : 0) | (command ? ZMTP_FLAG_COMMAND : 0));
    size_t hdr = len > 255 ? 9 : 2;
    if (cap < hdr + len) return 0;
    size_t i = 0;
    if (len > 255) {
        out[i++] = (uint8_t)(flags | ZMTP_FLAG_LONG);
        uint64_t l = len;
        for (int k = 7; k >= 0; k--) out[i++] = (uint8_t)(l >> (8 * k));
    } else {
        out[i++] = flags;
        out[i++] = (uint8_t)len;
    }
    for (size_t k = 0; k < len; k++) out[i++] = body[k];
    return i;
}

size_t ZmtpBuildReady(uint8_t *out, size_t cap, const char *socketType) {
    static const char kName[] = "READY";
    static const char kProp[] = "Socket-Type";
    uint8_t body[64];
    size_t tl = StrLen(socketType);
    if (tl > 32) return 0;
    size_t i = 0;
    body[i++] = (uint8_t)(sizeof kName - 1);
    for (size_t k = 0; k < sizeof kName - 1; k++) body[i++] = (uint8_t)kName[k];
    body[i++] = (uint8_t)(sizeof kProp - 1);
    for (size_t k = 0; k < sizeof kProp - 1; k++) body[i++] = (uint8_t)kProp[k];
    body[i++] = (uint8_t)(tl >> 24);
    body[i++] = (uint8_t)(tl >> 16);
    body[i++] = (uint8_t)(tl >> 8);
    body[i++] = (uint8_t)tl;
    for (size_t k = 0; k < tl; k++) body[i++] = (uint8_t)socketType[k];
    return ZmtpEncodeFrame(out, cap, body, i, false, true);
}

size_t ZmtpBuildSubscribeAll(uint8_t *out, size_t cap) {
    static const uint8_t kSub = 0x01;
    return ZmtpEncodeFrame(out, cap, &kSub, 1, false, false);
}

bool ZmtpParseReady(const uint8_t *body, size_t len, char *typeOut, size_t typeCap) {
    if (typeCap > 0) typeOut[0] = '\0';
    if (len < 6 || body[0] != 5 || !BytesEqual(&body[1], "READY", 5)) return false;
    size_t i = 6;
    while (i < len) {
        size_t nl = body[i++];
        if (nl == 0 || len - i < nl) return false;
        const uint8_t *name = &body[i];
        i += nl;
        if (len - i < 4) return false;
        uint64_t vl = (uint64_t)body[i] << 24 | (uint64_t)body[i + 1] << 16 |
                      (uint64_t)body[i + 2] << 8 | body[i + 3];
        i += 4;
        if (len - i < vl) return false;
        if (CaseEqual(name, nl, "Socket-Type") && typeCap > 0) {
            size_t c = vl < typeCap - 1 ? (size_t)vl : typeCap - 1;
            for (size_t k = 0; k < c; k++) typeOut[k] = (char)body[i + k];
            typeOut[c] = '\0';
        }
        i += (size_t)vl;
    }
    return true;
}

// ------------------------------------------------------------ frame decoder

void ZmtpFrameDecoder::Reset() {
    m_phase = Phase::Flags;
    m_flags = 0;
    m_lenGot = 0;
    m_len = 0;
    m_got = 0;
    m_stored = 0;
}

ZmtpFrameDecoder::Event ZmtpFrameDecoder::Feed(const uint8_t *in, size_t n, size_t *consumed) {
    size_t i = 0;
    while (i < n) {
        uint8_t b = in[i++];
        switch (m_phase) {
        case Phase::Flags:
            if (b & ~(ZMTP_FLAG_MORE | ZMTP_FLAG_LONG | ZMTP_FLAG_COMMAND)) {
                *consumed = i;
                return Event::Error;  // reserved bits set
            }
            m_flags = b;
            m_lenGot = 0;
            m_got = 0;
            m_stored = 0;
            m_phase = (b & ZMTP_FLAG_LONG) ? Phase::LenLong : Phase::LenShort;
            break;
        case Phase::LenShort:
            m_len = b;
            m_phase = Phase::Body;
            break;
        case Phase::LenLong:
            m_lenBuf[m_lenGot++] = b;
            if (m_lenGot == 8) {
                m_len = 0;
                for (unsigned k = 0; k < 8; k++) m_len = (m_len << 8) | m_lenBuf[k];
                if (m_len > ZMTP_MAX_FRAME_LEN) {
                    *consumed = i;
                    return Event::Error;
                }
                m_phase = Phase::Body;
            }
            break;
        case Phase::Body:
            if (m_stored < ZMTP_BODY_CAP) m_body[m_stored++] = b;
            m_got++;
            break;
        }
        if (m_phase == Phase::Body && m_got == m_len) {
            m_phase = Phase::Flags;
            *consumed = i;
            return Event::Frame;
        }
    }
    *consumed = i;
    return Event::NeedMore;
}

// ------------------------------------------------------------ SUB session

void ZmtpSubSession::Reset() {
    m_state = State::Idle;
    m_error = "";
    m_greetingGot = 0;
    m_dec.Reset();
}

bool ZmtpSubSession::Fail(const char *why) {
    m_state = State::Failed;
    m_error = why;
    return false;
}

bool ZmtpSubSession::Start(Sink &sink) {
    Reset();
    uint8_t g[ZMTP_GREETING_SIZE];
    ZmtpBuildGreeting(g);
    m_state = State::AwaitGreeting;
    if (!sink.Send(g, sizeof g)) return Fail("send greeting");
    return true;
}

bool ZmtpSubSession::Feed(const uint8_t *in, size_t n, Sink &sink) {
    size_t i = 0;
    while (i < n) {
        if (m_state == State::Failed || m_state == State::Idle) return Fail("not started");

        if (m_state == State::AwaitGreeting) {
            while (i < n && m_greetingGot < ZMTP_GREETING_SIZE) m_greeting[m_greetingGot++] = in[i++];
            if (m_greetingGot < ZMTP_GREETING_SIZE) return true;
            switch (ZmtpCheckGreeting(m_greeting)) {
            case ZmtpGreetingResult::Ok: break;
            case ZmtpGreetingResult::BadSignature: return Fail("bad greeting signature");
            case ZmtpGreetingResult::OldVersion: return Fail("peer ZMTP version < 3");
            case ZmtpGreetingResult::BadMechanism: return Fail("peer mechanism not NULL");
            }
            uint8_t ready[64];
            size_t rl = ZmtpBuildReady(ready, sizeof ready, "SUB");
            if (rl == 0 || !sink.Send(ready, rl)) return Fail("send READY");
            m_state = State::AwaitReady;
            continue;
        }

        size_t used = 0;
        ZmtpFrameDecoder::Event ev = m_dec.Feed(in + i, n - i, &used);
        i += used;
        if (ev == ZmtpFrameDecoder::Event::Error) return Fail("bad frame header");
        if (ev == ZmtpFrameDecoder::Event::Frame && !HandleFrame(sink)) return false;
    }
    return m_state != State::Failed;
}

bool ZmtpSubSession::HandleFrame(Sink &sink) {
    const uint8_t *d = m_dec.Data();
    size_t stored = m_dec.StoredLength();

    if (m_state == State::AwaitReady) {
        char type[16];
        if (!m_dec.IsCommand() || m_dec.Length() != stored ||
            !ZmtpParseReady(d, stored, type, sizeof type)) {
            return Fail("expected READY");
        }
        if (type[0] != '\0' && !CaseEqual((const uint8_t *)type, StrLen(type), "PUB") &&
            !CaseEqual((const uint8_t *)type, StrLen(type), "XPUB")) {
            return Fail("peer is not PUB/XPUB");
        }
        uint8_t sub[8];
        size_t sl = ZmtpBuildSubscribeAll(sub, sizeof sub);
        if (sl == 0 || !sink.Send(sub, sl)) return Fail("send subscribe");
        m_state = State::Running;
        return true;
    }

    // Running
    if (m_dec.IsCommand()) {
        // ERROR command ends the session; anything else (e.g. PING) is ignored.
        if (stored >= 6 && d[0] == 5 && BytesEqual(&d[1], "ERROR", 5)) return Fail("peer ERROR");
        return true;
    }
    if (m_dec.HasMore()) return true;  // topic / leading frame, ignored
    sink.OnMessage(d, stored, m_dec.Length());
    return true;
}

} // namespace se
