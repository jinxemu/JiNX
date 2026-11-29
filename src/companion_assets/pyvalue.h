// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Python's semantics on the builder's values: str.strip(), str.lower(), truth of a value, number
// equality and int(), so the parts that sort and filter names give the Python builder's output.

#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "companion_assets/formats.h"

namespace CompanionAssets {

/// str.strip(): removes the characters str.isspace() is true for from both ends (UTF-8).
std::string PyStrip(std::string_view s);
/// str.lower() (Unicode, as Python 3.14's tables; U+0130 becomes "i" + U+0307).
std::string PyLower(std::string_view s);

/// bool(value): null, false, 0, 0.0, "", [], {} and empty binaries are false.
bool PyTruthy(const Json& value);
/// The value as a whole number when Python's == would take it as one (bool, int, integral
/// float); nullopt otherwise.
std::optional<s64> PyWhole(const Json& value);
/// value == number in Python.
bool PyEqualsInt(const Json& value, s64 number);
/// int(value) of a number or bool; throws FormatError for anything else.
s64 PyInt(const Json& value, std::string_view what);

/// The values `for x in value or []` visits: an array's items, an object's keys, a string's
/// characters (as strings); nothing for a false value. Throws FormatError when Python could not
/// iterate it.
std::vector<Json> PyIterate(const Json& value, std::string_view what);

/// zlib.crc32(name.encode()).
u32 Crc32(std::string_view name);

} // namespace CompanionAssets
