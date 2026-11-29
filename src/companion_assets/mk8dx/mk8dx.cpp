// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "companion_assets/mk8dx/mk8dx.h"

namespace CompanionAssets::Mk8dx {

const Profile& GetProfile() {
    static const Profile profile = [] {
        Profile p;
        p.game = "mk8dx";
        p.schema = std::string{Schema};
        p.title_id = std::string{TitleId};
        p.make_parts = [](const Json& options) {
            std::vector<std::unique_ptr<Part>> parts;
            parts.push_back(MakeCoursesPart(options.value("courses", Json::object())));
            parts.push_back(MakeRacersPart(options.value("racers", Json::object())));
            parts.push_back(MakeItemsPart(options.value("items", Json::object())));
            parts.push_back(MakeCupsPart(options.value("cups", Json::object())));
            parts.push_back(MakeThemePart(options.value("theme", Json::object())));
            return parts;
        };
        p.root_marker = std::string{RootMarker};
        return p;
    }();
    return profile;
}

} // namespace CompanionAssets::Mk8dx
