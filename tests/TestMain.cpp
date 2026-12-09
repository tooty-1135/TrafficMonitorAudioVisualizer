#include "TestFramework.h"

#include "Common.h"

int main()
{
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token = 0;
    Gdiplus::GdiplusStartup(&token, &input, nullptr);

    int failed_cases = 0;
    for (const auto& test : avtest::Registry())
    {
        int before = avtest::FailureCount();
        test.fn();
        bool ok = avtest::FailureCount() == before;
        if (!ok)
            ++failed_cases;
        std::printf("[%s] %s\n", ok ? " OK " : "FAIL", test.name);
    }
    std::printf("\n%zu test cases, %d failed, %d failed checks\n", avtest::Registry().size(), failed_cases,
                avtest::FailureCount());

    Gdiplus::GdiplusShutdown(token);
    return failed_cases == 0 ? 0 : 1;
}
