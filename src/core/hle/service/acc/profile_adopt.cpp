// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstring>
#include <ctime>
#include <fstream>
#include <sstream>
#include <system_error>

#include <fmt/format.h>

#include "common/fs/path_util.h"
#include "core/hle/service/acc/profile_adopt.h"
#include "core/hle/service/acc/profile_manager.h"
#include "core/hle/service/acc/steam_profile.h"

namespace Service::Account {

namespace fs = std::filesystem;

namespace {

bool IsHex(std::string_view s) {
    return std::all_of(s.begin(), s.end(),
                       [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; });
}

std::string Upper(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](char c) { return static_cast<char>(std::toupper(static_cast<unsigned char>(c))); });
    return s;
}

std::optional<u64> ParseDecimal(std::string_view s) {
    if (s.empty() || s.size() > 20) {
        return std::nullopt;
    }
    u64 v = 0;
    for (const char c : s) {
        if (c < '0' || c > '9') {
            return std::nullopt;
        }
        v = v * 10 + static_cast<u64>(c - '0');
    }
    return v;
}

std::optional<u64> ParseTitleId(std::string s) {
    if (s.starts_with("0x") || s.starts_with("0X")) {
        s.erase(0, 2);
    }
    if (s.empty() || s.size() > 16 || !IsHex(s)) {
        return std::nullopt;
    }
    return std::stoull(s, nullptr, 16);
}

// --- tar (POSIX ustar, GNU long names) ---

void PutOctal(char* field, std::size_t width, u64 value) {
    // width includes the terminating NUL
    std::string digits = fmt::format("{:o}", value);
    if (digits.size() < width - 1) {
        digits.insert(0, width - 1 - digits.size(), '0');
    }
    std::memcpy(field, digits.data(), std::min(digits.size(), width - 1));
}

struct TarWriter {
    std::ofstream out;
    std::size_t entries{};

    bool Header(const std::string& name, char type, u64 size, u64 mtime, u32 mode,
                const std::string& link = {}) {
        if (name.size() >= 100) {
            // GNU long name: a pseudo entry whose data is the full name.
            if (!RawHeader("././@LongLink", 'L', name.size() + 1, 0, 0644, {}) ||
                !Data(name.c_str(), name.size() + 1)) {
                return false;
            }
        }
        if (link.size() >= 100) {
            return false;
        }
        ++entries;
        return RawHeader(name.substr(0, 99), type, size, mtime, mode, link);
    }

    bool RawHeader(const std::string& name, char type, u64 size, u64 mtime, u32 mode,
                   const std::string& link) {
        std::array<char, 512> h{};
        std::memcpy(h.data(), name.data(), std::min<std::size_t>(name.size(), 99));
        PutOctal(h.data() + 100, 8, mode);
        PutOctal(h.data() + 108, 8, 0);
        PutOctal(h.data() + 116, 8, 0);
        PutOctal(h.data() + 124, 12, size);
        PutOctal(h.data() + 136, 12, mtime);
        std::memset(h.data() + 148, ' ', 8);
        h[156] = type;
        std::memcpy(h.data() + 157, link.data(), std::min<std::size_t>(link.size(), 99));
        std::memcpy(h.data() + 257, "ustar", 6);
        std::memcpy(h.data() + 263, "00", 2);
        u32 sum = 0;
        for (const char c : h) {
            sum += static_cast<u8>(c);
        }
        PutOctal(h.data() + 148, 7, sum);
        h[155] = ' ';
        return static_cast<bool>(out.write(h.data(), h.size()));
    }

    bool Data(const char* data, std::size_t size) {
        if (!out.write(data, static_cast<std::streamsize>(size))) {
            return false;
        }
        const std::size_t pad = (512 - size % 512) % 512;
        static constexpr std::array<char, 512> zeros{};
        return static_cast<bool>(out.write(zeros.data(), static_cast<std::streamsize>(pad)));
    }

    bool File(const fs::path& path, const std::string& name, u64 mtime) {
        std::error_code ec;
        const auto size = fs::file_size(path, ec);
        if (ec || !Header(name, '0', size, mtime, 0644)) {
            return false;
        }
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            return false;
        }
        std::array<char, 65536> buf{};
        u64 left = size;
        while (left > 0) {
            const auto chunk = static_cast<std::streamsize>(std::min<u64>(left, buf.size()));
            if (!in.read(buf.data(), chunk) || !out.write(buf.data(), chunk)) {
                return false;
            }
            left -= static_cast<u64>(chunk);
        }
        const std::size_t pad = (512 - size % 512) % 512;
        static constexpr std::array<char, 512> zeros{};
        return static_cast<bool>(out.write(zeros.data(), static_cast<std::streamsize>(pad)));
    }
};

u64 MTime(const fs::path& path) {
    std::error_code ec;
    const auto t = fs::last_write_time(path, ec);
    if (ec) {
        return 0;
    }
    const auto sys = std::chrono::file_clock::to_sys(t);
    const auto secs = std::chrono::duration_cast<std::chrono::seconds>(sys.time_since_epoch());
    return secs.count() > 0 ? static_cast<u64>(secs.count()) : 0;
}

std::string Timestamp() {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &now);
#else
    localtime_r(&now, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y%m%d-%H%M%S", &tm);
    return buf;
}

// Persona name and avatar of a steamid from any loginusers.vdf on the machine.
std::optional<Common::Steam::LaunchAccount> FindAccount(u64 steam_id,
                                                        const Common::Steam::EnvGetter& env) {
    for (const auto& root : Common::Steam::SteamRoots(env)) {
        std::ifstream in(root / "config" / "loginusers.vdf", std::ios::binary);
        if (!in) {
            continue;
        }
        std::ostringstream ss;
        ss << in.rdbuf();
        for (const auto& user : Common::Steam::ParseLoginUsersVdf(ss.str())) {
            if (user.steam_id == steam_id) {
                return Common::Steam::LaunchAccount{.source = "loginusers.vdf",
                                                    .steam_id = steam_id,
                                                    .persona_name = user.persona_name,
                                                    .steam_root = root};
            }
        }
    }
    return std::nullopt;
}

} // namespace

bool HasAdoptProfileArg(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--adopt-profile") == 0) {
            return true;
        }
    }
    return false;
}

std::optional<AdoptOptions> ParseAdoptProfileArgs(int argc, char** argv, std::string& error) {
    AdoptOptions options{};
    bool have_id = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        const auto value = [&]() -> std::optional<std::string> {
            if (i + 1 >= argc) {
                return std::nullopt;
            }
            return std::string{argv[++i]};
        };
        if (arg == "--adopt-profile") {
            const auto v = value();
            const auto id = v ? ParseDecimal(*v) : std::nullopt;
            if (!id || *id == 0) {
                error = "--adopt-profile needs a steamid64 (decimal)";
                return std::nullopt;
            }
            options.steam_id = *id;
            have_id = true;
        } else if (arg == "--from") {
            const auto v = value();
            if (!v || v->size() != 32 || !IsHex(*v)) {
                error = "--from needs the old profile's save folder name (32 hex digits)";
                return std::nullopt;
            }
            options.from_folder = Upper(*v);
        } else if (arg == "--titles") {
            const auto v = value();
            if (!v) {
                error = "--titles needs a comma separated list of title ids";
                return std::nullopt;
            }
            std::stringstream ss(*v);
            std::string item;
            while (std::getline(ss, item, ',')) {
                if (item.empty()) {
                    continue;
                }
                const auto tid = ParseTitleId(item);
                if (!tid) {
                    error = fmt::format("bad title id '{}'", item);
                    return std::nullopt;
                }
                options.titles.push_back(*tid);
            }
            if (options.titles.empty()) {
                error = "--titles is empty";
                return std::nullopt;
            }
        } else if (arg == "--dry-run") {
            options.dry_run = true;
        } else {
            error = fmt::format("unknown argument '{}'", arg);
            return std::nullopt;
        }
    }
    if (!have_id || options.from_folder.empty()) {
        error = "usage: --adopt-profile <steamid64> --from <uuid> [--titles <tid,...>] [--dry-run]";
        return std::nullopt;
    }
    return options;
}

std::string SaveFolderName(const Common::UUID& uuid) {
    const auto id = uuid.AsU128();
    return fmt::format("{:016X}{:016X}", id[1], id[0]);
}

AdoptPlan PlanAdopt(const fs::path& user_save_root, const AdoptOptions& options) {
    AdoptPlan plan{};
    plan.to_folder = SaveFolderName(Common::Steam::ProfileUuidForSteamId(options.steam_id));

    const auto from_dir = user_save_root / options.from_folder;
    const auto to_dir = user_save_root / plan.to_folder;
    std::error_code ec;
    if (!fs::is_directory(from_dir, ec)) {
        plan.error = fmt::format("no save folder {} under {}", options.from_folder,
                                 user_save_root.string());
        return plan;
    }
    if (options.from_folder == plan.to_folder) {
        plan.error = "the old profile already is this account's profile";
        return plan;
    }

    std::vector<std::string> titles;
    if (options.titles.empty()) {
        for (const auto& entry : fs::directory_iterator(from_dir, ec)) {
            if (entry.is_directory()) {
                titles.push_back(Upper(entry.path().filename().string()));
            }
        }
        std::sort(titles.begin(), titles.end());
    } else {
        for (const auto tid : options.titles) {
            titles.push_back(fmt::format("{:016X}", tid));
        }
    }

    for (const auto& title : titles) {
        AdoptMove move{.title = title, .from = from_dir / title, .to = to_dir / title, .blocked = {}};
        if (!fs::is_directory(move.from, ec)) {
            move.blocked = "no save in the old profile";
        } else if (fs::exists(move.to, ec)) {
            move.blocked = "the account's profile already has a save (not overwritten)";
        }
        plan.moves.push_back(std::move(move));
    }
    if (plan.moves.empty()) {
        plan.error = "the old profile has no saves";
    }
    return plan;
}

bool WriteTarBackup(const fs::path& directory, const fs::path& tar_path, std::string& error) {
    std::error_code ec;
    fs::create_directories(tar_path.parent_path(), ec);
    const auto temp = fs::path{tar_path}.concat(".part");
    TarWriter tar;
    tar.out.open(temp, std::ios::binary | std::ios::trunc);
    if (!tar.out) {
        error = "cannot create " + temp.string();
        return false;
    }

    const auto base = directory.filename().string();
    bool ok = tar.Header(base + "/", '5', 0, MTime(directory), 0755);
    std::size_t expected = 1;
    fs::recursive_directory_iterator it(directory, ec);
    if (ec) {
        error = "cannot read " + directory.string();
        return false;
    }
    for (; ok && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) {
            ok = false;
            break;
        }
        const auto& path = it->path();
        const auto name = base + "/" + path.lexically_relative(directory).generic_string();
        ++expected;
        if (it->is_symlink()) {
            ok = tar.Header(name, '2', 0, MTime(path), 0777, fs::read_symlink(path).string());
        } else if (it->is_directory()) {
            ok = tar.Header(name + "/", '5', 0, MTime(path), 0755);
        } else if (it->is_regular_file()) {
            ok = tar.File(path, name, MTime(path));
        } else {
            --expected; // sockets, fifos: not part of a save
        }
    }
    if (ok) {
        static constexpr std::array<char, 1024> end{};
        ok = static_cast<bool>(tar.out.write(end.data(), end.size()));
    }
    tar.out.close();
    if (!ok || ec || tar.entries != expected) {
        error = "backup incomplete, nothing was moved";
        fs::remove(temp, ec);
        return false;
    }
    fs::rename(temp, tar_path, ec);
    if (ec) {
        error = "cannot finish " + tar_path.string();
        return false;
    }
    return true;
}

int RunAdoptProfile(const AdoptOptions& options, ProfileManager& manager, const fs::path& save_root,
                    const fs::path& backup_dir, const Common::Steam::EnvGetter& env,
                    std::ostream& out) {
    const auto plan = PlanAdopt(save_root / "0000000000000000", options);
    const auto uuid = Common::Steam::ProfileUuidForSteamId(options.steam_id);

    out << fmt::format("Adopt saves: {} -> {} (profile {})\n", options.from_folder,
                       plan.to_folder, uuid.FormattedString());
    if (!plan.error.empty()) {
        out << "Error: " << plan.error << "\n";
        return 1;
    }
    std::size_t runnable = 0;
    for (const auto& move : plan.moves) {
        if (move.blocked.empty()) {
            ++runnable;
            out << fmt::format("  move {}\n", move.title);
        } else {
            out << fmt::format("  skip {}: {}\n", move.title, move.blocked);
        }
    }
    const auto account = FindAccount(options.steam_id, env);
    out << fmt::format("  profile: {}\n",
                       manager.UserExists(uuid) ? "exists" : "will be created");
    if (!account) {
        out << "  note: account not in loginusers.vdf; profile name 'Player', default avatar\n";
    }
    const auto backup = backup_dir / fmt::format("save-{}.tar", Timestamp());
    out << fmt::format("  backup: {}\n", backup.string());

    if (options.dry_run) {
        out << "Dry run: nothing changed.\n";
        return 0;
    }
    if (runnable == 0) {
        out << "Nothing to move.\n";
        return 1;
    }

    const auto outcome = EnsureSteamProfile(manager, options.steam_id,
                                            account ? account->persona_name : std::string{},
                                            account ? account->AvatarPath() : fs::path{});
    if (outcome.result == SteamProfileResult::SlotsFull ||
        outcome.result == SteamProfileResult::Failed) {
        out << fmt::format("Error: profile not available ({}), nothing moved.\n",
                           ToString(outcome.result));
        return 1;
    }
    out << fmt::format("Profile {}: {}\n", uuid.FormattedString(), ToString(outcome.result));

    std::string error;
    if (!WriteTarBackup(save_root, backup, error)) {
        out << "Error: " << error << "\n";
        return 1;
    }
    out << "Backup written.\n";

    int failures = 0;
    std::error_code ec;
    fs::create_directories(save_root / "0000000000000000" / plan.to_folder, ec);
    for (const auto& move : plan.moves) {
        if (!move.blocked.empty()) {
            continue;
        }
        // Re-check right before the move: never overwrite.
        if (fs::exists(move.to, ec)) {
            out << fmt::format("  skip {}: appeared in the target\n", move.title);
            ++failures;
            continue;
        }
        fs::rename(move.from, move.to, ec);
        if (ec) {
            out << fmt::format("  FAILED {}: {}\n", move.title, ec.message());
            ++failures;
        } else {
            out << fmt::format("  moved {}\n", move.title);
        }
    }
    return failures == 0 ? 0 : 1;
}

int RunAdoptProfile(const AdoptOptions& options, ProfileManager& manager, std::ostream& out) {
    const auto save_root = Common::FS::GetEdenPath(Common::FS::EdenPath::SaveDir) / "user" / "save";
    const auto backup_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir) / "backups";
    return RunAdoptProfile(options, manager, save_root, backup_dir, Common::Steam::ProcessEnv, out);
}

} // namespace Service::Account
