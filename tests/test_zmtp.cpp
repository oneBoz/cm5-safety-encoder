// Task 2.3: ZMTP 3.0 codec - byte-exact against RFC 23 and chunk-split decoding.
#include "test.h"
#include "core/zmtp_codec.h"
#include <random>
#include <string>
#include <vector>

using Bytes = std::vector<uint8_t>;

namespace {

Bytes Str(const std::string &s) { return Bytes(s.begin(), s.end()); }

void Append(Bytes &a, const Bytes &b) { a.insert(a.end(), b.begin(), b.end()); }

Bytes Frame(const Bytes &body, bool more, bool cmd) {
    Bytes out(body.size() + 9);
    size_t n = se::ZmtpEncodeFrame(out.data(), out.size(), body.data(), body.size(), more, cmd);
    out.resize(n);
    return out;
}

// RFC 23 greeting as written out from the grammar:
//   signature = %xFF padding %x7F, padding = 8OCTET
//   version = %x03 %x00, mechanism = "NULL" + 16 x %x00
//   as-server = %x00, filler = 31 x %x00
Bytes RfcGreeting(uint8_t asServer) {
    Bytes g = {0xFF, 0, 0, 0, 0, 0, 0, 0, 0x01, 0x7F, 0x03, 0x00, 'N', 'U', 'L', 'L'};
    g.resize(32, 0);
    g.push_back(asServer);
    g.resize(64, 0);
    return g;
}

// READY command for a given Socket-Type, written out from RFC 23:
//   command-size(short) | %x05 "READY" | %x0B "Socket-Type" | 4-byte len | value
Bytes RfcReady(const std::string &type) {
    Bytes body = {0x05, 'R', 'E', 'A', 'D', 'Y', 0x0B};
    Append(body, Str("Socket-Type"));
    body.push_back(0); body.push_back(0); body.push_back(0); body.push_back((uint8_t)type.size());
    Append(body, Str(type));
    Bytes f = {0x04, (uint8_t)body.size()};
    Append(f, body);
    return f;
}

struct RecSink : se::ZmtpSubSession::Sink {
    Bytes sent;
    std::vector<std::string> msgs;
    std::vector<uint64_t> fullLens;
    bool failSend = false;
    bool Send(const uint8_t *d, size_t n) override {
        if (failSend) return false;
        sent.insert(sent.end(), d, d + n);
        return true;
    }
    void OnMessage(const uint8_t *b, size_t stored, uint64_t full) override {
        msgs.emplace_back(reinterpret_cast<const char *>(b), stored);
        fullLens.push_back(full);
    }
};

} // namespace

TEST(zmtp_greeting_byte_exact) {
    uint8_t g[64];
    se::ZmtpBuildGreeting(g);
    CHECK(Bytes(g, g + 64) == RfcGreeting(0));
    CHECK(se::ZmtpCheckGreeting(g) == se::ZmtpGreetingResult::Ok);
    Bytes srv = RfcGreeting(1);  // a PUB peer that says as-server = 1
    CHECK(se::ZmtpCheckGreeting(srv.data()) == se::ZmtpGreetingResult::Ok);
    Bytes v31 = RfcGreeting(0); v31[11] = 1;  // ZMTP 3.1 peer is fine
    CHECK(se::ZmtpCheckGreeting(v31.data()) == se::ZmtpGreetingResult::Ok);
}

TEST(zmtp_greeting_rejects) {
    Bytes g = RfcGreeting(0); g[0] = 0x00;
    CHECK(se::ZmtpCheckGreeting(g.data()) == se::ZmtpGreetingResult::BadSignature);
    g = RfcGreeting(0); g[9] = 0x00;
    CHECK(se::ZmtpCheckGreeting(g.data()) == se::ZmtpGreetingResult::BadSignature);
    g = RfcGreeting(0); g[10] = 2;
    CHECK(se::ZmtpCheckGreeting(g.data()) == se::ZmtpGreetingResult::OldVersion);
    g = RfcGreeting(0); g[12] = 'C'; g[13] = 'U'; g[14] = 'R'; g[15] = 'V'; g[16] = 'E';
    CHECK(se::ZmtpCheckGreeting(g.data()) == se::ZmtpGreetingResult::BadMechanism);
    g = RfcGreeting(0); g[12] = 'P'; g[13] = 'L'; g[14] = 'A'; g[15] = 'I'; g[16] = 'N';
    CHECK(se::ZmtpCheckGreeting(g.data()) == se::ZmtpGreetingResult::BadMechanism);
}

TEST(zmtp_ready_sub_byte_exact) {
    uint8_t buf[64];
    size_t n = se::ZmtpBuildReady(buf, sizeof buf, "SUB");
    Bytes expect = RfcReady("SUB");
    CHECK(Bytes(buf, buf + n) == expect);
    // Spelled out fully: 04 19 05 'READY' 0B 'Socket-Type' 00 00 00 03 'SUB'
    CHECK_EQ(n, 27u);
    CHECK_EQ(buf[0], 0x04);
    CHECK_EQ(buf[1], 25);
    CHECK_EQ(buf[2], 5);
    CHECK_EQ(buf[23], 3);
}

TEST(zmtp_subscribe_all_byte_exact) {
    uint8_t buf[8];
    size_t n = se::ZmtpBuildSubscribeAll(buf, sizeof buf);
    CHECK(Bytes(buf, buf + n) == (Bytes{0x00, 0x01, 0x01}));
}

TEST(zmtp_frame_encoding_short_long) {
    Bytes body(255, 0xAB);
    Bytes f = Frame(body, false, false);
    CHECK_EQ(f.size(), 257u);
    CHECK_EQ(f[0], 0x00);
    CHECK_EQ(f[1], 255);
    Bytes body2(256, 0xCD);
    Bytes f2 = Frame(body2, true, false);
    CHECK_EQ(f2.size(), 265u);
    CHECK_EQ(f2[0], 0x03);  // MORE | LONG
    CHECK(Bytes(f2.begin() + 1, f2.begin() + 9) == (Bytes{0, 0, 0, 0, 0, 0, 1, 0}));
    CHECK_EQ(se::ZmtpEncodeFrame(f2.data(), 10, body2.data(), body2.size(), false, false), 0u);
    Bytes cmd = Frame(Bytes{1, 2}, false, true);
    CHECK(cmd == (Bytes{0x04, 0x02, 1, 2}));
}

TEST(zmtp_parse_ready) {
    Bytes r = RfcReady("PUB");
    char type[16];
    CHECK(se::ZmtpParseReady(r.data() + 2, r.size() - 2, type, sizeof type));
    CHECK(std::string(type) == "PUB");
    CHECK(!se::ZmtpParseReady(r.data() + 2, r.size() - 3, type, sizeof type));  // truncated value
    Bytes bad = r; bad[3] = 'X';
    CHECK(!se::ZmtpParseReady(bad.data() + 2, bad.size() - 2, type, sizeof type));
}

// Decoder: a stream of frames decoded identically for every chunking.
TEST(zmtp_decoder_any_chunk_boundaries) {
    Bytes stream;
    Append(stream, Frame(Str("topic"), true, false));
    Append(stream, Frame(Str("{\"pitch\":0.1,\"yaw\":0.2}"), false, false));
    Append(stream, Frame(Bytes(300, 'x'), false, false));          // long frame
    Append(stream, Frame(Bytes{}, false, false));                  // empty frame
    Append(stream, Frame(Bytes{0x04, 'P', 'I', 'N', 'G'}, false, true));
    Append(stream, Frame(Bytes(1000, 'y'), false, false));         // > body cap

    // Reference decode in one piece.
    auto decodeAll = [&](const std::vector<size_t> &cuts) {
        se::ZmtpFrameDecoder d;
        std::vector<std::pair<uint8_t, std::string>> out;
        size_t pos = 0;
        for (size_t ci = 0; ci <= cuts.size(); ci++) {
            size_t end = ci < cuts.size() ? cuts[ci] : stream.size();
            while (pos < end) {
                size_t used = 0;
                auto ev = d.Feed(stream.data() + pos, end - pos, &used);
                pos += used;
                CHECK(ev != se::ZmtpFrameDecoder::Event::Error);
                if (ev == se::ZmtpFrameDecoder::Event::Frame) {
                    out.emplace_back(d.Flags(), std::string((const char *)d.Data(), d.StoredLength()) +
                                                    "#" + std::to_string(d.Length()));
                }
            }
        }
        return out;
    };
    auto ref = decodeAll({});
    CHECK_EQ(ref.size(), 6u);
    CHECK(ref[2].second.size() == 300 + 4);
    CHECK(ref[5].second.size() == se::ZMTP_BODY_CAP + 5);  // truncated store, "#1000"

    // Every single split point, and every byte separately.
    for (size_t cut = 1; cut < stream.size(); cut++) CHECK(decodeAll({cut}) == ref);
    std::vector<size_t> each;
    for (size_t k = 1; k < stream.size(); k++) each.push_back(k);
    CHECK(decodeAll(each) == ref);
    // Random multi-cuts.
    std::mt19937 rng(7);
    for (int t = 0; t < 500; t++) {
        std::vector<size_t> cuts;
        size_t p = 0;
        while (true) {
            p += 1 + rng() % 40;
            if (p >= stream.size()) break;
            cuts.push_back(p);
        }
        CHECK(decodeAll(cuts) == ref);
    }
}

TEST(zmtp_decoder_errors) {
    se::ZmtpFrameDecoder d;
    size_t used;
    uint8_t reserved[] = {0x08, 0x00};
    CHECK(d.Feed(reserved, 2, &used) == se::ZmtpFrameDecoder::Event::Error);
    d.Reset();
    uint8_t huge[] = {0x02, 0, 0, 0, 0, 0, 0x02, 0, 1};  // 128 KiB + 1
    CHECK(d.Feed(huge, sizeof huge, &used) == se::ZmtpFrameDecoder::Event::Error);
}

// Full session against a scripted PUB peer, delivered in random chunk sizes.
TEST(zmtp_session_end_to_end_chunked) {
    Bytes peer;
    Append(peer, RfcGreeting(1));
    Append(peer, RfcReady("PUB"));
    // message 1: single frame
    Append(peer, Frame(Str("{\"pitch\": 0.125, \"yaw\": -1.5708}"), false, false));
    // message 2: topic + body
    Append(peer, Frame(Str("enc"), true, false));
    Append(peer, Frame(Str("{\"pitch\":0,\"yaw\":1}"), false, false));
    // a PING command in between is ignored
    Append(peer, Frame(Bytes{0x04, 'P', 'I', 'N', 'G', 0, 0}, false, true));
    // message 3: oversized body (reported with full length)
    Append(peer, Frame(Bytes(300, 'z'), false, false));

    std::mt19937 rng(99);
    for (int trial = 0; trial < 300; trial++) {
        RecSink sink;
        se::ZmtpSubSession s;
        CHECK(s.Start(sink));
        CHECK(sink.sent == RfcGreeting(0));
        size_t pos = 0;
        while (pos < peer.size()) {
            size_t n = trial == 0 ? 1 : 1 + rng() % 70;
            if (n > peer.size() - pos) n = peer.size() - pos;
            CHECK(s.Feed(peer.data() + pos, n, sink));
            pos += n;
        }
        CHECK(s.GetState() == se::ZmtpSubSession::State::Running);
        Bytes expectSent = RfcGreeting(0);
        Append(expectSent, RfcReady("SUB"));
        Append(expectSent, Bytes{0x00, 0x01, 0x01});
        CHECK(sink.sent == expectSent);
        CHECK_EQ(sink.msgs.size(), 3u);
        if (sink.msgs.size() == 3) {
            CHECK(sink.msgs[0] == "{\"pitch\": 0.125, \"yaw\": -1.5708}");
            CHECK(sink.msgs[1] == "{\"pitch\":0,\"yaw\":1}");
            CHECK_EQ(sink.fullLens[2], 300u);
        }
    }
}

TEST(zmtp_session_failures) {
    {   // peer is not a ZMTP peer
        RecSink sink; se::ZmtpSubSession s; s.Start(sink);
        Bytes junk(64, 'H');
        CHECK(!s.Feed(junk.data(), junk.size(), sink));
        CHECK(s.GetState() == se::ZmtpSubSession::State::Failed);
    }
    {   // peer sends a message frame instead of READY
        RecSink sink; se::ZmtpSubSession s; s.Start(sink);
        Bytes p = RfcGreeting(1);
        Append(p, Frame(Str("hi"), false, false));
        CHECK(!s.Feed(p.data(), p.size(), sink));
    }
    {   // peer is a ROUTER, not a PUB
        RecSink sink; se::ZmtpSubSession s; s.Start(sink);
        Bytes p = RfcGreeting(1);
        Append(p, RfcReady("ROUTER"));
        CHECK(!s.Feed(p.data(), p.size(), sink));
        CHECK(std::string(s.Error()) == "peer is not PUB/XPUB");
    }
    {   // send failure
        RecSink sink; se::ZmtpSubSession s;
        sink.failSend = true;
        CHECK(!s.Start(sink));
    }
    {   // ERROR command while running
        RecSink sink; se::ZmtpSubSession s; s.Start(sink);
        Bytes p = RfcGreeting(1);
        Append(p, RfcReady("XPUB"));
        Bytes err = {0x05, 'E', 'R', 'R', 'O', 'R', 0x00};
        Append(p, Frame(err, false, true));
        CHECK(!s.Feed(p.data(), p.size(), sink));
    }
}
