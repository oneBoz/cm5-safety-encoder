#include "test.h"
#include <cstring>

namespace setest {
TestCase *&Registry() { static TestCase *head = nullptr; return head; }
int &Failures() { static int n = 0; return n; }
const char *&CurrentTest() { static const char *t = ""; return t; }
} // namespace setest

// Usage: test_all [substring-filter]
int main(int argc, char **argv) {
    const char *filter = argc > 1 ? argv[1] : nullptr;
    int run = 0;
    for (setest::TestCase *t = setest::Registry(); t; t = t->next) {
        if (filter && !std::strstr(t->name, filter)) continue;
        setest::CurrentTest() = t->name;
        int before = setest::Failures();
        t->fn();
        ++run;
        std::printf("%s %s\n", setest::Failures() == before ? "ok  " : "FAIL", t->name);
    }
    std::printf("%d tests, %d failed checks\n", run, setest::Failures());
    return setest::Failures() == 0 ? 0 : 1;
}
