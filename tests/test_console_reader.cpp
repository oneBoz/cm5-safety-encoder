// refactor-kernel-structure task 3.1: firmware/console_reader.h, the serial
// command-line assembly the kernel uses for "ack".
#include "test.h"
#include "firmware/console_reader.h"
#include <cstring>
#include <string>
#include <vector>

namespace {

// Feeds every byte of s and returns the lines that came out, in order.
std::vector<std::string> FeedAll(se::ConsoleReader &r, const std::string &s) {
    std::vector<std::string> lines;
    for (char c : s) {
        const char *l = r.Feed(c);
        if (l) lines.push_back(l);
    }
    return lines;
}

} // namespace

TEST(console_reader_cr_and_lf_end_a_line) {
    se::ConsoleReader r;
    auto a = FeedAll(r, "ack\r");
    CHECK_EQ(a.size(), (size_t)1);
    CHECK(a.size() == 1 && a[0] == "ack");
    auto b = FeedAll(r, "ack\n");
    CHECK(b.size() == 1 && b[0] == "ack");
}

TEST(console_reader_crlf_gives_one_line) {
    se::ConsoleReader r;
    auto a = FeedAll(r, "ack\r\nfoo\r\n");
    CHECK_EQ(a.size(), (size_t)2);
    CHECK(a.size() == 2 && a[0] == "ack" && a[1] == "foo");
}

TEST(console_reader_empty_lines_ignored) {
    se::ConsoleReader r;
    CHECK(FeedAll(r, "\r\n\r\n\n\r").empty());
}

TEST(console_reader_drops_control_and_non_ascii) {
    se::ConsoleReader r;
    auto a = FeedAll(r, std::string("a\x01" "c\x7f" "k\x1b\xe9\xff", 9) + "\r");
    CHECK(a.size() == 1 && a[0] == "ack");
    // A line made only of dropped bytes is empty, so it is ignored.
    CHECK(FeedAll(r, "\x02\x7f\x80\n").empty());
}

TEST(console_reader_cuts_long_line_to_31) {
    se::ConsoleReader r;
    std::string in(40, 'x');
    for (int i = 0; i < 40; i++) in[i] = (char)('a' + i % 26);
    auto a = FeedAll(r, in + "\n");
    CHECK_EQ(a.size(), (size_t)1);
    CHECK(a.size() == 1 && a[0] == in.substr(0, 31));
    CHECK_EQ(se::ConsoleReader::MAX_LEN, (size_t)31);
    // The next line starts empty again.
    auto b = FeedAll(r, "ack\n");
    CHECK(b.size() == 1 && b[0] == "ack");
}

TEST(console_reader_line_split_across_reads) {
    // The kernel reads up to 16 bytes at a time; a line may span reads.
    se::ConsoleReader r;
    CHECK(FeedAll(r, "a").empty());
    CHECK(FeedAll(r, "c").empty());
    auto a = FeedAll(r, "k\r");
    CHECK(a.size() == 1 && a[0] == "ack");
    CHECK(std::strcmp(r.Feed('\n') ? "line" : "none", "none") == 0);
}
