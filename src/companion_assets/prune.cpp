// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <system_error>

#include "companion_assets/prune.h"

namespace CompanionAssets {

std::string TileMask::Hex() const {
    static constexpr char digits[] = "0123456789abcdef";
    std::string out((bits.size() + 3) / 4, '0');
    for (std::size_t i = 0; i < bits.size(); ++i) {
        if (bits[i]) {
            auto& ch = out[i / 4];
            const int v = (ch <= '9' ? ch - '0' : ch - 'a' + 10) | (1 << (i % 4));
            ch = digits[v];
        }
    }
    return out;
}

std::optional<TileMask> TileMask::FromHex(const std::string& hex, std::size_t n) {
    if (hex.size() != (n + 3) / 4) {
        return std::nullopt;
    }
    TileMask m(n);
    for (std::size_t i = 0; i < n; ++i) {
        const char ch = hex[i / 4];
        int v;
        if (ch >= '0' && ch <= '9') {
            v = ch - '0';
        } else if (ch >= 'a' && ch <= 'f') {
            v = ch - 'a' + 10;
        } else {
            return std::nullopt;
        }
        if (v >> (i % 4) & 1) {
            m.Set(i);
        }
    }
    return m;
}

std::vector<std::string> CellVariantTiles(int max_level, int vmin) {
    std::vector<std::string> out;
    for (int z = max_level; z >= 0; --z) {
        const int k = 1 << z;
        for (int ty = 0; ty < k; ++ty) {
            for (int tx = 0; tx < k; ++tx) {
                out.push_back(std::to_string(z) + "/" + std::to_string(tx) + "/" +
                              std::to_string(ty) + ".png");
            }
        }
    }
    for (int z = -1; z >= vmin; --z) {
        out.push_back(std::to_string(z) + "/0/0.png");
    }
    return out;
}

u64 PruneFolder(const std::filesystem::path& out, const std::string& folder,
                const std::set<std::string>& keep,
                const std::function<void(const std::string&)>& log) {
    namespace fs = std::filesystem;
    // Only a folder of the part: relative, below out, no ".."
    const fs::path rel{folder};
    if (folder.empty() || rel.is_absolute() ||
        std::any_of(rel.begin(), rel.end(), [](const fs::path& p) { return p == ".." || p == "."; })) {
        return 0;
    }
    const auto root = out / rel;
    std::error_code ec;
    if (!fs::is_directory(root, ec) || fs::is_symlink(root, ec)) {
        return 0;
    }
    const std::string meta = (rel / "meta.json").generic_string();
    std::vector<fs::path> files, dirs;
    for (fs::recursive_directory_iterator it{root, fs::directory_options::none, ec}, end;
         !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_symlink(e2)) {
            files.push_back(it->path()); // a link is removed, never followed
        } else if (it->is_directory(e2)) {
            dirs.push_back(it->path());
        } else {
            files.push_back(it->path());
        }
    }
    u64 removed = 0;
    for (const auto& p : files) {
        const auto name = fs::relative(p, out, ec).generic_string();
        if (name == meta || keep.contains(name)) {
            continue;
        }
        std::error_code rm;
        if (fs::remove(p, rm)) {
            ++removed;
        }
    }
    // The deepest folders first; the part's folder itself stays
    std::sort(dirs.begin(), dirs.end(), [](const fs::path& a, const fs::path& b) {
        return std::distance(a.begin(), a.end()) > std::distance(b.begin(), b.end());
    });
    for (const auto& d : dirs) {
        std::error_code e2;
        if (fs::is_empty(d, e2)) {
            fs::remove(d, e2);
        }
    }
    if (log && removed) {
        log(folder + ": " + std::to_string(removed) + " files of an earlier build removed");
    }
    return removed;
}

} // namespace CompanionAssets
