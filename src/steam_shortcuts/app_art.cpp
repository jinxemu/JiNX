// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "steam_shortcuts/app_art.h"

#include <array>
#include <string>
#include <system_error>
#include <utility>

#ifdef __linux__
#include <unistd.h>
#endif

#include "steam_shortcuts/state.h"

namespace fs = std::filesystem;

namespace Jinx::SteamShortcuts {

namespace {

constexpr std::array<std::pair<ArtKind, const char*>, 5> Slots = {{
    {ArtKind::Grid, "grid"},
    {ArtKind::Wide, "wide"},
    {ArtKind::Hero, "hero"},
    {ArtKind::Logo, "logo"},
    {ArtKind::Icon, "icon"},
}};

} // Anonymous namespace

fs::path DefaultAppArtDir() {
#ifdef __linux__
    std::array<char, 4096> exe{};
    const ssize_t n = readlink("/proc/self/exe", exe.data(), exe.size() - 1);
    if (n > 0) {
        const fs::path dir =
            fs::path(std::string(exe.data(), static_cast<std::size_t>(n))).parent_path();
        std::error_code ec;
        for (const fs::path& p : {dir / ".." / "share" / "JiNX" / "app-art", dir / "app-art"}) {
            if (fs::is_directory(p, ec)) {
                return p.lexically_normal();
            }
        }
    }
#endif
    return {};
}

std::optional<std::string> AppArtHash(const fs::path& shipped_dir) {
    if (shipped_dir.empty()) {
        return std::nullopt;
    }
    std::string all = "app-art-1";
    for (const auto& [kind, name] : Slots) {
        const auto hash = FileHash(shipped_dir / (std::string{name} + ".png"));
        if (!hash) {
            return std::nullopt;
        }
        all += ":" + *hash;
    }
    return all;
}

std::optional<ArtSet> CopyAppArt(const fs::path& shipped_dir, const fs::path& out_dir,
                                 std::string* error) {
    const auto failed = [error](std::string why) -> std::optional<ArtSet> {
        if (error) {
            *error = std::move(why);
        }
        return std::nullopt;
    };
    const auto hash = AppArtHash(shipped_dir);
    if (!hash) {
        return failed("JiNX's own art is missing in " + shipped_dir.string());
    }
    std::error_code ec;
    fs::create_directories(out_dir, ec);
    if (ec) {
        return failed("could not make " + out_dir.string() + ": " + ec.message());
    }
    ArtSet set;
    set.credit = "JiNX's own art";
    set.hash = *hash;
    for (const auto& [kind, name] : Slots) {
        const fs::path from = shipped_dir / (std::string{name} + ".png");
        const fs::path to = out_dir / ("app-" + std::string{name} + ".png");
        if (FileHash(to) != FileHash(from)) {
            // Through a temporary name, so Steam never reads half a file
            const fs::path tmp = out_dir / ("app-" + std::string{name} + ".png.new");
            fs::copy_file(from, tmp, fs::copy_options::overwrite_existing, ec);
            if (!ec) {
                fs::rename(tmp, to, ec);
            }
            if (ec) {
                fs::remove(tmp, ec);
                return failed("could not copy " + from.string() + " to " + to.string());
            }
        }
        set.files[kind] = to.string();
    }
    return set;
}

} // namespace Jinx::SteamShortcuts
