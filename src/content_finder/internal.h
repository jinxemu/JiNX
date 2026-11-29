// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "content_finder/content_finder.h"

// Helpers shared by the parts of the finder; not for use outside it.
namespace Jinx::ContentFinder {

std::string Lower(std::string_view s);
/// True when `path` is strictly inside `base` (both compared as written).
bool IsUnder(const fs::path& path, const fs::path& base);
bool IsDir(const fs::path& path);
bool IsFile(const fs::path& path);
/// The home folder (when known), then each drive's root: the order places are preferred in.
std::vector<fs::path> PlaceRoots(const Env& env, const std::vector<Drive>& drives);
/// The label of the drive holding `path`, else "internal storage".
std::string WhereOf(const fs::path& path, const std::vector<Drive>& drives);

} // namespace Jinx::ContentFinder
