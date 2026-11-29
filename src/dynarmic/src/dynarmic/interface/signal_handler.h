// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

namespace Dynarmic {

/// Installs dynarmic's fault handler now, instead of when the first JIT is created.
///
/// A handler is first in the chain if it was installed last. Whoever needs to see faults before
/// dynarmic does, must call this before installing its own handler.
/// Only provided on POSIX hosts that use signals (not Windows, macOS or the generic backend).
void RegisterSignalHandler();

} // namespace Dynarmic
