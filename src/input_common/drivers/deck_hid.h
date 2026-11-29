// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// The Steam Deck controller's HID reports carry gyro and accelerometer data. Steam Input's
// virtual pad (what SDL sees in Game Mode) drops them, so this engine reads the HID device
// directly. Linux only.
#if defined(__linux__) && !defined(__ANDROID__)
#define INPUT_COMMON_HAS_DECK_HID

#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include "common/common_types.h"
#include "input_common/input_engine.h"

namespace InputCommon {

/// True if a readable hidraw node of a Steam Deck controller exists right now. Only looks at sysfs
/// and file permissions, nothing is opened.
bool DeckHidNodeAvailable();

/// Motion-only input engine fed by raw reports of a Steam Deck controller (USB 28de:1205), real
/// or emulated. The device is opened read-only; nothing is ever written to it.
class DeckHid final : public InputEngine {
public:
    explicit DeckHid(std::string input_engine_);
    ~DeckHid() override;

    /// True while a hidraw node is delivering Deck state reports
    bool IsActive() const;

    /// Used for automapping features
    std::vector<Common::ParamPackage> GetInputDevices() const override;
    MotionMapping GetMotionMappingForDevice(const Common::ParamPackage& params) override;
    Common::Input::ButtonNames GetUIName(const Common::ParamPackage& params) const override;

private:
    struct Candidate {
        int fd{-1};
        std::string path;
    };

    void ThreadLoop();
    std::vector<Candidate> ScanDevices() const;
    /// Waits for a change in /dev (or stop) while no device delivers reports
    void WaitForDevices(int inotify_fd);
    /// Reads from the candidates until the active one disappears or a stop is requested
    void RunDevices(std::vector<Candidate>& candidates);
    bool HandleReport(const u8* data, std::size_t size);
    void WakeThread() const;

    const PadIdentifier identifier;

    std::thread thread;
    std::atomic<bool> stop_requested{false};
    /// A matching node is open (it may not have delivered a report yet)
    std::atomic<bool> present{false};
    /// A node is delivering Deck state reports
    std::atomic<bool> active{false};
    int stop_fd{-1};

    // Only touched by the reader thread
    bool have_last{};
    std::chrono::steady_clock::time_point last_report;
    std::chrono::steady_clock::time_point rate_start;
    u32 rate_count{};
    bool rate_logged{};
};

} // namespace InputCommon

#endif
