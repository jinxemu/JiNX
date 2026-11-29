// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <system_error>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/syscall.h>
#endif
#if defined(__APPLE__)
#include <stdio.h>
#endif

#include "game_move/game_move.h"
#include "game_move/internal.h"

namespace Jinx::GameMove {

// ---- XXH64 ----

namespace {

constexpr uint64_t kP1 = 0x9E3779B185EBCA87ull;
constexpr uint64_t kP2 = 0xC2B2AE3D27D4EB4Full;
constexpr uint64_t kP3 = 0x165667B19E3779F9ull;
constexpr uint64_t kP4 = 0x85EBCA77C2B2AE63ull;
constexpr uint64_t kP5 = 0x27D4EB2F165667C5ull;

constexpr uint64_t Rotl(uint64_t x, int r) {
    return (x << r) | (x >> (64 - r));
}

uint64_t Read64(const unsigned char* p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) {
        v = (v << 8) | p[i];
    }
    return v;
}

uint32_t Read32(const unsigned char* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

constexpr uint64_t Round(uint64_t acc, uint64_t input) {
    return Rotl(acc + input * kP2, 31) * kP1;
}

constexpr uint64_t Merge(uint64_t acc, uint64_t value) {
    return (acc ^ Round(0, value)) * kP1 + kP4;
}

} // namespace

Xxh64::Xxh64(uint64_t seed) : v{seed + kP1 + kP2, seed + kP2, seed, seed - kP1}, seed_{seed} {}

void Xxh64::Update(const void* data, std::size_t size) {
    const auto* p = static_cast<const unsigned char*>(data);
    total += size;
    if (buffered + size < 32) {
        std::memcpy(buffer + buffered, p, size);
        buffered += size;
        return;
    }
    if (buffered > 0) {
        const std::size_t take = 32 - buffered;
        std::memcpy(buffer + buffered, p, take);
        for (int i = 0; i < 4; ++i) {
            v[i] = Round(v[i], Read64(buffer + 8 * i));
        }
        p += take;
        size -= take;
        buffered = 0;
    }
    while (size >= 32) {
        for (int i = 0; i < 4; ++i) {
            v[i] = Round(v[i], Read64(p + 8 * i));
        }
        p += 32;
        size -= 32;
    }
    std::memcpy(buffer, p, size);
    buffered = size;
}

uint64_t Xxh64::Digest() const {
    uint64_t h;
    if (total >= 32) {
        h = Rotl(v[0], 1) + Rotl(v[1], 7) + Rotl(v[2], 12) + Rotl(v[3], 18);
        for (int i = 0; i < 4; ++i) {
            h = Merge(h, v[i]);
        }
    } else {
        h = seed_ + kP5;
    }
    h += total;
    const unsigned char* p = buffer;
    std::size_t left = buffered;
    while (left >= 8) {
        h = Rotl(h ^ Round(0, Read64(p)), 27) * kP1 + kP4;
        p += 8;
        left -= 8;
    }
    if (left >= 4) {
        h = Rotl(h ^ (static_cast<uint64_t>(Read32(p)) * kP1), 23) * kP2 + kP3;
        p += 4;
        left -= 4;
    }
    while (left > 0) {
        h = Rotl(h ^ (*p * kP5), 11) * kP1;
        ++p;
        --left;
    }
    h ^= h >> 33;
    h *= kP2;
    h ^= h >> 29;
    h *= kP3;
    h ^= h >> 32;
    return h;
}

// ---- Places ----

std::vector<fs::path> OpenElsewhere(const std::vector<fs::path>& paths, const fs::path& proc,
                                    int self_pid) {
    std::vector<fs::path> keys;
    for (const auto& p : paths) {
        keys.push_back(Key(p));
    }
    std::set<std::size_t> hit;
    std::error_code ec;
    for (fs::directory_iterator it{proc, ec}, end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        const bool pid = !name.empty() && std::all_of(name.begin(), name.end(), [](char c) {
            return c >= '0' && c <= '9';
        });
        if (!pid || name == std::to_string(self_pid)) {
            continue;
        }
        std::error_code ec2;
        for (fs::directory_iterator fd{it->path() / "fd", ec2}; !ec2 && fd != end;
             fd.increment(ec2)) {
            std::error_code ec3;
            const fs::path target = fs::read_symlink(fd->path(), ec3);
            if (ec3 || target.is_relative()) {
                continue;
            }
            for (std::size_t i = 0; i < keys.size(); ++i) {
                const fs::path t = target.lexically_normal();
                const fs::path rel = t.lexically_relative(keys[i]);
                if (t == keys[i] || (!rel.empty() && *rel.begin() != "..")) {
                    hit.insert(i);
                }
            }
        }
    }
    std::vector<fs::path> out;
    for (const std::size_t i : hit) {
        out.push_back(paths[i]);
    }
    return out;
}

bool SameFileSystem(const fs::path& a, const fs::path& b) {
    fs::path at = b;
    struct stat sb {};
    // stat, not lstat: a destination folder that is a link counts where it points
    while (::stat(at.c_str(), &sb) != 0) {
        if (!at.has_parent_path() || at.parent_path() == at) {
            return false;
        }
        at = at.parent_path();
    }
    struct stat sa {};
    return ::lstat(a.c_str(), &sa) == 0 && sa.st_dev == sb.st_dev;
}

int RenameNoReplace(const fs::path& from, const fs::path& to) {
#if defined(__linux__) && defined(SYS_renameat2)
    constexpr unsigned kNoReplace = 1; // RENAME_NOREPLACE
    if (::syscall(SYS_renameat2, AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), kNoReplace) == 0) {
        return 0;
    }
    if (errno != EINVAL && errno != ENOSYS && errno != EOPNOTSUPP) {
        return -1;
    }
#elif defined(__APPLE__)
    if (::renamex_np(from.c_str(), to.c_str(), RENAME_EXCL) == 0) {
        return 0;
    }
    if (errno != ENOTSUP && errno != EINVAL) {
        return -1;
    }
#endif
    struct stat st {};
    if (::lstat(from.c_str(), &st) != 0) {
        return -1;
    }
    if (!S_ISDIR(st.st_mode)) {
        if (::link(from.c_str(), to.c_str()) == 0) {
            if (::unlink(from.c_str()) != 0) {
                const int e = errno;
                ::unlink(to.c_str());
                errno = e;
                return -1;
            }
            return 0;
        }
        if (errno == EEXIST || errno == EXDEV || errno == ENOENT) {
            return -1;
        }
    }
    // No hard links on this file system (FAT, exFAT), or a folder: check, then rename
    if (::lstat(to.c_str(), &st) == 0) {
        errno = EEXIST;
        return -1;
    }
    return ::rename(from.c_str(), to.c_str());
}

// ---- The move ----

namespace {

std::string SystemText(int error) {
    return std::system_category().message(error);
}

/// One step, written to the journal before it is done. Undoing it looks at what is on disk, so
/// it is safe however far the step went.
struct Step {
    enum Kind : char {
        Storage = 's', ///< a drive the move touches: root, file system UUID, st_dev, label
        MkDir = 'm',
        RmDir = 'r',
        Rename = 'n',
        Copy = 'c',
        Done = 'd',
    };
    Kind kind = Done;
    fs::path a; ///< the folder (MkDir, RmDir), else the source
    fs::path b; ///< the target
    fs::path c; ///< Copy: the temporary file
    fs::path d; ///< the replaced target's place aside (empty when nothing is replaced)
};

constexpr std::string_view kJournalHeader = "JINX-MOVE 1\n";

std::string Encode(const Step& s) {
    std::string out(1, static_cast<char>(s.kind));
    for (const fs::path* p : {&s.a, &s.b, &s.c, &s.d}) {
        const std::string text = p->string();
        out += ' ' + std::to_string(text.size()) + ':' + text;
    }
    out += '\n';
    return out;
}

/// The steps of a journal; a record cut short (the write was interrupted, so its step never
/// started) ends the list.
std::optional<std::vector<Step>> Decode(const std::string& text) {
    if (text.compare(0, kJournalHeader.size(), kJournalHeader) != 0) {
        return std::nullopt;
    }
    std::vector<Step> out;
    std::size_t at = kJournalHeader.size();
    while (at < text.size()) {
        Step s;
        const char kind = text[at++];
        if (kind != 's' && kind != 'm' && kind != 'r' && kind != 'n' && kind != 'c' && kind != 'd') {
            break;
        }
        s.kind = static_cast<Step::Kind>(kind);
        bool ok = true;
        for (fs::path* p : {&s.a, &s.b, &s.c, &s.d}) {
            const std::size_t colon = text.find(':', at);
            if (at >= text.size() || text[at] != ' ' || colon == std::string::npos) {
                ok = false;
                break;
            }
            std::size_t length = 0;
            try {
                length = std::stoul(text.substr(at + 1, colon - at - 1));
            } catch (...) {
                ok = false;
                break;
            }
            if (colon + 1 + length > text.size()) {
                ok = false;
                break;
            }
            *p = text.substr(colon + 1, length);
            at = colon + 1 + length;
        }
        if (!ok || at >= text.size() || text[at] != '\n') {
            break;
        }
        ++at;
        out.push_back(std::move(s));
    }
    return out;
}

class Journal {
public:
    explicit Journal(fs::path path_) : path{std::move(path_)} {}
    ~Journal() {
        if (fd >= 0) {
            ::close(fd);
        }
    }

    bool Open() {
        if (path.empty()) {
            return true;
        }
        std::error_code ec;
        fs::create_directories(path.parent_path(), ec);
        // Never over another move's journal: that one has to be finished or put back first
        fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        owned = fd >= 0;
        return fd >= 0 && Write(std::string{kJournalHeader});
    }

    /// Recovery takes over a journal found on disk.
    void Adopt() {
        owned = true;
    }

    bool Append(const Step& s) {
        return path.empty() || Write(Encode(s));
    }

    void Remove() {
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
        if (!path.empty() && owned) {
            ::unlink(path.c_str());
        }
        owned = false;
    }

    const fs::path& Path() const {
        return path;
    }

private:
    bool Write(const std::string& text) {
        for (std::size_t done = 0; done < text.size();) {
            const ssize_t put = ::write(fd, text.data() + done, text.size() - done);
            if (put < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return false;
            }
            done += static_cast<std::size_t>(put);
        }
        return ::fsync(fd) == 0;
    }

    fs::path path;
    int fd = -1;
    bool owned = false; ///< this created or took over the file: only then is it removed
};

/// Name for a temporary file or a replaced file next to `to`, not in use.
fs::path BesideName(const fs::path& to, const char* suffix) {
    for (int n = 0;; ++n) {
        fs::path p = to.parent_path() /
                     ("." + to.filename().string() + suffix + (n ? std::to_string(n) : std::string{}));
        if (!Exists(p)) {
            return p;
        }
    }
}

class Mover {
public:
    Mover(const Plan* plan_, const Options& options_)
        : plan{plan_}, options{options_}, journal{options_.journal} {}

    Result Run() {
        if (!Check()) {
            return result;
        }
        if (!journal.Open()) {
            const int e = errno ? errno : EIO;
            Fail(e == EEXIST ? Error::JournalExists : Error::Io, journal.Path(), SystemText(e));
            journal.Remove(); // only when this made it
            return result;
        }
        if (!RecordStorages()) {
            Undo();
            return result;
        }
        if (!MakeDirs(plan->folder)) {
            Undo();
            return result;
        }
        std::vector<bool> same(plan->items.size());
        for (std::size_t i = 0; i < plan->items.size(); ++i) {
            same[i] = !options.force_copy && SameFileSystem(plan->items[i].from, plan->folder);
            if (!same[i]) {
                progress.total += plan->items[i].bytes;
            }
        }
        if (progress.total > 0) {
            const auto available = FreeSpace(plan->folder);
            const uint64_t needed = SpaceNeeded(progress.total);
            if (available && *available < needed) {
                result.needed = needed;
                result.available = *available;
                Fail(Error::NoSpace, plan->folder, {});
                Undo();
                return result;
            }
        }
        progress.items = plan->items.size();
        for (std::size_t i = 0; i < plan->items.size(); ++i) {
            const Item& item = plan->items[i];
            progress.item = i;
            progress.file = item.from;
            Report();
            const bool ok = Cancelled() ? Fail(Error::Cancelled, item.from, {})
                            : !MakeDirs(item.to.parent_path()) ? false
                            : item.folder ? MoveFolder(item, same[i])
                                          : MoveFile(item.from, item.to, item.replace, same[i]);
            if (!ok) {
                Undo();
                return result;
            }
        }
        if (!Record({Step::Done, {}, {}, {}, {}})) {
            Undo();
            return result;
        }
        Finalize(log);
        journal.Remove();
        progress.item = plan->items.size();
        Report();
        return result;
    }

    /// RecoverJournal: finishes a completed move, else puts back what the steps did.
    Recovery Recover(std::vector<Step> steps, const std::vector<ContentFinder::Drive>& drives) {
        Recovery out;
        out.found = true;
        undoing = true;
        // Every drive the move touched must be the same one at the same place: a card that is
        // out, or another card in its slot, keeps the journal and is not touched
        for (const Step& st : steps) {
            if (st.kind != Step::Storage) {
                continue;
            }
            const bool here = std::any_of(drives.begin(), drives.end(), [&st](const auto& d) {
                if (d.root.lexically_normal() != st.a.lexically_normal()) {
                    return false;
                }
                if (!st.b.empty()) {
                    return d.uuid == st.b.string();
                }
                struct stat now {};
                return ::stat(d.root.c_str(), &now) == 0 &&
                       std::to_string(now.st_dev) == st.c.string();
            });
            if (!here) {
                out.pending = true;
                out.missing.push_back(MissingStorage{st.d.string(), st.a, st.b.string()});
            }
        }
        if (out.pending) {
            return out;
        }
        journal.Adopt();
        const bool done = !steps.empty() && steps.back().kind == Step::Done;
        if (done) {
            Finalize(steps);
            out.finished = true;
        } else {
            log = std::move(steps);
            Undo();
        }
        journal.Remove();
        out.result = result;
        return out;
    }

    /// The end of a move: the replaced files and any temporary file go.
    static void Finalize(const std::vector<Step>& steps) {
        std::error_code ec;
        for (const Step& s : steps) {
            if (s.kind == Step::Storage) {
                continue;
            }
            if (!s.c.empty()) {
                fs::remove(s.c, ec);
            }
            if (!s.d.empty() && Exists(s.b)) {
                fs::remove(s.d, ec);
            }
        }
    }

private:
    bool Cancelled() const {
        return !undoing && options.cancel && options.cancel->load();
    }

    bool Injected(std::string_view step, const fs::path& path) const {
        return !undoing && options.fail && options.fail(step, path);
    }

    void Report() {
        if (options.progress) {
            options.progress(progress);
        }
    }

    /// Records the first failure; always false.
    bool Fail(Error error, const fs::path& path, std::string detail) {
        if (result.error == Error::None) {
            result.error = error;
            result.path = path;
            result.detail = std::move(detail);
        }
        return false;
    }

    /// Writes the step to the journal before it is done.
    bool Record(Step step) {
        if (!journal.Append(step)) {
            return Fail(Error::Io, journal.Path(), SystemText(errno ? errno : EIO));
        }
        log.push_back(std::move(step));
        return true;
    }

    /// Writes each drive the move reads from or writes to (from Options::drives), so a recovery
    /// can tell when that card is out or another card is in its place.
    bool RecordStorages() {
        std::vector<fs::path> places{plan->folder};
        for (const Item& item : plan->items) {
            places.push_back(item.from);
            places.push_back(item.to);
        }
        std::set<std::string> done;
        for (const fs::path& place : places) {
            const ContentFinder::Drive* best = nullptr;
            for (const auto& d : options.drives) {
                if (SameOrInside(place, d.root) &&
                    (!best || d.root.string().size() > best->root.string().size())) {
                    best = &d;
                }
            }
            if (!best || !done.insert(best->root.string()).second) {
                continue;
            }
            struct stat st {};
            const std::string dev =
                ::stat(best->root.c_str(), &st) == 0 ? std::to_string(st.st_dev) : std::string{};
            if (!Record({Step::Storage, best->root, best->uuid, dev, best->label})) {
                return false;
            }
        }
        return true;
    }

    /// fsync of a folder, so a new or renamed entry in it survives a power cut or a pulled card.
    /// A failure fails the step (the source is kept), unless `required` is false.
    bool SyncDir(const fs::path& dir, bool required = true) {
        int e = 0;
        if (Injected("dirsync", dir)) {
            e = EIO;
        } else if (Injected("dirsync-unsupported", dir)) {
            e = EINVAL;
        } else if (const int fd = ::open(dir.c_str(), O_RDONLY | O_CLOEXEC); fd < 0) {
            e = errno;
        } else {
            if (::fsync(fd) != 0) {
                e = errno;
            }
            ::close(fd);
        }
        // Some file systems (FUSE ones) cannot fsync a folder at all: nothing to wait for there.
        // EIO and the other errors are real.
        if (e == EINVAL || e == ENOTSUP || e == EOPNOTSUPP) {
            return true;
        }
        return e == 0 || !required || Fail(Error::Io, dir, SystemText(e));
    }

    std::optional<uint64_t> FreeSpace(const fs::path& dir) const {
        if (options.free_space) {
            return options.free_space(dir);
        }
        std::error_code ec;
        const auto info = fs::space(dir, ec);
        return ec ? std::nullopt : std::optional<uint64_t>{info.available};
    }

    /// Links and special files are never moved: a link would move the link, not the data, and
    /// a FIFO would block the copy.
    bool CheckKind(const fs::path& path, bool allow_dir) {
        std::error_code ec;
        const auto status = fs::symlink_status(path, ec);
        if (ec || !fs::exists(status)) {
            return Fail(Error::Missing, path, {});
        }
        if (fs::is_symlink(status)) {
            return Fail(Error::Symlink, path, {});
        }
        if (!fs::is_regular_file(status) && !(allow_dir && fs::is_directory(status))) {
            return Fail(Error::NotRegular, path, {});
        }
        return true;
    }

    bool Check() {
        for (const Item& item : plan->items) {
            if (!CheckKind(item.from, item.folder)) {
                return false;
            }
            if (item.folder) {
                std::error_code ec;
                for (fs::recursive_directory_iterator it{item.from, ec}, end; it != end;
                     it.increment(ec)) {
                    if (ec) {
                        return Fail(Error::Io, item.from, ec.message());
                    }
                    if (!CheckKind(it->path(), true)) {
                        return false;
                    }
                }
            }
            // The source must be removable after the copy, or there would be two
            const fs::path parent = item.from.parent_path();
            if (::access(parent.c_str(), W_OK) != 0 ||
                (item.folder && ::access(item.from.c_str(), W_OK) != 0)) {
                return Fail(Error::NotWritable, parent, SystemText(errno));
            }
            if (Exists(item.to) && !(item.replace && !item.folder)) {
                return Fail(Error::Exists, item.to, {});
            }
        }
        return true;
    }

    bool MakeDirs(const fs::path& dir) {
        std::vector<fs::path> missing;
        for (fs::path at = dir; !at.empty() && !Exists(at); at = at.parent_path()) {
            missing.push_back(at);
            if (at.parent_path() == at) {
                break;
            }
        }
        for (auto it = missing.rbegin(); it != missing.rend(); ++it) {
            if (!Record({Step::MkDir, *it, {}, {}, {}})) {
                return false;
            }
            if (Injected("mkdir", *it) || ::mkdir(it->c_str(), 0755) != 0) {
                return Fail(Error::Io, *it, SystemText(errno ? errno : EIO));
            }
            if (!SyncDir(*it) || !SyncDir(it->parent_path())) {
                return false;
            }
        }
        return true;
    }

    /// Copies `from` to `part`, syncs it, reads it back and checks it. Leaves no `part` behind
    /// when it fails.
    bool CopyToPart(const fs::path& from, const fs::path& part) {
        std::error_code ec;
        const int in = ::open(from.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
        if (in < 0) {
            return Fail(errno == ENOENT ? Error::Missing : Error::Io, from, SystemText(errno));
        }
        struct stat st {};
        if (::fstat(in, &st) != 0 || !S_ISREG(st.st_mode)) {
            ::close(in);
            return Fail(Error::NotRegular, from, {});
        }
        const int out = ::open(part.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
        if (out < 0) {
            const int e = errno;
            ::close(in);
            return Fail(Error::Io, part, SystemText(e));
        }
        const auto give_up = [&](Error error, const fs::path& path, std::string detail) {
            ::close(in);
            ::close(out);
            std::error_code ec2;
            fs::remove(part, ec2);
            return Fail(error, path, std::move(detail));
        };
        std::vector<unsigned char> buffer(options.chunk);
        Xxh64 source_hash;
        uint64_t copied = 0;
        for (;;) {
            if (Cancelled()) {
                return give_up(Error::Cancelled, from, {});
            }
            const ssize_t got = ::read(in, buffer.data(), buffer.size());
            if (got < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return give_up(Error::Io, from, SystemText(errno));
            }
            if (got == 0) {
                break;
            }
            source_hash.Update(buffer.data(), static_cast<std::size_t>(got));
            for (ssize_t done = 0; done < got;) {
                const ssize_t put =
                    Injected("write", from) ? (errno = ENOSPC, ssize_t{-1})
                                            : ::write(out, buffer.data() + done,
                                                      static_cast<std::size_t>(got - done));
                if (put < 0) {
                    if (errno == EINTR) {
                        continue;
                    }
                    return give_up(Error::Io, part, SystemText(errno));
                }
                done += put;
            }
            copied += static_cast<uint64_t>(got);
            if (!undoing) {
                progress.done += static_cast<uint64_t>(got);
            }
            Report();
        }
        if (copied != static_cast<uint64_t>(st.st_size)) {
            return give_up(Error::Io, from, "the file changed while it was copied");
        }
        if (Injected("fsync", from) || ::fsync(out) != 0) {
            return give_up(Error::Io, part, SystemText(errno ? errno : EIO));
        }
        ::close(in);
        ::close(out);
        // Read back what the disk has, not what is still in memory
        Xxh64 copy_hash;
        uint64_t read_back = 0;
        const int check = ::open(part.c_str(), O_RDONLY | O_CLOEXEC);
        if (check >= 0) {
#if defined(__linux__)
            ::posix_fadvise(check, 0, 0, POSIX_FADV_DONTNEED);
#endif
            for (;;) {
                const ssize_t got = ::read(check, buffer.data(), buffer.size());
                if (got < 0 && errno == EINTR) {
                    continue;
                }
                if (got <= 0) {
                    break;
                }
                copy_hash.Update(buffer.data(), static_cast<std::size_t>(got));
                read_back += static_cast<uint64_t>(got);
            }
            ::close(check);
        }
        if (Injected("verify", from) || check < 0 || read_back != copied ||
            copy_hash.Digest() != source_hash.Digest()) {
            fs::remove(part, ec);
            return Fail(Error::Io, part, "the copy does not read back the same");
        }
        // The Library's "Recently added" goes by the file's time
        fs::last_write_time(part, fs::last_write_time(from, ec), ec);
        ::chmod(part.c_str(), st.st_mode & 07777);
        return true;
    }

    /// Places a checked temporary file at `to` (never over anything) and syncs the folder.
    bool Place(const fs::path& part, const fs::path& to, const fs::path& from) {
        if (Injected("rename", from) || RenameNoReplace(part, to) != 0) {
            const int e = errno ? errno : EIO;
            std::error_code ec;
            fs::remove(part, ec);
            return Fail(e == EEXIST ? Error::Exists : Error::Io, to, SystemText(e));
        }
        return SyncDir(to.parent_path());
    }

    bool MoveFile(const fs::path& from, const fs::path& to, bool replace, bool try_rename) {
        if (!CheckKind(from, false)) {
            return false;
        }
        const bool clash = Exists(to);
        if (clash && !replace) {
            return Fail(Error::Exists, to, {});
        }
        const fs::path aside = clash ? BesideName(to, ".jinx-old") : fs::path{};
        if (try_rename) {
            if (!Record({Step::Rename, from, to, {}, aside})) {
                return false;
            }
            if (clash && ::rename(to.c_str(), aside.c_str()) != 0) {
                return Fail(Error::Io, to, SystemText(errno));
            }
            errno = 0;
            const bool exdev = Injected("exdev", from);
            if (!exdev && !Injected("rename", from) && RenameNoReplace(from, to) == 0) {
                return SyncDir(to.parent_path()) && SyncDir(from.parent_path());
            }
            if (!exdev && errno != EXDEV) {
                const int e = errno ? errno : EIO;
                return Fail(e == EEXIST ? Error::Exists : Error::Io, from, SystemText(e));
            }
            // Not one file system after all (a bind mount): copy instead
            if (clash && ::rename(aside.c_str(), to.c_str()) != 0) {
                return Fail(Error::Io, aside, SystemText(errno));
            }
            log.pop_back();
        }
        const fs::path part = BesideName(to, ".jinx-part");
        if (!Record({Step::Copy, from, to, part, aside})) {
            return false;
        }
        if (!CopyToPart(from, part)) {
            return false;
        }
        // Only now, with the new file checked, does the replaced one leave its place
        if (clash && (Injected("aside", to) || ::rename(to.c_str(), aside.c_str()) != 0)) {
            std::error_code ec;
            fs::remove(part, ec);
            return Fail(Error::Io, to, SystemText(errno ? errno : EIO));
        }
        if (!Place(part, to, from)) {
            return false;
        }
        // In place and synced: now the source goes, so there is never a second copy for long
        if (Injected("remove", from) || ::unlink(from.c_str()) != 0) {
            return Fail(Error::NotWritable, from, SystemText(errno ? errno : EIO));
        }
        SyncDir(from.parent_path(), false); // at worst the source comes back: two copies
        return true;
    }

    bool MoveFolder(const Item& item, bool try_rename) {
        if (Exists(item.to)) {
            return Fail(Error::Exists, item.to, {}); // a folder is never replaced
        }
        if (try_rename) {
            if (!Record({Step::Rename, item.from, item.to, {}, {}})) {
                return false;
            }
            errno = 0;
            const bool exdev = Injected("exdev", item.from);
            if (!exdev && !Injected("rename", item.from) && RenameNoReplace(item.from, item.to) == 0) {
                return SyncDir(item.to.parent_path()) && SyncDir(item.from.parent_path());
            }
            if (!exdev && errno != EXDEV) {
                const int e = errno ? errno : EIO;
                return Fail(e == EEXIST ? Error::Exists : Error::Io, item.from, SystemText(e));
            }
            log.pop_back(); // a bind mount: copy instead
        }
        if (!MakeDirs(item.to)) {
            return false;
        }
        std::vector<fs::path> dirs, files;
        std::error_code ec;
        for (fs::recursive_directory_iterator it{item.from, ec}, end; !ec && it != end;
             it.increment(ec)) {
            std::error_code ec2;
            if (it->is_directory(ec2) && !it->is_symlink(ec2)) {
                dirs.push_back(it->path());
            } else {
                files.push_back(it->path());
            }
        }
        if (ec) {
            return Fail(Error::Io, item.from, ec.message());
        }
        std::sort(dirs.begin(), dirs.end());
        std::sort(files.begin(), files.end());
        for (const auto& dir : dirs) {
            if (!MakeDirs(item.to / dir.lexically_relative(item.from))) {
                return false;
            }
        }
        for (const auto& file : files) {
            progress.file = file;
            if (Cancelled()) {
                return Fail(Error::Cancelled, file, {});
            }
            if (!MoveFile(file, item.to / file.lexically_relative(item.from), false, false)) {
                return false;
            }
        }
        // The emptied source folders, deepest first
        dirs.push_back(item.from);
        std::sort(dirs.begin(), dirs.end(), [](const fs::path& a, const fs::path& b) {
            return a.string().size() > b.string().size();
        });
        for (const auto& dir : dirs) {
            if (!Record({Step::RmDir, dir, {}, {}, {}})) {
                return false;
            }
            ::rmdir(dir.c_str());
        }
        return true;
    }

    /// Copies `from` back to `to` (an undo), checked, never over anything.
    bool CopyBack(const fs::path& from, const fs::path& to) {
        std::error_code ec;
        fs::create_directories(to.parent_path(), ec);
        const fs::path part = BesideName(to, ".jinx-part");
        const Result kept = result;
        result = {};
        const bool ok = CopyToPart(from, part) && Place(part, to, from);
        result = kept;
        return ok;
    }

    /// Puts back everything the steps did, last step first, judged by what is on disk.
    void Undo() {
        undoing = true;
        progress.undoing = true;
        Report();
        std::error_code ec;
        for (auto it = log.rbegin(); it != log.rend(); ++it) {
            const Step& s = *it;
            switch (s.kind) {
            case Step::Done:
            case Step::Storage:
                break;
            case Step::MkDir:
                ::rmdir(s.a.c_str()); // only when empty
                break;
            case Step::RmDir:
                if (!Exists(s.a)) {
                    fs::create_directories(s.a, ec);
                }
                break;
            case Step::Rename:
                if (Exists(s.b) && !Exists(s.a)) {
                    fs::create_directories(s.a.parent_path(), ec);
                    if (RenameNoReplace(s.b, s.a) != 0) {
                        result.stranded.push_back(s.b);
                    }
                }
                RestoreAside(s);
                break;
            case Step::Copy: {
                fs::remove(s.c, ec);
                const bool aside_done = !s.d.empty() && Exists(s.d);
                if (!s.d.empty() && !aside_done) {
                    // The replaced file never left: what is at the target is still the old one
                } else if (Exists(s.a)) {
                    // The source is still here: a copy at the target that is the same goes
                    if (Exists(s.b)) {
                        if (SameContent(s.a, s.b)) {
                            fs::remove(s.b, ec);
                        } else {
                            result.leftovers.push_back(s.b); // not this move's copy: kept
                        }
                    }
                } else if (Exists(s.b)) {
                    progress.file = s.a;
                    Report();
                    if (CopyBack(s.b, s.a)) {
                        fs::remove(s.b, ec);
                    } else {
                        result.stranded.push_back(s.b);
                    }
                }
                RestoreAside(s);
                break;
            }
            }
        }
        log.clear();
        journal.Remove();
        Report();
    }

    void RestoreAside(const Step& s) {
        if (s.d.empty() || !Exists(s.d)) {
            return;
        }
        if (Exists(s.b) || ::rename(s.d.c_str(), s.b.c_str()) != 0) {
            result.stranded.push_back(s.d);
        }
    }

    static bool SameContent(const fs::path& a, const fs::path& b) {
        std::error_code ec;
        if (fs::file_size(a, ec) != fs::file_size(b, ec) || ec) {
            return false;
        }
        const auto hash = [](const fs::path& p) -> std::optional<uint64_t> {
            const int fd = ::open(p.c_str(), O_RDONLY | O_CLOEXEC);
            if (fd < 0) {
                return std::nullopt;
            }
            Xxh64 h;
            std::vector<unsigned char> buffer(std::size_t{1} << 20);
            for (;;) {
                const ssize_t got = ::read(fd, buffer.data(), buffer.size());
                if (got < 0 && errno == EINTR) {
                    continue;
                }
                if (got < 0) {
                    ::close(fd);
                    return std::nullopt;
                }
                if (got == 0) {
                    break;
                }
                h.Update(buffer.data(), static_cast<std::size_t>(got));
            }
            ::close(fd);
            return h.Digest();
        };
        const auto ha = hash(a);
        const auto hb = hash(b);
        return ha && hb && *ha == *hb;
    }

    const Plan* plan;
    const Options& options;
    Journal journal;
    Result result;
    Progress progress;
    std::vector<Step> log;
    bool undoing = false;
};

} // namespace

Result Execute(const Plan& plan, const Options& options) {
    return Mover{&plan, options}.Run();
}

Recovery RecoverJournal(const fs::path& journal, const std::vector<ContentFinder::Drive>& drives) {
    std::ifstream in{journal, std::ios::binary};
    if (!in) {
        return {};
    }
    const std::string text{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
    in.close();
    auto steps = Decode(text);
    Options options;
    options.journal = journal;
    if (!steps) {
        // Not a journal of ours: leave it alone
        return {};
    }
    return Mover{nullptr, options}.Recover(std::move(*steps), drives);
}

std::vector<fs::path> JournalPaths(const fs::path& journal) {
    std::ifstream in{journal, std::ios::binary};
    const std::string text{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
    std::vector<fs::path> out;
    if (const auto steps = Decode(text)) {
        for (const Step& s : *steps) {
            if (s.kind == Step::Rename || s.kind == Step::Copy) {
                out.push_back(s.a);
                out.push_back(s.b);
            }
        }
    }
    return out;
}

} // namespace Jinx::GameMove
