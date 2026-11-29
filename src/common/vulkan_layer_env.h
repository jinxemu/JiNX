// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

namespace Common {

/// Removes Valve's VR foveation layer (VK_LAYER_VALVE_fdm_injection) from the Vulkan loader
/// environment. Steam Game Mode injects it through VK_INSTANCE_LAYERS; it hangs some games (Super
/// Mario Odyssey) and is suspected of corrupting others. Linux only, no-op elsewhere. Must run
/// before any Vulkan instance is created. Set JINX_KEEP_VR_LAYER=1 to leave the environment alone.
void StripSteamVrLayer();

/// Logs what StripSteamVrLayer did. Call once the logging backend is running.
void LogStripSteamVrLayer();

} // namespace Common
