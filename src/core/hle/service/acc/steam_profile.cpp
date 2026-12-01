// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <fstream>
#include <iterator>
#include <system_error>
#include <vector>

#include <fmt/format.h>

#include "common/fs/path_util.h"
#include "common/logging.h"
#include "common/settings.h"
#include "common/stb.h"
#include "common/string_util.h"
#include "core/hle/service/acc/profile_manager.h"
#include "core/hle/service/acc/steam_profile.h"

namespace Service::Account {

namespace fs = std::filesystem;

namespace {

constexpr int ProfileImageSize = 256;

void AppendToVector(void* context, void* data, int len) {
    auto* out = static_cast<std::vector<u8>*>(context);
    const auto* bytes = static_cast<const u8*>(data);
    out->insert(out->end(), bytes, bytes + len);
}

std::string UsernameString(const ProfileUsername& username) {
    return Common::StringFromFixedZeroTerminatedBuffer(
        reinterpret_cast<const char*>(username.data()), username.size());
}

ProfileUsername ToUsername(std::string_view name) {
    ProfileUsername out{};
    std::copy_n(name.begin(), std::min(name.size(), out.size()), out.begin());
    return out;
}

// True when the avatar file should be (re)written: no image yet, or the Steam one is newer.
bool AvatarNeedsWrite(const fs::path& source, const fs::path& destination) {
    std::error_code ec;
    if (!fs::is_regular_file(source, ec)) {
        return false;
    }
    if (!fs::exists(destination, ec)) {
        return true;
    }
    const auto src_time = fs::last_write_time(source, ec);
    if (ec) {
        return false;
    }
    const auto dst_time = fs::last_write_time(destination, ec);
    return ec || src_time > dst_time;
}

} // namespace

const char* ToString(SteamProfileResult result) {
    switch (result) {
    case SteamProfileResult::Created:
        return "created";
    case SteamProfileResult::Existing:
        return "existing";
    case SteamProfileResult::Updated:
        return "updated";
    case SteamProfileResult::SlotsFull:
        return "slots-full";
    case SteamProfileResult::Failed:
        return "failed";
    }
    return "unknown";
}

std::string SteamProfileName(std::string_view persona_name) {
    auto name = Common::Steam::TruncateUtf8(persona_name, profile_username_size);
    if (name.empty()) {
        name = "Player";
    }
    return name;
}

fs::path ProfileImagePath(const Common::UUID& uuid) {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) /
           fmt::format("system/save/8000000000000010/su/avators/{}.jpg", uuid.FormattedString());
}

bool WriteProfileImage(const fs::path& source, const fs::path& destination) {
    std::ifstream in(source, std::ios::binary);
    if (!in) {
        return false;
    }
    const std::vector<u8> encoded{std::istreambuf_iterator<char>(in),
                                  std::istreambuf_iterator<char>()};
    if (encoded.empty()) {
        return false;
    }

    int width = 0, height = 0, channels = 0;
    u8* pixels = stbi_load_from_memory(encoded.data(), static_cast<int>(encoded.size()), &width,
                                       &height, &channels, STBI_rgb);
    if (pixels == nullptr) {
        return false;
    }
    std::vector<u8> scaled(ProfileImageSize * ProfileImageSize * STBI_rgb);
    const int resized = stbir_resize_uint8_srgb(pixels, width, height, 0, scaled.data(),
                                                ProfileImageSize, ProfileImageSize, 0, STBI_rgb,
                                                STBIR_ALPHA_CHANNEL_NONE, 0);
    stbi_image_free(pixels);
    if (!resized) {
        return false;
    }

    std::vector<u8> jpeg;
    if (!stbi_write_jpg_to_func(AppendToVector, &jpeg, ProfileImageSize, ProfileImageSize,
                                STBI_rgb, scaled.data(), 90)) {
        return false;
    }

    std::error_code ec;
    fs::create_directories(destination.parent_path(), ec);
    const auto temp = fs::path{destination}.concat(".tmp");
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out.write(reinterpret_cast<const char*>(jpeg.data()),
                       static_cast<std::streamsize>(jpeg.size()))) {
            return false;
        }
    }
    fs::rename(temp, destination, ec);
    return !ec;
}

namespace {

fs::path UserSaveRoot(const Common::UUID& uuid) {
    const auto id = uuid.AsU128();
    return Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) /
           fmt::format("user/save/{:016X}/{:016X}{:016X}", 0, id[1], id[0]);
}

// Written once the first Steam profile exists, so a later account never takes over saves.
fs::path AdoptedMarkerPath() {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) /
           "system/save/8000000000000010/su/JiNX-steam-saves-adopted";
}

// The marker's name before the rename to JiNX (migration): it counts, and takes the new name.
bool TakeOverOldMarker(const fs::path& marker) {
    std::error_code ec;
    const fs::path old = marker.parent_path() / "edinx-steam-saves-adopted";
    if (!fs::exists(old, ec)) {
        return false;
    }
    fs::rename(old, marker, ec);
    return true;
}

// The first Steam account takes over the saves of the profile that was there before Steam
// profiles (a single "JiNX" or, in older installs, "Eden" profile from first-run setup). They are copied, so
// the old profile keeps its own and nothing is lost if the account was the wrong one.
void AdoptPreviousSaves(const ProfileManager& manager, const Common::UUID& uuid) {
    std::error_code ec;
    const auto marker = AdoptedMarkerPath();
    if (fs::exists(marker, ec) || TakeOverOldMarker(marker)) {
        return;
    }
    std::ofstream{marker};
    if (manager.GetUserCount() != 2) {
        return;
    }
    Common::UUID previous{};
    for (const auto& user : manager.GetAllUsers()) {
        if (user.IsValid() && user != uuid) {
            previous = user;
        }
    }
    const auto source = UserSaveRoot(previous);
    const auto destination = UserSaveRoot(uuid);
    if (previous.IsInvalid() || !fs::is_directory(source, ec) ||
        (fs::exists(destination, ec) && !fs::is_empty(destination, ec))) {
        return;
    }
    fs::create_directories(destination, ec);
    fs::copy(source, destination, fs::copy_options::recursive, ec);
    if (ec) {
        LOG_ERROR(Service_ACC, "Steam profile {}: saves of {} not copied: {}",
                  uuid.FormattedString(), previous.FormattedString(), ec.message());
        return;
    }
    LOG_INFO(Service_ACC, "Steam profile {}: copied the saves of {}", uuid.FormattedString(),
             previous.FormattedString());
}

} // namespace

SteamProfileOutcome EnsureSteamProfile(ProfileManager& manager, u64 steam_id,
                                       std::string_view persona_name,
                                       const fs::path& avatar_source) {
    const auto uuid = Common::Steam::ProfileUuidForSteamId(steam_id);
    const auto name = SteamProfileName(persona_name);
    const auto image = ProfileImagePath(uuid);

    if (!manager.UserExists(uuid)) {
        if (manager.GetUserCount() >= MAX_USERS) {
            return {SteamProfileResult::SlotsFull, uuid};
        }
        if (manager.CreateNewUser(uuid, name).IsError()) {
            return {SteamProfileResult::Failed, uuid};
        }
        manager.WriteUserSaveFile();
        AdoptPreviousSaves(manager, uuid);
        if (AvatarNeedsWrite(avatar_source, image) && !WriteProfileImage(avatar_source, image)) {
            LOG_WARNING(Service_ACC, "Steam profile {}: avatar not converted, default image used",
                        uuid.FormattedString());
        }
        return {SteamProfileResult::Created, uuid};
    }

    bool updated = false;
    ProfileBase base{};
    if (manager.GetProfileBase(uuid, base) && UsernameString(base.username) != name) {
        base.username = ToUsername(name);
        if (manager.SetProfileBase(uuid, base)) {
            updated = true;
        }
    }
    if (AvatarNeedsWrite(avatar_source, image)) {
        if (WriteProfileImage(avatar_source, image)) {
            updated = true;
        } else {
            LOG_WARNING(Service_ACC, "Steam profile {}: avatar not converted",
                        uuid.FormattedString());
        }
    }
    return {updated ? SteamProfileResult::Updated : SteamProfileResult::Existing, uuid};
}

bool SelectProfile(ProfileManager& manager, const Common::UUID& uuid) {
    const auto index = manager.GetUserIndex(uuid);
    if (!index) {
        return false;
    }
    const auto previous = manager.GetLastOpenedUser();
    if (previous != uuid) {
        manager.CloseUser(previous);
    }
    Settings::values.current_user = static_cast<s32>(*index);
    manager.OpenUser(uuid);
    return true;
}

std::optional<Common::UUID> ApplyLaunchAccount(ProfileManager& manager,
                                               const Common::Steam::EnvGetter& env) {
    std::string why;
    const auto account = Common::Steam::ResolveLaunchAccount(env, &why);
    if (!account) {
        LOG_INFO(Service_ACC, "Steam profile: source=none ({}), last-opened profile kept", why);
        return std::nullopt;
    }

    const auto outcome =
        EnsureSteamProfile(manager, account->steam_id, account->persona_name, account->AvatarPath());
    const bool usable = outcome.result != SteamProfileResult::SlotsFull &&
                        outcome.result != SteamProfileResult::Failed;
    if (!usable || !SelectProfile(manager, outcome.uuid)) {
        LOG_WARNING(Service_ACC, "Steam profile: source={} profile={} {}, last-opened profile kept",
                    account->source, outcome.uuid.FormattedString(), ToString(outcome.result));
        return std::nullopt;
    }
    LOG_INFO(Service_ACC, "Steam profile: source={} profile={} {}", account->source,
             outcome.uuid.FormattedString(), ToString(outcome.result));
    return outcome.uuid;
}

} // namespace Service::Account
