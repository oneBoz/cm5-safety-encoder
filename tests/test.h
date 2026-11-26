// Minimal host test harness: plain checks, no framework.
// Each test is a function registered with TEST(name); failures are counted
// and the binary exits non-zero if any check failed.
#ifndef SE_TEST_H
#define SE_TEST_H

#include <cstdio>
#include <cmath>

namespace setest {

struct TestCase {
    const char *name;
    void (*fn)();
    TestCase *next;
};

TestCase *&Registry();
int &Failures();
const char *&CurrentTest();

struct Registrar {
    TestCase tc;
    Registrar(const char *name, void (*fn)()) : tc{name, fn, nullptr} {
        TestCase **p = &Registry();
        while (*p) p = &(*p)->next;
        *p = &tc;
    }
};

} // namespace setest

#define TEST(name)                                                    \
    static void test_##name();                                        \
    static setest::Registrar reg_##name(#name, &test_##name);         \
    static void test_##name()

#define CHECK(cond)                                                   \
    do {                                                              \
        if (!(cond)) {                                                \
            std::printf("  FAIL %s:%d [%s] %s\n", __FILE__, __LINE__, \
                        setest::CurrentTest(), #cond);                \
            ++setest::Failures();                                     \
        }                                                             \
    } while (0)

#define CHECK_EQ(a, b)                                                       \
    do {                                                                     \
        auto va_ = (a);                                                      \
        auto vb_ = (b);                                                      \
        if (!(va_ == vb_)) {                                                 \
            std::printf("  FAIL %s:%d [%s] %s == %s (%lld vs %lld)\n",       \
                        __FILE__, __LINE__, setest::CurrentTest(), #a, #b,   \
                        (long long)va_, (long long)vb_);                     \
            ++setest::Failures();                                            \
        }                                                                    \
    } while (0)

#define CHECK_NEAR(a, b, eps)                                                \
    do {                                                                     \
        double va_ = (a), vb_ = (b);                                         \
        if (!(std::fabs(va_ - vb_) <= (eps))) {                              \
            std::printf("  FAIL %s:%d [%s] %s ~= %s (%.9g vs %.9g)\n",       \
                        __FILE__, __LINE__, setest::CurrentTest(), #a, #b,   \
                        va_, vb_);                                           \
            ++setest::Failures();                                            \
        }                                                                    \
    } while (0)

#endif
