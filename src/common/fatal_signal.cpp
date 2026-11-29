// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <csignal>
#include <cstdint>
#include <iterator>

#if defined(__linux__) && defined(__GLIBC__)
#include <dlfcn.h>
#include <execinfo.h>
#endif

#include "common/fatal_signal.h"
#include "common/logging.h"

namespace Common {

#if defined(__linux__) && defined(__GLIBC__)
static void LogAddress(const char* label, int index, const void* address) {
    Dl_info info{};
    if (dladdr(address, &info) != 0 && info.dli_fname != nullptr) {
        LOG_CRITICAL(Debug, "  {} #{} {}+{:#x}", label, index, info.dli_fname,
                     reinterpret_cast<uintptr_t>(address) -
                         reinterpret_cast<uintptr_t>(info.dli_fbase));
    } else {
        LOG_CRITICAL(Debug, "  {} #{} {}", label, index, address);
    }
}
#endif

void LogFatalSignal(int sig, u64 pc, u64 fault_addr) {
    LOG_CRITICAL(Debug, "Unhandled {} at pc={:#018x} fault_addr={:#018x}",
                 sig == SIGSEGV ? "SIGSEGV" : "SIGBUS", pc, fault_addr);
#if defined(__linux__) && defined(__GLIBC__)
    LogAddress("pc", 0, reinterpret_cast<const void*>(pc));
    void* frames[32];
    const int count = backtrace(frames, static_cast<int>(std::size(frames)));
    for (int i = 0; i < count; ++i) {
        LogAddress("frame", i, frames[i]);
    }
#endif
}

} // namespace Common
