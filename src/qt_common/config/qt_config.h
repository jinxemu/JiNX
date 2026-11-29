// SPDX-FileCopyrightText: Copyright 2025 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <map>
#include <memory>
#include <optional>
#include <utility>

#include <QMetaType>

#include "frontend_common/config.h"

class QtConfig final : public Config {
public:
    explicit QtConfig(const std::string& config_name = "qt-config",
                      ConfigType config_type = ConfigType::GlobalConfig);
    ~QtConfig() override;

    void ReloadAllValues() override;
    void SaveAllValues() override;

    /// True if the global config file holds Player 1 or Handheld input that was set up: a value
    /// that differs from the built-in one. Keys that only repeat the built-in keyboard bindings do
    /// not count (every save writes them, also from front ends that never touch the controllers).
    static bool HasInputConfig(const std::string& config_name = "qt-config");

    /// Re-reads only the game and content folder lists from the file on disk, so edits made by
    /// another process in the meantime are kept.
    void ReloadPathValues();
    /// Writes only the [Paths] values back, leaving every other key as it was loaded.
    /// False when the file could not be written.
    bool SavePathValuesOnly();

    /// Re-reads the file and loads every shared setting from it. Writes nothing.
    void ReloadSettingValues();
    /// Writes only these settings. The file is read again first, so every other key keeps what
    /// another process (the emulator, the desktop front end) wrote in the meantime. False when the
    /// file could not be written.
    bool SaveSettingValues(const std::vector<Settings::BasicSetting*>& settings);
    /// Writes the [Data Storage] section (data folders and the settings in that category) from the
    /// loaded values, on top of a fresh read of the file. False when the file could not be written.
    bool SaveDataStorageOnly();
    /// Re-reads the [DisabledAddOns] section from the file on disk. Writes nothing.
    void ReloadDisabledAddOns();
    /// Sets the add-ons that are off for one game and writes only the [DisabledAddOns] section, on
    /// top of a fresh read of the file. The emulator reads that section from the global file only,
    /// also for a game with its own settings file. False when the file could not be written; the
    /// loaded list of that game is then put back as it was in the file.
    bool SaveDisabledAddOns(u64 title_id, const std::vector<std::string>& disabled);

    /// A game's own settings file (config/custom/<config_name>.ini), for a front end that edits it
    /// one key at a time. Unlike the PerGameConfig constructor, opening it reads nothing into the
    /// settings and writes nothing; the file is created by the first save.
    static std::unique_ptr<QtConfig> OpenGameFile(const std::string& config_name);
    /// True for a setting a game's own file may change: what the emulator reads from that file
    /// when a game starts (switchable, saved, and in a section it reads per game).
    static bool ReadsPerGame(const Settings::BasicSetting& setting);
    /// Reads the game's file again. Returns the settings it sets for this game (key -> value in
    /// the setting's own string form). Every setting is left on its global value. Writes nothing.
    std::map<std::string, std::string> ReadGameSettingValues();
    /// Writes only these settings of the game's file; the file is read again first. A value makes
    /// it the game's own one (use_global=false, default=false, value); no value puts the setting
    /// back on the global one (use_global=true, the value removed). Every setting is left on its
    /// global value. False when the file could not be written.
    bool SaveGameSettingValues(
        const std::vector<std::pair<Settings::BasicSetting*, std::optional<std::string>>>& values);

    void ReadQtControlPlayerValues(std::size_t player_index);
    void SaveQtControlPlayerValues(std::size_t player_index);

    /// Reads every player's input (connection, type, bindings, profile name) from the file on disk
    /// again. Writes nothing. In a game's file a player without a profile gets the global input.
    void ReloadControlPlayerValues();
    /// Writes only these players' input keys, on top of a fresh read of the file; their old keys
    /// are removed first. In a game's file a player without a profile name writes nothing (it uses
    /// the global input). False when the file could not be written.
    bool SaveControlPlayerValuesOnly(const std::vector<std::size_t>& player_indices);
    /// Removes these players' input keys, so their defaults (or, per game, the global input) apply
    /// again. A game's file that does not exist stays missing. False when it could not be written.
    bool RemoveControlPlayerValues(const std::vector<std::size_t>& player_indices);
    /// Every player's input profile name as the file holds it (per game: empty = global input).
    std::vector<std::string> ReadControlProfileNames();

protected:
    struct NoLoad {};
    QtConfig(const std::string& config_path, NoLoad);
    /// The ini section a setting is read from and written to (some categories share one).
    static std::string IniSection(const Settings::BasicSetting& setting);
    /// Reads the file if there is one; a missing file stays missing (an empty one is used).
    void LoadGameIni();
    /// LoadGameIni for a game's file, SetUpIni for the others.
    void LoadForPartialWrite();
    /// Deletes every [Controls] key of these players from the loaded file. True if any was there.
    bool EraseControlPlayerKeys(const std::vector<std::size_t>& player_indices);

    void ReadQtValues();
    void ReadQtPlayerValues(std::size_t player_index);
    void ReadQtControlValues();
    void ReadHidbusValues() override;
    void ReadDebugControlValues() override;
    void ReadPathValues() override;
    void ReadShortcutValues() override;
    void ReadUIValues() override;
    void ReadUIGamelistValues() override;
    void ReadUILayoutValues() override;
    void ReadMultiplayerValues() override;

    void SaveQtValues();
    void SaveQtPlayerValues(std::size_t player_index);
    void SaveQtControlValues();
    void SaveHidbusValues() override;
    void SaveDebugControlValues() override;
    void SavePathValues() override;
    void SaveShortcutValues() override;
    void SaveUIValues() override;
    void SaveUIGamelistValues() override;
    void SaveUILayoutValues() override;
    void SaveMultiplayerValues() override;

    std::vector<Settings::BasicSetting*>& FindRelevantList(Settings::Category category) override;

public:
    static const std::array<int, Settings::NativeButton::NumButtons> default_buttons;
    static const std::array<int, Settings::NativeMotion::NumMotions> default_motions;
    static const std::array<std::array<int, 4>, Settings::NativeAnalog::NumAnalogs> default_analogs;
    static const std::array<int, 2> default_stick_mod;
    static const std::array<int, 2> default_ringcon_analogs;
};
