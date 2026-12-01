// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "jinx_ui/companion_offer_logic.h"

#include <algorithm>
#include <fstream>
#include <system_error>

namespace fs = std::filesystem;

namespace Jinx::CompanionOffer {

namespace {

Decision Skip(const State& state, std::string reason) {
    Decision d;
    d.outcome = Outcome::Skip;
    d.reason = std::move(reason);
    d.state = state;
    return d;
}

std::string Trim(std::string s) {
    const auto not_space = [](unsigned char c) { return c != ' ' && c != '\n' && c != '\r' && c != '\t'; };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), not_space));
    s.erase(std::find_if(s.rbegin(), s.rend(), not_space).base(), s.end());
    return s;
}

} // Anonymous namespace

Decision Decide(const Inputs& in) {
    if (in.internal_panels < 2) {
        return Skip(in.state, "this device has one screen");
    }
    const Game* pending = nullptr;
    bool compatible = false;
    for (const Game& g : in.games) {
        const auto m = std::find_if(in.modules.begin(), in.modules.end(),
                                    [&g](const Module& mod) { return mod.title_id == g.title_id; });
        if (m == in.modules.end() || g.version.empty() || g.version != m->game_version) {
            continue;
        }
        compatible = true;
        if (!in.state.offered.contains(g.title_id)) {
            pending = &g;
            break;
        }
    }
    if (!compatible) {
        return Skip(in.state, "no compatible game (a game with a companion module at its version)");
    }
    if (pending == nullptr) {
        return Skip(in.state, "already offered for every compatible game");
    }
    if (in.state.last_shown) {
        if (in.now < *in.state.last_shown) {
            // The clock went back: wait two hours from now
            State state = in.state;
            state.last_shown = in.now;
            return Skip(state, "shown less than 2 hours ago (the clock went back), not marked: " +
                                   pending->title);
        }
        if (in.now - *in.state.last_shown < MinGapSeconds) {
            return Skip(in.state, "shown less than 2 hours ago, not marked: " + pending->title);
        }
    }
    switch (in.helper) {
    case Helper::NotChecked: {
        Decision d;
        d.outcome = Outcome::CheckHelper;
        d.game = *pending;
        d.state = in.state;
        return d;
    }
    case Helper::Missing:
        return Skip(in.state, "this system has no companion store helper");
    case Helper::Failed:
        return Skip(in.state, "the companion store helper did not answer");
    case Helper::Unavailable:
        return Skip(in.state, "JiNX Companion is not available from this system's store");
    case Helper::Installed:
        return Skip(in.state, "JiNX Companion is installed");
    case Helper::Available:
        break;
    }
    Decision d;
    d.outcome = Outcome::Show;
    d.game = *pending;
    d.state = in.state;
    d.state.offered.insert(pending->title_id);
    d.state.last_shown = in.now;
    d.reason = "shown for " + pending->title;
    return d;
}

int CountInternalPanels(const fs::path& drm_class) {
    std::error_code ec;
    int count = 0;
    for (fs::directory_iterator it{drm_class, ec}, end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        // card<N>-<type>-<n>; the connector type is between the first and the last '-'
        const auto first = name.find('-');
        const auto last = name.rfind('-');
        if (!name.starts_with("card") || first == std::string::npos || last <= first) {
            continue;
        }
        const std::string type = name.substr(first + 1, last - first - 1);
        if (type != "DSI" && type != "eDP") {
            continue;
        }
        std::ifstream status{it->path() / "status"};
        std::string value;
        std::getline(status, value);
        if (Trim(value) == "connected") {
            ++count;
        }
    }
    return count;
}

std::optional<fs::path> FindHelper(const char* override_path, const char* data_dirs,
                                   const std::function<bool(const fs::path&)>& is_executable) {
    if (override_path != nullptr && *override_path != '\0') {
        const fs::path p{override_path};
        return is_executable(p) ? std::make_optional(p) : std::nullopt;
    }
    const std::string dirs =
        data_dirs != nullptr && *data_dirs != '\0' ? data_dirs : "/usr/local/share:/usr/share";
    std::size_t start = 0;
    while (start <= dirs.size()) {
        const auto end = std::min(dirs.find(':', start), dirs.size());
        const std::string dir = dirs.substr(start, end - start);
        if (!dir.empty()) {
            const fs::path p = fs::path{dir} / "JiNX" / "companion-store";
            if (is_executable(p)) {
                return p;
            }
        }
        start = end + 1;
    }
    return std::nullopt;
}

} // namespace Jinx::CompanionOffer
