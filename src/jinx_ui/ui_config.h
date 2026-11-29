// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

class QtConfig;

namespace JinxUi {

/// The one config object of the front end (qt-config.ini, the file the emulator reads), created on
/// first use. Never destroyed on purpose: its destructor writes the whole file again, and every
/// change is saved at once by the class that makes it.
QtConfig& Config();

} // namespace JinxUi
