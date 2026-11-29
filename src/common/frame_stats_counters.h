// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>

#include "common/common_types.h"

namespace Common::FrameStatsCounters {

/// Total shader pipelines (graphics and compute) whose compilation was started this run.
inline std::atomic<u64> pipeline_compiles{0};

/// Total guest instructions NCE could not handle in a fault and silently skipped this run.
inline std::atomic<u64> nce_skipped_instructions{0};

/// Total GPU-modified images downloaded because the guest CPU or a GPU engine read their memory.
inline std::atomic<u64> image_downloads{0};

/// Total host waits for the GPU (queue drains) done to complete those image downloads.
inline std::atomic<u64> image_download_waits{0};

} // namespace Common::FrameStatsCounters
