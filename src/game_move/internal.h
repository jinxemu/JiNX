// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

// Helpers shared by the parts of the mover; not for use outside it.
namespace Jinx::GameMove {

std::string Lower(std::string_view s);
/// The path with links resolved as far as it exists, for comparing places.
std::filesystem::path Key(const std::filesystem::path& path);
/// `path` is strictly inside `base` (links resolved).
bool Inside(const std::filesystem::path& path, const std::filesystem::path& base);
bool SameOrInside(const std::filesystem::path& path, const std::filesystem::path& base);
/// A file's size, or the size of every file in a folder; links count as nothing.
uint64_t SizeOf(const std::filesystem::path& path);
/// Something (also a dangling link) is at `path`.
bool Exists(const std::filesystem::path& path);

} // namespace Jinx::GameMove
