// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>
#include <span>
#include <string_view>

#include "common/logging.h"
#include "common/settings.h"
#include "common/settings_game_defaults.h"

namespace Settings {
namespace {

struct GameSetting {
    std::string_view key;
    std::string_view value;
};

struct GameDefaults {
    u64 title_id;
    std::string_view name;
    std::span<const GameSetting> settings;
};

// Values tested on the Thor and the Retroid Pocket Nova. Enum values are
// the ini numbers: cpu_accuracy 2 = Unsafe, dma_accuracy 2 = Safe, anti_aliasing 2 = SMAA,
// gpu_accuracy 1 = High, use_docked_mode 0 = Handheld.

// Docked draws lines in the grass; reactive flushing costs ~7 fps (23 -> 30).
constexpr std::array botw{
    GameSetting{"use_docked_mode", "0"},
    GameSetting{"anti_aliasing", "2"},
    GameSetting{"use_reactive_flushing", "false"},
};

// Reactive flushing off and Unsafe CPU accuracy for speed; docked 1x misses 30 fps.
constexpr std::array totk{
    GameSetting{"use_docked_mode", "0"},
    GameSetting{"cpu_accuracy", "2"},
    GameSetting{"use_reactive_flushing", "false"},
};

// Low GPU accuracy flashes white; the rest stops the color bleed.
constexpr std::array rabbids{
    GameSetting{"gpu_accuracy", "1"},
    GameSetting{"dma_accuracy", "2"},
    GameSetting{"enable_buffer_history", "true"},
    GameSetting{"use_asynchronous_shaders", "false"},
};

constexpr std::array games{
    GameDefaults{0x01007EF00011E000, "The Legend of Zelda: Breath of the Wild", botw},
    GameDefaults{0x0100F2C0115B6000, "The Legend of Zelda: Tears of the Kingdom", totk},
    GameDefaults{0x010067300059A000, "Mario + Rabbids Kingdom Battle", rabbids},
};

const GameDefaults* FindGame(u64 title_id) {
    for (const auto& entry : games) {
        if (entry.title_id == title_id) {
            return &entry;
        }
    }
    return nullptr;
}

} // Anonymous namespace

int ApplyGameDefaults(u64 title_id) {
    const GameDefaults* game = FindGame(title_id);
    if (game == nullptr) {
        return 0;
    }

    int applied = 0;
    for (const auto& [key, value] : game->settings) {
        const auto it = values.linkage.by_key.find(std::string{key});
        if (it == values.linkage.by_key.end() || !it->second->Switchable()) {
            LOG_ERROR(Config, "Built-in setting {} for {:016X} is not a per-game setting", key,
                      title_id);
            continue;
        }
        BasicSetting* setting = it->second;
        if (!setting->UsingGlobal()) {
            LOG_INFO(Config, "{}: keeping the game's own {}={}", game->name, key,
                     setting->ToString());
            continue;
        }
        setting->SetGlobal(false);
        setting->LoadString(std::string{value});
        LOG_INFO(Config, "{}: built-in {}={}", game->name, key, setting->ToString());
        ++applied;
    }
    return applied;
}

std::optional<std::string_view> GameDefault(u64 title_id, std::string_view key) {
    if (const GameDefaults* game = FindGame(title_id)) {
        for (const auto& setting : game->settings) {
            if (setting.key == key) {
                return setting.value;
            }
        }
    }
    return std::nullopt;
}

std::vector<std::string_view> GameDefaultKeys(u64 title_id) {
    std::vector<std::string_view> keys;
    if (const GameDefaults* game = FindGame(title_id)) {
        for (const auto& setting : game->settings) {
            keys.push_back(setting.key);
        }
    }
    return keys;
}

std::vector<u64> GamesWithDefaults() {
    std::vector<u64> ids;
    for (const auto& entry : games) {
        ids.push_back(entry.title_id);
    }
    return ids;
}

} // namespace Settings
