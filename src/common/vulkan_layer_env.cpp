// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "common/vulkan_layer_env.h"

#include <string>
#include <string_view>

#ifdef __linux__
#include <cstdlib>
#include <vector>
#endif

#include "common/jinx_env.h"
#include "common/logging.h"

namespace Common {

namespace {

enum class Result {
    NotRun,
    Skipped, // Linux, but JINX_KEEP_VR_LAYER is set
    Removed,
    NotPresent,
};

Result result = Result::NotRun;
#ifdef __linux__
constexpr std::string_view LAYER_NAME = "VK_LAYER_VALVE_fdm_injection";

/// Removes every exact occurrence of LAYER_NAME from a list split by `sep`. Returns true if any
/// was removed; `list` is rewritten without it.
bool RemoveFromList(std::string& list, char sep) {
    std::vector<std::string> kept;
    bool found = false;
    size_t pos = 0;
    while (pos <= list.size()) {
        size_t end = list.find(sep, pos);
        if (end == std::string::npos) {
            end = list.size();
        }
        std::string item = list.substr(pos, end - pos);
        if (item == LAYER_NAME) {
            found = true;
        } else if (!item.empty()) {
            kept.push_back(std::move(item));
        }
        pos = end + 1;
    }
    if (found) {
        list.clear();
        for (const std::string& item : kept) {
            if (!list.empty()) {
                list += sep;
            }
            list += item;
        }
    }
    return found;
}

/// Strips the layer from env var `name`; unsets the variable if it ends up empty.
bool StripFromEnv(const char* name, char sep) {
    const char* value = std::getenv(name);
    if (value == nullptr) {
        return false;
    }
    std::string list{value};
    if (!RemoveFromList(list, sep)) {
        return false;
    }
    if (list.empty()) {
        unsetenv(name);
    } else {
        setenv(name, list.c_str(), 1);
    }
    return true;
}
#endif

} // namespace

void StripSteamVrLayer() {
#ifdef __linux__
    if (const char* keep = Common::GetJinxEnv("JINX_KEEP_VR_LAYER", "EDINX_KEEP_VR_LAYER"); keep != nullptr && keep[0] == '1') {
        result = Result::Skipped;
        return;
    }
    bool removed = StripFromEnv("VK_INSTANCE_LAYERS", ':');
    removed |= StripFromEnv("VK_LOADER_LAYERS_ENABLE", ',');

    // The loader ignores unknown names here, so this is safe when the layer is not installed. It
    // also covers the layer being loaded as an implicit layer.
    std::string disable;
    if (const char* value = std::getenv("VK_LOADER_LAYERS_DISABLE"); value != nullptr) {
        disable = value;
    }
    std::string probe = disable;
    if (!RemoveFromList(probe, ',')) {
        if (!disable.empty()) {
            disable += ',';
        }
        disable += LAYER_NAME;
        setenv("VK_LOADER_LAYERS_DISABLE", disable.c_str(), 1);
    }
    result = removed ? Result::Removed : Result::NotPresent;
#endif
}

void LogStripSteamVrLayer() {
    switch (result) {
    case Result::Removed:
        LOG_INFO(Common, "Removed VK_LAYER_VALVE_fdm_injection from the Vulkan layer environment");
        break;
    case Result::NotPresent:
        LOG_INFO(Common, "VK_LAYER_VALVE_fdm_injection not enabled; added to VK_LOADER_LAYERS_DISABLE");
        break;
    case Result::Skipped:
        LOG_INFO(Common, "JINX_KEEP_VR_LAYER=1: Vulkan layer environment left unchanged");
        break;
    case Result::NotRun:
        break;
    }
}

} // namespace Common
