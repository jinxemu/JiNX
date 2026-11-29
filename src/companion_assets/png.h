// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <vector>

#include "common/common_types.h"
#include "companion_assets/image.h"

namespace CompanionAssets {

/// An 8-bit PNG: RGB when every pixel is opaque, else RGBA (like image.write_png). Rows get the
/// filter that suits them (the Python writes no filter), so the bytes differ but not the pixels.
std::vector<u8> EncodePng(const Image& img, int level);
/// Writes atomically: <path>.tmp, then a rename. Makes the folder when needed.
bool WritePng(const std::filesystem::path& path, const Image& img, int level);

/// (w, h) from a PNG header after checking its signature and the IHDR CRC.
std::optional<std::pair<int, int>> PngSize(std::span<const u8> header);
/// Reads an 8-bit non-interlaced PNG (grey, grey+alpha, RGB, RGBA) to RGBA, for tests and checks.
std::optional<Image> DecodePng(std::span<const u8> data);

/// Writes bytes atomically (<path>.tmp + rename), making the folder when needed.
bool WriteFileAtomic(const std::filesystem::path& path, std::span<const u8> data);

} // namespace CompanionAssets
