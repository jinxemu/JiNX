// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// The few Catch2 macros the steam_shortcuts tests use, for the standalone build with a plain
// compiler (tests/CMakeLists.txt next to this folder). JiNX's own build uses the real Catch2.

#include <cstdio>
#include <exception>
#include <functional>
#include <string>
#include <vector>

namespace MiniCatch {

struct TestCase {
    const char* name;
    std::function<void()> fn;
};

inline std::vector<TestCase>& Registry() {
    static std::vector<TestCase> tests;
    return tests;
}

struct Registrar {
    Registrar(const char* name, std::function<void()> fn) {
        Registry().push_back({name, std::move(fn)});
    }
};

struct RequireFailed : std::exception {};

inline int& Failures() {
    static int failures = 0;
    return failures;
}

inline int& Checks() {
    static int checks = 0;
    return checks;
}

inline bool Check(bool ok, const char* expr, const char* file, int line, bool fatal) {
    ++Checks();
    if (!ok) {
        ++Failures();
        std::fprintf(stderr, "%s:%d: FAILED: %s\n", file, line, expr);
        if (fatal) {
            throw RequireFailed{};
        }
    }
    return ok;
}

} // namespace MiniCatch

#define MINI_CATCH_CAT2(a, b) a##b
#define MINI_CATCH_CAT(a, b) MINI_CATCH_CAT2(a, b)
#define MINI_CATCH_TEST(fn, name)                                                                  \
    static void fn();                                                                              \
    static const MiniCatch::Registrar MINI_CATCH_CAT(fn, _reg){name, fn};                          \
    static void fn()
#define TEST_CASE(name, ...) MINI_CATCH_TEST(MINI_CATCH_CAT(mini_catch_test_, __LINE__), name)
#define REQUIRE(...) MiniCatch::Check(static_cast<bool>(__VA_ARGS__), #__VA_ARGS__, __FILE__, __LINE__, true)
#define CHECK(...) MiniCatch::Check(static_cast<bool>(__VA_ARGS__), #__VA_ARGS__, __FILE__, __LINE__, false)
#define REQUIRE_FALSE(...) MiniCatch::Check(!(__VA_ARGS__), "!(" #__VA_ARGS__ ")", __FILE__, __LINE__, true)
#define CHECK_FALSE(...) MiniCatch::Check(!(__VA_ARGS__), "!(" #__VA_ARGS__ ")", __FILE__, __LINE__, false)

#ifdef MINI_CATCH_MAIN
int main() {
    int failed_tests = 0;
    for (const auto& t : MiniCatch::Registry()) {
        const int before = MiniCatch::Failures();
        try {
            t.fn();
        } catch (const MiniCatch::RequireFailed&) {
        } catch (const std::exception& e) {
            ++MiniCatch::Failures();
            std::fprintf(stderr, "%s: exception: %s\n", t.name, e.what());
        }
        if (MiniCatch::Failures() != before) {
            ++failed_tests;
            std::fprintf(stderr, "  in test case: %s\n", t.name);
        }
    }
    std::printf("%zu test cases, %d failed; %d checks, %d failed\n", MiniCatch::Registry().size(),
                failed_tests, MiniCatch::Checks(), MiniCatch::Failures());
    return failed_tests == 0 ? 0 : 1;
}
#endif
