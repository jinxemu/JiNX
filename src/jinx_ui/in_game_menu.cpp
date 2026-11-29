// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <filesystem>
#include <system_error>

#include <sys/socket.h>
#include <unistd.h>

#include <QDebug>
#include <QGuiApplication>
#include <QVariantMap>

#include "common/fs/path_util.h"
#include "common/settings.h"
#include "common/settings_common.h"
#include "common/settings_game_defaults.h"
#include "dialogs.h"
#include "game_launcher.h"
#include "game_properties.h"
#include "in_game_menu.h"
#include "navigation.h"
#include "qt_common/config/qt_config.h"
#include "qt_common/in_game_menu_channel.h"
#include "shell.h"

#define T(text) QT_TRANSLATE_NOOP("JinxUiSettings", text)

namespace JinxUi {

namespace {

constexpr auto kMenuScreen = "ScreenInGameMenu";
/// A game that has not closed this long after Exit is stopped for good. Longer than the 2.6 s of
/// Steam's exit: nobody kills the game here, it only must not hang the screen forever.
constexpr int kExitTimeoutMs = 10000;

} // namespace

const std::vector<LayoutScreen>& QuickSettingsScreens() {
    // Spec 2.10: speed modes, the frame limit, docked mode, renderer accuracy, scaling filter and
    // FSR sharpness, anti-aliasing. Each one can change while a game runs (CheckInGameMenu).
    static const std::vector<LayoutScreen> screens = {
        {"quick", T("Quick settings"), T("Settings that change the running game at once"),
         {
             {T("Speed"),
              {
                  {"use_speed_limit", T("Limit speed"),
                   T("Holds the game at a top speed. Turn it off to unlock the frame rate.")},
                  {"speed_limit"},
                  {"turbo_speed_limit"},
                  {"slow_speed_limit"},
              }},
             {T("Console"),
              {
                  {"use_docked_mode"},
              }},
             {T("Picture"),
              {
                  {"gpu_accuracy"},
                  {"scaling_filter"},
                  {"fsr_sharpening_slider"},
                  {"anti_aliasing"},
              }},
         }},
    };
    return screens;
}

InGameMenu::InGameMenu(QObject* parent) : QObject(parent) {
    exit_timer.setSingleShot(true);
    exit_timer.setInterval(kExitTimeoutMs);
    connect(&exit_timer, &QTimer::timeout, this, [this] {
        qWarning() << "The game did not close after Exit, stopping it";
        if (is_standalone) {
            QGuiApplication::quit(); // the game is our parent; this only gives the screen back
        } else {
            GameLauncher::instance()->kill();
        }
    });
}

InGameMenu::~InGameMenu() {
    if (child_fd >= 0) {
        ::close(child_fd);
    }
}

bool InGameMenu::connected() const {
    return channel && channel->IsOpen();
}

QStringList InGameMenu::speedTexts() const {
    const QString standard = limit_on ? tr("Standard %1 %").arg(limits[0]) : tr("Standard, unlimited");
    return {standard, tr("Turbo %1 %").arg(limits[1]), tr("Slow %1 %").arg(limits[2])};
}

int InGameMenu::prepareChild() {
    childEnded(); // a link left from an earlier game
    int fds[2];
    if (!QtCommon::InGameMenuChannel::MakePair(fds)) {
        qWarning() << "In-game menu: no socket pair, the game starts without the menu";
        return -1;
    }
    child_fd = fds[1];
    Attach(fds[0]);
    return child_fd;
}

void InGameMenu::childStarted() {
    if (child_fd >= 0) {
        ::close(child_fd);
        child_fd = -1;
    }
}

void InGameMenu::childEnded() {
    childStarted();
    if (channel) {
        channel->disconnect(this);
        channel->deleteLater();
        channel = nullptr;
    }
    exit_timer.stop();
    Hide();
}

bool InGameMenu::attachFromEnvironment() {
    const int fd = QtCommon::InGameMenuChannel::TakeFromEnvironment();
    if (fd < 0) {
        return false;
    }
    is_standalone = true;
    Attach(fd);
    return true;
}

void InGameMenu::Attach(int fd) {
    channel = new QtCommon::InGameMenuChannel(fd, this);
    connect(channel, &QtCommon::InGameMenuChannel::Received, this, &InGameMenu::OnMessage);
    connect(channel, &QtCommon::InGameMenuChannel::Closed, this, &InGameMenu::OnClosed);
}

void InGameMenu::OnMessage(const QStringList& fields) {
    const QString& command = fields.front();
    if (command == QLatin1String("open") && fields.size() >= 4) {
        title_id = fields[1];
        own_settings = fields[2] == QLatin1String("1");
        game_title = fields[3];
        emit gameChanged();
        Show();
    } else if (command == QLatin1String("state") && fields.size() >= 6) {
        speed_mode = fields[1];
        limit_on = fields[2] == QLatin1String("1");
        for (int i = 0; i < 3; ++i) {
            limits[i] = fields[3 + i].toInt();
        }
        emit stateChanged();
    }
}

void InGameMenu::OnClosed() {
    // The game ended (or crashed). The Library learns it from GameLauncher too.
    if (is_standalone) {
        QGuiApplication::quit();
        return;
    }
    if (channel) {
        channel->deleteLater();
        channel = nullptr;
    }
    if (is_exiting && GameLauncher::instance()->running()) {
        // The socket closes a moment before the process is reaped: keep the screen up until
        // childEnded(), or the closing game would flash up in between
        return;
    }
    exit_timer.stop();
    Hide();
}

void InGameMenu::Show() {
    if (is_open) {
        return;
    }
    told_next_start = false;
    Navigation* navigation = Navigation::instance();
    if (is_standalone) {
        base_depth = 0;
        navigation->setRoot(QString::fromLatin1(kMenuScreen));
    } else {
        base_depth = navigation->depth();
        navigation->push(QString::fromLatin1(kMenuScreen));
    }
    is_open = true;
    is_exiting = false;
    // The game is paused; the menu reads the controllers until it closes
    Shell::instance()->resumeGamepads();
    emit openChanged();
}

void InGameMenu::Hide() {
    if (!is_open) {
        return;
    }
    is_open = false;
    is_exiting = false;
    Navigation* navigation = Navigation::instance();
    while (navigation->depth() > base_depth && navigation->pop()) {
    }
    // Back to the game, or the game ended and the Library takes the controllers again itself
    if (GameLauncher::instance()->running()) {
        Shell::instance()->releaseGamepads();
    }
    emit openChanged();
}

bool InGameMenu::handleBack() {
    if (!is_open) {
        return false;
    }
    const int top = Navigation::instance()->depth() - 1;
    if (Navigation::instance()->screenAt(top) != QLatin1String(kMenuScreen)) {
        return false; // a screen opened from the menu: Back goes to the menu
    }
    if (!is_exiting) {
        resume();
    }
    return true;
}

void InGameMenu::resume() {
    if (!is_open || is_exiting) {
        return;
    }
    if (channel) {
        channel->Send({QStringLiteral("resume")});
    }
    if (is_standalone) {
        // This process was only the menu; the game resumes once its buttons are released
        QGuiApplication::quit();
        return;
    }
    Hide();
}

void InGameMenu::exitGame() {
    if (!is_open || is_exiting) {
        return;
    }
    if (!channel || !channel->Send({QStringLiteral("exit")})) {
        Hide();
        return;
    }
    // The screen stays until the game is gone (OnClosed), so the half-closed game is not shown
    is_exiting = true;
    exit_timer.start();
    emit openChanged();
}

void InGameMenu::setSpeed(const QString& mode) {
    if (channel && (mode == QLatin1String("standard") || mode == QLatin1String("turbo") ||
                    mode == QLatin1String("slow"))) {
        channel->Send({QStringLiteral("speed"), mode});
    }
}

QString InGameMenu::QuickTarget() const {
    const u64 program_id = GameProperties::ProgramId(title_id);
    if (!own_settings || program_id == 0) {
        return {};
    }
    if (!Settings::GameDefaultKeys(program_id).empty()) {
        return title_id;
    }
    if (const auto config = GameProperties::OpenSettingsFile(program_id)) {
        std::error_code ec;
        if (std::filesystem::exists(Common::FS::ToU8String(config->GetConfigFilePath()), ec)) {
            return title_id;
        }
    }
    return {};
}

void InGameMenu::openQuickSettings() {
    Navigation::instance()->push(QStringLiteral("ScreenSettings"),
                                 {{QStringLiteral("screenId"), QStringLiteral("quick")},
                                  {QStringLiteral("titleId"), QuickTarget()},
                                  {QStringLiteral("gameTitle"), game_title},
                                  {QStringLiteral("live"), true}});
}

void InGameMenu::openGameSettings() {
    if (GameProperties::ProgramId(title_id) == 0) {
        return;
    }
    Navigation::instance()->push(QStringLiteral("ScreenSettings"),
                                 {{QStringLiteral("titleId"), title_id},
                                  {QStringLiteral("gameTitle"), game_title},
                                  {QStringLiteral("live"), true}});
}

void InGameMenu::sendLive(u64 program_id, const Settings::BasicSetting* setting,
                          const std::optional<std::string>& value) {
    if (!setting || !connected()) {
        return;
    }
    // A game's own file reaches the game only when it is this game and it started with that file
    const bool reaches = program_id == 0 ||
                         (own_settings && program_id == GameProperties::ProgramId(title_id));
    if (!reaches || !setting->RuntimeModifiable()) {
        if (!told_next_start) {
            told_next_start = true;
            Dialogs::instance()->showMessage(tr("Saved"),
                                             tr("The game uses this change the next time it starts."));
        }
        return;
    }
    const QString key = QString::fromStdString(setting->GetLabel());
    if (!value) {
        channel->Send({QStringLiteral("unset"), key});
        return;
    }
    channel->Send({QStringLiteral("set"), program_id == 0 ? QStringLiteral("global") : QStringLiteral("game"), key,
                   QString::fromStdString(*value)});
}

QStringList CheckInGameMenu() {
    QStringList problems;
    const auto& by_key = Settings::values.linkage.by_key;
    for (const LayoutScreen& screen : QuickSettingsScreens()) {
        for (const LayoutSection& section : screen.sections) {
            for (const LayoutRow& row : section.rows) {
                const auto found = by_key.find(row.key);
                if (found == by_key.end()) {
                    problems.push_back(QStringLiteral("quick: %1 is not a setting").arg(QLatin1String(row.key)));
                    continue;
                }
                const Settings::BasicSetting* setting = found->second;
                if (!setting->RuntimeModifiable()) {
                    problems.push_back(QStringLiteral("quick: %1 cannot change while a game runs")
                                           .arg(QLatin1String(row.key)));
                }
                if (!QtConfig::ReadsPerGame(*setting)) {
                    problems.push_back(
                        QStringLiteral("quick: %1 is not a per-game setting").arg(QLatin1String(row.key)));
                }
            }
        }
    }

    // A message with every awkward character goes through a real socket pair and comes back whole
    const QStringList sent{QStringLiteral("open"), QStringLiteral("0100000000010000"), QString(),
                           QStringLiteral("Title with spaces\tand a tab\nand 100 % é")};
    int fds[2];
    if (!QtCommon::InGameMenuChannel::MakePair(fds)) {
        problems.push_back(QStringLiteral("in-game menu: no socket pair"));
        return problems;
    }
    QByteArray line;
    {
        QtCommon::InGameMenuChannel channel(fds[0]);
        if (!channel.Send(sent)) {
            problems.push_back(QStringLiteral("in-game menu: send failed"));
        }
        char chunk[1024];
        ssize_t got = 0;
        while (!line.endsWith('\n') && (got = ::recv(fds[1], chunk, sizeof(chunk), 0)) > 0) {
            line.append(chunk, got);
        }
    }
    ::close(fds[1]);
    const QStringList back = QtCommon::InGameMenuChannel::Decode(line.left(line.size() - 1));
    if (back != sent) {
        problems.push_back(QStringLiteral("in-game menu: message changed on the way: %1")
                               .arg(QString::fromUtf8(line.trimmed())));
    }
    return problems;
}

} // namespace JinxUi
