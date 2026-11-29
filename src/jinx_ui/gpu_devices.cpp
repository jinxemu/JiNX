// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <optional>
#include <string>
#include <vector>

#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>

#include <fmt/format.h>

#include "common/settings.h"
#include "common/settings_game_defaults.h"
#include "dialogs.h"
#include "game_properties.h"
#include "gpu_devices.h"
#include "qt_common/config/qt_config.h"
#include "ui_config.h"
#include "video_core/vulkan_common/vulkan_instance.h"
#include "video_core/vulkan_common/vulkan_library.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace JinxUi {

namespace {

struct DeviceInfo {
    std::string name;
    std::string driver;  ///< short driver name ("Turnip", "RADV")
    std::string version; ///< the driver's own version text, else its version number
    bool turnip = false;
};

struct Enumeration {
    std::vector<DeviceInfo> devices;
    std::string error; ///< empty when the list could be read
};

std::string VersionText(const VkPhysicalDeviceProperties& properties,
                        const VkPhysicalDeviceDriverProperties& driver) {
    // Mesa and most drivers say it best themselves ("Mesa 25.1.0")
    const std::string info = driver.driverInfo;
    if (!info.empty()) {
        return info;
    }
    const u32 version = properties.driverVersion;
    if (driver.driverID == VK_DRIVER_ID_NVIDIA_PROPRIETARY) {
        return fmt::format("{}.{}.{}.{}", (version >> 22) & 0x3ff, (version >> 14) & 0x0ff,
                           (version >> 6) & 0x0ff, version & 0x003f);
    }
    return fmt::format("{}.{}.{}", VK_VERSION_MAJOR(version), VK_VERSION_MINOR(version),
                       VK_VERSION_PATCH(version));
}

/// A bare instance, the devices in the order the renderer indexes them (renderer_vulkan.cpp
/// CreateDevice), and their driver properties. No surface: the list does not depend on one.
Enumeration Enumerate() {
    Enumeration out;
    try {
        const auto library = Vulkan::OpenLibrary();
        if (!library || !library->IsOpen()) {
            out.error = "no Vulkan loader";
            return out;
        }
        Vulkan::vk::InstanceDispatch dld;
        const Vulkan::vk::Instance instance = Vulkan::CreateInstance(*library, dld, VK_API_VERSION_1_1);
        // The driver must stay loaded: it keeps thread-exit handlers on this worker thread
        Vulkan::PinLoadedLibraries(*library);
        for (const VkPhysicalDevice handle : instance.EnumeratePhysicalDevices()) {
            VkPhysicalDeviceDriverProperties driver{};
            driver.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
            VkPhysicalDeviceProperties2 properties{};
            properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
            properties.pNext = &driver;
            dld.vkGetPhysicalDeviceProperties2(handle, &properties);

            DeviceInfo info;
            info.name = properties.properties.deviceName;
            info.driver = Vulkan::vk::GetDriverName(driver);
            if (info.driver.empty()) {
                info.driver = driver.driverName[0] != '\0' ? driver.driverName : "Unknown";
            }
            info.version = VersionText(properties.properties, driver);
            info.turnip = driver.driverID == VK_DRIVER_ID_MESA_TURNIP;
            out.devices.push_back(std::move(info));
        }
        if (out.devices.empty()) {
            out.error = "no Vulkan device";
        }
    } catch (const Vulkan::vk::Exception& exception) {
        out.error = exception.what();
    }
    return out;
}

/// What the game sets for vulkan_device, or nothing.
std::optional<int> OwnIndex(u64 program_id) {
    const auto config = GameProperties::OpenSettingsFile(program_id);
    if (!config) {
        return std::nullopt;
    }
    const auto values = config->ReadGameSettingValues();
    const auto found = values.find(Settings::values.vulkan_device.GetLabel());
    if (found == values.end()) {
        return std::nullopt;
    }
    try {
        return std::stoi(found->second);
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<int> BuiltInIndex(u64 program_id) {
    const auto value = Settings::GameDefault(program_id, Settings::values.vulkan_device.GetLabel());
    if (!value) {
        return std::nullopt;
    }
    try {
        return std::stoi(std::string(*value));
    } catch (...) {
        return std::nullopt;
    }
}

} // namespace

GpuDevices::GpuDevices(QObject* parent) : QObject(parent) {}

GpuDevices::~GpuDevices() = default;

void GpuDevices::Changed() {
    ++rev;
    emit changed();
}

void GpuDevices::load() {
    if (loaded || is_loading) {
        return;
    }
    is_loading = true;
    emit changed();
    auto* watcher = new QFutureWatcher<Enumeration>(this);
    connect(watcher, &QFutureWatcher<Enumeration>::finished, this, [this, watcher] {
        const Enumeration result = watcher->result();
        watcher->deleteLater();
        list.clear();
        for (std::size_t i = 0; i < result.devices.size(); ++i) {
            const DeviceInfo& device = result.devices[i];
            QVariantMap entry;
            entry.insert(QStringLiteral("index"), static_cast<int>(i));
            entry.insert(QStringLiteral("name"), QString::fromStdString(device.name));
            entry.insert(QStringLiteral("driver"), QString::fromStdString(device.driver));
            entry.insert(QStringLiteral("version"), QString::fromStdString(device.version));
            entry.insert(QStringLiteral("turnip"), device.turnip);
            list.push_back(entry);
        }
        problem = result.error.empty()
                      ? QString{}
                      : tr("No Vulkan device was found (%1). Games cannot start without one.")
                            .arg(QString::fromStdString(result.error));
        is_loading = false;
        loaded = true;
        Changed();
    });
    watcher->setFuture(QtConcurrent::run(&Enumerate));
}

QVariantMap GpuDevices::state(const QString& titleId) {
    const u64 program_id = GameProperties::ProgramId(titleId);
    Config().ReloadSettingValues();
    const int global_index = static_cast<int>(Settings::values.vulkan_device.GetValue());
    int selected = global_index;
    bool own = false;
    QString source;
    if (program_id != 0) {
        if (const auto value = OwnIndex(program_id)) {
            selected = *value;
            own = true;
            source = tr("Set for this game");
        } else if (const auto built_in = BuiltInIndex(program_id)) {
            selected = *built_in;
            source = tr("JiNX default for this game");
        } else {
            source = tr("Global");
        }
    }
    QVariantMap out;
    out.insert(QStringLiteral("perGame"), program_id != 0);
    out.insert(QStringLiteral("own"), own);
    out.insert(QStringLiteral("selected"), selected);
    out.insert(QStringLiteral("globalIndex"), global_index);
    out.insert(QStringLiteral("source"), source);

    const auto describe = [this](int index) -> QVariantMap {
        if (index >= 0 && index < list.size()) {
            return list[index].toMap();
        }
        return {};
    };
    const QVariantMap device = describe(selected);
    const bool missing = loaded && device.isEmpty();
    out.insert(QStringLiteral("missing"), missing);
    out.insert(QStringLiteral("turnip"), device.value(QStringLiteral("turnip")).toBool());
    out.insert(QStringLiteral("name"),
               !device.isEmpty() ? device.value(QStringLiteral("name")).toString()
               : missing         ? tr("Device %1 (not found)").arg(selected + 1)
                                 : tr("Device %1").arg(selected + 1));
    const QVariantMap global_device = describe(global_index);
    out.insert(QStringLiteral("globalName"),
               !global_device.isEmpty() ? global_device.value(QStringLiteral("name")).toString()
                                        : tr("Device %1").arg(global_index + 1));
    return out;
}

void GpuDevices::select(const QString& titleId, int index) {
    if (index < 0) {
        return;
    }
    const u64 program_id = GameProperties::ProgramId(titleId);
    const std::string value = std::to_string(index);
    bool saved = false;
    if (program_id != 0) {
        const auto config = GameProperties::OpenSettingsFile(program_id);
        // The game reads its file when it starts; keep its settings as they were then
        if (!config || GameProperties::RefuseWhileRunning()) {
            return;
        }
        saved = config->SaveGameSettingValues({{&Settings::values.vulkan_device, value}});
    } else {
        Config().ReloadSettingValues();
        Settings::values.vulkan_device.LoadString(value);
        saved = Config().SaveSettingValues({&Settings::values.vulkan_device});
    }
    if (!saved) {
        Dialogs::instance()->showMessage(
            tr("Cannot save"),
            tr("The settings file could not be saved. Check that the disk is not full or read-only."));
    }
    Changed();
}

void GpuDevices::useGlobal(const QString& titleId) {
    const u64 program_id = GameProperties::ProgramId(titleId);
    const auto config = GameProperties::OpenSettingsFile(program_id);
    if (!config || !OwnIndex(program_id) || GameProperties::RefuseWhileRunning()) {
        return;
    }
    if (!config->SaveGameSettingValues({{&Settings::values.vulkan_device, std::nullopt}})) {
        Dialogs::instance()->showMessage(
            tr("Cannot save"),
            tr("The settings file could not be saved. Check that the disk is not full or read-only."));
    }
    Changed();
}

QStringList GpuDevices::DescribeDevices(QString* error) {
    const Enumeration result = Enumerate();
    QStringList out;
    for (std::size_t i = 0; i < result.devices.size(); ++i) {
        const DeviceInfo& device = result.devices[i];
        out.push_back(QStringLiteral("%1: %2 (%3, %4)%5")
                          .arg(i)
                          .arg(QString::fromStdString(device.name), QString::fromStdString(device.driver),
                               QString::fromStdString(device.version),
                               device.turnip ? QStringLiteral(" [Turnip]") : QString{}));
    }
    if (error) {
        *error = QString::fromStdString(result.error);
    }
    return out;
}

} // namespace JinxUi
