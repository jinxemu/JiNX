// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <sstream>
#include <system_error>

#if defined(__linux__) && !defined(__ANDROID__)
#include <pwd.h>
#include <unistd.h>
#endif

#include "content_finder/content_finder.h"
#include "content_finder/internal.h"

namespace Jinx::ContentFinder {

namespace {

[[maybe_unused]] std::string Getenv(const char* name) {
    const char* value = std::getenv(name);
    return value ? std::string{value} : std::string{};
}

/// Decodes the octal escapes the kernel writes for space, tab, newline and backslash.
std::string Unescape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        const auto octal = [](char c) { return c >= '0' && c <= '7'; };
        if (s[i] == '\\' && i + 3 < s.size() && octal(s[i + 1]) && octal(s[i + 2]) &&
            octal(s[i + 3])) {
            out.push_back(static_cast<char>((s[i + 1] - '0') * 64 + (s[i + 2] - '0') * 8 +
                                            (s[i + 3] - '0')));
            i += 3;
            continue;
        }
        out.push_back(s[i]);
    }
    return out;
}

bool StartsWith(std::string_view s, std::string_view prefix) {
    return s.substr(0, prefix.size()) == prefix;
}

} // namespace

std::string Lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool IsUnder(const fs::path& path, const fs::path& base) {
    const fs::path rel = path.lexically_normal().lexically_relative(base.lexically_normal());
    return !rel.empty() && rel != "." && *rel.begin() != "..";
}

bool IsDir(const fs::path& path) {
    std::error_code ec;
    return fs::is_directory(path, ec);
}

bool IsFile(const fs::path& path) {
    std::error_code ec;
    return fs::is_regular_file(path, ec);
}

std::vector<fs::path> PlaceRoots(const Env& env, const std::vector<Drive>& drives) {
    std::vector<fs::path> out;
    if (!env.home.empty()) {
        out.push_back(env.home);
    }
    for (const auto& d : drives) {
        out.push_back(d.root);
    }
    return out;
}

std::vector<fs::path> DefaultMountBases(const std::string& user) {
    std::vector<fs::path> out;
    if (!user.empty()) {
        out.push_back(fs::path{"/run/media"} / user);
    }
    out.emplace_back("/run/media");
    if (!user.empty()) {
        out.push_back(fs::path{"/media"} / user);
    }
    out.emplace_back("/media");
    out.emplace_back("/mnt");
    return out;
}

Env ProcessEnv() {
    Env env;
#if defined(__linux__) && !defined(__ANDROID__)
    env.home = Getenv("HOME");
    env.user = Getenv("USER");
    if (env.home.empty() || env.user.empty()) {
        if (const passwd* pw = getpwuid(getuid())) {
            if (env.home.empty() && pw->pw_dir) {
                env.home = pw->pw_dir;
            }
            if (env.user.empty() && pw->pw_name) {
                env.user = pw->pw_name;
            }
        }
    }
    const std::string data = Getenv("XDG_DATA_HOME");
    env.data_home = !data.empty() ? fs::path{data} : env.home / ".local/share";
    const std::string config = Getenv("XDG_CONFIG_HOME");
    env.config_home = !config.empty() ? fs::path{config} : env.home / ".config";
    std::ifstream file{"/proc/self/mountinfo"};
    env.mountinfo.assign(std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{});
    env.mount_bases = DefaultMountBases(env.user);
    env.by_uuid_dir = "/dev/disk/by-uuid";
#endif
    return env;
}

std::vector<Mount> ParseMountInfo(std::string_view text) {
    std::vector<Mount> out;
    std::istringstream lines{std::string{text}};
    std::string line;
    while (std::getline(lines, line)) {
        std::istringstream fields{line};
        std::vector<std::string> parts{std::istream_iterator<std::string>{fields},
                                       std::istream_iterator<std::string>{}};
        // id parent major:minor root mount-point options [optional...] - type source super
        // The separator comes after the six fixed fields: a mount point named "-" is no separator
        if (parts.size() < 9) {
            continue;
        }
        const auto dash = std::find(parts.begin() + 6, parts.end(), "-");
        if (dash == parts.end() || std::distance(dash, parts.end()) < 3) {
            continue;
        }
        out.push_back(Mount{Unescape(parts[4]), *(dash + 1), Unescape(*(dash + 2)), parts[2],
                            Unescape(parts[3])});
    }
    return out;
}

bool IsNetworkFs(std::string_view type) {
    const std::string t = Lower(type);
    for (const char* prefix : {"nfs", "cifs", "smb", "ncp", "afs", "ceph", "gluster", "9p", "davfs"}) {
        if (StartsWith(t, prefix)) {
            return true;
        }
    }
    for (const char* part : {"sshfs", "rclone", "curlftpfs", "gvfs", "s3", "nfs"}) {
        if (t.find(part) != std::string::npos) {
            return true;
        }
    }
    return false;
}

namespace {

/// The index of the first mount base `root` is strictly inside; -1 when none (or a base itself).
int BaseIndex(const fs::path& root, const std::vector<fs::path>& bases) {
    for (const auto& b : bases) {
        if (root.lexically_normal() == b.lexically_normal()) {
            return -1;
        }
    }
    for (std::size_t i = 0; i < bases.size(); ++i) {
        if (IsUnder(root, bases[i])) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

/// The UUID whose by-uuid link points at `source`; empty when none does.
std::string UuidOf(const std::string& source, const fs::path& by_uuid_dir) {
    if (by_uuid_dir.empty() || source.empty() || source.front() != '/') {
        return {};
    }
    std::error_code ec;
    const fs::path device = fs::weakly_canonical(source, ec);
    if (ec) {
        return {};
    }
    for (fs::directory_iterator it{by_uuid_dir, ec}, end; !ec && it != end; it.increment(ec)) {
        std::error_code link_ec;
        fs::path target = fs::read_symlink(it->path(), link_ec);
        if (link_ec) {
            continue;
        }
        if (target.is_relative()) {
            target = by_uuid_dir / target;
        }
        if (fs::weakly_canonical(target, link_ec) == device && !link_ec) {
            return it->path().filename().string();
        }
    }
    return {};
}

} // namespace

std::vector<Drive> FindDrives(const Env& env) {
    // The last mount on a folder is the one on top, the one its files come from
    std::vector<Mount> top;
    for (Mount& m : ParseMountInfo(env.mountinfo)) {
        m.root = m.root.lexically_normal();
        std::erase_if(top, [&](const Mount& t) { return t.root == m.root; });
        top.push_back(std::move(m));
    }
    struct Candidate {
        Mount mount;
        int base;
    };
    std::vector<Candidate> found;
    for (Mount& m : top) {
        const int base = BaseIndex(m.root, env.mount_bases);
        // A base itself (a tmpfs on /run/media/<user>) is not a drive, and an automount point
        // that is not mounted yet would wait for its device or server when looked at
        if (base < 0 || Lower(m.fs_type) == "autofs" || IsNetworkFs(m.fs_type)) {
            continue;
        }
        found.push_back(Candidate{std::move(m), base});
    }
    // One file system at two folders: the one under the earlier base, else the shorter path
    std::stable_sort(found.begin(), found.end(), [](const Candidate& a, const Candidate& b) {
        if (a.base != b.base) {
            return a.base < b.base;
        }
        return a.mount.root < b.mount.root;
    });
    std::vector<Drive> out;
    std::set<std::string> seen;
    for (const auto& c : found) {
        const Mount& m = c.mount;
        if (!m.dev.empty() && !seen.insert(m.dev + " " + m.fs_root).second) {
            continue;
        }
        const bool sd = StartsWith(m.source, "/dev/mmcblk");
        out.push_back(Drive{m.root, sd ? "SD card" : m.root.filename().string(),
                            m.fs_root == "/" ? UuidOf(m.source, env.by_uuid_dir) : std::string{}});
    }
    std::sort(out.begin(), out.end(), [](const Drive& a, const Drive& b) { return a.root < b.root; });
    return out;
}

bool SameDrives(const std::vector<Drive>& a, const std::vector<Drive>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const Drive& x, const Drive& y) {
        return x.root == y.root && x.uuid == y.uuid && x.label == y.label;
    });
}

std::string StableId(const fs::path& path, const std::vector<Drive>& drives) {
    const fs::path p = path.lexically_normal();
    const Drive* best = nullptr;
    for (const auto& d : drives) {
        if ((p == d.root || IsUnder(p, d.root)) &&
            (!best || d.root.string().size() > best->root.string().size())) {
            best = &d;
        }
    }
    if (!best || best->uuid.empty()) {
        return p.generic_string();
    }
    const fs::path rel = p == best->root ? fs::path{} : p.lexically_relative(best->root);
    return "uuid:" + best->uuid + "/" + rel.generic_string();
}

std::optional<fs::path> ResolveStableId(std::string_view id, const std::vector<Drive>& drives) {
    constexpr std::string_view kPrefix = "uuid:";
    if (!StartsWith(id, kPrefix)) {
        return fs::path{std::string{id}}.lexically_normal();
    }
    id.remove_prefix(kPrefix.size());
    const auto slash = id.find('/');
    const std::string uuid{id.substr(0, slash)};
    const std::string rel{slash == std::string_view::npos ? std::string_view{} : id.substr(slash + 1)};
    for (const auto& d : drives) {
        if (!uuid.empty() && d.uuid == uuid) {
            return rel.empty() ? d.root : (d.root / rel).lexically_normal();
        }
    }
    return std::nullopt;
}

std::string WhereOf(const fs::path& path, const std::vector<Drive>& drives) {
    const Drive* best = nullptr;
    for (const auto& d : drives) {
        if ((path == d.root || IsUnder(path, d.root)) &&
            (!best || d.root.string().size() > best->root.string().size())) {
            best = &d;
        }
    }
    return best ? best->label : std::string{"internal storage"};
}

std::string DescribeLocation(const fs::path& path, const Env& env, const std::vector<Drive>& drives) {
    const fs::path p = path.lexically_normal();
    const Drive* best = nullptr;
    for (const auto& d : drives) {
        if (IsUnder(p, d.root) && (!best || d.root.string().size() > best->root.string().size())) {
            best = &d;
        }
    }
    if (best) {
        return best->label + ", " + p.lexically_relative(best->root).generic_string();
    }
    if (!env.home.empty() && IsUnder(p, env.home)) {
        return "internal storage, ~/" + p.lexically_relative(env.home).generic_string();
    }
    return "internal storage, " + p.generic_string();
}

std::vector<fs::path> ResolveCi(const fs::path& base, const std::vector<std::string_view>& parts) {
    std::vector<fs::path> level{base};
    for (const auto part : parts) {
        const std::string want = Lower(part);
        std::vector<fs::path> next;
        for (const auto& dir : level) {
            std::error_code ec;
            for (fs::directory_iterator it{dir, ec}, end; !ec && it != end; it.increment(ec)) {
                if (Lower(it->path().filename().string()) == want && IsDir(it->path())) {
                    next.push_back(it->path());
                }
            }
        }
        std::sort(next.begin(), next.end());
        level = std::move(next);
        if (level.empty()) {
            break;
        }
    }
    return level;
}

std::string FolderKey(const fs::path& path) {
    std::error_code ec;
    const fs::path real = fs::weakly_canonical(path, ec);
    return (ec ? path.lexically_normal() : real).generic_string();
}

} // namespace Jinx::ContentFinder
