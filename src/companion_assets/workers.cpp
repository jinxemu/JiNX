// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <exception>
#include <mutex>
#include <thread>
#include <vector>

#if defined(__linux__)
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#elif defined(__APPLE__)
#include <pthread.h>
#include <sys/qos.h>
#endif

#include "companion_assets/workers.h"

namespace CompanionAssets {

void LowerThreadPriority() {
#if defined(__linux__)
    // On Linux the nice value is per thread
    setpriority(PRIO_PROCESS, static_cast<id_t>(syscall(SYS_gettid)), 10);
#elif defined(__APPLE__)
    pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
#endif
}

void RunWorkers(int count, bool low_priority, const std::atomic<bool>& cancel,
                const std::function<void(int worker)>& fn) {
    count = std::max(1, count);
    std::mutex error_mutex;
    std::exception_ptr error;
    // A failing worker makes the others stop through this flag as well as the caller's.
    std::atomic<bool> failed{false};
    const auto body = [&](int worker) {
        if (low_priority) {
            LowerThreadPriority();
        }
        try {
            if (!failed && !cancel) {
                fn(worker);
            }
        } catch (...) {
            std::scoped_lock lk{error_mutex};
            if (!error) {
                error = std::current_exception();
            }
            failed = true;
        }
    };
    std::vector<std::thread> threads;
    threads.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        threads.emplace_back(body, i);
    }
    for (auto& t : threads) {
        t.join();
    }
    if (error) {
        std::rethrow_exception(error);
    }
    if (cancel) {
        throw Cancelled{};
    }
}

void ParallelFor(int count, bool low_priority, const std::atomic<bool>& cancel, int n,
                 const std::function<void(int index)>& fn) {
    std::atomic<int> next{0};
    std::atomic<bool> abort{false};
    RunWorkers(std::min(count, std::max(1, n)), low_priority, cancel, [&](int) {
        for (int i; !abort && (i = next.fetch_add(1)) < n;) {
            if (cancel) {
                throw Cancelled{};
            }
            try {
                fn(i);
            } catch (...) {
                abort = true;
                throw;
            }
        }
    });
}

} // namespace CompanionAssets
