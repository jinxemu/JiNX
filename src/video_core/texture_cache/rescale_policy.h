// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "common/common_types.h"
#include "common/settings.h"
#include "video_core/texture_cache/image_info.h"

namespace VideoCommon {

/// Only render targets larger than half the guest screen in both directions are rescaled.
/// Smaller targets (half-resolution effect chains, shadow and top-down maps) stay native:
/// passes that read scaled images into native targets, or the reverse, produce wrong results
/// (e.g. whole-scene tint flips in Zelda: Tears of the Kingdom at any scale above 1x).
[[nodiscard]] inline bool IsBelowRescaleSize(const ImageInfo& info) {
    const bool docked = Settings::IsDockedMode();
    const u32 screen_width = docked ? 1920 : 1280;
    const u32 screen_height = docked ? 1080 : 720;
    return info.size.width <= screen_width / 2 || info.size.height <= screen_height / 2;
}

} // namespace VideoCommon
