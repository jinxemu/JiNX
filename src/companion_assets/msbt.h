// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <map>
#include <span>
#include <string>

#include "common/common_types.h"

namespace CompanionAssets::Msbt {

/// An MSBT message file as label -> plain text (UTF-8, control tags removed), as msbt.py.
std::map<std::string, std::string, std::less<>> Parse(std::span<const u8> data);

} // namespace CompanionAssets::Msbt
