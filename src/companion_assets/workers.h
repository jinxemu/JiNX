// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <functional>
#include <stdexcept>

namespace CompanionAssets {

/// The build was stopped (game shutdown, a new request): not an error of the data.
class Cancelled : public std::runtime_error {
public:
    Cancelled() : std::runtime_error{"stopped"} {}
};

/// Runs fn(worker) on `count` threads at once and waits for all of them. The first exception
/// thrown by any of them stops the others at their next CheckCancel() (through `cancel`) and is
/// rethrown here. With low_priority the threads run niced (Linux), so a running game keeps the
/// CPU it needs.
void RunWorkers(int count, bool low_priority, const std::atomic<bool>& cancel,
                const std::function<void(int worker)>& fn);

/// Lowers the calling thread's CPU priority (nice 10 on Linux; QoS utility on macOS).
void LowerThreadPriority();

/// Runs fn(i) for i in [0, n) on the workers, each index once.
void ParallelFor(int count, bool low_priority, const std::atomic<bool>& cancel, int n,
                 const std::function<void(int index)>& fn);

} // namespace CompanionAssets
