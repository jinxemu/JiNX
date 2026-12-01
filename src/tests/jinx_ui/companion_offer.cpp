// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

#include "jinx_ui/companion_offer_logic.h"

namespace fs = std::filesystem;
using namespace Jinx::CompanionOffer;

namespace {

constexpr const char* Botw = "01007EF00011E000";
constexpr const char* Totk = "0100F2C0115B6000";
constexpr std::int64_t Now = 1'800'000'000;

Inputs Base() {
    Inputs in;
    in.internal_panels = 2;
    in.modules = {{Botw, "1.9.0"}, {Totk, "1.4.3"}};
    in.games = {{"0100000000010000", "Other game", "1.0.0"}, {Botw, "Game A", "1.9.0"},
                {Totk, "Game B", "1.4.3"}};
    in.now = Now;
    in.helper = Helper::Available;
    return in;
}

// A made-up /sys/class/drm
struct FakeDrm {
    fs::path root;
    FakeDrm() {
        root = fs::temp_directory_path() /
               ("jinx-drm-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(root);
    }
    ~FakeDrm() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    void Connector(const std::string& name, const char* status) {
        fs::create_directories(root / name);
        if (status != nullptr) {
            std::ofstream{root / name / "status"} << status << "\n";
        }
    }
};

} // Anonymous namespace

TEST_CASE("CompanionOffer: shows once per game and marks it", "[jinx_ui]") {
    auto in = Base();
    in.helper = Helper::NotChecked;
    const auto check = Decide(in);
    CHECK(check.outcome == Outcome::CheckHelper);
    CHECK(check.game.title_id == Botw);

    in.helper = Helper::Available;
    const auto shown = Decide(in);
    REQUIRE(shown.outcome == Outcome::Show);
    CHECK(shown.game.title_id == Botw);
    CHECK(shown.state.offered.contains(Botw));
    CHECK(shown.state.last_shown == Now);

    // Next game only after two hours; then BotW is never offered again
    in.state = shown.state;
    in.now = Now + MinGapSeconds - 1;
    const auto early = Decide(in);
    CHECK(early.outcome == Outcome::Skip);
    CHECK_FALSE(early.state.offered.contains(Totk)); // skipped for the 2 hours: not marked
    in.now = Now + MinGapSeconds;
    const auto later = Decide(in);
    REQUIRE(later.outcome == Outcome::Show);
    CHECK(later.game.title_id == Totk);
    in.state = later.state;
    in.now += 10 * MinGapSeconds;
    CHECK(Decide(in).outcome == Outcome::Skip); // every compatible game offered
}

TEST_CASE("CompanionOffer: clock going back waits two hours from then", "[jinx_ui]") {
    auto in = Base();
    in.state.offered = {Botw};
    in.state.last_shown = Now;
    in.now = Now - 3 * MinGapSeconds;
    const auto back = Decide(in);
    CHECK(back.outcome == Outcome::Skip);
    CHECK(back.state.last_shown == Now - 3 * MinGapSeconds);
    in.state = back.state;
    in.now = Now - 3 * MinGapSeconds + MinGapSeconds - 1;
    CHECK(Decide(in).outcome == Outcome::Skip);
    in.now = Now - 3 * MinGapSeconds + MinGapSeconds;
    CHECK(Decide(in).outcome == Outcome::Show);
}

TEST_CASE("CompanionOffer: never shown", "[jinx_ui]") {
    auto in = Base();
    in.internal_panels = 1;
    CHECK(Decide(in).outcome == Outcome::Skip);

    for (const auto helper : {Helper::Missing, Helper::Failed, Helper::Unavailable, Helper::Installed}) {
        in = Base();
        in.helper = helper;
        const auto d = Decide(in);
        CHECK(d.outcome == Outcome::Skip);
        CHECK(d.state.offered.empty());
        CHECK_FALSE(d.state.last_shown.has_value());
    }

    // Another version than the module's, or an unknown one
    in = Base();
    in.games = {{Botw, "Game A", "1.6.0"}, {Totk, "Game B", ""}};
    CHECK(Decide(in).outcome == Outcome::Skip);
    // No module for the game
    in.games = {{"0100000000010000", "Other game", "1.0.0"}};
    CHECK(Decide(in).outcome == Outcome::Skip);
}

TEST_CASE("CompanionOffer: internal panels", "[jinx_ui]") {
    FakeDrm drm;
    drm.Connector("card0-DSI-1", "connected");
    drm.Connector("card0-DSI-2", "connected");
    drm.Connector("card0-eDP-1", "disconnected");
    drm.Connector("card1-HDMI-A-1", "connected");
    drm.Connector("card1-DP-1", "connected");
    drm.Connector("card0", nullptr);
    drm.Connector("renderD128", nullptr);
    drm.Connector("version", nullptr);
    CHECK(CountInternalPanels(drm.root) == 2);
    drm.Connector("card0-eDP-1", "connected");
    CHECK(CountInternalPanels(drm.root) == 3);
    CHECK(CountInternalPanels(drm.root / "missing") == 0);

    FakeDrm one;
    one.Connector("card0-eDP-1", "connected");
    one.Connector("card0-DP-2", "connected");
    CHECK(CountInternalPanels(one.root) == 1);
}

TEST_CASE("CompanionOffer: helper lookup", "[jinx_ui]") {
    const auto only = [](const char* which) {
        return [which](const fs::path& p) { return p == fs::path{which}; };
    };
    CHECK(FindHelper("/opt/x/helper", "/a:/b", only("/opt/x/helper")) == fs::path{"/opt/x/helper"});
    // An override that is not there wins anyway: no helper
    CHECK_FALSE(FindHelper("/opt/x/helper", "/a", only("/a/JiNX/companion-store")).has_value());
    CHECK(FindHelper(nullptr, "/a::/b", only("/b/JiNX/companion-store")) ==
          fs::path{"/b/JiNX/companion-store"});
    CHECK(FindHelper("", nullptr, only("/usr/share/JiNX/companion-store")) ==
          fs::path{"/usr/share/JiNX/companion-store"});
    CHECK(FindHelper(nullptr, "", only("/usr/local/share/JiNX/companion-store")) ==
          fs::path{"/usr/local/share/JiNX/companion-store"});
    CHECK_FALSE(FindHelper(nullptr, "/a", only("/usr/share/JiNX/companion-store")).has_value());
}
