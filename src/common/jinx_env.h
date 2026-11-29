// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdio>
#include <cstdlib>

// Header only and without the rest of common, so the Qt-free modules (steam_shortcuts) use it too.

namespace Common {

/// The environment variable `name` (JINX_...); when it is not set, `old_name`, its name before the
/// rename to JiNX (EDINX_...), with a one-line note on stderr. nullptr when neither is set.
inline const char* GetJinxEnv(const char* name, const char* old_name) {
    if (const char* value = std::getenv(name)) {
        return value;
    }
    const char* value = std::getenv(old_name);
    if (value != nullptr) {
        std::fprintf(stderr, "JiNX: %s is read as %s, its old name; set %s instead\n", old_name,
                     name, name);
    }
    return value;
}

} // namespace Common
