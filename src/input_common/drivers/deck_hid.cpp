// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "input_common/drivers/deck_hid.h"

#ifdef INPUT_COMMON_HAS_DECK_HID

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <optional>
#include <string_view>
#include <system_error>
#include <thread>

#include <fcntl.h>
#include <linux/hidraw.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "common/logging.h"
#include "common/param_package.h"
#include "common/settings.h"
#include "common/thread.h"
#include "common/uuid.h"

namespace InputCommon {

namespace {

constexpr u16 deck_vendor_id = 0x28de;
constexpr u16 deck_product_id = 0x1205;

// Layout of SteamDeckStatePacket_t (packed, little endian) behind ValveInReportHeader_t, from
// SDL3 src/joystick/hidapi/steam/controller_structs.h. The header is u16 version, u8 type,
// u8 length; the state fields follow it.
constexpr u8 report_type_deck_state = 9; // ID_CONTROLLER_DECK_STATE
constexpr std::size_t offset_accel = 24;  // s16 X, Y, Z
constexpr std::size_t offset_gyro = 30;   // s16 X, Y, Z
constexpr std::size_t min_report_size = offset_gyro + 3 * sizeof(s16);

// Scales from SDL_hidapi_steamdeck.c (HIDAPI_DriverSteamDeck_HandleState): the full s16 range is
// +-2 g for the accelerometer and +-2000 deg/s for the gyroscope.
constexpr float accel_full_scale_g = 2.0f;
constexpr float gyro_full_scale_dps = 2000.0f;

constexpr float standard_gravity = 9.80665f;
constexpr float pi = std::numbers::pi_v<float>;

// A real report is far below this; it only guards against a stuck stream
constexpr std::chrono::microseconds max_delta{100'000};

s16 ReadS16(const u8* data, std::size_t offset) {
    s16 value;
    std::memcpy(&value, data + offset, sizeof(value));
    return value;
}

bool IsDeckDevice(int fd) {
    hidraw_devinfo info{};
    if (ioctl(fd, HIDIOCGRAWINFO, &info) < 0) {
        return false;
    }
    return static_cast<u16>(info.vendor) == deck_vendor_id &&
           static_cast<u16>(info.product) == deck_product_id;
}

/// True if the sysfs uevent of a hidraw node names a Steam Deck controller. A node whose uevent
/// cannot be read yields nullopt and is checked by opening it instead.
std::optional<bool> UeventIsDeck(const std::filesystem::path& node) {
    std::ifstream uevent{node / "device" / "uevent"};
    if (!uevent) {
        return std::nullopt;
    }
    std::string line;
    while (std::getline(uevent, line)) {
        // HID_ID=0003:000028DE:00001205 (bus:vendor:product, hexadecimal)
        constexpr std::string_view key = "HID_ID=";
        if (line.compare(0, key.size(), key) != 0) {
            continue;
        }
        unsigned bus = 0;
        unsigned vendor = 0;
        unsigned product = 0;
        if (std::sscanf(line.c_str() + key.size(), "%x:%x:%x", &bus, &vendor, &product) != 3) {
            return std::nullopt;
        }
        return vendor == deck_vendor_id && product == deck_product_id;
    }
    return std::nullopt;
}

} // namespace

bool DeckHidNodeAvailable() {
    std::error_code ec;
    std::filesystem::directory_iterator it{"/sys/class/hidraw", ec};
    for (; !ec && it != std::filesystem::directory_iterator{}; it.increment(ec)) {
        if (UeventIsDeck(it->path()) != true) {
            continue;
        }
        const std::string path = "/dev/" + it->path().filename().string();
        if (access(path.c_str(), R_OK) == 0) {
            return true;
        }
    }
    return false;
}

DeckHid::DeckHid(std::string input_engine_)
    : InputEngine(std::move(input_engine_)),
      // Fixed identifier so saved mappings stay valid whether or not the device is present
      identifier{.guid = Common::UUID{"28de1205-0000-0000-0000-000000000000"},
                 .port = 0,
                 .pad = 0} {
    PreSetController(identifier);
    PreSetMotion(identifier, 0);

    stop_fd = eventfd(0, EFD_CLOEXEC);
    if (stop_fd < 0) {
        LOG_WARNING(Input, "Deck HID motion disabled, eventfd failed: {}", std::strerror(errno));
        return;
    }
    thread = std::thread{[this] { ThreadLoop(); }};
}

DeckHid::~DeckHid() {
    stop_requested = true;
    if (thread.joinable()) {
        WakeThread();
        thread.join();
    }
    if (stop_fd >= 0) {
        close(stop_fd);
    }
}

bool DeckHid::IsActive() const {
    return active;
}

void DeckHid::WakeThread() const {
    const u64 one = 1;
    if (write(stop_fd, &one, sizeof(one)) < 0) {
        LOG_ERROR(Input, "Deck HID could not wake its reader: {}", std::strerror(errno));
    }
}

std::vector<DeckHid::Candidate> DeckHid::ScanDevices() const {
    std::vector<Candidate> found;
    std::error_code ec;
    std::filesystem::directory_iterator it{"/sys/class/hidraw", ec};
    // The increment can fail when a node disappears during the scan, so use the error code form
    for (; !ec && it != std::filesystem::directory_iterator{}; it.increment(ec)) {
        // Skip other people's devices without opening them when sysfs already says what they are
        if (UeventIsDeck(it->path()) == false) {
            continue;
        }
        const std::string path = "/dev/" + it->path().filename().string();
        // Read only: this engine never sends feature or output reports
        const int fd = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) {
            continue;
        }
        if (!IsDeckDevice(fd)) {
            close(fd);
            continue;
        }
        found.push_back({.fd = fd, .path = path});
    }
    return found;
}

void DeckHid::WaitForDevices(int inotify_fd) {
    // New nodes, and nodes whose permissions were just fixed by udev, show up as events in /dev.
    // The timeout is only a safety net for file systems without notifications.
    pollfd fds[2] = {{.fd = stop_fd, .events = POLLIN, .revents = 0},
                     {.fd = inotify_fd, .events = POLLIN, .revents = 0}};
    const int count = inotify_fd >= 0 ? 2 : 1;
    const int timeout_ms = inotify_fd >= 0 ? 30'000 : 5'000;
    if (poll(fds, static_cast<nfds_t>(count), timeout_ms) > 0 && count == 2 &&
        (fds[1].revents & POLLIN) != 0) {
        char buffer[4096];
        while (read(inotify_fd, buffer, sizeof(buffer)) > 0) {
        }
        // Let udev finish setting up the node
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

void DeckHid::ThreadLoop() {
    Common::SetCurrentThreadName("DeckHid");

    int watch_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (watch_fd >= 0 &&
        inotify_add_watch(watch_fd, "/dev", IN_CREATE | IN_ATTRIB) < 0) {
        close(watch_fd);
        watch_fd = -1;
    }

    while (!stop_requested) {
        auto candidates = ScanDevices();
        if (candidates.empty()) {
            WaitForDevices(watch_fd);
            continue;
        }
        // Listed as soon as a node is open so a first-run mapping does not depend on the first
        // report arriving in time
        present = true;
        RunDevices(candidates);
        for (const auto& candidate : candidates) {
            if (candidate.fd >= 0) {
                close(candidate.fd);
            }
        }
        active = false;
        present = false;
        have_last = false;
        if (!stop_requested) {
            // The device went away or never delivered reports; wait for /dev to change
            WaitForDevices(watch_fd);
        }
    }
    if (watch_fd >= 0) {
        close(watch_fd);
    }
}

void DeckHid::RunDevices(std::vector<Candidate>& candidates) {
    // A Deck exposes several hidraw nodes and only one carries the gamepad state. All of them
    // are polled; the first to deliver a state report becomes the source and the rest are closed.
    int active_index = -1;
    u8 buffer[128];

    while (!stop_requested) {
        std::vector<pollfd> fds;
        std::vector<std::size_t> indices;
        fds.push_back({.fd = stop_fd, .events = POLLIN, .revents = 0});
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            if (candidates[i].fd >= 0) {
                fds.push_back({.fd = candidates[i].fd, .events = POLLIN, .revents = 0});
                indices.push_back(i);
            }
        }
        if (indices.empty()) {
            return;
        }
        if (poll(fds.data(), static_cast<nfds_t>(fds.size()), -1) < 0) {
            if (errno == EINTR) {
                continue;
            }
            return;
        }
        if ((fds[0].revents & POLLIN) != 0) {
            return;
        }
        for (std::size_t k = 0; k < indices.size(); ++k) {
            const std::size_t i = indices[k];
            const short revents = fds[k + 1].revents;
            if ((revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
                close(candidates[i].fd);
                candidates[i].fd = -1;
                if (active_index == static_cast<int>(i)) {
                    return;
                }
                continue;
            }
            if ((revents & POLLIN) == 0) {
                continue;
            }
            const ssize_t size = read(candidates[i].fd, buffer, sizeof(buffer));
            if (size < 0) {
                if (errno == EAGAIN || errno == EINTR) {
                    continue;
                }
                close(candidates[i].fd);
                candidates[i].fd = -1;
                if (active_index == static_cast<int>(i)) {
                    return;
                }
                continue;
            }
            if (active_index >= 0 && active_index != static_cast<int>(i)) {
                continue;
            }
            if (!HandleReport(buffer, static_cast<std::size_t>(size))) {
                continue;
            }
            if (active_index < 0) {
                active_index = static_cast<int>(i);
                for (std::size_t j = 0; j < candidates.size(); ++j) {
                    if (j != i && candidates[j].fd >= 0) {
                        close(candidates[j].fd);
                        candidates[j].fd = -1;
                    }
                }
                rate_start = std::chrono::steady_clock::now();
                rate_count = 0;
                rate_logged = false;
                active = true;
                LOG_INFO(Input, "Deck HID motion source: {}", candidates[i].path);
            }
        }
    }
}

bool DeckHid::HandleReport(const u8* data, std::size_t size) {
    if (size < min_report_size) {
        return false;
    }
    const u16 version = static_cast<u16>(data[0] | (data[1] << 8));
    if (version != 1 || data[2] != report_type_deck_state) {
        return false;
    }

    const auto now = std::chrono::steady_clock::now();
    if (active && !rate_logged) {
        ++rate_count;
        if (now - rate_start >= std::chrono::seconds(1)) {
            LOG_INFO(Input, "Deck HID motion report rate: {} per second", rate_count);
            rate_logged = true;
        }
    }

    // Same conversion as SDL3's Steam Deck driver, expressed as SDL sensor values
    // (accel in m/s^2, gyro in rad/s)
    const auto accel_si = [&](std::size_t offset) {
        return static_cast<float>(ReadS16(data, offset)) / 32768.0f * accel_full_scale_g *
               standard_gravity;
    };
    const auto gyro_si = [&](std::size_t offset) {
        return static_cast<float>(ReadS16(data, offset)) / 32768.0f * gyro_full_scale_dps *
               (pi / 180.0f);
    };
    const float sdl_accel[3] = {accel_si(offset_accel), accel_si(offset_accel + 4),
                                -accel_si(offset_accel + 2)};
    const float sdl_gyro[3] = {gyro_si(offset_gyro), gyro_si(offset_gyro + 4),
                               -gyro_si(offset_gyro + 2)};

    // Then SDLDriver::UpdateMotion's mapping into Eden's motion units
    BasicMotion motion{};
    motion.accel_x = -sdl_accel[0] / standard_gravity;
    motion.accel_y = sdl_accel[2] / standard_gravity;
    motion.accel_z = -sdl_accel[1] / standard_gravity;
    motion.gyro_x = sdl_gyro[0] / (pi * 2);
    motion.gyro_y = -sdl_gyro[2] / (pi * 2);
    motion.gyro_z = sdl_gyro[1] / (pi * 2);

    if (!have_last) {
        have_last = true;
        last_report = now;
        return true;
    }
    const auto delta = std::min(
        std::chrono::duration_cast<std::chrono::microseconds>(now - last_report), max_delta);
    last_report = now;
    if (delta.count() <= 0) {
        return true;
    }
    motion.delta_timestamp = static_cast<u64>(delta.count());
    SetMotion(identifier, 0, motion);
    return true;
}

std::vector<Common::ParamPackage> DeckHid::GetInputDevices() const {
    std::vector<Common::ParamPackage> devices;
    if (!present && !active) {
        return devices;
    }
    Common::ParamPackage params;
    params.Set("engine", GetEngineName());
    params.Set("display", "Steam Deck Motion (HID)");
    params.Set("guid", identifier.guid.RawString());
    params.Set("port", static_cast<int>(identifier.port));
    params.Set("pad", static_cast<int>(identifier.pad));
    devices.emplace_back(params);
    return devices;
}

MotionMapping DeckHid::GetMotionMappingForDevice(const Common::ParamPackage& params) {
    if (!params.Has("guid") || !params.Has("port") || !params.Has("pad")) {
        return {};
    }
    const auto build = [&] {
        Common::ParamPackage motion_params;
        motion_params.Set("engine", GetEngineName());
        motion_params.Set("guid", params.Get("guid", ""));
        motion_params.Set("port", params.Get("port", 0));
        motion_params.Set("pad", params.Get("pad", 0));
        motion_params.Set("motion", 0);
        return motion_params;
    };
    MotionMapping mapping = {};
    mapping.insert_or_assign(Settings::NativeMotion::MotionLeft, build());
    mapping.insert_or_assign(Settings::NativeMotion::MotionRight, build());
    return mapping;
}

Common::Input::ButtonNames DeckHid::GetUIName(
    [[maybe_unused]] const Common::ParamPackage& params) const {
    return Common::Input::ButtonNames::Engine;
}

} // namespace InputCommon

#endif
