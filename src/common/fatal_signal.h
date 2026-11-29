// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "common/common_types.h"

namespace Common {

/// Logs a fault nothing handled: signal, program counter, fault address, and the caller frames as
/// module+offset, which resolve against the unstripped binary. Only for a process about to die, as
/// it isn't async-signal-safe. Call it with the host's tpidr_el0.
void LogFatalSignal(int sig, u64 pc, u64 fault_addr);

} // namespace Common
