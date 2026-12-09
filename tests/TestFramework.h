// 極簡單元測試框架（不引入外部相依）
#pragma once

#include <cstdio>
#include <functional>
#include <vector>

namespace avtest
{
struct TestCase
{
    const char* name;
    std::function<void()> fn;
};

inline std::vector<TestCase>& Registry()
{
    static std::vector<TestCase> tests;
    return tests;
}

inline int& FailureCount()
{
    static int failures = 0;
    return failures;
}

struct Registrar
{
    Registrar(const char* name, std::function<void()> fn) { Registry().push_back({ name, std::move(fn) }); }
};

inline void ReportFailure(const char* file, int line, const char* expr)
{
    ++FailureCount();
    std::fprintf(stderr, "  FAIL %s:%d: %s\n", file, line, expr);
}
} // namespace avtest

#define AV_TEST_CONCAT2(a, b) a##b
#define AV_TEST_CONCAT(a, b) AV_TEST_CONCAT2(a, b)

#define TEST_CASE(name)                                                                                                \
    static void AV_TEST_CONCAT(test_fn_, __LINE__)();                                                                  \
    static avtest::Registrar AV_TEST_CONCAT(test_reg_, __LINE__)(name, &AV_TEST_CONCAT(test_fn_, __LINE__));           \
    static void AV_TEST_CONCAT(test_fn_, __LINE__)()

#define CHECK(expr)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(expr))                                                                                                   \
            avtest::ReportFailure(__FILE__, __LINE__, #expr);                                                          \
    } while (0)
