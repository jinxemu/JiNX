// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_test_macros.hpp>

#include "core/file_sys/companion_modules.h"

using namespace FileSys::CompanionModules;

namespace {

constexpr const char* Index = "# title id, module, version, game version, build IDs\n"
                              "01007EF00011E000 botw-companion 0.1.0 1.9.0 CD57B23FA4BBAD65803D9788C01821EE\n"
                              "0100F2C0115B6000 totk-companion 0.1.0 1.4.3 AABB00,277178B7DBA1B6D4\n"
                              "not a line\n"
                              "0100152000022000 mk8dx-companion 0.1.0 4.0.1\n";

Inputs Loadable(const Entry* entry) {
    Inputs in;
    in.entry = entry;
    in.main_build_id = "cd57b23fa4bbad65803d9788c01821ee";
    in.module_readable = true;
    return in;
}

} // Anonymous namespace

TEST_CASE("CompanionModules: index", "[core]") {
    const auto index = ParseIndex(Index);
    REQUIRE(index.size() == 2); // the malformed line and the one without build IDs are skipped
    CHECK(index[0].title_id == 0x01007EF00011E000ULL);
    CHECK(index[0].name == "botw-companion");
    CHECK(index[0].game_version == "1.9.0");
    CHECK(index[1].build_ids.size() == 2);
    CHECK(Find(index, 0x0100F2C0115B6000ULL) == &index[1]);
    CHECK(Find(index, 0x0100152000022000ULL) == nullptr);
}

TEST_CASE("CompanionModules: build IDs", "[core]") {
    const auto index = ParseIndex(Index);
    CHECK(AcceptsBuildId(index[0], "CD57B23FA4BBAD65803D9788C01821EE"));
    CHECK(AcceptsBuildId(index[0], "cd57b23fa4bbad65803d9788c01821ee00000000"));
    CHECK_FALSE(AcceptsBuildId(index[0], "CD57B23FA4BBAD65803D9788C01821EF"));
    CHECK_FALSE(AcceptsBuildId(index[0], ""));
    // a build ID whose last byte is zero: the patch manager cuts trailing zeros
    CHECK(AcceptsBuildId(index[1], "AABB"));
    CHECK(AcceptsBuildId(index[1], "aabb00"));
}

TEST_CASE("CompanionModules: choice", "[core]") {
    const auto index = ParseIndex(Index);
    CHECK(Choose(Inputs{}).choice == Choice::NotListed);
    CHECK(Choose(Loadable(&index[0])).choice == Choice::Load);

    auto in = Loadable(&index[0]);
    in.disabled = true;
    CHECK(Choose(in).choice == Choice::Disabled);

    in = Loadable(&index[0]);
    in.main_build_id = "0123";
    CHECK(Choose(in).choice == Choice::UnknownBuild);

    in = Loadable(&index[0]);
    in.game_has_slot = true;
    in.user_mod_with_slot = "my mod";
    CHECK(Choose(in).choice == Choice::SlotTaken);

    in = Loadable(&index[0]);
    in.user_mod_with_slot = "my mod";
    const auto user = Choose(in);
    CHECK(user.choice == Choice::UserModWins);
    CHECK(user.reason.find("my mod") != std::string::npos);

    in = Loadable(&index[0]);
    in.module_readable = false;
    CHECK(Choose(in).choice == Choice::Missing);
}
