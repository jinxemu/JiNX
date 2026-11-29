// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "input_common/main.h"
#include "qt_config.h"
#include "uisettings.h"

const std::array<int, Settings::NativeButton::NumButtons> QtConfig::default_buttons = {
    Qt::Key_C,    Qt::Key_X, Qt::Key_V,    Qt::Key_Z,  Qt::Key_F,
    Qt::Key_G,    Qt::Key_Q, Qt::Key_E,    Qt::Key_R,  Qt::Key_T,
    Qt::Key_M,    Qt::Key_N, Qt::Key_Left, Qt::Key_Up, Qt::Key_Right,
    Qt::Key_Down, Qt::Key_Q, Qt::Key_E,    0,          0,
    Qt::Key_Q,    Qt::Key_E,
};

const std::array<int, Settings::NativeMotion::NumMotions> QtConfig::default_motions = {
    Qt::Key_7,
    Qt::Key_8,
};

const std::array<std::array<int, 4>, Settings::NativeAnalog::NumAnalogs> QtConfig::default_analogs{{
    {
        Qt::Key_W,
        Qt::Key_S,
        Qt::Key_A,
        Qt::Key_D,
    },
    {
        Qt::Key_I,
        Qt::Key_K,
        Qt::Key_J,
        Qt::Key_L,
    },
}};

const std::array<int, 2> QtConfig::default_stick_mod = {
    Qt::Key_Shift,
    0,
};

const std::array<int, 2> QtConfig::default_ringcon_analogs{{
    Qt::Key_A,
    Qt::Key_D,
}};

namespace {

/// A serialized ParamPackage with its quotes dropped and its entries sorted, so two packages with
/// the same entries compare equal whatever order they were written in.
std::string NormalizedParam(std::string value) {
    std::erase(value, '"');
    std::vector<std::string> entries;
    std::string entry;
    std::istringstream stream{value};
    while (std::getline(stream, entry, ',')) {
        entries.push_back(entry);
    }
    std::sort(entries.begin(), entries.end());
    std::string out;
    for (const std::string& part : entries) {
        out.append(part).append(",");
    }
    return out;
}

} // namespace

bool QtConfig::HasInputConfig(const std::string& config_name) {
    // The bindings' built-in values. Their \default flag cannot be used: WriteStringSetting
    // compares the value with the default appended to itself, so a binding always gets
    // \default=false, even the built-in keyboard one every first save writes.
    std::map<std::string, std::string> bindings;
    for (int i = 0; i < Settings::NativeButton::NumButtons; ++i) {
        bindings.emplace(Settings::NativeButton::mapping[i],
                         NormalizedParam(InputCommon::GenerateKeyboardParam(default_buttons[i])));
    }
    for (int i = 0; i < Settings::NativeAnalog::NumAnalogs; ++i) {
        bindings.emplace(Settings::NativeAnalog::mapping[i],
                         NormalizedParam(InputCommon::GenerateAnalogParamFromKeys(
                             default_analogs[i][0], default_analogs[i][1], default_analogs[i][2],
                             default_analogs[i][3], default_stick_mod[i], 0.5f)));
    }
    for (int i = 0; i < Settings::NativeMotion::NumMotions; ++i) {
        bindings.emplace(Settings::NativeMotion::mapping[i],
                         NormalizedParam(InputCommon::GenerateKeyboardParam(default_motions[i])));
    }

    const auto config_file = fmt::format("{}.ini", config_name);
    std::ifstream file{Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / config_file};
    for (std::string line; std::getline(file, line);) {
        // Player 1 and the Handheld slot, as ApplyDefaultController and the controller screens
        // store them
        if (!line.starts_with("player_0_") && !line.starts_with("player_8_")) {
            continue;
        }
        const auto equals = line.find('=');
        if (equals == std::string::npos) {
            continue;
        }
        const std::string key = line.substr(9, equals - 9);
        const std::string value = line.substr(equals + 1);
        if (const auto flag = key.find('\\'); flag != std::string::npos) {
            // The other keys' \default flag is right: false marks a value that is not built in
            if (key.substr(flag) == "\\default" && value == "false" &&
                !bindings.contains(key.substr(0, flag))) {
                return true;
            }
            continue;
        }
        if (const auto binding = bindings.find(key);
            binding != bindings.end() && NormalizedParam(value) != binding->second) {
            return true;
        }
    }
    return false;
}

QtConfig::QtConfig(const std::string& config_name, const ConfigType config_type)
    : Config(config_type) {

    Initialize(config_name);
    if (config_type != ConfigType::InputProfile) {
        ReadQtValues();
        SaveQtValues();
    }
}

QtConfig::~QtConfig() {
    if (global) {
        QtConfig::SaveAllValues();
    }
}

void QtConfig::ReloadAllValues() {
    Reload();
    ReadQtValues();
    SaveQtValues();
}

void QtConfig::SaveAllValues() {
    SaveValues();
    SaveQtValues();
}

void QtConfig::ReloadPathValues() {
    SetUpIni();
    // ReadPathValues appends, so start from empty lists
    UISettings::values.game_dirs.clear();
    Settings::values.external_content_dirs.clear();
    BeginGroup(Settings::TranslateCategory(Settings::Category::Ui));
    ReadPathValues(); // closes only the Paths group
    EndGroup();
}

bool QtConfig::SavePathValuesOnly() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::Ui));
    SavePathValues();
    EndGroup();
    return WriteToIni();
}

void QtConfig::ReloadSettingValues() {
    SetUpIni();
    ReadValues();
}

bool QtConfig::SaveSettingValues(const std::vector<Settings::BasicSetting*>& settings) {
    SetUpIni();
    for (const Settings::BasicSetting* setting : settings) {
        // The same section the desktop front end writes this setting into
        BeginGroup(IniSection(*setting));
        WriteSettingGeneric(setting);
        EndGroup();
    }
    return WriteToIni();
}

bool QtConfig::SaveDataStorageOnly() {
    SetUpIni();
    SaveDataStorageValues();
    return WriteToIni();
}

void QtConfig::ReloadDisabledAddOns() {
    SetUpIni();
    ReadDisabledAddOnValues();
}

bool QtConfig::SaveDisabledAddOns(u64 title_id, const std::vector<std::string>& disabled) {
    SetUpIni();
    // Changes another process wrote since the start are kept
    ReadDisabledAddOnValues();
    const auto it = Settings::values.disabled_addons.find(title_id);
    const std::optional<std::vector<std::string>> before =
        it != Settings::values.disabled_addons.end() ? std::make_optional(it->second)
                                                     : std::nullopt;
    Settings::values.disabled_addons[title_id] = disabled;
    SaveDisabledAddOnValues();
    if (WriteToIni()) {
        return true;
    }
    Settings::values.disabled_addons[title_id] = before.value_or(std::vector<std::string>{});
    return false;
}

QtConfig::QtConfig(const std::string& config_path, NoLoad) : Config(ConfigType::PerGameConfig) {
    config_loc = config_path;
    config = std::make_unique<CSimpleIniA>();
    config->SetUnicode(true);
    config->SetSpaces(false);
}

std::unique_ptr<QtConfig> QtConfig::OpenGameFile(const std::string& config_name) {
    const auto path = Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "custom" /
                      Common::FS::ToU8String(fmt::format("{}.ini", config_name));
    return std::unique_ptr<QtConfig>(new QtConfig(Common::FS::PathToUTF8String(path), NoLoad{}));
}

std::string QtConfig::IniSection(const Settings::BasicSetting& setting) {
    // Config::ReadValues reads these inside another category's section
    switch (setting.GetCategory()) {
    case Settings::Category::Network:
        return Settings::TranslateCategory(Settings::Category::Services);
    case Settings::Category::UiAudio:
        return Settings::TranslateCategory(Settings::Category::Audio);
    default:
        return Settings::TranslateCategory(setting.GetCategory());
    }
}

bool QtConfig::ReadsPerGame(const Settings::BasicSetting& setting) {
    if (!setting.Switchable() || !setting.Save()) {
        return false;
    }
    // The sections Config::ReadValues reads for a game's file (not global: no Services,
    // Miscellaneous, Data Storage, Web Service; of Debugging only these two)
    switch (setting.GetCategory()) {
    case Settings::Category::LibraryApplet:
    case Settings::Category::Network:
    case Settings::Category::Controls:
    case Settings::Category::Core:
    case Settings::Category::Cpu:
    case Settings::Category::CpuDebug:
    case Settings::Category::CpuUnsafe:
    case Settings::Category::Renderer:
    case Settings::Category::RendererAdvanced:
    case Settings::Category::RendererHacks:
    case Settings::Category::RendererExtensions:
    case Settings::Category::RendererDebug:
    case Settings::Category::Audio:
    case Settings::Category::UiAudio:
    case Settings::Category::System:
    case Settings::Category::SystemAudio:
        return true;
    case Settings::Category::Debugging:
        return &setting == &Settings::values.program_args || &setting == &Settings::values.debug_knobs;
    default:
        return false;
    }
}

void QtConfig::LoadGameIni() {
    std::error_code ec;
    if (std::filesystem::exists(Common::FS::ToU8String(config_loc), ec) || ec) {
        SetUpIni();
        return;
    }
    // SetUpIni would create the file; viewing a game's settings must not
    config = std::make_unique<CSimpleIniA>();
    config->SetUnicode(true);
    config->SetSpaces(false);
    load_failed = false;
}

std::map<std::string, std::string> QtConfig::ReadGameSettingValues() {
    LoadGameIni();
    std::map<std::string, std::string> own;
    for (const auto& [key, setting] : Settings::values.linkage.by_key) {
        if (!ReadsPerGame(*setting)) {
            continue;
        }
        BeginGroup(IniSection(*setting));
        ReadSettingGeneric(setting); // sets the global state and the game's value from the file
        EndGroup();
        if (!setting->UsingGlobal()) {
            own.emplace(setting->GetLabel(), setting->ToString());
            setting->SetGlobal(true);
        }
    }
    return own;
}

bool QtConfig::SaveGameSettingValues(
    const std::vector<std::pair<Settings::BasicSetting*, std::optional<std::string>>>& values) {
    LoadGameIni();
    for (const auto& [setting, value] : values) {
        if (!ReadsPerGame(*setting)) {
            continue;
        }
        BeginGroup(IniSection(*setting));
        const std::string key = AdjustKey(setting->GetLabel());
        if (value.has_value()) {
            setting->SetGlobal(false);
            setting->LoadString(*value);
            WriteBooleanSetting(std::string(key).append("\\use_global"), false);
            // Always false, even when the value equals the plain default: with \default=true
            // the emulator reads the default instead of the value, and for a game with built-in
            // settings the plain default is not the same as what the user picked
            WriteBooleanSetting(std::string(key).append("\\default"), false);
            WriteStringSetting(key, setting->ToString());
            setting->SetGlobal(true);
        } else {
            WriteBooleanSetting(std::string(key).append("\\use_global"), true);
            const std::string section = GetSection();
            config->Delete(section.c_str(),
                           GetFullKey(std::string(key).append("\\default"), false).c_str());
            config->Delete(section.c_str(), GetFullKey(key, false).c_str());
        }
        EndGroup();
    }
    void(Common::FS::CreateParentDir(config_loc));
    return WriteToIni();
}

void QtConfig::ReadQtValues() {
    if (global) {
        ReadUIValues();
    }
    ReadQtControlValues();
}

void QtConfig::ReadQtPlayerValues(const std::size_t player_index) {
    std::string player_prefix;
    if (type != ConfigType::InputProfile) {
        player_prefix.append("player_").append(ToString(player_index)).append("_");
    }

    auto& player = Settings::values.players.GetValue()[player_index];
    if (IsCustomConfig()) {
        const auto profile_name =
            ReadStringSetting(std::string(player_prefix).append("profile_name"));
        if (profile_name.empty()) {
            // Use the global input config
            player = Settings::values.players.GetValue(true)[player_index];
            player.profile_name = "";
            return;
        }
    }

    for (int i = 0; i < Settings::NativeButton::NumButtons; ++i) {
        const std::string default_param = InputCommon::GenerateKeyboardParam(default_buttons[i]);
        auto& player_buttons = player.buttons[i];

        player_buttons = ReadStringSetting(
            std::string(player_prefix).append(Settings::NativeButton::mapping[i]), default_param);
        if (player_buttons.empty()) {
            player_buttons = default_param;
        }
    }

    for (int i = 0; i < Settings::NativeAnalog::NumAnalogs; ++i) {
        const std::string default_param = InputCommon::GenerateAnalogParamFromKeys(
            default_analogs[i][0], default_analogs[i][1], default_analogs[i][2],
            default_analogs[i][3], default_stick_mod[i], 0.5f);
        auto& player_analogs = player.analogs[i];

        player_analogs = ReadStringSetting(
            std::string(player_prefix).append(Settings::NativeAnalog::mapping[i]), default_param);
        if (player_analogs.empty()) {
            player_analogs = default_param;
        }
    }

    for (int i = 0; i < Settings::NativeMotion::NumMotions; ++i) {
        const std::string default_param = InputCommon::GenerateKeyboardParam(default_motions[i]);
        auto& player_motions = player.motions[i];

        player_motions = ReadStringSetting(
            std::string(player_prefix).append(Settings::NativeMotion::mapping[i]), default_param);
        if (player_motions.empty()) {
            player_motions = default_param;
        }
    }
}

void QtConfig::ReadHidbusValues() {
    const std::string default_param = InputCommon::GenerateAnalogParamFromKeys(
        0, 0, default_ringcon_analogs[0], default_ringcon_analogs[1], 0, 0.05f);
    auto& ringcon_analogs = Settings::values.ringcon_analogs;

    ringcon_analogs = ReadStringSetting(std::string("ring_controller"), default_param);
    if (ringcon_analogs.empty()) {
        ringcon_analogs = default_param;
    }
}

void QtConfig::ReadDebugControlValues() {
    for (int i = 0; i < Settings::NativeButton::NumButtons; ++i) {
        const std::string default_param = InputCommon::GenerateKeyboardParam(default_buttons[i]);
        auto& debug_pad_buttons = Settings::values.debug_pad_buttons[i];

        debug_pad_buttons = ReadStringSetting(
            std::string("debug_pad_").append(Settings::NativeButton::mapping[i]), default_param);
        if (debug_pad_buttons.empty()) {
            debug_pad_buttons = default_param;
        }
    }

    for (int i = 0; i < Settings::NativeAnalog::NumAnalogs; ++i) {
        const std::string default_param = InputCommon::GenerateAnalogParamFromKeys(
            default_analogs[i][0], default_analogs[i][1], default_analogs[i][2],
            default_analogs[i][3], default_stick_mod[i], 0.5f);
        auto& debug_pad_analogs = Settings::values.debug_pad_analogs[i];

        debug_pad_analogs = ReadStringSetting(
            std::string("debug_pad_").append(Settings::NativeAnalog::mapping[i]), default_param);
        if (debug_pad_analogs.empty()) {
            debug_pad_analogs = default_param;
        }
    }
}

void QtConfig::ReadQtControlValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::Controls));

    Settings::values.players.SetGlobal(!IsCustomConfig());
    for (std::size_t p = 0; p < Settings::values.players.GetValue().size(); ++p) {
        ReadQtPlayerValues(p);
    }
    if (IsCustomConfig()) {
        EndGroup();
        return;
    }
    ReadDebugControlValues();
    ReadHidbusValues();

    EndGroup();
}

void QtConfig::ReadPathValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::Paths));

    UISettings::values.roms_path = ReadStringSetting(std::string("romsPath"));
    UISettings::values.game_dir_deprecated =
        ReadStringSetting(std::string("gameListRootDir"), std::string("."));
    UISettings::values.game_dir_deprecated_deepscan =
        ReadBooleanSetting(std::string("gameListDeepScan"), std::make_optional(false));

    const int gamedirs_size = BeginArray(std::string("gamedirs"));
    for (int i = 0; i < gamedirs_size; ++i) {
        SetArrayIndex(i);
        UISettings::GameDir game_dir;
        game_dir.path = ReadStringSetting(std::string("path"));
        game_dir.deep_scan =
            ReadBooleanSetting(std::string("deep_scan"), std::make_optional(false));
        game_dir.expanded = ReadBooleanSetting(std::string("expanded"), std::make_optional(true));
        UISettings::values.game_dirs.append(game_dir);
    }
    EndArray();

    // Create NAND and SD card directories if empty, these are not removable through the UI,
    // also carries over old game list settings if present
    if (UISettings::values.game_dirs.empty()) {
        UISettings::GameDir game_dir;
        game_dir.path = std::string("SDMC");
        game_dir.expanded = true;
        UISettings::values.game_dirs.append(game_dir);
        game_dir.path = std::string("UserNAND");
        UISettings::values.game_dirs.append(game_dir);
        game_dir.path = std::string("SysNAND");
        UISettings::values.game_dirs.append(game_dir);
        if (UISettings::values.game_dir_deprecated != std::string(".")) {
            game_dir.path = UISettings::values.game_dir_deprecated;
            game_dir.deep_scan = UISettings::values.game_dir_deprecated_deepscan;
            UISettings::values.game_dirs.append(game_dir);
        }
    }
    UISettings::values.recent_files =
        QString::fromStdString(ReadStringSetting(std::string("recentFiles")))
            .split(QStringLiteral(", "), Qt::SkipEmptyParts, Qt::CaseSensitive);

    const int external_dirs_size = BeginArray(std::string("external_content_dirs"));
    for (int i = 0; i < external_dirs_size; ++i) {
        SetArrayIndex(i);
        std::string dir_path = ReadStringSetting(std::string("path"));
        if (!dir_path.empty()) {
            Settings::values.external_content_dirs.push_back(dir_path);
        }
    }
    EndArray();

    ReadCategory(Settings::Category::Paths);

    EndGroup();
}

void QtConfig::ReadShortcutValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::Shortcuts));

    for (const auto& [name, group, shortcut] : UISettings::default_hotkeys) {
        BeginGroup(group);
        BeginGroup(name);

        // No longer using ReadSetting for shortcut.second as it inaccurately returns a value of 1
        // for WidgetWithChildrenShortcut which is a value of 3. Needed to fix shortcuts the open
        // a file dialog in windowed mode
        UISettings::values.shortcuts.push_back(
            {name,
             group,
             {ReadStringSetting(std::string("KeySeq"), shortcut.keyseq),
              ReadStringSetting(std::string("Controller_KeySeq"), shortcut.controller_keyseq),
              shortcut.context,
              ReadBooleanSetting(std::string("Repeat"), std::optional(shortcut.repeat))}});

        EndGroup(); // name
        EndGroup(); // group
    }

    EndGroup();
}

void QtConfig::ReadUIValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::Ui));

    UISettings::values.theme = ReadStringSetting(
        std::string("theme"),
        std::string(UISettings::themes[static_cast<size_t>(UISettings::default_theme)].second));

    ReadUIGamelistValues();
    ReadUILayoutValues();
    ReadPathValues();
    ReadScreenshotValues();
    ReadShortcutValues();
    ReadMultiplayerValues();

    ReadCategory(Settings::Category::Ui);
    ReadCategory(Settings::Category::UiGeneral);

    EndGroup();
}

void QtConfig::ReadUIGamelistValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::UiGameList));

    ReadCategory(Settings::Category::UiGameList);

    const int favorites_size = BeginArray("favorites");
    for (int i = 0; i < favorites_size; i++) {
        SetArrayIndex(i);
        UISettings::values.favorited_ids.append(
            ReadUnsignedIntegerSetting(std::string("program_id")));
    }
    EndArray();

    const int linked_size = BeginArray("ryujinx_linked");
    for (int i = 0; i < linked_size; ++i) {
        SetArrayIndex(i);

        QDir ryu_dir = QString::fromStdString(ReadStringSetting("ryujinx_path"));
        u64 program_id = ReadUnsignedIntegerSetting("program_id");

        UISettings::values.ryujinx_link_paths.insert(program_id, ryu_dir);
    }
    EndArray();

    EndGroup();
}

void QtConfig::ReadUILayoutValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::UiLayout));

    ReadCategory(Settings::Category::UiLayout);

    EndGroup();
}

void QtConfig::ReadMultiplayerValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::Multiplayer));

    ReadCategory(Settings::Category::Multiplayer);

    // Read ban list back
    int size = BeginArray(std::string("username_ban_list"));
    UISettings::values.multiplayer_ban_list.first.resize(size);
    for (int i = 0; i < size; ++i) {
        SetArrayIndex(i);
        UISettings::values.multiplayer_ban_list.first[i] =
            ReadStringSetting(std::string("username"), std::string(""));
    }
    EndArray();

    size = BeginArray(std::string("ip_ban_list"));
    UISettings::values.multiplayer_ban_list.second.resize(size);
    for (int i = 0; i < size; ++i) {
        UISettings::values.multiplayer_ban_list.second[i] =
            ReadStringSetting("username", std::string(""));
    }
    EndArray();

    EndGroup();
}

void QtConfig::SaveQtValues() {
    if (global) {
        LOG_DEBUG(Config, "Saving global Qt configuration values");
        SaveUIValues();
    } else {
        LOG_DEBUG(Config, "Saving Qt configuration values");
    }
    SaveQtControlValues();

    WriteToIni();
}

void QtConfig::SaveQtPlayerValues(const std::size_t player_index) {
    std::string player_prefix;
    if (type != ConfigType::InputProfile) {
        player_prefix = std::string("player_").append(ToString(player_index)).append("_");
    }

    const auto& player = Settings::values.players.GetValue()[player_index];
    if (IsCustomConfig() && player.profile_name.empty()) {
        // No custom profile selected
        return;
    }

    for (int i = 0; i < Settings::NativeButton::NumButtons; ++i) {
        const std::string default_param = InputCommon::GenerateKeyboardParam(default_buttons[i]);
        WriteStringSetting(std::string(player_prefix).append(Settings::NativeButton::mapping[i]),
                           player.buttons[i], std::make_optional(default_param));
    }
    for (int i = 0; i < Settings::NativeAnalog::NumAnalogs; ++i) {
        const std::string default_param = InputCommon::GenerateAnalogParamFromKeys(
            default_analogs[i][0], default_analogs[i][1], default_analogs[i][2],
            default_analogs[i][3], default_stick_mod[i], 0.5f);
        WriteStringSetting(std::string(player_prefix).append(Settings::NativeAnalog::mapping[i]),
                           player.analogs[i], std::make_optional(default_param));
    }
    for (int i = 0; i < Settings::NativeMotion::NumMotions; ++i) {
        const std::string default_param = InputCommon::GenerateKeyboardParam(default_motions[i]);
        WriteStringSetting(std::string(player_prefix).append(Settings::NativeMotion::mapping[i]),
                           player.motions[i], std::make_optional(default_param));
    }
}

void QtConfig::SaveDebugControlValues() {
    for (int i = 0; i < Settings::NativeButton::NumButtons; ++i) {
        const std::string default_param = InputCommon::GenerateKeyboardParam(default_buttons[i]);
        WriteStringSetting(std::string("debug_pad_").append(Settings::NativeButton::mapping[i]),
                           Settings::values.debug_pad_buttons[i],
                           std::make_optional(default_param));
    }
    for (int i = 0; i < Settings::NativeAnalog::NumAnalogs; ++i) {
        const std::string default_param = InputCommon::GenerateAnalogParamFromKeys(
            default_analogs[i][0], default_analogs[i][1], default_analogs[i][2],
            default_analogs[i][3], default_stick_mod[i], 0.5f);
        WriteStringSetting(std::string("debug_pad_").append(Settings::NativeAnalog::mapping[i]),
                           Settings::values.debug_pad_analogs[i],
                           std::make_optional(default_param));
    }
}

void QtConfig::SaveHidbusValues() {
    const std::string default_param = InputCommon::GenerateAnalogParamFromKeys(
        0, 0, default_ringcon_analogs[0], default_ringcon_analogs[1], 0, 0.05f);
    WriteStringSetting(std::string("ring_controller"), Settings::values.ringcon_analogs,
                       std::make_optional(default_param));
}

void QtConfig::SaveQtControlValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::Controls));

    Settings::values.players.SetGlobal(!IsCustomConfig());
    for (std::size_t p = 0; p < Settings::values.players.GetValue().size(); ++p) {
        SaveQtPlayerValues(p);
    }
    if (IsCustomConfig()) {
        EndGroup();
        return;
    }
    SaveDebugControlValues();
    SaveHidbusValues();

    EndGroup();
}

void QtConfig::SavePathValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::Paths));

    WriteCategory(Settings::Category::Paths);

    WriteStringSetting(std::string("romsPath"), UISettings::values.roms_path);
    BeginArray(std::string("gamedirs"));
    for (int i = 0; i < UISettings::values.game_dirs.size(); ++i) {
        SetArrayIndex(i);
        const auto& game_dir = UISettings::values.game_dirs[i];
        WriteStringSetting(std::string("path"), game_dir.path);
        WriteBooleanSetting(std::string("deep_scan"), game_dir.deep_scan,
                            std::make_optional(false));
        WriteBooleanSetting(std::string("expanded"), game_dir.expanded, std::make_optional(true));
    }
    EndArray();

    WriteStringSetting(std::string("recentFiles"),
                       UISettings::values.recent_files.join(QStringLiteral(", ")).toStdString());

    BeginArray(std::string("external_content_dirs"));
    for (int i = 0; i < static_cast<int>(Settings::values.external_content_dirs.size()); ++i) {
        SetArrayIndex(i);
        WriteStringSetting(std::string("path"), Settings::values.external_content_dirs[i]);
    }
    EndArray();

    EndGroup();
}

void QtConfig::SaveShortcutValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::Shortcuts));

    // Lengths of UISettings::values.shortcuts & default_hotkeys are same.
    // However, their ordering must also be the same.
    for (std::size_t i = 0; i < UISettings::default_hotkeys.size(); i++) {
        const auto& [name, group, shortcut] = UISettings::values.shortcuts[i];
        const auto& default_hotkey = UISettings::default_hotkeys[i].shortcut;

        BeginGroup(group);
        BeginGroup(name);

        WriteStringSetting(std::string("KeySeq"), shortcut.keyseq,
                           std::make_optional(default_hotkey.keyseq));
        WriteStringSetting(std::string("Controller_KeySeq"), shortcut.controller_keyseq,
                           std::make_optional(default_hotkey.controller_keyseq));
        WriteIntegerSetting(std::string("Context"), shortcut.context,
                            std::make_optional(default_hotkey.context));
        WriteBooleanSetting(std::string("Repeat"), shortcut.repeat,
                            std::make_optional(default_hotkey.repeat));

        EndGroup(); // name
        EndGroup(); // group
    }

    EndGroup();
}

void QtConfig::SaveUIValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::Ui));

    WriteCategory(Settings::Category::Ui);
    WriteCategory(Settings::Category::UiGeneral);

    WriteStringSetting(
        std::string("theme"), UISettings::values.theme,
        std::make_optional(std::string(
            UISettings::themes[static_cast<size_t>(UISettings::default_theme)].second)));

    SaveUIGamelistValues();
    SaveUILayoutValues();
    SavePathValues();
    SaveScreenshotValues();
    SaveShortcutValues();
    SaveMultiplayerValues();

    EndGroup();
}

void QtConfig::SaveUIGamelistValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::UiGameList));

    WriteCategory(Settings::Category::UiGameList);

    BeginArray(std::string("favorites"));
    for (int i = 0; i < UISettings::values.favorited_ids.size(); i++) {
        SetArrayIndex(i);
        WriteIntegerSetting(std::string("program_id"), UISettings::values.favorited_ids[i]);
    }
    EndArray(); // favorites

    BeginArray(std::string("ryujinx_linked"));
    int i = 0;
    QMapIterator iter(UISettings::values.ryujinx_link_paths);

    while (iter.hasNext()) {
        iter.next();

        SetArrayIndex(i);
        WriteIntegerSetting("program_id", iter.key());
        WriteStringSetting("ryujinx_path", iter.value().absolutePath().toStdString());
        ++i;
    }

    EndArray(); // ryujinx

    EndGroup();
}

void QtConfig::SaveUILayoutValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::UiLayout));

    WriteCategory(Settings::Category::UiLayout);

    EndGroup();
}

void QtConfig::SaveMultiplayerValues() {
    BeginGroup(std::string("Multiplayer"));

    WriteCategory(Settings::Category::Multiplayer);

    // Write ban list
    BeginArray(std::string("username_ban_list"));
    for (std::size_t i = 0; i < UISettings::values.multiplayer_ban_list.first.size(); ++i) {
        SetArrayIndex(static_cast<int>(i));
        WriteStringSetting(std::string("username"),
                           UISettings::values.multiplayer_ban_list.first[i]);
    }
    EndArray(); // username_ban_list

    BeginArray(std::string("ip_ban_list"));
    for (std::size_t i = 0; i < UISettings::values.multiplayer_ban_list.second.size(); ++i) {
        SetArrayIndex(static_cast<int>(i));
        WriteStringSetting(std::string("ip"), UISettings::values.multiplayer_ban_list.second[i]);
    }
    EndArray(); // ip_ban_list

    EndGroup();
}

std::vector<Settings::BasicSetting*>& QtConfig::FindRelevantList(Settings::Category category) {
    auto& list = Settings::values.linkage.by_category[category];
    if (!list.empty())
        return list;

    return UISettings::values.linkage.by_category[category];
}

void QtConfig::ReadQtControlPlayerValues(std::size_t player_index) {
    BeginGroup(Settings::TranslateCategory(Settings::Category::Controls));

    ReadPlayerValues(player_index);
    ReadQtPlayerValues(player_index);

    EndGroup();
}

void QtConfig::SaveQtControlPlayerValues(std::size_t player_index) {
    BeginGroup(Settings::TranslateCategory(Settings::Category::Controls));

    LOG_DEBUG(Config, "Saving players control configuration values");
    SavePlayerValues(player_index);
    SaveQtPlayerValues(player_index);

    EndGroup();

    WriteToIni();
}

void QtConfig::LoadForPartialWrite() {
    if (IsCustomConfig()) {
        LoadGameIni();
    } else {
        SetUpIni();
    }
}

bool QtConfig::EraseControlPlayerKeys(const std::vector<std::size_t>& player_indices) {
    const char* section = Settings::TranslateCategory(Settings::Category::Controls);
    CSimpleIniA::TNamesDepend keys;
    config->GetAllKeys(section, keys);
    std::vector<std::string> doomed;
    for (const auto& key : keys) {
        const std::string_view name{key.pItem};
        for (const std::size_t index : player_indices) {
            if (name.starts_with(fmt::format("player_{}_", index))) {
                doomed.emplace_back(name);
                break;
            }
        }
    }
    for (const std::string& key : doomed) {
        config->Delete(section, key.c_str());
    }
    return !doomed.empty();
}

void QtConfig::ReloadControlPlayerValues() {
    LoadForPartialWrite();
    BeginGroup(Settings::TranslateCategory(Settings::Category::Controls));
    Settings::values.players.SetGlobal(!IsCustomConfig());
    for (std::size_t p = 0; p < Settings::values.players.GetValue().size(); ++p) {
        ReadPlayerValues(p);
        ReadQtPlayerValues(p);
    }
    Settings::values.players.SetGlobal(true);
    EndGroup();
}

bool QtConfig::SaveControlPlayerValuesOnly(const std::vector<std::size_t>& player_indices) {
    LoadForPartialWrite();
    EraseControlPlayerKeys(player_indices);
    BeginGroup(Settings::TranslateCategory(Settings::Category::Controls));
    Settings::values.players.SetGlobal(!IsCustomConfig());
    for (const std::size_t p : player_indices) {
        SavePlayerValues(p);
        SaveQtPlayerValues(p);
    }
    Settings::values.players.SetGlobal(true);
    EndGroup();
    void(Common::FS::CreateParentDir(config_loc));
    return WriteToIni();
}

bool QtConfig::RemoveControlPlayerValues(const std::vector<std::size_t>& player_indices) {
    LoadForPartialWrite();
    if (!EraseControlPlayerKeys(player_indices)) {
        return true; // nothing to remove; a missing game file is not created
    }
    return WriteToIni();
}

std::vector<std::string> QtConfig::ReadControlProfileNames() {
    LoadForPartialWrite();
    BeginGroup(Settings::TranslateCategory(Settings::Category::Controls));
    std::vector<std::string> names;
    for (std::size_t p = 0; p < Settings::values.players.GetValue().size(); ++p) {
        names.push_back(ReadStringSetting(fmt::format("player_{}_profile_name", p)));
    }
    EndGroup();
    return names;
}
