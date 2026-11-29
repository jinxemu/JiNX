// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Fonts (fonts.py). The game keeps its OpenType fonts lightly obfuscated (.bfotf / .bfttf: an
// 8-byte header, then the font XORed with a 32-bit key); decoding gives a plain OTF/TTF. The
// Latin UI text is a bitmap font, converted to TrueType in bffnt.h.

#pragma once

#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <vector>

#include "common/common_types.h"
#include "companion_assets/formats.h"
#include "companion_assets/game_files.h"

namespace CompanionAssets::Fonts {

inline constexpr const char* GlyphFont = "Font/ZeldaGlyphs-v2-Deco.sbfotf";

/// Plain font bytes from a .bfotf/.bfttf (already Yaz0-decompressed). Throws FormatError
/// "unknown font obfuscation".
std::vector<u8> DecodeObfuscated(std::span<const u8> data);

/// fonts.build: writes <theme_dir>/fonts/ and returns theme.json's "fonts". The body font's
/// failure is logged (as the Python does); a failure of the glyph font throws.
Json Build(GameFiles& files, const std::filesystem::path& theme_dir,
           const std::function<void(const std::string&)>& log,
           const std::function<void(int, const std::function<void(int)>&)>& parallel,
           std::vector<std::string>& written);

/// The plain files Build reads that exist.
std::vector<std::string> InputFiles(GameFiles& files);

} // namespace CompanionAssets::Fonts
