// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include "common/common_funcs.h"
#include "common/common_types.h"
#include "core/file_sys/fs_save_data_types.h"
#include "core/file_sys/vfs/vfs.h"
#include "core/hle/result.h"

namespace Core {
class System;
}

namespace FileSys {

constexpr const char* GetSaveDataSizeFileName() {
    return ".yuzu_save_size";
}

using ProgramId = u64;

/// Portable saves: the game this process runs keeps its saves in the save root on its own
/// drive (a NAND folder in JiNX's layout, holding user/save). The runner sets it before boot,
/// after putting the newest copy there (src/save_sync). Only that game's account and device
/// saves go there; system saves and every other title stay in JiNX's NAND.
void SetGameSaveRoot(ProgramId program_id, const std::filesystem::path& nand);

struct GameSaveRoot {
    ProgramId program_id = 0; ///< 0: none set
    std::filesystem::path nand;
};
GameSaveRoot GetGameSaveRoot();

/// File system interface to the SaveData archive
class SaveDataFactory {
public:
    explicit SaveDataFactory(Core::System& system_, ProgramId program_id_,
                             VirtualDir save_directory_);
    ~SaveDataFactory();

    VirtualDir Create(SaveDataSpaceId space, const SaveDataAttribute& meta) const;
    VirtualDir Open(SaveDataSpaceId space, const SaveDataAttribute& meta) const;

    VirtualDir GetSaveDataSpaceDirectory(SaveDataSpaceId space) const;

    static std::string GetSaveDataSpaceIdPath(SaveDataSpaceId space);
    static std::string GetFullPath(ProgramId program_id, VirtualDir dir, SaveDataSpaceId space,
                                   SaveDataType type, u64 title_id, u128 user_id, u64 save_id);
    static std::string GetUserGameSaveDataRoot(u128 user_id, bool future);

    SaveDataSize ReadSaveDataSize(SaveDataType type, u64 title_id, u128 user_id) const;
    void WriteSaveDataSize(SaveDataType type, u64 title_id, u128 user_id,
                           SaveDataSize new_value) const;

    void SetAutoCreate(bool state);

    /// The account and device saves of `game_program_id` are in `game_dir`, not the NAND.
    void SetGameSaveDirectory(ProgramId game_program_id, VirtualDir game_dir);

private:
    /// The folder a save is in: the game's save root for the running game's own account and
    /// device saves, else the NAND.
    const VirtualDir& DirFor(SaveDataSpaceId space, SaveDataType type, u64 title_id) const;

    Core::System& system;
    ProgramId program_id;
    VirtualDir dir;
    ProgramId game_program_id{};
    VirtualDir game_dir;
    bool auto_create{true};
};

} // namespace FileSys
