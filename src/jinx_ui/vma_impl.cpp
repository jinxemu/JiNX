// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// video_core uses the Vulkan Memory Allocator but leaves its implementation to the executable
// (the Widgets front end does the same at the end of main_window.cpp). The core session of the
// firmware installer pulls video_core in, so this executable needs the implementation too.
#define VMA_IMPLEMENTATION 1
#include "video_core/vulkan_common/vma.h"
