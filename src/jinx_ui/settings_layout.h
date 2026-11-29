// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <vector>

#include <QtTypes>

namespace JinxUi {

/// One row of a settings screen. `key` is a setting's label in `Settings::values.linkage` (its
/// name in qt-config.ini), or "path:<name>" for a data folder, or "link:<screen>" for a button
/// that opens another screen. Everything about the setting itself (type, range, default, choices)
/// comes from the C++ settings; the text comes from the shared translation table the desktop
/// front end uses. `label` and `hint` are used instead only where that table has no text, or has
/// text that does not fit a touch screen. Both are translated through "JinxUiSettings".
struct LayoutRow {
    const char* key;
    const char* label = nullptr;
    const char* hint = nullptr;
};

struct LayoutSection {
    const char* header;
    std::vector<LayoutRow> rows;
    /// Shown under the header; for warnings.
    const char* note = nullptr;
};

struct LayoutScreen {
    /// "screen:<qml screen>" for a screen of its own that the root list opens directly
    const char* id;
    const char* title;
    const char* summary;
    std::vector<LayoutSection> sections;
};

/// The screens in the order of the root list.
const std::vector<LayoutScreen>& SettingsScreens();

/// Where the Eden Android app or the C++ range is wrong for a touch UI (spec 3.2). A key listed here
/// uses these numbers instead of the setting's own.
struct RangeOverride {
    const char* key;
    qint64 min;
    qint64 max;
    qint64 step;
};

/// Null when the setting keeps its own range.
const RangeOverride* FindRangeOverride(const char* key);

} // namespace JinxUi
