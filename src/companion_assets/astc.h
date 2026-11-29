// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// ASTC (2D, LDR) block decoding, a port of astc.py operation by operation, so the pixels are the
// Python builder's: the HDR endpoint modes, a float void extent and the reserved modes decode
// to the error color (magenta) as there.

#pragma once

#include "common/common_types.h"

namespace CompanionAssets::Astc {

/// Decodes one 16-byte block of bw x bh texels into out (bw * bh RGBA8 pixels, row by row).
void DecodeBlock(const u8* block, int bw, int bh, bool srgb, u8* out);

/// ise_bits(): the bits `count` values of a quant level take.
int IseBits(int count, int levels);

} // namespace CompanionAssets::Astc
