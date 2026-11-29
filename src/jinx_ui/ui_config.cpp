// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "qt_common/config/qt_config.h"
#include "ui_config.h"

namespace JinxUi {

QtConfig& Config() {
    static QtConfig* config = [] {
        Common::FS::CreateEdenPaths();
        return new QtConfig();
    }();
    return *config;
}

} // namespace JinxUi
