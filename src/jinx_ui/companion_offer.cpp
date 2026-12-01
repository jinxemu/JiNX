// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "jinx_ui/companion_offer.h"

#include <algorithm>

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTimer>

#include "common/fs/path_util.h"
#include "core/file_sys/companion_modules.h"
#include "dialogs.h"
#include "game_launcher.h"
#include "game_library.h"
#include "navigation.h"

namespace JinxUi {

namespace CO = Jinx::CompanionOffer;
namespace fs = std::filesystem;

namespace {

constexpr int StatusTimeoutMs = 10000;

QString StatePath() {
    return QString::fromStdString(Common::FS::PathToUTF8String(
        Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "companion-offer.json"));
}

void Log(const QString& line) {
    qInfo().noquote() << "Companion offer:" << line;
}

/// The first JSON object line of the helper's output, or an empty object.
QJsonObject FirstObject(const QByteArray& out) {
    for (const QByteArray& line : out.split('\n')) {
        const auto doc = QJsonDocument::fromJson(line.trimmed());
        if (doc.isObject()) {
            return doc.object();
        }
    }
    return {};
}

} // Anonymous namespace

CompanionOffer::CompanionOffer(QObject* parent) : QObject(parent) {
    connect(GameLibrary::instance(), &GameLibrary::scanningChanged, this, [this] {
        const auto* library = GameLibrary::instance();
        if (!library->scanning() && library->loaded()) {
            Evaluate();
        }
    });
    connect(Dialogs::instance(), &Dialogs::answered, this, [this](int id, bool accepted) {
        if (id != ask_id) {
            return;
        }
        ask_id = -1;
        Log(accepted ? QStringLiteral("Install chosen") : QStringLiteral("Not now chosen"));
        if (accepted) {
            Install();
        }
    });
    connect(Dialogs::instance(), &Dialogs::dismissed, this, [this](int id) {
        if (id == ask_id) {
            ask_id = -1;
            Log(QStringLiteral("dismissed"));
        }
    });
    connect(Dialogs::instance(), &Dialogs::progressCancelled, this, [this] {
        if (install && install_shown) {
            // Only the dialog closes; the system's store goes on with the install
            install_shown = false;
            Dialogs::instance()->endProgress();
            Log(QStringLiteral("install dialog closed, the install goes on in the system's store"));
        }
    });
}

QString CompanionOffer::Blocked() const {
    if (GameLauncher::instance()->running()) {
        return QStringLiteral("a game runs");
    }
    if (Dialogs::instance()->modal() || ask_id >= 0 || install) {
        return QStringLiteral("another dialog is open");
    }
    if (Navigation::instance()->depth() > 1) {
        return QStringLiteral("another screen is open");
    }
    return {};
}

void CompanionOffer::Evaluate() {
    if (checking) {
        return;
    }
    if (const QString why = Blocked(); !why.isEmpty()) {
        Log(QStringLiteral("skipped, %1").arg(why));
        return;
    }
    CO::Inputs in;
    in.internal_panels = CO::CountInternalPanels("/sys/class/drm");
    for (const ScannedGame& g : GameLibrary::instance()->scannedGames()) {
        in.games.push_back({g.title_id.toStdString(), g.title.toStdString(), g.version.toStdString()});
    }
    for (const auto& m : FileSys::CompanionModules::InstalledIndex()) {
        in.modules.push_back({QStringLiteral("%1").arg(m.title_id, 16, 16, QLatin1Char('0'))
                                  .toUpper()
                                  .toStdString(),
                              m.game_version});
    }
    in.state = LoadState();
    in.now = QDateTime::currentSecsSinceEpoch();
    in.helper = CO::Helper::NotChecked;
    Decide(std::move(in));
}

void CompanionOffer::Decide(CO::Inputs in) {
    const auto d = CO::Decide(in);
    if (d.state.last_shown != in.state.last_shown && d.outcome == CO::Outcome::Skip) {
        SaveState(d.state); // the clock went back: the two hours count from now
    }
    if (d.outcome == CO::Outcome::Skip) {
        Log(QStringLiteral("skipped, %1").arg(QString::fromStdString(d.reason)));
        return;
    }
    if (d.outcome == CO::Outcome::Show) {
        if (const QString why = Blocked(); !why.isEmpty()) {
            Log(QStringLiteral("skipped, %1").arg(why)); // came up while the helper answered
            return;
        }
        if (!SaveState(d.state)) {
            Log(QStringLiteral("skipped, %1 could not be written").arg(StatePath()));
            return;
        }
        Log(QString::fromStdString(d.reason));
        Show(d.game);
        return;
    }
    // CheckHelper
    const QByteArray override_path = qgetenv("JINX_COMPANION_STORE");
    const QByteArray data_dirs = qgetenv("XDG_DATA_DIRS");
    const auto found = CO::FindHelper(
        override_path.isNull() ? nullptr : override_path.constData(),
        data_dirs.isNull() ? nullptr : data_dirs.constData(), [](const fs::path& p) {
            const QFileInfo info{QString::fromStdString(p.string())};
            return info.isFile() && info.isExecutable();
        });
    if (!found) {
        in.helper = CO::Helper::Missing;
        Decide(std::move(in));
        return;
    }
    helper = QString::fromStdString(found->string());
    checking = true;
    auto* process = new QProcess(this);
    process->setProgram(helper);
    process->setArguments({QStringLiteral("status")});
    auto* timer = new QTimer(process);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, process, [process] { process->kill(); });
    connect(process, &QProcess::finished, this,
            [this, process, in = std::move(in)](int code, QProcess::ExitStatus status) mutable {
                checking = false;
                const QJsonObject o = FirstObject(process->readAllStandardOutput());
                process->deleteLater();
                if (status != QProcess::NormalExit || code != 0 || !o.value(u"installed").isBool() ||
                    !o.value(u"available").isBool()) {
                    in.helper = CO::Helper::Failed;
                } else if (o.value(u"installed").toBool()) {
                    in.helper = CO::Helper::Installed;
                } else if (!o.value(u"available").toBool()) {
                    in.helper = CO::Helper::Unavailable;
                } else {
                    in.helper = CO::Helper::Available;
                }
                Decide(std::move(in));
            });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            checking = false;
            Log(QStringLiteral("skipped, the companion store helper %1 did not start").arg(helper));
            process->deleteLater();
        }
    });
    process->start();
    timer->start(StatusTimeoutMs);
}

void CompanionOffer::Show(const CO::Game& game) {
    const QString title = QString::fromStdString(game.title);
    ask_id = Dialogs::instance()->askConfirm(
        tr("JiNX Companion"),
        tr("This device has two screens. JiNX Companion shows %1's map and more on the second "
           "screen.")
            .arg(title.isEmpty() ? QString::fromStdString(game.title_id) : title),
        tr("Install"), tr("Not now"));
}

void CompanionOffer::Install() {
    install = new QProcess(this);
    install_shown = true;
    install_done = false;
    install_buffer.clear();
    install->setProgram(helper);
    install->setArguments({QStringLiteral("install")});
    connect(install, &QProcess::readyReadStandardOutput, this, [this] {
        install_buffer += install->readAllStandardOutput();
        qsizetype nl;
        while ((nl = install_buffer.indexOf('\n')) >= 0) {
            const QByteArray line = install_buffer.left(nl);
            install_buffer.remove(0, nl + 1);
            InstallLine(line);
        }
    });
    connect(install, &QProcess::finished, this, [this] {
        if (!install_buffer.trimmed().isEmpty()) {
            InstallLine(install_buffer);
        }
        InstallEnded();
    });
    connect(install, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            InstallEnded();
        }
    });
    Dialogs::instance()->beginProgress(tr("JiNX Companion"), tr("Starting the install"), true);
    install->start();
}

void CompanionOffer::InstallLine(const QByteArray& line) {
    const auto doc = QJsonDocument::fromJson(line.trimmed());
    if (!doc.isObject()) {
        return;
    }
    const QJsonObject o = doc.object();
    if (o.value(u"done").toBool()) {
        install_done = true;
        const bool ok = o.value(u"ok").toBool();
        const QString message = o.value(u"message").toString();
        Log(QStringLiteral("install %1: %2").arg(ok ? QStringLiteral("done") : QStringLiteral("failed"), message));
        if (install_shown) {
            install_shown = false;
            Dialogs::instance()->endProgress();
            Dialogs::instance()->showMessage(tr("JiNX Companion"), message);
        }
        return;
    }
    if (install_shown && o.contains(u"progress")) {
        Dialogs::instance()->updateProgress(std::clamp(o.value(u"progress").toDouble(), 0.0, 1.0),
                                            o.value(u"text").toString());
    }
}

void CompanionOffer::InstallEnded() {
    if (!install) {
        return;
    }
    if (!install_done) {
        Log(QStringLiteral("install ended without a result (exit %1)").arg(install->exitCode()));
        if (install_shown) {
            Dialogs::instance()->endProgress();
            Dialogs::instance()->showMessage(
                tr("JiNX Companion"),
                tr("The install did not report a result. The system's store may still be "
                   "installing JiNX Companion."));
        }
    }
    install_shown = false;
    install->deleteLater();
    install = nullptr;
}

CO::State CompanionOffer::LoadState() const {
    CO::State state;
    QFile file{StatePath()};
    if (!file.open(QIODevice::ReadOnly)) {
        return state;
    }
    const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
    for (const auto& v : o.value(u"offered").toArray()) {
        state.offered.insert(v.toString().toStdString());
    }
    if (o.value(u"lastShown").isDouble()) {
        state.last_shown = static_cast<std::int64_t>(o.value(u"lastShown").toDouble());
    }
    return state;
}

bool CompanionOffer::SaveState(const CO::State& state) const {
    QJsonArray offered;
    for (const auto& id : state.offered) {
        offered.append(QString::fromStdString(id));
    }
    QJsonObject o{{QStringLiteral("offered"), offered}};
    if (state.last_shown) {
        o.insert(QStringLiteral("lastShown"), static_cast<double>(*state.last_shown));
    }
    QSaveFile file{StatePath()};
    return file.open(QIODevice::WriteOnly) &&
           file.write(QJsonDocument{o}.toJson(QJsonDocument::Indented)) >= 0 && file.commit();
}

} // namespace JinxUi
