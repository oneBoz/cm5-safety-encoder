// core/zmtp_codec.h - pure, buffer-based ZMTP 3.0 codec for a SUB peer.
//
// Derived from circle/sample/50-ethercatzmq/zmtp.{h,cpp} (Circle, GPLv3,
// R. Stange and contributors): the greeting layout, READY command encoding
// and short/long frame format are taken from that DEALER client. Changes
// (design D7): restructured into socket-free functions plus a streaming
// decoder so it can be unit-tested on the host; Socket-Type is SUB; after
// READY the subscribe-all message (one frame, body 0x01) is sent; incoming
// multipart messages are reduced to their last frame (the body).
//
// Reference: ZMTP 3.0, https://rfc.zeromq.org/spec/23/ (NULL mechanism).
#ifndef SE_ZMTP_CODEC_H
#define SE_ZMTP_CODEC_H

#include <stddef.h>
#include <stdint.h>

namespace se {

constexpr size_t  ZMTP_GREETING_SIZE  = 64;
constexpr uint8_t ZMTP_FLAG_MORE      = 0x01;
constexpr uint8_t ZMTP_FLAG_LONG      = 0x02;
constexpr uint8_t ZMTP_FLAG_COMMAND   = 0x04;
constexpr uint64_t ZMTP_MAX_FRAME_LEN = 64 * 1024;  // larger = protocol error
constexpr size_t  ZMTP_BODY_CAP       = 512;        // bytes kept per frame

// 64-byte ZMTP 3.0 greeting, NULL mechanism, as-server = 0.
void ZmtpBuildGreeting(uint8_t out[ZMTP_GREETING_SIZE]);

enum class ZmtpGreetingResult { Ok, BadSignature, OldVersion, BadMechanism };
ZmtpGreetingResult ZmtpCheckGreeting(const uint8_t in[ZMTP_GREETING_SIZE]);

// Encodes one frame. Returns the encoded size, or 0 if cap is too small.
size_t ZmtpEncodeFrame(uint8_t *out, size_t cap, const uint8_t *body, size_t len,
                       bool more, bool command);

// READY command frame with a single Socket-Type property.
size_t ZmtpBuildReady(uint8_t *out, size_t cap, const char *socketType);

// ZMTP 3.0 subscription message for all topics: one frame, body = 0x01.
size_t ZmtpBuildSubscribeAll(uint8_t *out, size_t cap);

// Streaming frame decoder. Accepts bytes in arbitrary chunks.
class ZmtpFrameDecoder {
public:
    enum class Event { NeedMore, Frame, Error };

    ZmtpFrameDecoder() { Reset(); }
    void Reset();

    // Consumes bytes from in[0..n) until a frame completes or input runs out.
    // *consumed is set to the number of bytes used.
    Event Feed(const uint8_t *in, size_t n, size_t *consumed);

    // Valid after Event::Frame:
    uint8_t Flags() const { return m_flags; }
    bool IsCommand() const { return m_flags & ZMTP_FLAG_COMMAND; }
    bool HasMore() const { return m_flags & ZMTP_FLAG_MORE; }
    uint64_t Length() const { return m_len; }              // declared length
    size_t StoredLength() const { return m_stored; }       // min(len, cap)
    const uint8_t *Data() const { return m_body; }

private:
    enum class Phase { Flags, LenShort, LenLong, Body };
    Phase    m_phase;
    uint8_t  m_flags;
    uint8_t  m_lenBuf[8];
    unsigned m_lenGot;
    uint64_t m_len;
    uint64_t m_got;
    size_t   m_stored;
    uint8_t  m_body[ZMTP_BODY_CAP];
};

// Client-side SUB session state machine. Socket-agnostic: the caller passes
// received bytes in and sends whatever the sink is asked to send.
class ZmtpSubSession {
public:
    class Sink {
    public:
        // Bytes that must be written to the TCP connection, in order.
        virtual bool Send(const uint8_t *data, size_t len) = 0;
        // A complete message's last frame. 'stored' bytes are available;
        // 'fullLen' is the frame's declared length (may exceed 'stored').
        virtual void OnMessage(const uint8_t *body, size_t stored, uint64_t fullLen) = 0;
    protected:
        ~Sink() = default;
    };

    enum class State { Idle, AwaitGreeting, AwaitReady, Running, Failed };

    ZmtpSubSession() { Reset(); }
    void Reset();

    // Begins a session on a fresh connection: sends our greeting.
    bool Start(Sink &sink);

    // Processes received bytes. Returns false once the session has failed
    // (protocol error or send failure); the caller should then disconnect.
    bool Feed(const uint8_t *in, size_t n, Sink &sink);

    State GetState() const { return m_state; }
    const char *Error() const { return m_error; }

private:
    bool Fail(const char *why);
    bool HandleFrame(Sink &sink);

    State      m_state;
    const char *m_error;
    uint8_t    m_greeting[ZMTP_GREETING_SIZE];
    size_t     m_greetingGot;
    ZmtpFrameDecoder m_dec;
};

// Parses a READY command body; returns false if malformed. If a Socket-Type
// property is present, it is copied (NUL-terminated, truncated) to typeOut.
bool ZmtpParseReady(const uint8_t *body, size_t len, char *typeOut, size_t typeCap);

} // namespace se

#endif
