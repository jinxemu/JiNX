// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "steam_shortcuts/cdp.h"
#include "steam_shortcuts/types.h"

// The live writer: shortcuts are read and changed in the running Steam through its DevTools port
// (SteamClient.Apps in Steam's shared page), so Steam stays open and sees every change at once.
// The calls it relies on and their sources: docs/steam-shortcuts-live.md.
namespace Jinx::SteamShortcuts {

struct LiveOptions {
    int port = 0;                 ///< 0: $JINX_STEAM_DEVTOOLS_PORT, else 8080
    int connect_timeout_ms = 3000; ///< /json and the WebSocket handshake
    int call_timeout_ms = 15000;  ///< one change (add, rename, one art chunk, ...)
    int list_timeout_ms = 30000;  ///< List(), which asks Steam for each shortcut's details
    int details_timeout_ms = 5000; ///< one shortcut's details inside List()
    size_t art_chunk = 256 * 1024; ///< base64 bytes per message when sending art
    /// How long EnsureCollection waits for a new shortcut's app overview (Steam makes it a
    /// moment after AddShortcut); one still missing is added by the next sync.
    int collection_wait_ms = 3000;
    /// When set and true, calls stop within ~100 ms and fail with "cancelled" (JiNX quits).
    const std::atomic_bool* cancel = nullptr;
};

class LiveBackend final : public SteamBackend {
public:
    explicit LiveBackend(LiveOptions options = {});
    ~LiveBackend() override;

    /// Finds Steam's shared page and connects; also done by the first call.
    bool Connect();

    std::optional<std::vector<Shortcut>> List() override;
    std::optional<uint32_t> Add(const Shortcut& shortcut) override;
    bool Rename(uint32_t appid, const std::string& name) override;
    bool SetLaunchOptions(uint32_t appid, const std::string& opts) override;
    bool SetExe(uint32_t appid, const std::string& exe) override;
    /// The quoting is copied from SetShortcutExe, not checked on a device.
    bool SetStartDir(uint32_t appid, const std::string& dir) override;
    /// Grid, Wide, Hero and Logo go into Steam's custom artwork as PNG; Icon is the shortcut's
    /// icon path (SetShortcutIcon), so that file must stay where it is.
    bool SetArt(uint32_t appid, ArtKind kind, const std::string& png_path) override;
    bool Remove(uint32_t appid) override;
    /// Through Steam's collectionStore, as the Decky plugins do (docs/steam-shortcuts-live.md).
    bool EnsureCollection(const std::string& name, const std::vector<uint32_t>& add,
                          const std::vector<uint32_t>& remove, std::string& reason) override;

    /// A user collection as Steam has it (read-only, for the probe).
    struct CollectionInfo {
        std::string id;
        std::string name;
        size_t apps = 0;
        bool dynamic = false;
    };
    /// The user collection named `name` (Steam's own name match); nullopt with LastError()
    /// empty when there is none.
    std::optional<CollectionInfo> FindCollection(const std::string& name);

    bool SetIcon(uint32_t appid, const std::string& path);

    /// The 32-bit account id of the Steam account signed in to the running Steam (its
    /// SteamID64 minus SteamId64Base), so a sync can check it writes for the account whose
    /// state file it uses. nullopt when Steam does not say.
    std::optional<uint32_t> RunningAccountId();

    /// Why the last call failed, empty after a clean success. After List() succeeds it may hold
    /// a note about shortcuts whose details Steam did not send in time.
    const std::string& LastError() const {
        return last_error;
    }

private:
    std::optional<Json::Value> Run(const std::string& script, int timeout_ms);
    bool RunVoid(const std::string& script);
    bool Fail(std::string why);

    LiveOptions options;
    Cdp::Client client;
    std::string last_error;
};

/// The JavaScript the live writer sends, built here so tests can check it. Every string is put
/// in with Cdp::Quote; nothing is pasted raw.
namespace LiveScripts {

/// Steam's assetType for SetCustomArtworkForApp, -1 for Icon (a shortcut property instead).
int AssetType(ArtKind kind);

/// `body` in an async function that has `A` = SteamClient.Apps and `need("Name")`, which throws
/// a readable error when Steam lacks that call.
std::string Wrap(std::string_view body);

std::string List(int details_timeout_ms);
std::string Add(const Shortcut& shortcut);
std::string Call(std::string_view method, uint32_t appid, std::string_view arg);
std::string Remove(uint32_t appid);
/// The signed-in account's SteamID64 as a decimal string (window.App.m_CurrentUser, as the
/// SteamGridDB Decky plugin reads it).
std::string CurrentUser();
/// The 32-bit account id in CurrentUser()'s result; nullopt when it is not a SteamID64.
std::optional<uint32_t> ParseCurrentUser(const Json::Value& value);
std::string ArtChunk(std::string_view token, std::string_view chunk, bool first);
std::string ArtApply(std::string_view token, uint32_t appid, int asset_type);
std::string ArtDrop(std::string_view token);

/// Puts `add` into the user collection named `name` (made when none exists) and takes `remove`
/// out; waits up to `wait_ms` for app overviews of `add`. Returns
/// {id, created, added, removed, missing: [appids still not in it]}.
std::string EnsureCollection(std::string_view name, const std::vector<uint32_t>& add,
                             const std::vector<uint32_t>& remove, int wait_ms);
/// Read-only: {id, name, apps, dynamic} of the user collection named `name`, or null.
std::string FindCollection(std::string_view name);
/// EnsureCollection()'s result: true when complete; else false with `reason`. False with
/// "unexpected shape" when it is not that result.
bool ParseEnsureCollection(const Json::Value& value, std::string& reason);

/// Steam's own form of a path in a shortcut: in double quotes (unchanged when already quoted).
std::string QuotePath(std::string_view path);
/// A path as Steam returns it, without the surrounding double quotes.
std::string UnquotePath(std::string_view path);

/// The shortcuts in List()'s result; nullopt when it is not the expected shape.
std::optional<std::vector<Shortcut>> ParseList(const Json::Value& value, size_t& missing_details);

} // namespace LiveScripts

/// Why the DevTools port can't be reached, in words for the UI: Steam not running, or running
/// without remote debugging (and how to turn it on).
std::string DescribeUnreachable(int port);

} // namespace Jinx::SteamShortcuts
