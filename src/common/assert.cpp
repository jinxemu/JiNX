// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <atomic>
#include <cstdint>
#include <iterator>

#if defined(__linux__) && defined(__GLIBC__)
#include <dlfcn.h>
#include <execinfo.h>
#endif

#include "common/assert.h"
#include "common/common_funcs.h"
#include "common/logging.h"
#include "common/settings.h"

#ifdef _MSC_VER
extern "C" {
__declspec(dllimport) void __stdcall DebugBreak(void);
}
#endif

// Logs the caller frames of a failed assert as module+offset, which resolve against the unstripped
// binary. Only the first few failed asserts of a run log one, an assert in a hot path stays cheap.
YUZU_NO_INLINE static void LogAssertBacktrace() {
#if defined(__linux__) && defined(__GLIBC__)
    constexpr int max_logged_asserts = 16;
    static std::atomic<int> logged_asserts{0};
    if (logged_asserts.fetch_add(1, std::memory_order_relaxed) >= max_logged_asserts) {
        return;
    }
    void* frames[32];
    const int count = backtrace(frames, static_cast<int>(std::size(frames)));
    // Frame 0 is this function; then the assert handler, the assert lambda and its caller
    for (int i = 1; i < count; ++i) {
        Dl_info info{};
        if (dladdr(frames[i], &info) != 0 && info.dli_fname != nullptr) {
            LOG_CRITICAL(Debug, "  #{} {}+{:#x}", i - 1, info.dli_fname,
                         reinterpret_cast<uintptr_t>(frames[i]) -
                             reinterpret_cast<uintptr_t>(info.dli_fbase));
        } else {
            LOG_CRITICAL(Debug, "  #{} {}", i - 1, frames[i]);
        }
    }
#endif
}

void AssertFailSoftImpl() {
    LogAssertBacktrace();
    if (Settings::values.use_debug_asserts) {
        Common::Log::Stop();
#ifndef _MSC_VER
#   if defined(ARCHITECTURE_x86_64)
        __asm__ __volatile__("int $3");
#   elif defined(ARCHITECTURE_arm64)
        __asm__ __volatile__("brk #0");
#   else
        exit(1);
#   endif
#else // POSIX ^^^ _MSC_VER vvv
        DebugBreak();
#endif
    }
}
void AssertFatalImpl() {
    LogAssertBacktrace();
    Common::Log::Stop();
    std::abort();
}
