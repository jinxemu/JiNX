// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cctype>

#include "companion_assets/botw/botw.h"
#include "companion_assets/mk8dx/mk8dx.h"
#include "companion_assets/profiles.h"
#include "companion_assets/totk/totk.h"

namespace CompanionAssets {

namespace {

bool SameHex(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::toupper(static_cast<unsigned char>(a[i])) !=
            std::toupper(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

} // Anonymous namespace

const std::vector<const Profile*>& Profiles() {
    static const std::vector<const Profile*> all{&Botw::GetProfile(), &Totk::GetProfile(),
                                                   &Mk8dx::GetProfile()};
    return all;
}

const Profile* ProfileForSchema(std::string_view schema) {
    for (const auto* p : Profiles()) {
        if (p->schema == schema) {
            return p;
        }
    }
    return nullptr;
}

const Profile* ProfileForGame(std::string_view game) {
    for (const auto* p : Profiles()) {
        if (p->game == game) {
            return p;
        }
    }
    return nullptr;
}

const Profile* ProfileForTitle(std::string_view title_id) {
    for (const auto* p : Profiles()) {
        if (SameHex(p->title_id, title_id)) {
            return p;
        }
    }
    return nullptr;
}

const Profile* ProfileForRomFS(Source& source) {
    for (const auto* p : Profiles()) {
        if (!p->root_marker.empty() && source.Exists(p->root_marker)) {
            return p;
        }
    }
    return nullptr;
}

std::string SchemaList() {
    std::string out;
    for (const auto* p : Profiles()) {
        out += (out.empty() ? "" : ", ") + p->schema;
    }
    return out;
}

} // namespace CompanionAssets
