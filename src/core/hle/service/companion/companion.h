// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

namespace Core {
class System;
}

namespace Service::Companion {

/// "edx:cmp": a game-neutral channel between a game hook module and local companion apps
/// (docs/ports/companion-service.md). JiNX only; it does not exist on a real Switch.
void LoopProcess(Core::System& system);

} // namespace Service::Companion
