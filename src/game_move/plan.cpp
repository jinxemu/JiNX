// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <system_error>

#include "game_move/game_move.h"
#include "game_move/internal.h"

namespace Jinx::GameMove {

namespace CF = ContentFinder;

std::string Lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

fs::path Key(const fs::path& path) {
    return fs::path{CF::FolderKey(path)};
}

bool Inside(const fs::path& path, const fs::path& base) {
    const fs::path rel = Key(path).lexically_relative(Key(base));
    return !rel.empty() && rel != "." && *rel.begin() != "..";
}

bool SameOrInside(const fs::path& path, const fs::path& base) {
    return Key(path) == Key(base) || Inside(path, base);
}

uint64_t SizeOf(const fs::path& path) {
    std::error_code ec;
    if (fs::is_symlink(path, ec)) {
        return 0;
    }
    if (fs::is_regular_file(path, ec)) {
        const auto size = fs::file_size(path, ec);
        return ec ? 0 : size;
    }
    uint64_t total = 0;
    for (fs::recursive_directory_iterator it{path, ec}, end; !ec && it != end; it.increment(ec)) {
        std::error_code ec2;
        if (it->is_regular_file(ec2) && !it->is_symlink(ec2)) {
            const auto size = it->file_size(ec2);
            total += ec2 ? 0 : size;
        }
    }
    return total;
}

bool Exists(const fs::path& path) {
    std::error_code ec;
    return fs::exists(fs::symlink_status(path, ec));
}

// ---- Which files belong to a title ----

bool IsContainer(const fs::path& path) {
    const std::string ext = Lower(path.extension().string());
    return ext == ".nsp" || ext == ".xci" || ext == ".nsz" || ext == ".xcz";
}

std::optional<uint64_t> ParseTitleId(std::string_view hex) {
    if (hex.size() != 16) {
        return std::nullopt;
    }
    uint64_t value = 0;
    for (const char c : hex) {
        const auto u = static_cast<unsigned char>(c);
        if (!std::isxdigit(u)) {
            return std::nullopt;
        }
        value = (value << 4) |
                static_cast<uint64_t>(std::isdigit(u) ? u - '0' : std::tolower(u) - 'a' + 10);
    }
    return value;
}

std::optional<uint64_t> NameTitleId(std::string_view name) {
    for (std::size_t open = name.find('['); open != std::string_view::npos;
         open = name.find('[', open + 1)) {
        const std::size_t close = name.find(']', open);
        if (close == std::string_view::npos) {
            break;
        }
        if (const auto id = ParseTitleId(name.substr(open + 1, close - open - 1))) {
            return id;
        }
    }
    return std::nullopt;
}

std::vector<uint64_t> TitleIdsOf(const fs::path& file, const Identify& identify) {
    std::vector<uint64_t> ids = identify ? identify(file) : std::vector<uint64_t>{};
    if (ids.empty()) {
        if (const auto id = NameTitleId(file.filename().string())) {
            ids.push_back(*id);
        }
    }
    return ids;
}

std::vector<fs::path> ListContainers(const std::vector<fs::path>& dirs,
                                     const std::atomic_bool* cancel) {
    std::set<std::string> seen;
    std::vector<fs::path> out;
    for (const auto& dir : dirs) {
        std::error_code ec;
        for (fs::recursive_directory_iterator it{dir, ec}, end; !ec && it != end;
             it.increment(ec)) {
            if (cancel && cancel->load()) {
                return {};
            }
            std::error_code ec2;
            if (!IsContainer(it->path()) || !it->is_regular_file(ec2) || it->is_symlink(ec2)) {
                continue;
            }
            if (seen.insert(Key(it->path()).generic_string()).second) {
                out.push_back(it->path().lexically_normal());
            }
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<fs::path> AddOnFiles(const std::vector<fs::path>& candidates, uint64_t title_id,
                                 const Identify& identify) {
    const uint64_t base = BaseTitleId(title_id);
    std::vector<fs::path> out;
    for (const auto& file : candidates) {
        if (!IsContainer(file)) {
            continue;
        }
        // Named for another game: not read at all
        if (const auto named = NameTitleId(file.filename().string());
            named && BaseTitleId(*named) != base) {
            continue;
        }
        const auto ids = TitleIdsOf(file, identify);
        const bool ours = !ids.empty() && std::all_of(ids.begin(), ids.end(), [base](uint64_t id) {
            return BaseTitleId(id) == base && IsAddOnTitle(id);
        });
        if (ours) {
            out.push_back(file);
        }
    }
    return out;
}

// ---- The game, and where it can go ----

namespace {

/// Whether `dir` is the game's own folder (see FindGameItem).
bool OwnFolder(const fs::path& dir, const fs::path& game_file, uint64_t title_id, bool unpacked,
               const std::vector<fs::path>& scan_roots, const std::vector<fs::path>& never,
               const Identify& identify) {
    std::error_code ec;
    if (fs::is_symlink(dir, ec)) {
        return false;
    }
    bool in_root = false;
    for (const auto& root : scan_roots) {
        if (SameOrInside(root, dir)) {
            return false; // a games folder, or a folder holding one
        }
        in_root = in_root || Inside(dir, root);
    }
    for (const auto& place : never) {
        if (!place.empty() && SameOrInside(place, dir)) {
            return false; // home, a drive's root, a standard folder, or above one
        }
    }
    if (!in_root) {
        return false;
    }
    const uint64_t base = BaseTitleId(title_id);
    const fs::path game_key = Key(game_file);
    for (fs::recursive_directory_iterator it{dir, ec}, end; it != end; it.increment(ec)) {
        if (ec) {
            return false;
        }
        const fs::path& path = it->path();
        const fs::path rel = path.lexically_relative(dir);
        const std::string name = Lower(path.filename().string());
        std::error_code ec2;
        const auto status = it->symlink_status(ec2);
        if (ec2 || fs::is_symlink(status)) {
            return false;
        }
        if (fs::is_directory(status)) {
            if (name == "exefs" || name == "romfs") {
                // An unpacked game's own parts, right inside its folder; anywhere else another
                // unpacked game
                if (!unpacked || std::distance(rel.begin(), rel.end()) != 1) {
                    return false;
                }
                it.disable_recursion_pending();
            }
            continue;
        }
        if (!fs::is_regular_file(status)) {
            return false; // a FIFO, socket or device
        }
        if (Key(path) == game_key) {
            continue;
        }
        if (IsContainer(path)) {
            if (const auto named = NameTitleId(path.filename().string());
                named && BaseTitleId(*named) != base) {
                return false;
            }
            const auto ids = TitleIdsOf(path, identify);
            if (ids.empty() || std::any_of(ids.begin(), ids.end(), [base](uint64_t id) {
                    return BaseTitleId(id) != base;
                })) {
                return false;
            }
            continue;
        }
        return false; // anything else, covers and notes too: not only the game in here
    }
    return true;
}

} // namespace

GameItem FindGameItem(const fs::path& game_file, uint64_t title_id,
                      const std::vector<fs::path>& scan_roots, const Identify& identify,
                      const std::vector<fs::path>& never) {
    GameItem game;
    std::error_code ec;
    const fs::path lexical = game_file.lexically_normal();
    if (fs::is_symlink(lexical, ec)) {
        game.file = game.item = lexical;
        game.refusal = Refusal::Link;
        return game;
    }
    // The real folder: a symlinked folder on the way (~/Emulation linked to the card) is followed,
    // so the storage and every path below are judged where the files really are
    const fs::path dir = Key(lexical.parent_path());
    game.file = game.item = dir / lexical.filename();
    const bool unpacked = !IsContainer(game.file) && Lower(game.file.filename().string()) == "main";
    fs::path candidate = dir;
    if (unpacked && Lower(dir.filename().string()) == "exefs" && dir.has_parent_path()) {
        candidate = dir.parent_path(); // the game is the folder above, with its romfs
    }
    if (OwnFolder(candidate, game.file, title_id, unpacked, scan_roots, never, identify)) {
        game.item = candidate;
        game.folder = true;
    } else if (unpacked) {
        game.refusal = Refusal::SharedFolder; // part of an unpacked game would not run
    }
    return game;
}

std::vector<Storage> Storages(const fs::path& home, const std::vector<CF::Drive>& drives) {
    std::vector<Storage> out;
    if (!home.empty()) {
        out.push_back(Storage{"internal storage", home.lexically_normal(), true});
    }
    std::vector<Storage> sd, other;
    std::map<std::string, int> count;
    for (const auto& d : drives) {
        ++count[d.label];
    }
    for (const auto& d : drives) {
        Storage s{d.label, d.root.lexically_normal(), false};
        if (count[d.label] > 1) {
            s.label += " (" + d.root.filename().string() + ")";
        }
        (d.label == "SD card" ? sd : other).push_back(std::move(s));
    }
    const auto by_label = [](const Storage& a, const Storage& b) {
        return a.label != b.label ? a.label < b.label : a.root < b.root;
    };
    std::stable_sort(sd.begin(), sd.end(), by_label);
    std::stable_sort(other.begin(), other.end(), by_label);
    out.insert(out.end(), sd.begin(), sd.end());
    out.insert(out.end(), other.begin(), other.end());
    return out;
}

fs::path StandardFolder(const Storage& storage) {
    fs::path at = storage.root;
    for (const char* part : {"Emulation", "roms", "switch"}) {
        const auto found = CF::ResolveCi(at, {part});
        at = found.empty() ? at / part : found.front();
    }
    return at;
}

int StorageIndexOf(const fs::path& path, const std::vector<Storage>& storages) {
    int best = -1;
    std::size_t best_len = 0;
    int internal = -1;
    for (std::size_t i = 0; i < storages.size(); ++i) {
        const Storage& s = storages[i];
        if (s.internal) {
            internal = static_cast<int>(i);
            continue;
        }
        const std::string root = Key(s.root).generic_string();
        if (SameOrInside(path, s.root) && root.size() > best_len) {
            best = static_cast<int>(i);
            best_len = root.size();
        }
    }
    return best >= 0 ? best : internal;
}

std::vector<Choice> Choices(const GameItem& game, const std::vector<Storage>& storages) {
    std::vector<Choice> out;
    const int current = StorageIndexOf(game.item, storages);
    for (std::size_t i = 0; i < storages.size(); ++i) {
        if (static_cast<int>(i) == current) {
            continue;
        }
        const fs::path folder = StandardFolder(storages[i]);
        if (StorageIndexOf(folder, storages) != static_cast<int>(i) ||
            SameOrInside(folder, game.item)) {
            continue;
        }
        out.push_back(Choice{storages[i].internal ? std::string{"Move to internal storage"}
                                                  : "Move to " + storages[i].label,
                             i, false, folder});
    }
    if (current >= 0) {
        const fs::path folder = StandardFolder(storages[static_cast<std::size_t>(current)]);
        if (StorageIndexOf(folder, storages) == current && !Inside(game.item, folder) &&
            !SameOrInside(folder, game.item)) {
            out.push_back(Choice{"Move to the standard folder", static_cast<std::size_t>(current),
                                 true, folder});
        }
    }
    return out;
}

// ---- The plan ----

namespace {

/// "name (2).ext" (a file) or "name (2)" (a folder): the first that is neither on disk nor taken.
fs::path FreeName(const fs::path& to, bool folder, const std::set<fs::path>& taken) {
    const std::string stem = folder ? to.filename().string() : to.stem().string();
    const std::string ext = folder ? std::string{} : to.extension().string();
    for (int n = 2;; ++n) {
        fs::path candidate = to.parent_path() / (stem + " (" + std::to_string(n) + ")" + ext);
        if (!Exists(candidate) && !taken.contains(candidate)) {
            return candidate;
        }
    }
}

bool IsAddOnFolderName(const std::string& name) {
    const std::string lower = Lower(name);
    return lower == "update" || lower == "updates" || lower == "dlc" || lower == "dlcs" ||
           lower == "aoc";
}

} // namespace

Plan MakePlan(const GameItem& game, const std::vector<fs::path>& add_ons, const fs::path& folder) {
    Plan plan;
    plan.folder = folder.lexically_normal();
    std::set<fs::path> taken;
    Item game_item{game.item, plan.folder / game.item.filename(), game.folder, true, false,
                   SizeOf(game.item)};
    taken.insert(game_item.to);

    const fs::path root = game.item.parent_path();
    std::vector<Item> extras;
    std::set<std::string> seen{Key(game.file).generic_string()};
    for (const auto& file : add_ons) {
        if (!seen.insert(Key(file).generic_string()).second ||
            (game.folder && Inside(file, game.item)) || Inside(file, plan.folder)) {
            continue;
        }
        fs::path rel;
        if (Inside(file, root)) {
            rel = Key(file).lexically_relative(Key(root));
        } else if (IsAddOnFolderName(file.parent_path().filename().string())) {
            rel = file.parent_path().filename() / file.filename();
        } else {
            rel = file.filename();
        }
        // In its real folder, like the game (symlinked folders on the way followed)
        const fs::path from = Key(file.parent_path()) / file.filename();
        Item item{from, plan.folder / rel, false, false, false, SizeOf(from)};
        if (taken.contains(item.to)) {
            item.to = FreeName(item.to, false, taken);
        }
        taken.insert(item.to);
        extras.push_back(std::move(item));
    }
    std::stable_sort(extras.begin(), extras.end(),
                     [](const Item& a, const Item& b) { return a.bytes < b.bytes; });
    plan.items = std::move(extras);
    plan.items.push_back(std::move(game_item));
    for (const auto& item : plan.items) {
        plan.bytes += item.bytes;
    }
    const Item& g = plan.items.back();
    plan.new_game_file = game.folder ? g.to / Key(game.file).lexically_relative(Key(game.item))
                                     : g.to;
    return plan;
}

std::vector<std::size_t> Clashes(const Plan& plan) {
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < plan.items.size(); ++i) {
        if (Exists(plan.items[i].to)) {
            out.push_back(i);
        }
    }
    return out;
}

void ResolveClashes(Plan& plan, ClashChoice choice) {
    std::set<fs::path> taken;
    for (const auto& item : plan.items) {
        taken.insert(item.to);
    }
    for (auto& item : plan.items) {
        if (!Exists(item.to)) {
            continue;
        }
        if (choice == ClashChoice::Replace && !item.folder) {
            item.replace = true;
            continue;
        }
        const fs::path old_to = item.to;
        item.to = FreeName(item.to, item.folder, taken);
        taken.insert(item.to);
        if (item.game) {
            plan.new_game_file =
                item.folder ? item.to / plan.new_game_file.lexically_relative(old_to) : item.to;
        }
    }
}

uint64_t SpaceNeeded(uint64_t bytes) {
    return bytes + std::max<uint64_t>(uint64_t{256} << 20, bytes / 100);
}

std::optional<fs::path> MovedPath(const fs::path& path,
                                  const std::vector<std::pair<fs::path, fs::path>>& moves) {
    const fs::path p = path.lexically_normal();
    for (const auto& [from, to] : moves) {
        const fs::path f = from.lexically_normal();
        if (p == f) {
            return to;
        }
        const fs::path rel = p.lexically_relative(f);
        if (!rel.empty() && rel != "." && *rel.begin() != "..") {
            return to / rel;
        }
    }
    // The same places reached through a link (~/Emulation linked to the card)
    for (const auto& [from, to] : moves) {
        if (Key(p) == Key(from)) {
            return to;
        }
        if (Inside(p, from)) {
            return to / Key(p).lexically_relative(Key(from));
        }
    }
    return std::nullopt;
}

} // namespace Jinx::GameMove
