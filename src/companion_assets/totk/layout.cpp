// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstring>

#include "companion_assets/bflyt.h"
#include "companion_assets/formats.h"
#include "companion_assets/totk/layout.h"

namespace CompanionAssets::Totk::Layout {

namespace {

bool IsPane(const u8* m) {
    for (const char* k : {"pan1", "pic1", "txt1", "wnd1", "bnd1", "prt1", "ali1"}) {
        if (std::memcmp(m, k, 4) == 0) {
            return true;
        }
    }
    return false;
}

} // Anonymous namespace

std::vector<Pane> Tree(std::span<const u8> data) {
    if (data.size() < 4 || std::memcmp(data.data(), "FLYT", 4) != 0) {
        throw FormatError("not BFLYT");
    }
    const bool little = data.size() >= 6 && data[4] == 0xFF && data[5] == 0xFE;
    const Bytes b{data, little};
    std::size_t p = b.U16(6);
    const std::size_t count = b.U16(0x10);
    std::vector<Pane> out;
    std::vector<int> stack;
    int last = -1;
    for (std::size_t i = 0; i < count; ++i) {
        const u8* magic = b.Ptr(p, 4);
        const std::size_t size = b.U32(p + 4);
        if (size < 8) {
            break;
        }
        if (std::memcmp(magic, "pas1", 4) == 0) {
            stack.push_back(last);
        } else if (std::memcmp(magic, "pae1", 4) == 0) {
            if (!stack.empty()) {
                last = stack.back(); // the pane that owned the block is the current one again
                stack.pop_back();
            }
        } else if (IsPane(magic)) {
            const std::size_t q = p + 8;
            Pane pane;
            pane.t = {b.F32(q + 36), b.F32(q + 40)};
            pane.scale = {b.F32(q + 60), b.F32(q + 64)};
            pane.size = {b.F32(q + 68), b.F32(q + 72)};
            pane.parent = stack.empty() ? -1 : stack.back();
            pane.name = Bflyt::AsciiName(data, q + 4, 24);
            pane.type = std::string(reinterpret_cast<const char*>(magic), 4);
            const u8 flags = b.U8(q), origin = b.U8(q + 1);
            pane.visible = (flags & 1) != 0;
            pane.alpha = b.U8(q + 2);
            pane.origin = {origin & 3, origin >> 2 & 3};
            double px = 0.0, py = 0.0, psx = 1.0, psy = 1.0;
            if (pane.parent >= 0) {
                const auto& par = out[static_cast<std::size_t>(pane.parent)];
                px = par.x;
                py = par.y;
                psx = par.sx;
                psy = par.sy;
            }
            pane.x = px + pane.t[0] * psx;
            pane.y = py + pane.t[1] * psy;
            pane.sx = psx * pane.scale[0];
            pane.sy = psy * pane.scale[1];
            pane.w = pane.size[0] * psx * pane.scale[0];
            pane.h = pane.size[1] * psy * pane.scale[1];
            out.push_back(std::move(pane));
            last = static_cast<int>(out.size()) - 1;
        }
        p += size;
    }
    return out;
}

Pane Find(const std::vector<Pane>& panes, std::string_view name, int nth) {
    int n = 0;
    for (const auto& p : panes) {
        if (p.name == name && n++ == nth) {
            return p;
        }
    }
    throw FormatError("list index out of range");
}

std::array<double, 4> Box(const Pane& p) {
    const auto [ox, oy] = p.origin;
    const double cx = p.x + (ox == 1 ? p.w / 2 : ox == 2 ? -p.w / 2 : 0);
    const double cy = p.y + (oy == 1 ? -p.h / 2 : oy == 2 ? p.h / 2 : 0);
    return {cx, cy, p.w, p.h};
}

} // namespace CompanionAssets::Totk::Layout
