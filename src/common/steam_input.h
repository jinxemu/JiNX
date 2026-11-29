// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>

namespace Common::Steam {

/// Steam's Nintendo button layout setting for the controller behind Steam's virtual pad. The layout
/// swaps the virtual pad's A/B and X/Y, and only Steam's preferences for that controller show it.
/// Empty when not running under Steam Input or the setting can't be read.
[[nodiscard]] std::optional<bool> NintendoButtonLayout();

/// True when Steam's virtual pad is a Steam Deck controller, whose HID reports carry motion.
[[nodiscard]] bool VirtualPadIsDeckController();

} // namespace Common::Steam
