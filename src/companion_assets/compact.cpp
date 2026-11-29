// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <system_error>
#include <thread>

#include <zlib.h>

#if defined(__linux__)
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#elif defined(__APPLE__)
#include <pthread.h>
#include <sys/qos.h>
#endif

#include "companion_assets/compact.h"
#include "companion_assets/source.h"
#include "companion_assets/workers.h"

namespace CompanionAssets {

namespace {

constexpr std::array<u8, 8> Signature{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};

u32 GetU32(const u8* p) {
    return static_cast<u32>(p[0]) << 24 | static_cast<u32>(p[1]) << 16 |
           static_cast<u32>(p[2]) << 8 | p[3];
}

void PutU32(std::vector<u8>& out, u32 v) {
    out.push_back(static_cast<u8>(v >> 24));
    out.push_back(static_cast<u8>(v >> 16));
    out.push_back(static_cast<u8>(v >> 8));
    out.push_back(static_cast<u8>(v));
}

void Chunk(std::vector<u8>& out, const char* type, std::span<const u8> body) {
    PutU32(out, static_cast<u32>(body.size()));
    const std::size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), body.begin(), body.end());
    PutU32(out, static_cast<u32>(crc32(0L, out.data() + start, static_cast<uInt>(out.size() - start))));
}

int Paeth(int a, int b, int c) {
    const int p = a + b - c;
    const int pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
    return pa <= pb && pa <= pc ? a : (pb <= pc ? b : c);
}

struct ParsedPng {
    std::vector<u8> ihdr; // the 13 bytes
    std::vector<u8> idat;
    int w = 0, h = 0, ch = 0;
    bool marked = false;
};

// Only the PNGs the builder writes: 8-bit RGB or RGBA, not interlaced, chunks IHDR, IDAT, IEND
// (and the compaction mark), every CRC right.
std::optional<ParsedPng> Parse(std::span<const u8> d) {
    if (d.size() < 8 || std::memcmp(d.data(), Signature.data(), 8) != 0) {
        return std::nullopt;
    }
    ParsedPng png;
    std::size_t p = 8;
    bool end = false;
    while (p + 12 <= d.size()) {
        const std::size_t n = GetU32(d.data() + p);
        if (n > d.size() - p - 12) {
            return std::nullopt;
        }
        const u8* type = d.data() + p + 4;
        const u8* body = d.data() + p + 8;
        if (static_cast<u32>(crc32(0L, type, static_cast<uInt>(n + 4))) != GetU32(body + n)) {
            return std::nullopt;
        }
        if (std::memcmp(type, "IHDR", 4) == 0 && p == 8 && n == 13) {
            png.ihdr.assign(body, body + 13);
            png.w = static_cast<int>(GetU32(body));
            png.h = static_cast<int>(GetU32(body + 4));
            const u8 ctype = body[9];
            if (body[8] != 8 || body[10] != 0 || body[11] != 0 || body[12] != 0 ||
                (ctype != 2 && ctype != 6) || png.w <= 0 || png.h <= 0) {
                return std::nullopt;
            }
            png.ch = ctype == 6 ? 4 : 3;
        } else if (std::memcmp(type, "IDAT", 4) == 0 && !png.ihdr.empty()) {
            png.idat.insert(png.idat.end(), body, body + n);
        } else if (std::memcmp(type, CompactChunk, 4) == 0) {
            png.marked = true;
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            end = true;
            break;
        } else {
            return std::nullopt;
        }
        p += 12 + n;
    }
    if (!end || png.ihdr.empty() || png.idat.empty()) {
        return std::nullopt;
    }
    return png;
}

// IDAT -> the unfiltered rows (stride * h bytes), or empty on a bad stream
std::vector<u8> Unfilter(const std::vector<u8>& idat, int w, int h, int ch) {
    const std::size_t stride = static_cast<std::size_t>(w) * ch;
    std::vector<u8> filtered((stride + 1) * h);
    uLongf size = static_cast<uLongf>(filtered.size());
    if (uncompress(filtered.data(), &size, idat.data(), static_cast<uLong>(idat.size())) != Z_OK ||
        size != filtered.size()) {
        return {};
    }
    std::vector<u8> rows(stride * h);
    for (int y = 0; y < h; ++y) {
        const u8 f = filtered[y * (stride + 1)];
        if (f > 4) {
            return {};
        }
        const u8* src = filtered.data() + y * (stride + 1) + 1;
        u8* line = rows.data() + y * stride;
        const u8* prev = y ? line - stride : nullptr;
        for (std::size_t i = 0; i < stride; ++i) {
            const int a = i >= static_cast<std::size_t>(ch) ? line[i - ch] : 0;
            const int b = prev ? prev[i] : 0;
            const int c = prev && i >= static_cast<std::size_t>(ch) ? prev[i - ch] : 0;
            int pred = 0;
            switch (f) {
            case 1:
                pred = a;
                break;
            case 2:
                pred = b;
                break;
            case 3:
                pred = (a + b) >> 1;
                break;
            case 4:
                pred = Paeth(a, b, c);
                break;
            default:
                break;
            }
            line[i] = static_cast<u8>(src[i] + pred);
        }
    }
    return rows;
}

// One row filtered with filter f into out (stride bytes); returns the sum of absolute values.
u64 FilterRow(const u8* cur, const u8* prev, std::size_t stride, int ch, int f, u8* out) {
    u64 sum = 0;
    for (std::size_t i = 0; i < stride; ++i) {
        const int a = i >= static_cast<std::size_t>(ch) ? cur[i - ch] : 0;
        const int b = prev ? prev[i] : 0;
        const int c = prev && i >= static_cast<std::size_t>(ch) ? prev[i - ch] : 0;
        int pred = 0;
        switch (f) {
        case 1:
            pred = a;
            break;
        case 2:
            pred = b;
            break;
        case 3:
            pred = (a + b) >> 1;
            break;
        case 4:
            pred = Paeth(a, b, c);
            break;
        default:
            break;
        }
        const u8 v = static_cast<u8>(cur[i] - pred);
        out[i] = v;
        sum += v < 128 ? v : 256 - v;
    }
    return sum;
}

// The rows with a filter byte each: strategy 0..4 = that filter on every row, 5 = per row the
// one with the smallest sum of absolute values (as libpng picks).
std::vector<u8> Filter(const std::vector<u8>& rows, int w, int h, int ch, int strategy) {
    const std::size_t stride = static_cast<std::size_t>(w) * ch;
    std::vector<u8> out((stride + 1) * h);
    std::vector<u8> trial(stride);
    for (int y = 0; y < h; ++y) {
        const u8* cur = rows.data() + y * stride;
        const u8* prev = y ? cur - stride : nullptr;
        u8* o = out.data() + y * (stride + 1);
        if (strategy < 5) {
            o[0] = static_cast<u8>(strategy);
            FilterRow(cur, prev, stride, ch, strategy, o + 1);
            continue;
        }
        u64 best = ~u64{0};
        for (int f = 0; f < 5; ++f) {
            const u64 sum = FilterRow(cur, prev, stride, ch, f, trial.data());
            if (sum < best) {
                best = sum;
                o[0] = static_cast<u8>(f);
                std::memcpy(o + 1, trial.data(), stride);
            }
        }
    }
    return out;
}

std::vector<u8> Deflate(const std::vector<u8>& data, int level, int strategy) {
    z_stream zs{};
    if (deflateInit2(&zs, level, Z_DEFLATED, 15, 9, strategy) != Z_OK) {
        return {};
    }
    std::vector<u8> out(deflateBound(&zs, static_cast<uLong>(data.size())));
    zs.next_in = const_cast<u8*>(data.data());
    zs.avail_in = static_cast<uInt>(data.size());
    zs.next_out = out.data();
    zs.avail_out = static_cast<uInt>(out.size());
    const int rc = deflate(&zs, Z_FINISH);
    out.resize(zs.total_out);
    deflateEnd(&zs);
    return rc == Z_STREAM_END ? out : std::vector<u8>{};
}

} // Anonymous namespace

bool IsCompactedPng(std::span<const u8> d) {
    // The mark sits right after IHDR: signature (8) + IHDR chunk (25), then length and type
    return d.size() >= 41 && std::memcmp(d.data(), Signature.data(), 8) == 0 &&
           std::memcmp(d.data() + 37, CompactChunk, 4) == 0;
}

RecompressResult RecompressPng(std::span<const u8> data, int level) {
    RecompressResult result;
    if (IsCompactedPng(data)) {
        result.status = RecompressStatus::Marked;
        return result;
    }
    const auto png = Parse(data);
    if (!png) {
        return result;
    }
    if (png->marked) {
        result.status = RecompressStatus::Marked;
        return result;
    }
    const auto rows = Unfilter(png->idat, png->w, png->h, png->ch);
    if (rows.empty()) {
        return result;
    }
    // Rank the filters at level 1 (it orders them as level 9 does, at a fraction of the time), then
    // the best one at full level with both zlib strategies
    std::array<std::pair<std::size_t, int>, 6> rank{};
    std::array<std::vector<u8>, 6> filtered;
    for (int s = 0; s < 6; ++s) {
        filtered[s] = Filter(rows, png->w, png->h, png->ch, s);
        rank[s] = {Deflate(filtered[s], 1, Z_DEFAULT_STRATEGY).size(), s};
    }
    std::sort(rank.begin(), rank.end());
    std::vector<u8> best;
    {
        const int i = 0;
        for (const int strategy : {Z_DEFAULT_STRATEGY, Z_FILTERED}) {
            auto z = Deflate(filtered[rank[i].second], level, strategy);
            if (!z.empty() && (best.empty() || z.size() < best.size())) {
                best = std::move(z);
            }
        }
    }
    std::vector<u8> out(Signature.begin(), Signature.end());
    Chunk(out, "IHDR", png->ihdr);
    static constexpr std::array<u8, 1> mark_body{'1'};
    Chunk(out, CompactChunk, mark_body);
    Chunk(out, "IDAT", best);
    Chunk(out, "IEND", {});
    if (best.empty() || out.size() >= data.size()) {
        result.status = RecompressStatus::NotSmaller;
        return result;
    }
    // The same rows, or the old file stays
    if (Unfilter(best, png->w, png->h, png->ch) != rows) {
        result.status = RecompressStatus::NotSmaller;
        return result;
    }
    result.status = RecompressStatus::Smaller;
    result.bytes = std::move(out);
    return result;
}

void MakeThreadIdle() {
#if defined(__linux__)
    sched_param param{};
    param.sched_priority = 0;
    pthread_setschedparam(pthread_self(), SCHED_IDLE, &param);
    const auto tid = static_cast<id_t>(syscall(SYS_gettid));
    setpriority(PRIO_PROCESS, tid, 19);
#ifdef SYS_ioprio_set
    constexpr int IoprioWhoProcess = 1;
    constexpr int IoprioClassIdle = 3;
    syscall(SYS_ioprio_set, IoprioWhoProcess, 0, IoprioClassIdle << 13);
#endif
#elif defined(__APPLE__)
    pthread_set_qos_class_self_np(QOS_CLASS_BACKGROUND, 0);
#endif
}

CompactProgress CompactFolder(const std::filesystem::path& out, const CompactSettings& settings,
                              Json& state, const std::atomic<bool>& cancel,
                              const std::function<void(const Json&)>& save,
                              const std::function<void(const CompactProgress&)>& progress) {
    if (settings.idle) {
        MakeThreadIdle();
    }
    namespace fs = std::filesystem;
    // Every PNG, in one fixed order; temp files of an interrupted run go
    std::vector<std::string> files;
    std::error_code ec;
    for (fs::recursive_directory_iterator it{out, ec}, end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) {
            continue;
        }
        const auto name = it->path().filename().string();
        if (name.ends_with(std::string{".png"} + std::string{CompactTempSuffix})) {
            std::error_code rm;
            fs::remove(it->path(), rm);
        } else if (name.ends_with(".png")) {
            files.push_back(fs::relative(it->path(), out, ec).generic_string());
        }
    }
    std::sort(files.begin(), files.end());

    CompactProgress p;
    p.total = files.size();
    p.rewritten = static_cast<u64>(JsonInt(state.value("rewritten", Json(0))));
    p.bytes_before = static_cast<u64>(JsonInt(state.value("bytesBefore", Json(0))));
    p.bytes_after = static_cast<u64>(JsonInt(state.value("bytesAfter", Json(0))));
    const std::string cursor = state.value("cursor", std::string{});
    std::size_t i = cursor.empty()
                        ? 0
                        : static_cast<std::size_t>(
                              std::upper_bound(files.begin(), files.end(), cursor) - files.begin());
    p.done = i;
    // finished: files[0..finished) are done; the cursor names the last of them
    const auto record = [&](std::size_t finished) {
        state["cursor"] = finished ? files[finished - 1] : std::string{};
        state["done"] = p.done;
        state["total"] = p.total;
        state["rewritten"] = p.rewritten;
        state["bytesBefore"] = p.bytes_before;
        state["bytesAfter"] = p.bytes_after;
        state["finished"] = p.finished;
        save(state);
    };
    u64 since_save = 0;
    auto last_save = std::chrono::steady_clock::now();
    for (; i < files.size(); ++i) {
        if (cancel) {
            record(i);
            throw Cancelled{};
        }
        const auto t0 = std::chrono::steady_clock::now();
        const auto path = out / files[i];
        if (const auto data = ReadHostFile(path)) {
            auto r = RecompressPng(*data, settings.level);
            if (r.status == RecompressStatus::Smaller) {
                auto tmp = path;
                tmp += std::string{CompactTempSuffix};
                bool ok = false;
                if (std::FILE* f = std::fopen(tmp.string().c_str(), "wb")) {
                    ok = std::fwrite(r.bytes.data(), 1, r.bytes.size(), f) == r.bytes.size();
                    ok = std::fclose(f) == 0 && ok;
                }
                std::error_code rn;
                if (ok) {
                    fs::rename(tmp, path, rn);
                }
                if (!ok || rn) {
                    fs::remove(tmp, rn);
                } else {
                    ++p.rewritten;
                    p.bytes_before += data->size();
                    p.bytes_after += r.bytes.size();
                }
            }
        }
        ++p.done;
        // The cursor every save_every files, and at least every 2 s
        if (++since_save >= settings.save_every ||
            std::chrono::steady_clock::now() - last_save > std::chrono::seconds(2)) {
            since_save = 0;
            last_save = std::chrono::steady_clock::now();
            record(i + 1);
        }
        if (progress) {
            progress(p);
        }
        if (settings.duty > 0 && settings.duty < 1) {
            const auto worked = std::chrono::steady_clock::now() - t0;
            const auto rest = std::chrono::duration_cast<std::chrono::microseconds>(
                worked * ((1.0 - settings.duty) / settings.duty));
            std::this_thread::sleep_for(std::min(rest, std::chrono::microseconds(200000)));
        }
    }
    p.finished = true;
    record(files.size());
    if (progress) {
        progress(p);
    }
    return p;
}

} // namespace CompanionAssets
