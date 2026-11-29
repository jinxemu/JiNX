// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Compaction: after a build, every PNG of the output is encoded again, losslessly and harder
// (zlib level 9, the best of several row filters), one file at a time in the background. A file
// is replaced only by a smaller one with the same pixels (checked by decoding the new bytes), via a
// temp file next to it and a rename, so the app never sees a partial file and at most one temp file
// exists. A cursor in assets-progress.json lets a stopped run go on where it was.

#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <span>
#include <vector>

#include "common/common_types.h"
#include "companion_assets/formats.h"

namespace CompanionAssets {

/// The ancillary chunk a compacted PNG carries (after IHDR): such a file is skipped at once.
/// Readers ignore it (ancillary, private).
inline constexpr char CompactChunk[5] = "wfCp";
/// The suffix of the temp file next to the PNG being replaced.
inline constexpr std::string_view CompactTempSuffix = ".cpt";

enum class RecompressStatus {
    Unsupported, // not an 8-bit RGB/RGBA non-interlaced PNG with only IHDR/IDAT/IEND: left alone
    Marked,      // compacted before
    NotSmaller,  // the stronger encoding is not smaller: left as it is
    Smaller,     // `bytes` is the new file
};

struct RecompressResult {
    RecompressStatus status = RecompressStatus::Unsupported;
    std::vector<u8> bytes;
};

/// The PNG encoded again at `level` with the smallest of the row filters tried (none, each fixed
/// filter, the per-row choice), verified to decode to the same rows.
RecompressResult RecompressPng(std::span<const u8> png, int level = 9);
/// True when the PNG carries CompactChunk (reads only the start of the file).
bool IsCompactedPng(std::span<const u8> head);

struct CompactSettings {
    int level = 9;
    bool idle = true;            // SCHED_IDLE + nice 19 + idle I/O priority on the worker (Linux)
    double duty = 0.5;           // share of the time the worker works; it sleeps the rest
    u64 save_every = 64;         // files between cursor writes
};

struct CompactProgress {
    u64 done = 0;   // files looked at (all runs)
    u64 total = 0;  // PNG files in the output
    u64 rewritten = 0;
    u64 bytes_before = 0; // of the files rewritten
    u64 bytes_after = 0;
    bool finished = false;
};

/// Compacts every PNG under out in sorted order, from the cursor in `state` (a JSON object:
/// {"cursor", "done", "rewritten", "bytesBefore", "bytesAfter", "finished"}; changed in place).
/// save(state) is called every save_every files and at the end; progress() after every file.
/// Runs on the calling thread (lowered as the settings say). Throws Cancelled when cancel is set.
/// Leftover temp files of an interrupted run are removed first.
CompactProgress CompactFolder(const std::filesystem::path& out, const CompactSettings& settings,
                              Json& state, const std::atomic<bool>& cancel,
                              const std::function<void(const Json&)>& save,
                              const std::function<void(const CompactProgress&)>& progress);

/// Puts the calling thread at the lowest CPU and I/O priority (Linux: SCHED_IDLE, nice 19,
/// IOPRIO_CLASS_IDLE; macOS: background QoS).
void MakeThreadIdle();

} // namespace CompanionAssets
