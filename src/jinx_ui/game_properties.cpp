// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <filesystem>
#include <system_error>

#include <fmt/format.h>

#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/settings_game_defaults.h"
#include "dialogs.h"
#include "frontend_common/data_manager.h"
#include "frontend_common/play_time_manager.h"
#include "game_launcher.h"
#include "game_library.h"
#include "game_properties.h"
#include "in_game_menu.h"
#include "qt_common/config/qt_config.h"

namespace JinxUi {

namespace {

/// The game's part of the shader cache: the pipeline caches write <ShaderDir>/<program id, lower
/// case>/ (vk_pipeline_cache.cpp, gl_shader_cache.cpp). The static pipeline file next to those
/// folders is shared by every game and stays.
std::filesystem::path ShaderDir(u64 program_id) {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::ShaderDir) /
           fmt::format("{:016x}", program_id);
}

u64 DirSize(const std::filesystem::path& dir) {
    std::error_code ec;
    u64 total = 0;
    for (auto it = std::filesystem::recursive_directory_iterator(dir, ec);
         !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code size_ec;
        if (it->is_regular_file(size_ec)) {
            const auto size = it->file_size(size_ec);
            total += size_ec ? 0 : size;
        }
    }
    return total;
}

u64 PlaySeconds(u64 program_id) {
    const auto database = PlayTime::PlayTimeManager::ReadDatabase();
    const auto it = database.find(program_id);
    return it != database.end() ? it->second : 0;
}

} // namespace

struct GameProperties::Pending {
    int id = 0;
    u64 program_id = 0;
    int part = 0; ///< 0 hours, 1 minutes, 2 seconds
    u64 seconds = 0; ///< the play time when the dialogs started
    u64 hours = 0;
    u64 minutes = 0;
};

GameProperties::GameProperties(QObject* parent) : QObject(parent) {
    connect(Dialogs::instance(), &Dialogs::edited, this, &GameProperties::OnEdited);
}

GameProperties::~GameProperties() = default;

u64 GameProperties::ProgramId(const QString& titleId) {
    if (titleId.size() != 16) {
        return 0;
    }
    bool ok = false;
    const u64 id = titleId.toULongLong(&ok, 16);
    return ok ? id : 0;
}

std::unique_ptr<QtConfig> GameProperties::OpenSettingsFile(u64 program_id) {
    if (program_id == 0) {
        return {};
    }
    // The name the emulator uses for this game (main_window.cpp BootGame)
    return QtConfig::OpenGameFile(fmt::format("{:016X}", program_id));
}

bool GameProperties::RefuseWhileRunning() {
    // The menu-only process (`--in-game-menu`) did not start the game, but one runs all the same
    if (!GameLauncher::instance()->running() && !InGameMenu::instance()->connected()) {
        return false;
    }
    Dialogs::instance()->showMessage(tr("A game is running"),
                                     tr("Close the game first, then change this."));
    return true;
}

void GameProperties::Changed() {
    ++rev;
    emit changed();
}

QVariantMap GameProperties::state(const QString& titleId) {
    const u64 program_id = ProgramId(titleId);
    QVariantMap out;
    out.insert(QStringLiteral("perGame"), program_id != 0);
    out.insert(QStringLiteral("builtIn"), !Settings::GameDefaultKeys(program_id).empty());
    int own = 0;
    bool file = false;
    if (const auto config = OpenSettingsFile(program_id)) {
        std::error_code ec;
        file = std::filesystem::exists(Common::FS::ToU8String(config->GetConfigFilePath()), ec);
        own = file ? static_cast<int>(config->ReadGameSettingValues().size()) : 0;
    }
    out.insert(QStringLiteral("ownSettings"), own);
    out.insert(QStringLiteral("settingsFile"), file);

    const u64 shader_bytes = program_id != 0 ? DirSize(ShaderDir(program_id)) : 0;
    out.insert(QStringLiteral("hasShaders"), shader_bytes > 0);
    out.insert(QStringLiteral("shaderSize"),
               shader_bytes > 0 ? QString::fromStdString(
                                      FrontendCommon::DataManager::ReadableBytesSize(shader_bytes))
                                : tr("Empty"));

    const u64 seconds = PlaySeconds(program_id);
    out.insert(QStringLiteral("playTime"),
               seconds > 0 ? QString::fromStdString(
                                 PlayTime::PlayTimeManager::GetReadablePlayTime(seconds))
                           : tr("Not played yet"));
    return out;
}

bool GameProperties::hasOwnSettings(const QString& titleId) {
    const auto config = OpenSettingsFile(ProgramId(titleId));
    return config && !config->ReadGameSettingValues().empty();
}

void GameProperties::editPlayTime(const QString& titleId) {
    const u64 program_id = ProgramId(titleId);
    if (program_id == 0 || RefuseWhileRunning()) {
        return; // a running game owns the play time file
    }
    pending = std::make_unique<Pending>();
    pending->program_id = program_id;
    pending->seconds = PlaySeconds(program_id);
    AskPlayTimePart();
}

void GameProperties::AskPlayTimePart() {
    Dialogs* dialogs = Dialogs::instance();
    const u64 t = pending->seconds;
    // Same limits as the Android app: 0-9999 h, 0-59 min, 0-59 s
    switch (pending->part) {
    case 0:
        pending->id = dialogs->askNumber(tr("Play time: hours"), tr("Step 1 of 3"),
                                         static_cast<qlonglong>(std::min<u64>(t / 3600, 9999)), 0,
                                         9999, 1, 0, tr("h"));
        break;
    case 1:
        pending->id = dialogs->askNumber(tr("Play time: minutes"), tr("Step 2 of 3"),
                                         static_cast<qlonglong>((t / 60) % 60), 0, 59, 1, 0,
                                         tr("min"));
        break;
    default:
        pending->id = dialogs->askNumber(tr("Play time: seconds"), tr("Step 3 of 3"),
                                         static_cast<qlonglong>(t % 60), 0, 59, 1, 0, tr("s"));
        break;
    }
}

void GameProperties::OnEdited(int id, const QVariant& value) {
    if (!pending || pending->id != id) {
        return;
    }
    if (!value.isValid()) {
        pending.reset(); // cancelled: nothing is written
        return;
    }
    const u64 number = static_cast<u64>(std::max<qlonglong>(0, value.toLongLong()));
    switch (pending->part) {
    case 0:
        pending->hours = number;
        break;
    case 1:
        pending->minutes = number;
        break;
    default: {
        const std::unique_ptr<Pending> done = std::move(pending);
        SetPlayTime(done->program_id, done->hours * 3600 + done->minutes * 60 + number);
        return;
    }
    }
    ++pending->part;
    AskPlayTimePart();
}

void GameProperties::SetPlayTime(u64 program_id, u64 seconds) {
    if (RefuseWhileRunning()) {
        return;
    }
    // The manager reads the file when made and writes it on each change. It refuses to write
    // when the read failed, so the other games' play times are never lost.
    PlayTime::PlayTimeManager manager;
    const bool saved = seconds == 0 ? manager.ResetProgramPlayTime(program_id)
                                    : manager.SetPlayTime(program_id, seconds);
    if (!saved) {
        Dialogs::instance()->showMessage(
            tr("Cannot change the play time"),
            manager.Loaded()
                ? tr("The play time file could not be saved. Check that the disk is not full or read-only.")
                : tr("The play time file could not be read, so it was left as it is."));
    }
    GameLibrary::instance()->reloadPlayTimes();
    Changed();
}

void GameProperties::resetPlayTime(const QString& titleId) {
    const u64 program_id = ProgramId(titleId);
    if (program_id != 0) {
        SetPlayTime(program_id, 0);
    }
}

void GameProperties::clearShaderCache(const QString& titleId) {
    const u64 program_id = ProgramId(titleId);
    if (program_id == 0 || RefuseWhileRunning()) {
        return;
    }
    std::error_code ec;
    std::filesystem::remove_all(ShaderDir(program_id), ec);
    if (ec) {
        Dialogs::instance()->showMessage(tr("Cannot clear the shader cache"),
                                         QString::fromStdString(ec.message()));
    }
    Changed();
}

void GameProperties::resetSettings(const QString& titleId) {
    const auto config = OpenSettingsFile(ProgramId(titleId));
    if (!config || RefuseWhileRunning()) {
        return;
    }
    std::error_code ec;
    std::filesystem::remove(Common::FS::ToU8String(config->GetConfigFilePath()), ec);
    if (ec) {
        Dialogs::instance()->showMessage(tr("Cannot reset the settings"),
                                         QString::fromStdString(ec.message()));
    }
    Changed();
}

} // namespace JinxUi
