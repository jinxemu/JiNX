// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "video_core/surface.h"

namespace VideoCore::Surface {

/// Limits format views to formats the GPU can keep compressed (UBWC) together.
/// The groups follow Mesa's fd6_ubwc_compat_mode (freedreno_ubwc.h) and ubwc_possible (tu_image.cc).
enum class UbwcViewRule : u8 {
    None,          ///< Every format of the view class may be used
    Adreno7xxGen1, ///< Turnip on A710-A730: UNORM and integer variants compress apart, SNORM never
    Adreno7xxGen2, ///< Turnip on A735/A740: UNORM, SNORM and integer variants compress together
};

bool IsViewCompatible(PixelFormat format_a, PixelFormat format_b, bool broken_views,
                      bool native_bgr, UbwcViewRule ubwc_rule = UbwcViewRule::None);

bool IsCopyCompatible(PixelFormat format_a, PixelFormat format_b, bool native_bgr);

} // namespace VideoCore::Surface
