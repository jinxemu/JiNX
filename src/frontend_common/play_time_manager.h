// SPDX-FileCopyrightText: Copyright 2025 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <map>

#include "common/common_funcs.h"
#include "common/common_types.h"
#include <common/polyfill_thread.h>

// TODO(crueter): Extract this into frontend_common
namespace Service::Account {
class ProfileManager;
}

namespace PlayTime {

using ProgramId = u64;
using PlayTime = u64;
using PlayTimeDatabase = std::map<ProgramId, PlayTime>;

class PlayTimeManager {
public:
    explicit PlayTimeManager();
    ~PlayTimeManager();

    YUZU_NON_COPYABLE(PlayTimeManager);
    YUZU_NON_MOVEABLE(PlayTimeManager);

    u64 GetPlayTime(u64 program_id) const;
    /// False when the file could not be read at construction (nothing is written then, so the
    /// other games keep their play time) or could not be written.
    bool ResetProgramPlayTime(u64 program_id);
    void SetProgramId(u64 program_id);
    bool SetPlayTime(u64 program_id, u64 play_time);
    /// False when the file existed but could not be read; the manager then never writes it.
    bool Loaded() const {
        return loaded;
    }
    void Start();
    void Stop();

    /// Reads the saved play times without writing anything back (the constructor and destructor
    /// of the manager do). For a front end that only shows them while no game runs.
    static PlayTimeDatabase ReadDatabase();

    static std::string GetReadablePlayTime(u64 time_seconds);
    static std::string GetPlayTimeHours(u64 time_seconds);
    static std::string GetPlayTimeMinutes(u64 time_seconds);
    static std::string GetPlayTimeSeconds(u64 time_seconds);

private:
    void AutoTimestamp(std::stop_token stop_token);
    bool Save();

    PlayTimeDatabase database;
    bool loaded = false;
    u64 running_program_id{};
    std::jthread play_time_thread;
};


} // namespace PlayTime
