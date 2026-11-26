// Host harness (task 2.5): core/zmtp_codec + core/ext_message over a POSIX TCP
// socket, connecting as a SUB to tools/ext_encoder_sim.py (real libzmq PUB).
//
// Usage: zmq_sub_probe HOST PORT N YAW PITCH
// Receives N messages from a simulator started with --seq --yaw YAW
// --pitch PITCH, and checks every body is accepted with exactly those values
// and an increasing "seq" member. Exit 0 on success.
#include "core/ext_message.h"
#include "core/json_lite.h"
#include "core/zmtp_codec.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

struct SockSink : se::ZmtpSubSession::Sink {
    int fd;
    int received = 0;
    int bad = 0;
    long lastSeq = -1;
    double expectYaw, expectPitch;

    bool Send(const uint8_t *d, size_t n) override {
        while (n > 0) {
            ssize_t r = ::send(fd, d, n, 0);
            if (r <= 0) return false;
            d += r;
            n -= (size_t)r;
        }
        return true;
    }

    void OnMessage(const uint8_t *body, size_t stored, uint64_t full) override {
        se::ExtSample s{0, 0};
        se::ExtReject r = full > stored ? se::ExtReject::Size : se::ParseExtMessage(body, stored, &s);
        se::JsonNumberField seq[1] = {{"seq", false, false, 0}};
        se::JsonParseFlat(reinterpret_cast<const char *>(body), stored, seq, 1);
        received++;
        bool ok = r == se::ExtReject::None && seq[0].isNumber &&
                  std::fabs(s.yaw - expectYaw) < 1e-12 && std::fabs(s.pitch - expectPitch) < 1e-12 &&
                  (long)seq[0].value > lastSeq;
        if (!ok) {
            bad++;
            std::printf("BAD message %d: %.*s (reject=%s)\n", received, (int)stored, body,
                        se::ExtRejectName(r));
        }
        lastSeq = (long)seq[0].value;
    }
};

} // namespace

int main(int argc, char **argv) {
    if (argc < 6) {
        std::fprintf(stderr, "usage: %s HOST PORT N YAW PITCH\n", argv[0]);
        return 2;
    }
    int want = std::atoi(argv[3]);
    SockSink sink;
    sink.expectYaw = std::atof(argv[4]);
    sink.expectPitch = std::atof(argv[5]);

    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)std::atoi(argv[2]));
    inet_pton(AF_INET, argv[1], &a.sin_addr);

    // Retry connect for up to 5 s while the simulator starts.
    for (int attempt = 0;; attempt++) {
        sink.fd = ::socket(AF_INET, SOCK_STREAM, 0);
        if (::connect(sink.fd, (sockaddr *)&a, sizeof a) == 0) break;
        ::close(sink.fd);
        if (attempt > 50) { std::printf("connect failed\n"); return 1; }
        usleep(100000);
    }
    timeval tv{5, 0};
    setsockopt(sink.fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    se::ZmtpSubSession session;
    if (!session.Start(sink)) { std::printf("start failed\n"); return 1; }
    uint8_t buf[97];  // odd size so frames straddle reads
    while (sink.received < want) {
        ssize_t n = ::recv(sink.fd, buf, sizeof buf, 0);
        if (n <= 0) { std::printf("recv ended after %d messages\n", sink.received); return 1; }
        if (!session.Feed(buf, (size_t)n, sink)) {
            std::printf("session failed: %s\n", session.Error());
            return 1;
        }
    }
    ::close(sink.fd);
    std::printf("probe: %d messages received, %d bad, ZMTP state running\n", sink.received, sink.bad);
    return sink.bad == 0 ? 0 : 1;
}
