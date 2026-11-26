// Task 6.1 host part: two-thread stress test of firmware/shared.h.
// Usage: shared_stress [seconds]   (default 10)
//
// - Mailbox: a writer thread publishes records whose every field is derived
//   from one counter; reader threads check each copy is self-consistent
//   (no torn reads) and that versions never go backwards.
// - Event ring: a producer pushes a strictly increasing sequence into a
//   small ring; the consumer checks every popped event is intact, in order,
//   and that popped + dropped accounts for every push.
// - Tolerance exchange (add-runtime-cross-tolerance 3.1): a "core 0" thread
//   posts tolerance requests and waits for each result while a "core 1"
//   thread runs TolApplier in a loop; every posted seq must be applied
//   exactly once and its result must come back with the right value.
#include <vector>
#include "firmware/shared.h"
#include "firmware/tol_exchange.h"
#include "core/types.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace {

struct Record {
    uint64_t counter;
    se::StatusSnapshot snap;   // the real payload type, 100+ bytes
    uint64_t check;            // counter * golden ratio
};

Record Make(uint64_t c) {
    Record r{};
    r.counter = c;
    r.snap.cycle = (uint32_t)c;
    r.snap.uptimeMs = (uint32_t)(c * 3);
    r.snap.ssiPosition = (uint32_t)(c * 7);
    r.snap.yaw = (double)c;
    r.snap.pitch = -(double)c;
    r.snap.ssiInvalidFrames = (uint32_t)(c ^ 0x5555);
    r.snap.extRejected = (uint32_t)(c + 11);
    r.check = c * 0x9E3779B97F4A7C15ull;
    return r;
}

bool Consistent(const Record &r) {
    Record e = Make(r.counter);
    return r.snap.cycle == e.snap.cycle && r.snap.uptimeMs == e.snap.uptimeMs &&
           r.snap.ssiPosition == e.snap.ssiPosition && r.snap.yaw == e.snap.yaw &&
           r.snap.pitch == e.snap.pitch && r.snap.ssiInvalidFrames == e.snap.ssiInvalidFrames &&
           r.snap.extRejected == e.snap.extRejected && r.check == e.check;
}

struct Event {
    uint64_t seq;
    uint64_t payload[3];
};

} // namespace

int main(int argc, char **argv) {
    double seconds = argc > 1 ? std::atof(argv[1]) : 10.0;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    std::atomic<bool> stop{false};

    // ---------------- mailbox
    static se::SeqlockMailbox<Record> box;
    std::atomic<uint64_t> writes{0}, reads{0}, torn{0}, backwards{0}, failedReads{0};

    std::thread writer([&] {
        uint64_t c = 1;
        while (!stop.load(std::memory_order_relaxed)) {
            box.Write(Make(c++));
            writes.store(c, std::memory_order_relaxed);
        }
    });
    auto reader = [&] {
        uint64_t last = 0;
        Record r{};
        while (!stop.load(std::memory_order_relaxed)) {
            if (!box.Read(&r, 8)) { failedReads++; continue; }
            reads++;
            if (r.counter == 0) continue;  // initial zero state
            if (!Consistent(r)) torn++;
            if (r.counter < last) backwards++;
            last = r.counter;
        }
    };
    std::thread r1(reader), r2(reader);

    // ---------------- event ring
    static se::EventRing<Event, 64> ring;
    std::atomic<uint64_t> pushed{0};
    uint64_t popped = 0, ringBad = 0, ringOrder = 0;
    std::thread producer([&] {
        uint64_t s = 0;
        while (!stop.load(std::memory_order_relaxed)) {
            Event e{s, {s * 3, s * 5, ~s}};
            ring.Push(e);
            s++;
            pushed.store(s, std::memory_order_relaxed);
            if ((s & 1023) == 0) std::this_thread::yield();
        }
    });
    std::thread consumer([&] {
        uint64_t expectAtLeast = 0;
        Event e{};
        auto drain = [&] {
            while (ring.Pop(&e)) {
                popped++;
                if (e.payload[0] != e.seq * 3 || e.payload[1] != e.seq * 5 || e.payload[2] != ~e.seq) ringBad++;
                if (e.seq < expectAtLeast) ringOrder++;
                expectAtLeast = e.seq + 1;
            }
        };
        while (!stop.load(std::memory_order_relaxed)) drain();
        drain();
    });

    // ---------------- tolerance exchange
    static se::SeqlockMailbox<se::TolRequestBox> tolReq;
    static se::SeqlockMailbox<se::TolResultBox> tolRes;
    std::vector<uint32_t> appliedSeqs;      // written by the core-1 thread only
    std::vector<uint32_t> appliedValues;
    uint64_t tolPosted = 0, tolAnswered = 0, tolWrong = 0;
    std::atomic<bool> core0Done{false};
    std::thread core1([&] {
        se::TolApplier applier;
        uint32_t seqSeen = 0;
        uint32_t gen = 0;
        auto cycle = [&] {
            applier.Step(tolReq, tolRes, [&](uint32_t urad) {
                se::TolRequestBox cur;
                while (!tolReq.Read(&cur, 8)) {}
                seqSeen = cur.seq;
                appliedSeqs.push_back(seqSeen);
                appliedValues.push_back(urad);
                return se::TolChange{se::TolResult::Applied, 0, urad, ++gen};
            });
        };
        while (!core0Done.load(std::memory_order_acquire)) cycle();
        cycle();
    });
    std::thread core0([&] {
        se::TolRequester req;
        uint32_t value = 10000;
        while (!stop.load(std::memory_order_relaxed)) {
            value = 10000 + (value * 7919u) % 490001u;
            uint32_t seq = req.Post(tolReq, value);
            tolPosted++;
            se::TolChange c{};
            while (!se::TolRequester::Poll(tolRes, seq, &c)) {}
            tolAnswered++;
            if (c.activeUrad != value || c.result != se::TolResult::Applied) tolWrong++;
        }
        core0Done.store(true, std::memory_order_release);
    });

    while (std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    stop = true;
    writer.join(); r1.join(); r2.join(); producer.join(); consumer.join();
    core0.join(); core1.join();
    uint64_t tolDup = 0;
    for (size_t i = 0; i < appliedSeqs.size(); i++) {
        if (appliedSeqs[i] != (uint32_t)(i + 1)) tolDup++;   // each seq once, in order
    }
    // final drain after the producer stopped
    Event e{};
    while (ring.Pop(&e)) popped++;

    uint64_t accounted = popped + ring.Dropped();
    std::printf("mailbox: %llu writes, %llu reads, %llu torn, %llu backwards, %llu retries-exhausted\n",
                (unsigned long long)writes.load(), (unsigned long long)reads.load(),
                (unsigned long long)torn.load(), (unsigned long long)backwards.load(),
                (unsigned long long)failedReads.load());
    std::printf("ring:    %llu pushed, %llu popped, %llu dropped, %llu corrupt, %llu out of order\n",
                (unsigned long long)ring.Pushed(), (unsigned long long)popped,
                (unsigned long long)ring.Dropped(), (unsigned long long)ringBad,
                (unsigned long long)ringOrder);
    std::printf("tol:     %llu posted, %llu answered, %llu applied, %llu wrong results, %llu duplicate/missing\n",
                (unsigned long long)tolPosted, (unsigned long long)tolAnswered,
                (unsigned long long)appliedSeqs.size(), (unsigned long long)tolWrong,
                (unsigned long long)tolDup);
    bool tolOk = tolPosted > 1000 && tolAnswered == tolPosted && appliedSeqs.size() == tolPosted &&
                 tolWrong == 0 && tolDup == 0;
    bool ok = tolOk && torn == 0 && backwards == 0 && reads > 1000 && ringBad == 0 && ringOrder == 0 &&
              accounted == ring.Pushed() && popped > 1000;
    std::printf("%s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
