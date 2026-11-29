// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <string>
#include <vector>

#if defined(__linux__) && !defined(__ANDROID__)
#include <dlfcn.h>
#include <link.h>
#endif

#include "common/dynamic_library.h"
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "video_core/vulkan_common/vulkan_library.h"

namespace Vulkan {

std::shared_ptr<Common::DynamicLibrary> OpenLibrary(
    [[maybe_unused]] Core::Frontend::GraphicsContext* context) {
    LOG_DEBUG(Render_Vulkan, "Looking for a Vulkan library");
#if defined(__ANDROID__) && defined(ARCHITECTURE_arm64)
    // Android manages its Vulkan driver from the frontend.
    return context->GetDriverLibrary();
#else
    auto library = std::make_shared<Common::DynamicLibrary>();
#ifdef __APPLE__
    const auto libvulkan_filename =
        Common::FS::GetBundleDirectory() / "Contents/Frameworks/libvulkan.1.dylib";
    const auto libmoltenvk_filename =
        Common::FS::GetBundleDirectory() / "Contents/Frameworks/libMoltenVK.dylib";
    const char* library_paths[] = {std::getenv("LIBVULKAN_PATH"), libvulkan_filename.c_str(),
                                   libmoltenvk_filename.c_str()};
    // Check if a path to a specific Vulkan library has been specified.
    for (const auto& library_path : library_paths) {
        if (library_path && library->Open(library_path)) {
            break;
        }
    }
#else
    std::string filename = Common::DynamicLibrary::GetVersionedFilename("vulkan", 1);
    LOG_DEBUG(Render_Vulkan, "Trying Vulkan library: {}", filename);
    if (!library->Open(filename.c_str())) {
        // Android devices may not have libvulkan.so.1, only libvulkan.so.
        filename = Common::DynamicLibrary::GetVersionedFilename("vulkan");
        LOG_DEBUG(Render_Vulkan, "Trying Vulkan library (second attempt): {}", filename);
        void(library->Open(filename.c_str()));
    }
#endif
    return library;
#endif
}

void PinLoadedLibraries([[maybe_unused]] const Common::DynamicLibrary& library) {
#if defined(__linux__) && !defined(__ANDROID__)
    void* const symbol = library.GetSymbolAddress("vkGetInstanceProcAddr");
    Dl_info info{};
    if (symbol == nullptr || dladdr(symbol, &info) == 0 || info.dli_fname == nullptr) {
        LOG_WARNING(Render_Vulkan, "Could not locate the Vulkan loader; libraries not pinned");
        return;
    }

    // dl_iterate_phdr walks objects in load order, so everything after the loader was loaded
    // by it or later.
    struct Walk {
        std::string loader;
        bool found = false;
        std::vector<std::string> names;
    } walk{info.dli_fname};
    dl_iterate_phdr(
        [](dl_phdr_info* object, size_t, void* data) -> int {
            auto& state = *static_cast<Walk*>(data);
            if (object->dlpi_name == nullptr || object->dlpi_name[0] == '\0') {
                return 0;
            }
            if (!state.found) {
                state.found = state.loader == object->dlpi_name;
            }
            if (state.found) {
                state.names.emplace_back(object->dlpi_name);
            }
            return 0;
        },
        &walk);

    std::string pinned;
    for (const auto& name : walk.names) {
        // RTLD_NOLOAD only promotes the already loaded object to RTLD_NODELETE. The reference
        // taken here is never dropped on purpose.
        if (dlopen(name.c_str(), RTLD_NOW | RTLD_NOLOAD | RTLD_NODELETE) == nullptr) {
            continue;
        }
        const auto slash = name.find_last_of('/');
        pinned += pinned.empty() ? "" : ", ";
        pinned += slash == std::string::npos ? name : name.substr(slash + 1);
    }
    LOG_INFO(Render_Vulkan, "Pinned until exit: {}", pinned.empty() ? "nothing" : pinned);
#endif
}

} // namespace Vulkan
