// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <csignal>

#include <sys/prctl.h>
#include <unistd.h>

#include <QCoreApplication>
#include <QFileInfo>
#include <QKeyEvent>
#include <QProcess>
#include <QProcessEnvironment>

#include "common/logging.h"
#include "common/settings.h"
#include "core/core.h"
#include "hid_core/frontend/emulated_controller.h"
#include "hid_core/hid_core.h"
#include "hid_core/hid_types.h"
#include "qt_common/in_game_menu_channel.h"
#include "yuzu/in_game_menu_link.h"

namespace {

/// How long Start + Select must be held
constexpr int kHoldMs = 1000;
/// After "resume", how often and how long to wait for every button to be released
constexpr int kReleasePollMs = 30;
constexpr int kReleaseMaxChecks = 50;
/// The key a Steam Input binding sends to open the menu
constexpr int kMenuKey = Qt::Key_F1;
/// A, B, X, Y, the stick clicks, L, R, ZL, ZR, Plus, Minus and the D-pad (not the stick directions)
constexpr u64 kDigitalButtons = 0xFFFF;

QString SpeedModeName(Settings::SpeedMode mode) {
    switch (mode) {
    case Settings::SpeedMode::Turbo:
        return QStringLiteral("turbo");
    case Settings::SpeedMode::Slow:
        return QStringLiteral("slow");
    default:
        return QStringLiteral("standard");
    }
}

} // namespace

InGameMenuLink::InGameMenuLink(Core::System& system_, Hooks hooks_, QObject* parent)
    : QObject(parent), system{system_}, hooks{std::move(hooks_)} {
    hold_timer.setSingleShot(true);
    hold_timer.setInterval(kHoldMs);
    connect(&hold_timer, &QTimer::timeout, this, &InGameMenuLink::Open);
    release_timer.setInterval(kReleasePollMs);
    connect(&release_timer, &QTimer::timeout, this, [this] {
        if (menu_open) {
            release_timer.stop(); // opened again before the buttons were released
            return;
        }
        if (ButtonsHeld() && ++release_checks < kReleaseMaxChecks) {
            return;
        }
        release_timer.stop();
        if (hooks.menu_shown) {
            hooks.menu_shown(false); // after the release, so the closing press is no hotkey
        }
        if (hooks.can_open()) {
            LOG_INFO(Frontend, "In-game menu closed, the game goes on");
            hooks.resume();
        }
    });

    // The touch front end that started this game listens on the other end
    if (const int fd = QtCommon::InGameMenuChannel::TakeFromEnvironment(); fd >= 0) {
        Attach(fd);
    }

    auto& hid = system.HIDCore();
    controllers[0] = hid.GetEmulatedController(Core::HID::NpadIdType::Player1);
    controllers[1] = hid.GetEmulatedController(Core::HID::NpadIdType::Handheld);
    for (int i = 0; i < 2; ++i) {
        Core::HID::EmulatedController* controller = controllers[i];
        if (!controller) {
            continue;
        }
        // Runs on the input thread: only look at this controller, hand the result to the main one
        Core::HID::ControllerUpdateCallback callback{
            .on_change =
                [this, controller, i](Core::HID::ControllerTriggerType type) {
                    if (type != Core::HID::ControllerTriggerType::Button &&
                        type != Core::HID::ControllerTriggerType::Disconnected) {
                        return;
                    }
                    constexpr auto chord = Core::HID::NpadButton::Plus | Core::HID::NpadButton::Minus;
                    const bool held = (controller->GetNpadButtons().raw & chord) == chord;
                    if (chord_held[i].exchange(held) != held) {
                        QMetaObject::invokeMethod(this, [this] { OnChord(chord_held[0] || chord_held[1]); },
                                                  Qt::QueuedConnection);
                    }
                },
            .is_npad_service = false,
        };
        callback_keys[i] = controller->SetCallback(callback);
    }
    qApp->installEventFilter(this);
}

InGameMenuLink::~InGameMenuLink() {
    qApp->removeEventFilter(this);
    for (int i = 0; i < 2; ++i) {
        if (controllers[i] && callback_keys[i] >= 0) {
            controllers[i]->DeleteCallback(callback_keys[i]);
        }
    }
    if (menu_process) {
        // The menu ends with this process anyway (PR_SET_PDEATHSIG); do not wait for it here
        menu_process->disconnect(this);
        menu_process->setParent(nullptr);
        menu_process = nullptr;
    }
}

void InGameMenuLink::SetGame(u64 program_id_, bool own_settings_, const QString& title_) {
    program_id = program_id_;
    own_settings = own_settings_;
    title = title_;
}

bool InGameMenuLink::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == kMenuKey && key->modifiers() == Qt::NoModifier) {
            if (!key->isAutoRepeat()) {
                Open();
            }
            return true;
        }
    }
    return QObject::eventFilter(watched, event);
}

void InGameMenuLink::OnChord(bool held) {
    if (held && !menu_open && hooks.can_open()) {
        hold_timer.start();
    } else {
        hold_timer.stop();
    }
}

bool InGameMenuLink::ButtonsHeld() const {
    for (const Core::HID::EmulatedController* controller : controllers) {
        if (controller && (static_cast<u64>(controller->GetNpadButtons().raw) & kDigitalButtons) != 0) {
            return true;
        }
    }
    return false;
}

void InGameMenuLink::Open() {
    if (menu_open || !hooks.can_open()) {
        return;
    }
    if (!channel && !StartMenuProcess()) {
        LOG_WARNING(Frontend, "In-game menu: the touch front end could not be started");
        return;
    }
    release_timer.stop();
    LOG_INFO(Frontend, "In-game menu opens, the game is paused");
    hooks.pause();
    if (hooks.menu_shown) {
        hooks.menu_shown(true);
    }
    menu_open = true;
    channel->Send({QStringLiteral("open"), QStringLiteral("%1").arg(program_id, 16, 16, QLatin1Char('0')).toUpper(),
                   own_settings ? QStringLiteral("1") : QStringLiteral("0"), title});
    SendState();
}

bool InGameMenuLink::StartMenuProcess() {
    // Steam started this game directly: the menu is the touch front end in menu-only mode
    const QString program = QCoreApplication::applicationDirPath() + QStringLiteral("/JiNX-ui");
    if (!QFileInfo(program).isExecutable()) {
        return false;
    }
    int fds[2];
    if (!QtCommon::InGameMenuChannel::MakePair(fds)) {
        return false;
    }
    const int child_fd = fds[1];
    menu_process = new QProcess(this);
    menu_process->setProcessChannelMode(QProcess::ForwardedChannels);
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QString::fromLatin1(QtCommon::InGameMenuChannel::kEnvName), QString::number(child_fd));
    menu_process->setProcessEnvironment(environment);
    // The menu must not outlive the game: Steam waits for every process of the app
    menu_process->setChildProcessModifier([child_fd] {
        prctl(PR_SET_PDEATHSIG, SIGTERM);
        QtCommon::InGameMenuChannel::KeepAcrossExec(child_fd);
    });
    QProcess* process = menu_process;
    connect(process, &QProcess::finished, this, [this, process](int exit_code) {
        LOG_INFO(Frontend, "In-game menu process ended, exit code {}", exit_code);
        if (menu_process == process) {
            menu_process = nullptr;
        }
        process->deleteLater();
    });
    menu_process->start(program, {QStringLiteral("--in-game-menu")});
    ::close(child_fd);
    if (!menu_process->waitForStarted(3000)) {
        ::close(fds[0]);
        menu_process->deleteLater();
        menu_process = nullptr;
        return false;
    }
    Attach(fds[0]);
    return true;
}

void InGameMenuLink::Attach(int fd) {
    channel = new QtCommon::InGameMenuChannel(fd, this);
    connect(channel, &QtCommon::InGameMenuChannel::Received, this, &InGameMenuLink::OnMessage);
    connect(channel, &QtCommon::InGameMenuChannel::Closed, this, &InGameMenuLink::OnClosed);
}

void InGameMenuLink::OnClosed() {
    if (channel) {
        channel->deleteLater();
        channel = nullptr;
    }
    if (menu_open) {
        // The menu is gone without an answer (it crashed or was stopped): give the game back
        menu_open = false;
        Resume();
    }
}

void InGameMenuLink::Resume() {
    release_checks = 0;
    release_timer.start();
}

void InGameMenuLink::SendState() {
    if (!channel) {
        return;
    }
    const auto& values = Settings::values;
    channel->Send({QStringLiteral("state"), SpeedModeName(values.current_speed_mode.GetValue()),
                   values.use_speed_limit.GetValue() ? QStringLiteral("1") : QStringLiteral("0"),
                   QString::number(values.speed_limit.GetValue()),
                   QString::number(values.turbo_speed_limit.GetValue()),
                   QString::number(values.slow_speed_limit.GetValue())});
}

void InGameMenuLink::OnMessage(const QStringList& fields) {
    const QString& command = fields.front();
    if (command == QLatin1String("resume")) {
        if (menu_open) {
            menu_open = false;
            Resume();
        }
    } else if (command == QLatin1String("exit")) {
        menu_open = false;
        LOG_INFO(Frontend, "In-game menu: exit");
        hooks.exit();
    } else if (command == QLatin1String("speed") && fields.size() >= 2) {
        const QString& mode = fields[1];
        Settings::SetSpeedMode(mode == QLatin1String("turbo")  ? Settings::SpeedMode::Turbo
                               : mode == QLatin1String("slow") ? Settings::SpeedMode::Slow
                                                               : Settings::SpeedMode::Standard);
        SendState();
    } else if (command == QLatin1String("set") && fields.size() >= 4) {
        ApplySetting(fields[1], fields[2], fields[3], false);
        SendState();
    } else if (command == QLatin1String("unset") && fields.size() >= 2) {
        ApplySetting({}, fields[1], {}, true);
        SendState();
    } else {
        LOG_WARNING(Frontend, "In-game menu: unknown message {}", command.toStdString());
    }
}

void InGameMenuLink::ApplySetting(const QString& layer, const QString& key, const QString& value,
                                  bool unset) {
    const auto& by_key = Settings::values.linkage.by_key;
    const auto found = by_key.find(key.toStdString());
    if (found == by_key.end()) {
        return;
    }
    Settings::BasicSetting* setting = found->second;
    if (!setting->RuntimeModifiable()) {
        // Saved by the menu already; the game reads it the next time it starts
        LOG_INFO(Frontend, "In-game menu: {} applies from the next start", key.toStdString());
        return;
    }
    const bool was_docked = Settings::IsDockedMode();
    const std::string text = value.toStdString();
    if (unset) {
        // The game's own value is gone: the global one applies again
        setting->SetGlobal(true);
    } else if (layer == QLatin1String("game")) {
        if (!setting->Switchable()) {
            return;
        }
        setting->SetGlobal(false);
        setting->LoadString(text);
    } else {
        const bool using_global = setting->UsingGlobal();
        setting->SetGlobal(true);
        setting->LoadString(text);
        if (!using_global) {
            // The game runs on a value of its own (an JiNX built-in one): the user asked for this
            // value now, so it shows now; the next start uses the files again
            setting->SetGlobal(false);
            setting->LoadString(text);
        }
    }
    LOG_INFO(Frontend, "In-game menu: {} = {}", key.toStdString(), setting->ToString());
    system.ApplySettings();
    if (setting == &Settings::values.use_docked_mode && Settings::IsDockedMode() != was_docked &&
        hooks.docked_changed) {
        hooks.docked_changed(was_docked);
    }
    if (hooks.settings_changed) {
        hooks.settings_changed();
    }
}
