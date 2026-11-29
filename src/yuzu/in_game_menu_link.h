// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <functional>
#include <memory>

#include <QObject>
#include <QString>
#include <QTimer>

#include "common/common_types.h"

class QProcess;

namespace Core {
class System;
}
namespace Core::HID {
class EmulatedController;
}
namespace QtCommon {
class InGameMenuChannel;
}

/// The game's side of the touch front end's in-game menu (docs/ports/touch-ui.md 2.10). Only for a
/// direct launch (`-f -g`). Nothing is drawn here: the menu is the touch front end's window, which
/// gamescope shows over the game while it is mapped.
///
/// Opening: Start + Select (Plus + Minus) held for one second on Player 1 or Handheld, or F1 (the
/// key a Steam Input "Open JiNX menu" binding sends). The game pauses first (play time stops with
/// it), then the menu is told to show. When the touch front end started this game it is already
/// running and listens on JINX_MENU_FD. When Steam started the game directly, `JiNX-ui
/// --in-game-menu` is started for the menu and ends again when the menu closes.
///
/// The menu sends back: resume (the game goes on once every button is released, so the button
/// that closed the menu does not reach the game), exit (the same orderly close as Steam's exit
/// signal), a speed mode, and setting changes. The menu has already written a change to the file;
/// here it only reaches the running game, and only when the setting may change while a game runs.
class InGameMenuLink : public QObject {
    Q_OBJECT

public:
    struct Hooks {
        /// A game is booted and the window is not closing.
        std::function<bool()> can_open;
        std::function<bool()> is_running;
        std::function<void()> pause;
        std::function<void()> resume;
        std::function<void()> exit;
        /// After use_docked_mode changed: re-plug the controllers for the new mode.
        std::function<void(bool was_docked)> docked_changed;
        /// After any setting changed (status buttons).
        std::function<void()> settings_changed;
        /// The menu opened (true) or the game has the controllers again (false).
        std::function<void(bool shown)> menu_shown;
    };

    InGameMenuLink(Core::System& system, Hooks hooks, QObject* parent = nullptr);
    ~InGameMenuLink() override;

    /// The booted game: its program id, whether its own settings file was read, and its name.
    void SetGame(u64 program_id, bool own_settings, const QString& title);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void OnChord(bool held);
    void Open();
    bool StartMenuProcess();
    void Attach(int fd);
    void OnMessage(const QStringList& fields);
    void OnClosed();
    void SendState();
    void Resume();
    void ApplySetting(const QString& layer, const QString& key, const QString& value, bool unset);
    bool ButtonsHeld() const;

    Core::System& system;
    Hooks hooks;
    Core::HID::EmulatedController* controllers[2] = {};
    int callback_keys[2] = {-1, -1};
    std::atomic_bool chord_held[2] = {false, false}; ///< per controller, written on the input thread

    QtCommon::InGameMenuChannel* channel = nullptr;
    QProcess* menu_process = nullptr; ///< only when Steam started the game directly
    bool menu_open = false;
    QTimer hold_timer;
    QTimer release_timer;
    int release_checks = 0;

    u64 program_id = 0;
    bool own_settings = false;
    QString title;
};
