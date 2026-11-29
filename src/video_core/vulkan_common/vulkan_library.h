// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>

#include "common/dynamic_library.h"
#include "core/frontend/graphics_context.h"

namespace Vulkan {

std::shared_ptr<Common::DynamicLibrary> OpenLibrary(
    [[maybe_unused]] Core::Frontend::GraphicsContext* context = nullptr);

/// Keeps the Vulkan loader in `library` and every shared object loaded after it (ICD, layers and
/// their dependencies) mapped until the process exits. Drivers and layers register pthread key
/// destructors; if they are unloaded while a thread that used them is still alive, that thread
/// crashes when it exits. Does nothing outside desktop Linux.
void PinLoadedLibraries(const Common::DynamicLibrary& library);

} // namespace Vulkan
