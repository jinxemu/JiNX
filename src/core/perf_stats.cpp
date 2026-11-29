// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2017 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <mutex>
#include <numeric>
#include <sstream>
#include <thread>
#include <fmt/chrono.h>
#include <fmt/ranges.h>
#include "common/jinx_env.h"
#include "common/fs/file.h"
#include "common/fs/fs.h"
#include "common/frame_stats_counters.h"
#include "common/fs/path_util.h"
#include "common/settings.h"
#include "core/perf_stats.h"

using namespace std::chrono_literals;
using DoubleSecs = std::chrono::duration<double, std::chrono::seconds::period>;
using std::chrono::duration_cast;
using std::chrono::microseconds;

// Purposefully ignore the first five frames, as there's a significant amount of overhead in
// booting that we shouldn't account for
constexpr std::size_t IgnoreFrames = 5;

namespace Core {

struct PerfStats::FrameStatsLog {
    Common::FS::IOFile file;
    std::string buffer;
    Clock::time_point last_flush = Clock::now();
    u64 last_compiles = 0;
    u64 last_nce_skips = 0;
    u64 last_downloads = 0;
    u64 last_download_waits = 0;
};

PerfStats::PerfStats(u64 title_id_) : title_id(title_id_) {}

PerfStats::~PerfStats() {
    FlushFrameStats();

    if (!Settings::values.record_frame_times || title_id == 0) {
        return;
    }

    const std::time_t t = std::time(nullptr);
    std::ostringstream stream;
    std::copy(perf_history.begin() + IgnoreFrames, perf_history.begin() + current_index,
              std::ostream_iterator<double>(stream, "\n"));

    const auto path = Common::FS::GetEdenPath(Common::FS::EdenPath::LogDir);
    // %F Date format expanded is "%Y-%m-%d"
    const auto filename = fmt::format("{}_{:016X}.csv",
        [&] {
            std::ostringstream oss;
            oss << std::put_time(std::localtime(&t), "%F-%H-%M");
            return oss.str();
        }(),
        title_id);

    const auto filepath = path / filename;

    if (Common::FS::CreateParentDir(filepath)) {
        Common::FS::IOFile file(filepath, Common::FS::FileAccessMode::Write,
                                Common::FS::FileType::TextFile);
        void(file.WriteString(stream.str()));
    }
}

void PerfStats::BeginSystemFrame() {
    std::scoped_lock lock{object_mutex};

    frame_begin = Clock::now();
}

void PerfStats::EndSystemFrame() {
    std::scoped_lock lock{object_mutex};

    auto frame_end = Clock::now();
    const auto frame_time = frame_end - frame_begin;
    WriteFrameStatsRow(frame_end, frame_time);
    if (current_index < perf_history.size()) {
        perf_history[current_index++] =
            std::chrono::duration<double, std::milli>(frame_time).count();
    }
    accumulated_frametime += frame_time;
    system_frames += 1;

    previous_frame_length = frame_end - previous_frame_end;
    previous_frame_end = frame_end;
}

void PerfStats::EndGameFrame() {
    game_frames.fetch_add(1, std::memory_order_relaxed);
}

double PerfStats::GetMeanFrametime() const {
    std::scoped_lock lock{object_mutex};

    if (current_index <= IgnoreFrames) {
        return 0;
    }

    const double sum = std::accumulate(perf_history.begin() + IgnoreFrames,
                                       perf_history.begin() + current_index, 0.0);
    return sum / static_cast<double>(current_index - IgnoreFrames);
}

PerfStatsResults PerfStats::GetAndResetStats(microseconds current_system_time_us) {
    std::scoped_lock lock{object_mutex};

    const auto now = Clock::now();
    // Walltime elapsed since stats were reset
    const auto interval = duration_cast<DoubleSecs>(now - reset_point).count();

    const auto system_us_per_second = (current_system_time_us - reset_point_system_us) / interval;
    const auto current_frames = static_cast<double>(game_frames.load(std::memory_order_relaxed));
    const auto current_fps = current_frames / interval;
    const PerfStatsResults results{
        .system_fps = static_cast<double>(system_frames) / interval,
        .average_game_fps = (current_fps + previous_fps) / 2.0,
        .frametime = duration_cast<DoubleSecs>(accumulated_frametime).count() /
                     static_cast<double>(system_frames),
        .emulation_speed = system_us_per_second.count() / 1'000'000.0,
    };

    // Reset counters
    reset_point = now;
    reset_point_system_us = current_system_time_us;
    accumulated_frametime = Clock::duration::zero();
    system_frames = 0;
    game_frames.store(0, std::memory_order_relaxed);
    previous_fps = current_fps;
    last_results = results;

    return results;
}

void PerfStats::WriteFrameStatsRow(Clock::time_point frame_end, Clock::duration frame_time) {
    if (!frame_stats_checked) {
        frame_stats_checked = true;
        const char* env = Common::GetJinxEnv("JINX_FRAME_STATS", "EDINX_FRAME_STATS");
        const bool env_on = env != nullptr && std::strcmp(env, "1") == 0;
        if (title_id == 0 || !(env_on || Settings::values.frame_stats_log.GetValue())) {
            return;
        }
        const std::time_t t = std::time(nullptr);
        std::ostringstream stamp;
        stamp << std::put_time(std::localtime(&t), "%Y%m%d-%H%M%S");
        const auto filepath = Common::FS::GetEdenPath(Common::FS::EdenPath::LogDir) /
                              fmt::format("frame_stats_{:016X}_{}.csv", title_id, stamp.str());
        if (!Common::FS::CreateParentDir(filepath)) {
            return;
        }
        auto log = std::make_shared<FrameStatsLog>();
        log->file = Common::FS::IOFile(filepath, Common::FS::FileAccessMode::Write,
                                       Common::FS::FileType::TextFile);
        if (!log->file.IsOpen()) {
            return;
        }
        log->buffer =
            "host_ns,frame_ms,present_interval_ms,system_fps,game_fps,speed,"
            "pipeline_compiles,nce_skipped,image_downloads,download_waits\n";
        log->last_compiles = Common::FrameStatsCounters::pipeline_compiles.load();
        log->last_nce_skips = Common::FrameStatsCounters::nce_skipped_instructions.load();
        log->last_downloads = Common::FrameStatsCounters::image_downloads.load();
        log->last_download_waits = Common::FrameStatsCounters::image_download_waits.load();
        frame_stats = std::move(log);
    }
    if (!frame_stats) {
        return;
    }
    auto& log = *frame_stats;

    const u64 compiles = Common::FrameStatsCounters::pipeline_compiles.load(std::memory_order_relaxed);
    const u64 nce_skips =
        Common::FrameStatsCounters::nce_skipped_instructions.load(std::memory_order_relaxed);
    const u64 downloads =
        Common::FrameStatsCounters::image_downloads.load(std::memory_order_relaxed);
    const u64 download_waits =
        Common::FrameStatsCounters::image_download_waits.load(std::memory_order_relaxed);
    const auto host_ns =
        std::chrono::duration_cast<std::chrono::nanoseconds>(frame_end.time_since_epoch()).count();
    const double frame_ms = std::chrono::duration<double, std::milli>(frame_time).count();
    const double interval_ms =
        std::chrono::duration<double, std::milli>(frame_end - previous_frame_end).count();
    fmt::format_to(std::back_inserter(log.buffer), "{},{:.3f},{:.3f},{:.2f},{:.2f},{:.3f},{},{},{},{}\n",
                   host_ns, frame_ms, interval_ms, last_results.system_fps,
                   last_results.average_game_fps, last_results.emulation_speed,
                   compiles - log.last_compiles, nce_skips - log.last_nce_skips,
                   downloads - log.last_downloads, download_waits - log.last_download_waits);
    log.last_compiles = compiles;
    log.last_nce_skips = nce_skips;
    log.last_downloads = downloads;
    log.last_download_waits = download_waits;

    if (frame_end - log.last_flush >= 1s) {
        log.last_flush = frame_end;
        FlushFrameStats();
    }
}

void PerfStats::FlushFrameStats() {
    if (!frame_stats || frame_stats->buffer.empty()) {
        return;
    }
    void(frame_stats->file.WriteString(frame_stats->buffer));
    void(frame_stats->file.Flush());
    frame_stats->buffer.clear();
}

double PerfStats::GetLastFrameTimeScale() const {
    std::scoped_lock lock{object_mutex};

    constexpr double FRAME_LENGTH = 1.0 / 60;
    return duration_cast<DoubleSecs>(previous_frame_length).count() / FRAME_LENGTH;
}

void SpeedLimiter::DoSpeedLimiting(microseconds current_system_time_us) {
    if (Settings::values.use_multi_core.GetValue() ||
        !Settings::values.use_speed_limit.GetValue()) {
        return;
    }

    auto now = Clock::now();

    const double sleep_scale = Settings::SpeedLimit() / 100.0;

    // Max lag caused by slow frames. Shouldn't be more than the length of a frame at the current
    // speed percent or it will clamp too much and prevent this from properly limiting to that
    // percent. High values means it'll take longer after a slow frame to recover and start
    // limiting
    const microseconds max_lag_time_us = duration_cast<microseconds>(
        std::chrono::duration<double, std::chrono::microseconds::period>(25ms / sleep_scale));
    speed_limiting_delta_err += duration_cast<microseconds>(
        std::chrono::duration<double, std::chrono::microseconds::period>(
            (current_system_time_us - previous_system_time_us) / sleep_scale));
    speed_limiting_delta_err -= duration_cast<microseconds>(now - previous_walltime);
    speed_limiting_delta_err =
        std::clamp(speed_limiting_delta_err, -max_lag_time_us, max_lag_time_us);

    if (speed_limiting_delta_err > microseconds::zero()) {
        std::this_thread::sleep_for(speed_limiting_delta_err);
        auto now_after_sleep = Clock::now();
        speed_limiting_delta_err -= duration_cast<microseconds>(now_after_sleep - now);
        now = now_after_sleep;
    }

    previous_system_time_us = current_system_time_us;
    previous_walltime = now;
}

} // namespace Core
