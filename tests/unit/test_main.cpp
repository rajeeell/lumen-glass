// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0

#include "test.h"

#include <cstring>

#if defined(_DEBUG) && !defined(__SANITIZE_ADDRESS__)
#define LUMEN_CHECK_LEAKS 1
#include <crtdbg.h>

#include "win/crt_debug.h"
#endif

namespace lumen::test {

namespace {
int g_failures = 0;
} // namespace

std::vector<TestCase>& Registry() {
    static std::vector<TestCase> tests;
    return tests;
}

void ReportFailure(const char* file, int line, const char* expression) {
    ++g_failures;
    std::printf("  FAILED %s(%d): %s\n", file, line, expression);
}

} // namespace lumen::test

// Exit codes: 0 all passed, 1 a test failed, 2 the filter matched nothing,
// 3 (Debug builds) the C runtime found heap corruption or a failed assertion.
// Usage: lumen_unit_tests [name-filter]
int main(int argc, char** argv) {
    using namespace lumen::test;
#ifdef LUMEN_CHECK_LEAKS
    lumen::ExitOnCrtErrors(3);
#endif
    const char* filter = argc > 1 ? argv[1] : nullptr;
    int run = 0;
    int failedTests = 0;
    for (const auto& test : Registry()) {
        if (filter && !std::strstr(test.name, filter)) continue;
        ++run;
        const int before = g_failures;
#ifdef LUMEN_CHECK_LEAKS
        _CrtMemState start{};
        _CrtMemCheckpoint(&start);
#endif
        test.body();
#ifdef LUMEN_CHECK_LEAKS
        _CrtMemState end{};
        _CrtMemState diff{};
        _CrtMemCheckpoint(&end);
        if (_CrtMemDifference(&diff, &start, &end) && diff.lCounts[_NORMAL_BLOCK] > 0) {
            ReportFailure(__FILE__, __LINE__, "test leaked heap memory");
            std::printf("  leaked %zu bytes in %zu blocks\n", diff.lSizes[_NORMAL_BLOCK],
                        diff.lCounts[_NORMAL_BLOCK]);
        }
#endif
        const bool passed = g_failures == before;
        if (!passed) ++failedTests;
        std::printf("[%s] %s\n", passed ? " OK " : "FAIL", test.name);
    }
    std::printf("\n%d tests, %d failed\n", run, failedTests);
    if (run == 0) return 2; // a filter that matches nothing is a mistake, not a pass
    return failedTests == 0 ? 0 : 1;
}
