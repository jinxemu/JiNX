// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>
#include <string>
#include <vector>

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include "common/common_types.h"
#include "settings_layout.h"
#include "singleton.h"

namespace QtCommon {
class InGameMenuChannel;
}
namespace Settings {
class BasicSetting;
}

namespace JinxUi {

/// The in-game menu (spec 2.10). The game runs in its own process (`JiNX -f -g`); this front end's
/// window is the menu: while it is mapped, gamescope shows it over the game, and once it is hidden
/// (or this process ends) the game has the screen again. Nothing is drawn inside the game.
///
/// The game opens the menu (Start + Select held one second, or F1 from a Steam Input binding,
/// yuzu/in_game_menu_link.cpp): it pauses itself, then sends "open" over the socket pair
/// (qt_common/in_game_menu_channel.h). Two ways to be the other end:
///   - The Library started the game: GameLauncher hands the child its end of a pair from
///     prepareChild(). The menu is pushed on top of the screen stack and popped again on close.
///   - Steam started the game directly: the game starts `JiNX-ui --in-game-menu`, whose only
///     screen is the menu (attachFromEnvironment()). Closing the menu ends that process.
///
/// Settings: quick settings is the generated settings screen with a fixed key list ("quick",
/// QuickSettingsScreens()). It writes the game's own file when the game has one or JiNX has
/// built-in settings for it (a global value would not reach that game), else the global file; the
/// game was started with its own settings in both cases. Settings screens opened from here are
/// "live": what they save also reaches the running game (sendLive()), when the setting may change
/// while a game runs. The game never writes its own settings file, so the two cannot overwrite each
/// other; the global keys the menu offers are written by the game on exit with the same value.
class InGameMenu : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    JINX_QML_SINGLETON(InGameMenu)
    Q_PROPERTY(bool open READ isOpen NOTIFY openChanged)
    /// Exit was chosen: the game is saving and closing.
    Q_PROPERTY(bool exiting READ exiting NOTIFY openChanged)
    /// Steam started the game; this process is only the menu.
    Q_PROPERTY(bool standalone READ standalone CONSTANT)
    Q_PROPERTY(QString titleId READ titleId NOTIFY gameChanged)
    Q_PROPERTY(QString gameTitle READ gameTitle NOTIFY gameChanged)
    /// The game was started with its own settings (not "Start with global settings")
    Q_PROPERTY(bool ownSettings READ ownSettings NOTIFY gameChanged)
    /// "standard", "turbo" or "slow"
    Q_PROPERTY(QString speedMode READ speedMode NOTIFY stateChanged)
    /// The three speed buttons' text, e.g. "Standard 100 %", "Turbo 200 %", "Slow 50 %"
    Q_PROPERTY(QStringList speedTexts READ speedTexts NOTIFY stateChanged)

public:
    explicit InGameMenu(QObject* parent);
    ~InGameMenu() override;

    bool isOpen() const {
        return is_open;
    }
    bool exiting() const {
        return is_exiting;
    }
    bool standalone() const {
        return is_standalone;
    }
    QString titleId() const {
        return title_id;
    }
    QString gameTitle() const {
        return game_title;
    }
    bool ownSettings() const {
        return own_settings;
    }
    QString speedMode() const {
        return speed_mode;
    }
    QStringList speedTexts() const;
    /// A game is linked to this process (the menu can be opened, or is open).
    bool connected() const;

    /// Library launch, before the child starts: makes the pair and returns the child's end (or -1).
    int prepareChild();
    /// Right after the child started (or failed to): drops this process's copy of its end.
    void childStarted();
    /// The game ended: the link goes, an open menu closes.
    void childEnded();
    /// `--in-game-menu`: takes JINX_MENU_FD. False when there is none.
    bool attachFromEnvironment();

    /// Escape / B: on the menu screen itself it is Resume. True when used.
    bool handleBack();

    /// A settings screen opened from the menu saved `setting`. `program_id` is the game whose own
    /// file was written, 0 for the global file. `value` is what the game should use now (its own
    /// string form); empty means "the game's own value is gone, the global one applies". Settings
    /// that cannot change while a game runs are only saved; the user is told once.
    void sendLive(u64 program_id, const Settings::BasicSetting* setting,
                  const std::optional<std::string>& value);

    Q_INVOKABLE void resume();
    Q_INVOKABLE void exitGame();
    Q_INVOKABLE void setSpeed(const QString& mode);
    Q_INVOKABLE void openQuickSettings();
    Q_INVOKABLE void openGameSettings();

signals:
    void openChanged();
    void gameChanged();
    void stateChanged();

private:
    void Attach(int fd);
    void OnMessage(const QStringList& fields);
    void OnClosed();
    void Show();
    void Hide();
    /// The title id quick settings writes for, or empty for the global file.
    QString QuickTarget() const;

    QPointer<QtCommon::InGameMenuChannel> channel;
    int child_fd = -1;
    bool is_open = false;
    bool is_exiting = false;
    bool is_standalone = false;
    bool told_next_start = false;
    int base_depth = 0;
    QTimer exit_timer;

    QString title_id;
    QString game_title;
    bool own_settings = false;
    QString speed_mode = QStringLiteral("standard");
    bool limit_on = true;
    int limits[3] = {100, 200, 50}; ///< standard, turbo, slow
};

/// The quick settings screen ("quick"): a fixed key list, shown only from the in-game menu.
const std::vector<LayoutScreen>& QuickSettingsScreens();

/// Developer check, run by `JiNX-ui --check-settings`: every quick setting can change while a
/// game runs and can be set per game, and a message survives the socket encoding.
QStringList CheckInGameMenu();

} // namespace JinxUi
