// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// JSON text exactly as Python's json.dump writes it (key order, separators, indent, float repr,
// escapes), so files match the Python builder's byte for byte.

#pragma once

#include <filesystem>
#include <string>

#include "companion_assets/formats.h"

namespace CompanionAssets {

enum class JsonStyle {
    Compact, // separators=(",", ":")
    Indent1, // indent=1 (separators "," and ": ")
    Indent0, // indent=0: a newline before every item, no indentation (separators "," and ": ")
};

/// json.dumps(value, ...) with the given style; ensure_ascii as Python's flag.
std::string PyJsonDump(const Json& value, JsonStyle style, bool ensure_ascii);
/// Python's repr() of a float.
std::string PyFloatRepr(double value);
/// Python's round(value, digits) for 0 <= digits <= 6.
double PyRound(double value, int digits);

/// Writes PyJsonDump(value) atomically (<path>.tmp + rename).
bool WritePyJson(const std::filesystem::path& path, const Json& value, JsonStyle style,
                 bool ensure_ascii);

} // namespace CompanionAssets
