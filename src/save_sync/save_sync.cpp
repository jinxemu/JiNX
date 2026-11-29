// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <system_error>

#if !defined(_WIN32)
#include <unistd.h>
#endif

#include "content_finder/content_finder.h"
#include "save_sync/save_sync.h"

namespace Jinx::SaveSync {

namespace {

namespace CF = Jinx::ContentFinder;

constexpr char kClassicSpace[] = "0000000000000000";
constexpr char kWorkDir[] = ".JiNX-sync";

std::string Hex16(uint64_t v) {
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llX", static_cast<unsigned long long>(v));
    return buf;
}

bool IsHex32(const std::string& s) {
    return s.size() == 32 &&
           std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isxdigit(c); });
}

std::string Upper(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return s;
}

std::string Lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool IsDir(const fs::path& p) {
    std::error_code ec;
    return fs::is_directory(p, ec);
}

bool SameFolder(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    return fs::equivalent(a, b, ec) || CF::FolderKey(a) == CF::FolderKey(b);
}

/// The existing folder nand/parts..., names matched case-insensitively; empty when there is none.
fs::path FindCi(const fs::path& nand, const std::vector<std::string>& parts) {
    std::vector<std::string_view> views(parts.begin(), parts.end());
    const auto found = CF::ResolveCi(nand, views);
    return found.empty() ? fs::path{} : found.front();
}

std::vector<std::string> NewerParts(const std::string& profile, uint64_t title_id) {
    const std::string title = Hex16(title_id & ~uint64_t{0xFF});
    if (profile == kDeviceProfile) {
        return {"user", "save", "device", title, "0"};
    }
    return {"user", "save", "account", RawFromClassic(profile), title, "0"};
}

std::vector<std::string> ClassicParts(const std::string& profile, uint64_t title_id) {
    return {"user", "save", kClassicSpace, profile, Hex16(title_id)};
}

std::vector<fs::path> Children(const fs::path& dir) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (fs::directory_iterator it{dir, ec}, end; !ec && it != end; it.increment(ec)) {
        out.push_back(it->path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

// ---- Folder contents ----

struct Info {
    bool ok = true;
    std::size_t files = 0;
    fs::file_time_type newest = fs::file_time_type::min();
    std::string error;
};

/// The files of a save folder and its latest file write. A symlink or a special file makes it
/// not ok: a save holds only folders and files, and following a link could copy anything.
Info ReadInfo(const fs::path& dir) {
    Info info;
    std::error_code ec;
    for (fs::recursive_directory_iterator it{dir, ec}, end; it != end; it.increment(ec)) {
        if (ec) {
            break;
        }
        const auto status = it->symlink_status(ec);
        if (ec) {
            break;
        }
        if (fs::is_directory(status)) {
            continue;
        }
        if (!fs::is_regular_file(status)) {
            info.ok = false;
            info.error = "not a file or folder: " + it->path().string();
            return info;
        }
        const auto time = it->last_write_time(ec);
        if (ec) {
            break;
        }
        ++info.files;
        info.newest = std::max(info.newest, time);
    }
    if (ec) {
        info.ok = false;
        info.error = "cannot read " + dir.string() + ": " + ec.message();
    }
    return info;
}

/// relative path -> size (-1 for a folder).
std::map<std::string, long long> Listing(const fs::path& dir, std::string& error) {
    std::map<std::string, long long> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it{dir, ec}, end; it != end; it.increment(ec)) {
        if (ec) {
            break;
        }
        const auto rel = it->path().lexically_relative(dir).generic_string();
        const auto status = it->symlink_status(ec);
        if (ec) {
            break;
        }
        if (fs::is_directory(status)) {
            out[rel] = -1;
        } else {
            const auto size = it->file_size(ec);
            if (ec) {
                break;
            }
            out[rel] = static_cast<long long>(size);
        }
    }
    if (ec) {
        error = "cannot read " + dir.string() + ": " + ec.message();
    }
    return out;
}

bool SameBytes(const fs::path& a, const fs::path& b) {
    std::ifstream fa{a, std::ios::binary};
    std::ifstream fb{b, std::ios::binary};
    if (!fa || !fb) {
        return false;
    }
    std::array<char, 64 * 1024> ba{};
    std::array<char, 64 * 1024> bb{};
    while (fa && fb) {
        fa.read(ba.data(), ba.size());
        fb.read(bb.data(), bb.size());
        if (fa.gcount() != fb.gcount() ||
            !std::equal(ba.begin(), ba.begin() + fa.gcount(), bb.begin())) {
            return false;
        }
    }
    return fa.eof() && fb.eof();
}

/// Empty when `copy` holds the same folders and files, of the same sizes, as `original` (and,
/// with `bytes`, the same contents).
std::string Verify(const fs::path& original, const fs::path& copy, bool bytes) {
    std::string error;
    const auto a = Listing(original, error);
    if (!error.empty()) {
        return error;
    }
    const auto b = Listing(copy, error);
    if (!error.empty()) {
        return error;
    }
    if (a != b) {
        return "the copy in " + copy.string() + " differs from " + original.string();
    }
    if (bytes) {
        for (const auto& [rel, size] : a) {
            if (size >= 0 && !SameBytes(original / rel, copy / rel)) {
                return "the copy of " + (original / rel).string() + " differs";
            }
        }
    }
    return {};
}

/// Copies the folder `from` to the new folder `to` (which must not exist), keeping file times so
/// the copy is exactly as new as its source. Only reads `from`.
std::string CopyTree(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    if (fs::exists(to, ec)) {
        return "already exists: " + to.string();
    }
    fs::create_directories(to, ec);
    if (ec) {
        return "cannot make " + to.string() + ": " + ec.message();
    }
    for (fs::recursive_directory_iterator it{from, ec}, end; it != end; it.increment(ec)) {
        if (ec) {
            break;
        }
        const fs::path dest = to / it->path().lexically_relative(from);
        const auto status = it->symlink_status(ec);
        if (ec) {
            break;
        }
        if (fs::is_directory(status)) {
            fs::create_directory(dest, ec);
        } else if (fs::is_regular_file(status)) {
            fs::copy_file(it->path(), dest, fs::copy_options::none, ec);
            if (!ec) {
                const auto time = it->last_write_time(ec);
                if (!ec) {
                    fs::last_write_time(dest, time, ec);
                }
            }
        } else {
            return "not a file or folder: " + it->path().string();
        }
        if (ec) {
            return "cannot copy " + it->path().string() + ": " + ec.message();
        }
    }
    if (ec) {
        return "cannot read " + from.string() + ": " + ec.message();
    }
    return {};
}

/// `base`, else `base`-2, -3, ...: a name not taken yet.
fs::path FreePath(const fs::path& base) {
    std::error_code ec;
    fs::path p = base;
    for (int n = 2; fs::exists(p, ec) || ec; ++n) {
        p = base;
        p += "-" + std::to_string(n);
        ec.clear();
    }
    return p;
}

std::string SafeName(const std::string& s) {
    std::string out;
    for (const unsigned char c : s) {
        out.push_back(std::isalnum(c) || c == '-' || c == '.' ? static_cast<char>(c) : '_');
    }
    return out.empty() ? std::string{"unknown"} : out;
}

std::string NowStamp() {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
#if defined(_WIN32)
    gmtime_s(&tm, &now);
#else
    gmtime_r(&now, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y%m%dT%H%M%SZ", &tm);
    return buf;
}

std::string JsonString(const std::string& s) {
    std::string out = "\"";
    for (const unsigned char c : s) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
    }
    return out + "\"";
}

/// One line per copy or failure (JSON Lines): for the Library to tell the user once.
void WriteNote(const fs::path& data_dir, const std::string& stamp, uint64_t title_id,
               const Item& item, const std::string& from_label, const std::string& to_label) {
    std::error_code ec;
    fs::create_directories(data_dir, ec);
    std::ofstream out{data_dir / "save-notes.json", std::ios::app | std::ios::binary};
    out << "{\"time\":" << JsonString(stamp) << ",\"title\":" << JsonString(Hex16(title_id))
        << ",\"profile\":" << JsonString(item.profile) << ",\"result\":"
        << JsonString(item.action == Item::Action::Copied ? "copied" : "failed")
        << ",\"from_where\":" << JsonString(from_label) << ",\"to_where\":" << JsonString(to_label)
        << ",\"from\":" << JsonString(item.from.string()) << ",\"to\":" << JsonString(item.to.string())
        << ",\"backup\":" << JsonString(item.backup.string())
        << ",\"replaced\":" << JsonString(item.replaced.string())
        << ",\"error\":" << JsonString(item.error) << "}\n";
}

std::map<std::string, std::string> ParseFlatJson(std::string_view line);

struct Copy {
    const Root* root;
    fs::path path;
    Info info;
};

/// Puts `best` in the target's place for one profile. Each step is checked before the next; on a
/// failure what was there stays (or is put back), and nothing is removed.
void Replace(const Options& o, const std::string& stamp, const Copy& best, const Copy& target,
             bool target_exists, Item& item) {
    const std::string title = Hex16(o.title_id);
    std::error_code ec;
    item.from = best.path;
    item.to = target.path;

    // 1. The target's copy, backed up and verified byte for byte
    if (target_exists) {
        const fs::path backup = FreePath(o.data_dir / "save-backups" / title / item.profile /
                                         (stamp + "-" + SafeName(o.target.label)));
        std::string error = CopyTree(target.path, backup);
        if (error.empty()) {
            error = Verify(target.path, backup, true);
        }
        if (!error.empty()) {
            item.error = "backup failed, nothing changed: " + error;
            return;
        }
        item.backup = backup;
    }

    // 2. The newest copy, next to the target's (same file system: the rename below is atomic)
    const fs::path work = o.target.nand / kWorkDir;
    const fs::path temp = FreePath(work / ("tmp-" + title + "-" + item.profile + "-" + stamp));
    fs::create_directories(work, ec);
    std::string error = ec ? "cannot make " + work.string() + ": " + ec.message() : CopyTree(best.path, temp);
    if (error.empty()) {
        error = Verify(best.path, temp, true);
    }
    if (!error.empty()) {
        item.error = "copy failed, nothing changed: " + error;
        return;
    }

    // 3. The target's copy moved aside (kept, never removed), then the new one renamed in
    if (target_exists) {
        const fs::path aside = FreePath(work / "replaced" / title / item.profile / stamp);
        fs::create_directories(aside.parent_path(), ec);
        if (!ec) {
            fs::rename(target.path, aside, ec);
        }
        if (ec) {
            item.error = "cannot move the old save aside, nothing changed: " + ec.message();
            return;
        }
        item.replaced = aside;
    }
    fs::create_directories(target.path.parent_path(), ec);
    if (!ec) {
        fs::rename(temp, target.path, ec);
    }
    if (ec) {
        item.error = "cannot put the new save in place: " + ec.message();
        if (target_exists) {
            std::error_code back_ec;
            fs::rename(item.replaced, target.path, back_ec);
            item.error += back_ec ? "; the old save is in " + item.replaced.string() +
                                        " (could not go back: " + back_ec.message() + ")"
                                  : "; the old save was put back";
            if (!back_ec) {
                item.replaced.clear();
            }
        }
        return;
    }
    if (const auto check = Verify(best.path, target.path, false); !check.empty()) {
        item.error = "the save in place does not match its source: " + check;
        return;
    }
    item.action = Item::Action::Copied;
}

} // namespace

std::string ClassicFromRaw(const std::string& raw) {
    if (!IsHex32(raw)) {
        return {};
    }
    // RawString is the 16 bytes in order; the classic name is the two little-endian u64 halves
    // printed high first, i.e. the bytes reversed
    std::string out;
    for (int i = 15; i >= 0; --i) {
        out += raw.substr(static_cast<std::size_t>(i) * 2, 2);
    }
    return Upper(out);
}

std::string RawFromClassic(const std::string& classic) {
    if (!IsHex32(classic)) {
        return {};
    }
    std::string out;
    for (int i = 15; i >= 0; --i) {
        out += classic.substr(static_cast<std::size_t>(i) * 2, 2);
    }
    return Lower(out);
}

fs::path ClassicPath(const fs::path& nand, const std::string& profile, uint64_t title_id) {
    fs::path p = nand;
    for (const auto& part : ClassicParts(profile, title_id)) {
        p /= part;
    }
    return p;
}

fs::path NewerPath(const fs::path& nand, const std::string& profile, uint64_t title_id) {
    fs::path p = nand;
    for (const auto& part : NewerParts(profile, title_id)) {
        p /= part;
    }
    return p;
}

fs::path EffectivePath(const fs::path& nand, const std::string& profile, uint64_t title_id) {
    if (auto newer = FindCi(nand, NewerParts(profile, title_id)); !newer.empty()) {
        return newer;
    }
    if (auto classic = FindCi(nand, ClassicParts(profile, title_id)); !classic.empty()) {
        return classic;
    }
    return ClassicPath(nand, profile, title_id);
}

std::vector<std::string> ProfilesWithSave(const fs::path& nand, uint64_t title_id) {
    std::set<std::string> out;
    const std::string title = Hex16(title_id);
    const std::string newer_title = Hex16(title_id & ~uint64_t{0xFF});
    for (const auto& dir : Children(FindCi(nand, {"user", "save", kClassicSpace}))) {
        const std::string name = Upper(dir.filename().string());
        if (IsHex32(name) && !FindCi(dir, {title}).empty()) {
            out.insert(name);
        }
    }
    for (const auto& dir : Children(FindCi(nand, {"user", "save", "account"}))) {
        const std::string classic = ClassicFromRaw(dir.filename().string());
        if (!classic.empty() && !FindCi(dir, {newer_title, "0"}).empty()) {
            out.insert(classic);
        }
    }
    if (!FindCi(nand, {"user", "save", "device", newer_title, "0"}).empty()) {
        out.insert(kDeviceProfile);
    }
    return {out.begin(), out.end()};
}

bool PrepareWritable(const fs::path& nand) {
    std::error_code ec;
    fs::create_directories(nand, ec);
    if (ec || !IsDir(nand)) {
        return false;
    }
#if !defined(_WIN32)
    // Also EROFS: a card mounted read-only
    return ::access(nand.c_str(), W_OK) == 0;
#else
    return true;
#endif
}

int Result::Copied() const {
    return static_cast<int>(std::count_if(items.begin(), items.end(), [](const Item& i) {
        return i.action == Item::Action::Copied;
    }));
}

int Result::Failed() const {
    return static_cast<int>(std::count_if(items.begin(), items.end(), [](const Item& i) {
        return i.action == Item::Action::Failed;
    }));
}

namespace {

/// The target first (on equal times its copy stays), then the other roots, each folder once.
std::vector<Root> Ordered(const Root& target, const std::vector<Root>& roots) {
    std::vector<Root> out{target};
    for (const auto& r : roots) {
        if (!r.nand.empty() && std::none_of(out.begin(), out.end(), [&](const Root& k) {
                return SameFolder(k.nand, r.nand);
            })) {
            out.push_back(r);
        }
    }
    return out;
}

/// Which copy of one profile's save the target should hold. `roots` is Ordered().
struct Choice {
    Copy target;
    bool target_exists = false;
    std::optional<Copy> best; ///< the newest readable copy with files (may be the target's)
    bool replace = false;     ///< best is another root's and newer: it goes into the target
};

Choice Choose(uint64_t title_id, const std::string& profile, const std::vector<Root>& roots) {
    Choice c;
    c.target = Copy{&roots.front(), EffectivePath(roots.front().nand, profile, title_id), {}};
    c.target_exists = IsDir(c.target.path);
    if (c.target_exists) {
        c.target.info = ReadInfo(c.target.path);
    }
    std::vector<Copy> copies{c.target};
    for (std::size_t i = 1; i < roots.size(); ++i) {
        const fs::path path = EffectivePath(roots[i].nand, profile, title_id);
        if (IsDir(path)) {
            copies.push_back(Copy{&roots[i], path, ReadInfo(path)});
        }
    }
    std::size_t best = copies.size();
    for (std::size_t i = 0; i < copies.size(); ++i) {
        const auto& k = copies[i];
        // A copy that cannot be read fully, or holds no files, is never the one used
        if (k.info.ok && k.info.files > 0 &&
            (best == copies.size() || k.info.newest > copies[best].info.newest)) {
            best = i;
        }
    }
    if (best == copies.size()) {
        return c;
    }
    c.best = copies[best];
    const bool target_has_files = c.target_exists && c.target.info.ok && c.target.info.files > 0;
    c.replace = best != 0 && c.target.info.ok &&
                (!target_has_files ||
                 copies[best].info.newest >
                     c.target.info.newest + std::chrono::seconds{kTimeSlackSeconds});
    return c;
}

} // namespace

// ---- Pins: a save the user chose stays until the game writes to it ----

uint64_t ContentHash(const fs::path& dir) {
    // FNV-1a 64 over each file's relative path, size and bytes, in path order: it only has to
    // tell "the same save" from "the game wrote to it"
    uint64_t h = 1469598103934665603ULL;
    const auto mix = [&h](const char* data, std::size_t n) {
        for (std::size_t i = 0; i < n; ++i) {
            h ^= static_cast<unsigned char>(data[i]);
            h *= 1099511628211ULL;
        }
    };
    std::string error;
    const auto listing = Listing(dir, error);
    if (!error.empty() || !IsDir(dir)) {
        return 0;
    }
    for (const auto& [rel, size] : listing) {
        mix(rel.data(), rel.size() + 1);
        const std::string sz = std::to_string(size);
        mix(sz.data(), sz.size() + 1);
        if (size < 0) {
            continue;
        }
        std::ifstream in{dir / rel, std::ios::binary};
        std::array<char, 64 * 1024> buf{};
        while (in) {
            in.read(buf.data(), buf.size());
            mix(buf.data(), static_cast<std::size_t>(in.gcount()));
        }
    }
    return h == 0 ? 1 : h;
}

namespace {

fs::path PinsFile(const fs::path& data_dir) {
    return data_dir / "save-pins.json";
}

std::string HashText(uint64_t h) {
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
    return buf;
}

} // namespace

std::vector<Pin> ReadPins(const fs::path& data_dir) {
    std::vector<Pin> out;
    std::ifstream in{PinsFile(data_dir), std::ios::binary};
    for (std::string line; std::getline(in, line);) {
        const auto f = ParseFlatJson(line);
        const auto get = [&f](const char* k) {
            const auto it = f.find(k);
            return it == f.end() ? std::string{} : it->second;
        };
        if (!f.empty() && !get("title").empty()) {
            out.push_back(Pin{get("title"), get("profile"), fs::path{get("root")}, get("hash"), get("time")});
        }
    }
    return out;
}

bool WritePins(const fs::path& data_dir, const std::vector<Pin>& pins) {
    // A whole new file renamed over the old one: never half a list of pins
    std::error_code ec;
    fs::create_directories(data_dir, ec);
    const fs::path file = PinsFile(data_dir);
    fs::path temp = file;
    temp += ".part";
    {
        std::ofstream out{temp, std::ios::binary | std::ios::trunc};
        for (const auto& p : pins) {
            out << "{\"title\":" << JsonString(p.title) << ",\"profile\":" << JsonString(p.profile)
                << ",\"root\":" << JsonString(p.root.string()) << ",\"hash\":" << JsonString(p.hash)
                << ",\"time\":" << JsonString(p.time) << "}\n";
        }
        if (!out.flush()) {
            return false;
        }
    }
    fs::rename(temp, file, ec);
    return !ec;
}

namespace {

/// Whether a pin keeps the target's copy of this save: one for this title and profile on this
/// root, and the copy is still exactly the chosen one. A pin that no longer holds (the game
/// wrote to the save, or it is gone) is dropped when `drop` is set; only the pin, never a file.
bool PinHolds(const fs::path& data_dir, uint64_t title_id, const std::string& profile,
              const fs::path& target_nand, const fs::path& target_path, bool drop) {
    if (data_dir.empty()) {
        return false;
    }
    auto pins = ReadPins(data_dir);
    const std::string title = Hex16(title_id);
    const auto it = std::find_if(pins.begin(), pins.end(), [&](const Pin& p) {
        return Upper(p.title) == title && Upper(p.profile) == profile &&
               SameFolder(p.root, target_nand);
    });
    if (it == pins.end()) {
        return false;
    }
    if (IsDir(target_path) && it->hash == HashText(ContentHash(target_path))) {
        return true;
    }
    if (drop) {
        pins.erase(it);
        WritePins(data_dir, pins);
    }
    return false;
}

} // namespace

Result Sync(const Options& o) {
    Result result;
    if (o.title_id == 0 || o.target.nand.empty()) {
        return result;
    }
    const std::string stamp = o.stamp.empty() ? NowStamp() : o.stamp;
    const auto roots = Ordered(o.target, o.roots);
    std::set<std::string> profiles;
    for (const auto& r : roots) {
        for (auto& p : ProfilesWithSave(r.nand, o.title_id)) {
            profiles.insert(std::move(p));
        }
    }

    for (const auto& profile : profiles) {
        Item item;
        item.profile = profile;
        const Choice c = Choose(o.title_id, profile, roots);
        // A save the user chose stays, even when older, until the game writes to it
        if (PinHolds(o.data_dir, o.title_id, profile, o.target.nand, c.target.path, true)) {
            result.items.push_back(std::move(item)); // Kept, no note
            continue;
        }
        if (c.target_exists && !c.target.info.ok) {
            item.action = Item::Action::Failed;
            item.error = "the save in place cannot be read, nothing changed: " + c.target.info.error;
            WriteNote(o.data_dir, stamp, o.title_id, item, {}, o.target.label);
            result.items.push_back(std::move(item));
            continue;
        }
        if (!c.replace) {
            result.items.push_back(std::move(item)); // Kept
            continue;
        }
        Replace(o, stamp, *c.best, c.target, c.target_exists, item);
        if (item.action != Item::Action::Copied) {
            item.action = Item::Action::Failed;
        }
        WriteNote(o.data_dir, stamp, o.title_id, item, c.best->root->label, o.target.label);
        result.items.push_back(std::move(item));
    }
    return result;
}

std::optional<InUse> CopyInUse(uint64_t title_id, const std::string& profile, const Root& target,
                               const std::vector<Root>& roots, const fs::path& data_dir) {
    const auto ordered = Ordered(target, roots);
    const Choice c = Choose(title_id, profile, ordered);
    if (c.target_exists && PinHolds(data_dir, title_id, profile, target.nand, c.target.path, false)) {
        return InUse{c.target.path, *c.target.root, true};
    }
    if (c.target_exists && !c.target.info.ok) {
        // The game opens it as it is; Sync leaves it alone
        return InUse{c.target.path, *c.target.root, true};
    }
    if (c.replace) {
        return InUse{c.best->path, *c.best->root, false};
    }
    if (c.target_exists && c.target.info.files > 0) {
        return InUse{c.target.path, *c.target.root, true};
    }
    return std::nullopt;
}

bool IsWritable(const fs::path& dir) {
    if (!IsDir(dir)) {
        return false;
    }
#if !defined(_WIN32)
    return ::access(dir.c_str(), W_OK) == 0;
#else
    return true;
#endif
}

Place FindPlace(const fs::path& game_file, const fs::path& own_nand,
                const ContentFinder::Env& env, const std::vector<ContentFinder::Drive>& drives) {
    const auto found = CF::FindSaveRoots(env, drives, own_nand);
    const auto target = CF::SaveRootForGame(game_file, found, drives, own_nand);
    Place place;
    place.target = Root{target.nand, target.where, target.emulator};
    place.on_drive = target.on_drive;
    place.create = target.create;
    for (const auto& r : found) {
        place.roots.push_back(Root{r.nand, r.where, r.emulator});
    }
    return place;
}

Place UsablePlace(Place place, const fs::path& own_nand, bool make) {
    if (!place.on_drive) {
        return place;
    }
    const bool usable = make ? PrepareWritable(place.target.nand)
                             : !place.create && IsWritable(place.target.nand);
    if (!usable) {
        place.target = Root{own_nand, "internal storage", "JiNX"};
        place.on_drive = false;
        place.create = false;
    }
    return place;
}

void MarkNewest(const fs::path& dir) {
    const auto now = fs::file_time_type::clock::now();
    std::error_code ec;
    for (fs::recursive_directory_iterator it{dir, ec}, end; !ec && it != end; it.increment(ec)) {
        std::error_code file_ec;
        if (it->is_regular_file(file_ec)) {
            fs::last_write_time(it->path(), now, file_ec);
        }
    }
}

// ---- Notes ----

namespace {

/// The "key":"value" pairs of one note line (string values only, as WriteNote writes them).
std::map<std::string, std::string> ParseFlatJson(std::string_view line) {
    std::map<std::string, std::string> out;
    std::size_t i = 0;
    const auto read_string = [&](std::string& s) {
        if (i >= line.size() || line[i] != '"') {
            return false;
        }
        ++i;
        while (i < line.size() && line[i] != '"') {
            char ch = line[i++];
            if (ch == '\\' && i < line.size()) {
                const char e = line[i++];
                switch (e) {
                case 'n': ch = '\n'; break;
                case 'r': ch = '\r'; break;
                case 't': ch = '\t'; break;
                case 'u': {
                    if (i + 4 > line.size()) {
                        return false;
                    }
                    ch = static_cast<char>(std::stoi(std::string{line.substr(i, 4)}, nullptr, 16));
                    i += 4;
                    break;
                }
                default: ch = e; break;
                }
            }
            s.push_back(ch);
        }
        if (i >= line.size()) {
            return false;
        }
        ++i;
        return true;
    };
    const auto skip = [&] {
        while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i]))) {
            ++i;
        }
    };
    skip();
    if (i >= line.size() || line[i] != '{') {
        return {};
    }
    ++i;
    while (true) {
        skip();
        std::string key;
        std::string value;
        if (!read_string(key)) {
            return {};
        }
        skip();
        if (i >= line.size() || line[i] != ':') {
            return {};
        }
        ++i;
        skip();
        if (!read_string(value)) {
            return {};
        }
        out[key] = value;
        skip();
        if (i < line.size() && line[i] == ',') {
            ++i;
            continue;
        }
        if (i < line.size() && line[i] == '}') {
            return out;
        }
        return {};
    }
}

} // namespace

NotesRead ReadNotes(const fs::path& file, std::uint64_t from) {
    NotesRead out;
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    if (ec) {
        out.end = 0;
        return out;
    }
    // A file shorter than what was seen was started again: read it all
    if (from > size) {
        from = 0;
    }
    out.end = from;
    std::ifstream in{file, std::ios::binary};
    in.seekg(static_cast<std::streamoff>(from));
    std::string text{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
    std::size_t at = 0;
    while (true) {
        const auto nl = text.find('\n', at);
        if (nl == std::string::npos) {
            break; // a line still being written is read next time
        }
        const auto fields = ParseFlatJson(std::string_view{text}.substr(at, nl - at));
        at = nl + 1;
        out.end = from + at;
        if (fields.empty()) {
            continue;
        }
        const auto get = [&fields](const char* k) {
            const auto it = fields.find(k);
            return it == fields.end() ? std::string{} : it->second;
        };
        Note n;
        n.time = get("time");
        n.title = get("title");
        n.profile = get("profile");
        n.result = get("result");
        n.from_where = get("from_where");
        n.to_where = get("to_where");
        n.from = get("from");
        n.to = get("to");
        n.backup = get("backup");
        n.replaced = get("replaced");
        n.error = get("error");
        out.notes.push_back(std::move(n));
    }
    return out;
}

// ---- Every copy of a save, for the user to choose from ----

namespace {

int64_t UnixSeconds(fs::file_time_type t) {
    // file_clock's epoch is not 1970 everywhere: go through "now" on both clocks
    const auto file_now = fs::file_time_type::clock::now();
    const auto sys_now = std::chrono::system_clock::now();
    const auto sys = sys_now + std::chrono::duration_cast<std::chrono::system_clock::duration>(t - file_now);
    return std::chrono::duration_cast<std::chrono::seconds>(sys.time_since_epoch()).count();
}

bool IsHex16(const std::string& s) {
    return s.size() == 16 &&
           std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isxdigit(c); });
}

} // namespace

std::map<std::string, std::string> ReadProfileNames(const fs::path& nand) {
    std::map<std::string, std::string> names;
    const fs::path avators = FindCi(nand, {"system", "save", "8000000000000010", "su", "avators"});
    if (avators.empty()) {
        return names;
    }
    std::ifstream in(avators / "profiles.dat", std::ios::binary);
    if (!in) {
        return names;
    }
    std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    constexpr std::size_t kHeader = 0x10, kEntry = 0xC8, kUsers = 8, kName = 0x28, kNameSize = 0x20;
    for (std::size_t i = 0; i < kUsers; ++i) {
        const std::size_t at = kHeader + i * kEntry;
        if (at + kEntry > data.size()) {
            break;
        }
        // The folder name is the UUID's 16 bytes printed in reverse order (see ClassicFromRaw)
        static const char* const hex = "0123456789ABCDEF";
        std::string folder;
        bool zero = true;
        for (int b = 15; b >= 0; --b) {
            const auto byte = static_cast<unsigned char>(data[at + static_cast<std::size_t>(b)]);
            zero = zero && byte == 0;
            folder += hex[byte >> 4];
            folder += hex[byte & 0xF];
        }
        if (zero) {
            continue;
        }
        std::string name = data.substr(at + kName, kNameSize);
        name = name.substr(0, name.find('\0'));
        if (!name.empty()) {
            names.emplace(folder, name);
        }
    }
    return names;
}

std::vector<Candidate> ListCopies(uint64_t title_id, const std::string& profile,
                                  const Place& place, const fs::path& data_dir) {
    std::vector<Candidate> out;
    const std::string title = Hex16(title_id);
    const auto in_use = CopyInUse(title_id, profile, place.target, place.roots, data_dir);
    const auto add = [&](Candidate::Kind kind, const fs::path& path, const std::string& where,
                         const std::string& emulator, const std::string& owner) {
        if (std::any_of(out.begin(), out.end(),
                        [&](const Candidate& c) { return SameFolder(c.path, path); })) {
            return;
        }
        const Info info = ReadInfo(path);
        if (!info.ok || info.files == 0) {
            return; // nothing a game could load
        }
        Candidate c;
        c.kind = kind;
        c.path = path;
        c.where = where;
        c.emulator = emulator;
        c.profile = owner;
        c.other_profile = owner != profile;
        c.in_use = in_use && SameFolder(in_use->path, path);
        c.files = info.files;
        c.newest = info.newest;
        std::string error;
        for (const auto& [rel, size] : Listing(path, error)) {
            c.bytes += size > 0 ? static_cast<uint64_t>(size) : 0;
        }
        out.push_back(std::move(c));
    };

    // The save roots (every profile), then the copies Sync moved aside in them
    const auto roots = Ordered(place.target, place.roots);
    for (const auto& r : roots) {
        for (const auto& owner : ProfilesWithSave(r.nand, title_id)) {
            add(Candidate::Kind::Save, EffectivePath(r.nand, owner, title_id), r.label, r.emulator, owner);
        }
    }
    for (const auto& r : roots) {
        for (const auto& owner_dir : Children(FindCi(r.nand, {kWorkDir, "replaced", title}))) {
            const std::string owner = Upper(owner_dir.filename().string());
            if (!IsHex32(owner)) {
                continue;
            }
            for (const auto& dir : Children(owner_dir)) {
                add(Candidate::Kind::Replaced, dir, r.label, r.emulator, owner);
            }
        }
    }
    // JiNX's backups: Sync's folders, and the save views' ZIPs ("<title> <8 digits> <date>.zip")
    if (!data_dir.empty()) {
        for (const auto& owner_dir : Children(FindCi(data_dir, {"save-backups", title}))) {
            const std::string owner = Upper(owner_dir.filename().string());
            if (!IsHex32(owner)) {
                continue;
            }
            for (const auto& dir : Children(owner_dir)) {
                add(Candidate::Kind::Backup, dir, "backup", {}, owner);
            }
        }
        for (const auto& zip : Children(data_dir / "save-backups")) {
            const std::string name = zip.filename().string();
            std::error_code ec;
            if (Lower(zip.extension().string()) != ".zip" || !fs::is_regular_file(zip, ec) ||
                name.size() < 26 || !IsHex16(name.substr(0, 16)) ||
                Upper(name.substr(0, 16)) != title || name[16] != ' ') {
                continue;
            }
            // The 8 digits name the profile; recovered ZIPs of a whole folder may lack them
            const std::string tag = Upper(name.substr(17, 8));
            Candidate c;
            c.kind = Candidate::Kind::BackupZip;
            c.path = zip;
            c.where = "backup";
            c.profile = profile.compare(0, 8, tag) == 0 ? profile : tag;
            c.other_profile = c.profile != profile;
            c.bytes = fs::file_size(zip, ec);
            c.newest = fs::last_write_time(zip, ec);
            out.push_back(std::move(c));
        }
    }
    for (auto& c : out) {
        c.newest_unix = UnixSeconds(c.newest);
    }
    // The copy in use first, then this profile's, newest first
    std::stable_sort(out.begin(), out.end(), [](const Candidate& a, const Candidate& b) {
        if (a.in_use != b.in_use) {
            return a.in_use;
        }
        if (a.other_profile != b.other_profile) {
            return !a.other_profile;
        }
        return a.newest > b.newest;
    });
    // The other profiles' names, from the profile files of every root (Eden's on the card)
    std::map<std::string, std::string> names;
    for (const auto& r : Ordered(place.target, place.roots)) {
        for (auto& [folder, name] : ReadProfileNames(r.nand)) {
            names.emplace(folder, std::move(name));
        }
    }
    for (auto& c : out) {
        for (const auto& [folder, name] : names) {
            if (!c.profile.empty() && folder.compare(0, c.profile.size(), c.profile) == 0) {
                c.profile_name = name; // a backup ZIP names only the first 8 digits
                break;
            }
        }
    }
    return out;
}

ChosenResult ApplyChosen(uint64_t title_id, const std::string& profile, const Root& target,
                         const fs::path& source, const fs::path& data_dir, const std::string& stamp_in) {
    ChosenResult r;
    const std::string stamp = stamp_in.empty() ? NowStamp() : stamp_in;
    const fs::path dest = EffectivePath(target.nand, profile, title_id);
    r.to = dest;
    const Info info = ReadInfo(source);
    if (!IsDir(source) || !info.ok || info.files == 0) {
        r.error = info.error.empty() ? "the chosen save holds no files" : info.error;
        return r;
    }
    if (IsDir(dest) && SameFolder(source, dest)) {
        r.error = "the chosen save is already the one in use";
        return r;
    }
    if (!PrepareWritable(target.nand)) {
        r.error = "cannot write to " + target.nand.string();
        return r;
    }
    Options o;
    o.title_id = title_id;
    o.target = target;
    o.data_dir = data_dir;
    const Copy from{nullptr, source, info};
    const Copy to{&target, dest, {}};
    Item item;
    item.profile = profile;
    Replace(o, stamp, from, to, IsDir(dest), item);
    r.backup = item.backup;
    r.replaced = item.replaced;
    if (item.action != Item::Action::Copied) {
        r.error = item.error;
        return r;
    }
    // Chosen always wins: the newest file times, and a pin while the game has not written to it
    MarkNewest(dest);
    auto pins = ReadPins(data_dir);
    const std::string title = Hex16(title_id);
    std::erase_if(pins, [&](const Pin& p) {
        return Upper(p.title) == title && Upper(p.profile) == profile;
    });
    pins.push_back(Pin{title, profile, target.nand, HashText(ContentHash(dest)), stamp});
    if (!WritePins(data_dir, pins)) {
        r.error = "the save is in place, but it could not be pinned";
        return r;
    }
    r.ok = true;
    return r;
}

int DeleteResult::Removed() const {
    return static_cast<int>(std::count_if(items.begin(), items.end(), [](const DeletedItem& i) { return i.ok; }));
}

int DeleteResult::Failed() const {
    return static_cast<int>(items.size()) - Removed();
}

DeleteResult DeleteCopies(uint64_t title_id, const std::string& profile, const Place& place,
                          const fs::path& data_dir, const std::vector<fs::path>& checked,
                          const BackupCopy& backup) {
    DeleteResult result;
    // What is there now: a path is only removed when it is one of these
    const auto copies = ListCopies(title_id, profile, place, data_dir);
    const auto same = [](const fs::path& a, const fs::path& b) {
        std::error_code ec;
        return a.lexically_normal() == b.lexically_normal() || fs::equivalent(a, b, ec);
    };
    const std::string title = Hex16(title_id);
    // The copy each pin of this title points at, before anything goes
    auto pins = ReadPins(data_dir);
    std::vector<fs::path> pinned;
    for (const auto& p : pins) {
        pinned.push_back(Upper(p.title) == title ? EffectivePath(p.root, Upper(p.profile), title_id)
                                                 : fs::path{});
    }
    std::vector<fs::path> removed;
    std::vector<fs::path> done; // a path checked twice is handled once
    for (const auto& path : checked) {
        if (std::any_of(done.begin(), done.end(), [&](const fs::path& d) { return same(d, path); })) {
            continue;
        }
        DeletedItem item;
        item.path = path;
        const auto it = std::find_if(copies.begin(), copies.end(),
                                     [&](const Candidate& c) { return same(c.path, path); });
        if (it == copies.end()) {
            item.error = "not one of the listed copies of this save, left alone";
            result.items.push_back(std::move(item));
            continue;
        }
        done.push_back(it->path);
        item.path = it->path;
        item.kind = it->kind;
        item.where = it->where;
        std::error_code ec;
        const bool is_save = it->kind == Candidate::Kind::Save || it->kind == Candidate::Kind::Replaced;
        if (is_save) {
            // A save goes only once its backup is written
            std::string error = backup ? backup(*it, item.backup) : std::string{"no backup"};
            std::error_code exists_ec;
            if (error.empty() && (item.backup.empty() || !fs::exists(item.backup, exists_ec))) {
                error = "the backup was not written";
            }
            if (!error.empty()) {
                item.error = "backup failed, the save stays: " + error;
                result.items.push_back(std::move(item));
                continue;
            }
            fs::remove_all(it->path, ec);
        } else if (it->kind == Candidate::Kind::BackupZip) {
            fs::remove(it->path, ec);
        } else {
            fs::remove_all(it->path, ec);
        }
        if (ec) {
            item.error = "cannot remove: " + ec.message();
        } else {
            item.ok = true;
            removed.push_back(it->path);
            result.in_use_deleted = result.in_use_deleted || it->in_use;
        }
        result.items.push_back(std::move(item));
    }
    // A pin on a removed copy means nothing any more
    if (!removed.empty()) {
        std::vector<Pin> kept;
        for (std::size_t i = 0; i < pins.size(); ++i) {
            const bool gone = !pinned[i].empty() &&
                              (!IsDir(pinned[i]) ||
                               std::any_of(removed.begin(), removed.end(), [&](const fs::path& r) {
                                   return r.lexically_normal() == pinned[i].lexically_normal();
                               }));
            if (!gone) {
                kept.push_back(pins[i]);
            }
        }
        if (kept.size() != pins.size()) {
            WritePins(data_dir, kept);
        }
    }
    result.next_in_use = CopyInUse(title_id, profile, place.target, place.roots, data_dir);
    return result;
}

std::string Describe(const Result& result) {
    std::string out = std::to_string(result.Copied()) + " copied, " +
                      std::to_string(result.Failed()) + " failed, " +
                      std::to_string(result.items.size() - result.Copied() - result.Failed()) +
                      " kept";
    for (const auto& i : result.items) {
        if (i.action == Item::Action::Copied) {
            out += "; " + i.profile + ": " + i.from.string() + " -> " + i.to.string() +
                   (i.backup.empty() ? std::string{} : " (old copy backed up to " + i.backup.string() + ")");
        } else if (i.action == Item::Action::Failed) {
            out += "; " + i.profile + " FAILED: " + i.error;
        }
    }
    return out;
}

} // namespace Jinx::SaveSync
