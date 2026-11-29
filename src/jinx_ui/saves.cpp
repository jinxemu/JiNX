// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <exception>

#include <fmt/format.h>

#include <QDir>
#include <QMetaObject>

#include "common/fs/fs_util.h"
#include "dialogs.h"
#include "file_picker.h"
#include "frontend_common/data_manager.h"
#include "game_library.h"
#include "game_properties.h"
#include "profiles.h"
#include "qt_common/config/qt_config.h"
#include "saves.h"
#include "ui_config.h"

namespace JinxUi {

namespace {

QString Bytes(u64 bytes) {
    return QString::fromStdString(FrontendCommon::DataManager::ReadableBytesSize(bytes));
}

QString FromPath(const std::filesystem::path& path) {
    return QString::fromStdString(Common::FS::PathToUTF8String(path));
}

/// "Title (0100...)" when the Library knows the game, else the program id.
QString GameName(const QString& program_id) {
    const QString title = GameLibrary::instance()->detail(program_id).value(QStringLiteral("title")).toString();
    return title.isEmpty() ? program_id : QStringLiteral("%1 (%2)").arg(title, program_id);
}

} // namespace

Saves::Saves(QObject* parent) : QObject(parent) {
    connect(FilePicker::instance(), &FilePicker::picked, this, &Saves::OnPicked);
    connect(FilePicker::instance(), &FilePicker::cancelled, this, &Saves::OnCancelled);
    connect(Dialogs::instance(), &Dialogs::answered, this, &Saves::OnAnswered);
    connect(Dialogs::instance(), &Dialogs::progressCancelled, this, [this] { cancel_flag = true; });
}

QVariantMap Saves::gameState(const QString& titleId, const QString& uuid) {
    QVariantMap out;
    const u64 program_id = GameProperties::ProgramId(titleId);
    Common::UUID user = Profiles::ParseUuid(uuid);
    if (user.IsInvalid()) {
        user = Profiles::CurrentUser().value_or(Common::InvalidUUID);
    }
    out.insert(QStringLiteral("profiles"), user.IsValid());
    if (user.IsInvalid() || program_id == 0) {
        out.insert(QStringLiteral("has"), false);
        out.insert(QStringLiteral("size"), tr("No profile yet"));
        return out;
    }
    const QString id = QString::fromStdString(user.FormattedString());
    out.insert(QStringLiteral("uuid"), id);
    out.insert(QStringLiteral("userName"), Profiles::instance()->user(id).value(QStringLiteral("name")));
    const u64 bytes = SaveData::DirSize(SaveData::GamePath(program_id, user));
    const bool has = SaveData::HasSave(program_id, user);
    out.insert(QStringLiteral("has"), has);
    out.insert(QStringLiteral("size"), has ? Bytes(bytes) : tr("No save"));
    return out;
}

bool Saves::Begin(Action action, const QString& titleId, const QString& uuid,
                  const QString& gameTitle) {
    if (is_busy) {
        Dialogs::instance()->showMessage(tr("Busy"), tr("Wait until the running step ends."));
        return false;
    }
    if (GameProperties::RefuseWhileRunning()) {
        return false;
    }
    request = {};
    request.action = action;
    const bool needs_user = action != Action::ExportData && action != Action::ImportData;
    if (needs_user) {
        if (Profiles::instance()->users().isEmpty()) {
            Profiles::instance()->refresh();
        }
        request.user = Profiles::ParseUuid(uuid);
        if (request.user.IsInvalid()) {
            request.user = Profiles::CurrentUser().value_or(Common::InvalidUUID);
        }
        if (request.user.IsInvalid()) {
            request = {};
            Dialogs::instance()->showMessage(tr("No profile yet"),
                                             tr("JiNX makes the first profile when a game starts."));
            return false;
        }
        request.user_name = Profiles::instance()
                                ->user(QString::fromStdString(request.user.FormattedString()))
                                .value(QStringLiteral("name"))
                                .toString();
    }
    const bool needs_game =
        action == Action::ExportGame || action == Action::ImportGame || action == Action::DeleteGame;
    if (needs_game) {
        request.program_id = GameProperties::ProgramId(titleId);
        request.game_title = gameTitle.isEmpty() ? titleId : gameTitle;
        if (request.program_id == 0) {
            request = {};
            return false;
        }
    }
    return true;
}

void Saves::exportGame(const QString& titleId, const QString& uuid, const QString& gameTitle) {
    if (!Begin(Action::ExportGame, titleId, uuid, gameTitle)) {
        return;
    }
    if (!SaveData::HasSave(request.program_id, request.user)) {
        Dialogs::instance()->showMessage(tr("No save data"),
                                         tr("%1 has no save data for this game.").arg(request.user_name));
        request = {};
        return;
    }
    request.pick_id = FilePicker::instance()->pickFolder(tr("Choose where the ZIP goes"));
}

void Saves::importGame(const QString& titleId, const QString& uuid, const QString& gameTitle) {
    if (Begin(Action::ImportGame, titleId, uuid, gameTitle)) {
        request.pick_id = FilePicker::instance()->pickFile(tr("Choose a save ZIP"), {QStringLiteral("zip")});
    }
}

void Saves::deleteGame(const QString& titleId, const QString& uuid, const QString& gameTitle) {
    if (!Begin(Action::DeleteGame, titleId, uuid, gameTitle)) {
        return;
    }
    if (!SaveData::HasSave(request.program_id, request.user)) {
        Dialogs::instance()->showMessage(tr("No save data"),
                                         tr("%1 has no save data for this game.").arg(request.user_name));
        request = {};
        return;
    }
    const u64 bytes = SaveData::DirSize(SaveData::GamePath(request.program_id, request.user));
    QString text = tr("The save of %1 for %2 (%3) is deleted. A backup ZIP goes to %4 first, so it "
                      "can be imported again.")
                       .arg(request.game_title, request.user_name, Bytes(bytes),
                            FromPath(SaveData::BackupDir()));
    if (SaveData::HasOlderSave(request.program_id, request.user)) {
        text += QLatin1Char('\n') + tr("An older save of this game is in the classic save folder. "
                                       "After this delete the game uses that older save.");
    }
    request.ask_id = Dialogs::instance()->askConfirm(tr("Delete the save?"), text, tr("Delete"),
                                                     tr("Keep"));
}

void Saves::exportProfile(const QString& uuid) {
    if (!Begin(Action::ExportProfile, {}, uuid, {})) {
        return;
    }
    if (SaveData::UserSummary(request.user).games == 0) {
        Dialogs::instance()->showMessage(tr("No save data"), tr("%1 has no saves yet.").arg(request.user_name));
        request = {};
        return;
    }
    request.pick_id = FilePicker::instance()->pickFolder(tr("Choose where the ZIP goes"));
}

void Saves::importProfile(const QString& uuid) {
    if (Begin(Action::ImportProfile, {}, uuid, {})) {
        request.pick_id = FilePicker::instance()->pickFile(tr("Choose a ZIP of saves"), {QStringLiteral("zip")});
    }
}

void Saves::exportUserData() {
    if (Begin(Action::ExportData, {}, {}, {})) {
        request.pick_id = FilePicker::instance()->pickFolder(tr("Choose where the ZIP goes"));
    }
}

void Saves::importUserData() {
    if (Begin(Action::ImportData, {}, {}, {})) {
        request.pick_id = FilePicker::instance()->pickFile(tr("Choose a user data ZIP"), {QStringLiteral("zip")});
    }
}

void Saves::OnCancelled(int id) {
    if (request.pick_id != 0 && id == request.pick_id) {
        request = {};
    }
}

void Saves::OnPicked(int id, const QString& path) {
    if (request.pick_id == 0 || id != request.pick_id) {
        return;
    }
    request.pick_id = 0;
    Dialogs* dialogs = Dialogs::instance();
    const QString stamp = SaveData::DateStamp();
    switch (request.action) {
    case Action::ExportGame:
        request.zip = QDir(path).filePath(SaveData::SafeFileName(request.game_title) +
                                          QLatin1Char(' ') + stamp + QStringLiteral(".zip"));
        Start();
        return;
    case Action::ExportProfile:
        request.zip = QDir(path).filePath(SaveData::SafeFileName(request.user_name + tr(" saves")) +
                                          QLatin1Char(' ') + stamp + QStringLiteral(".zip"));
        Start();
        return;
    case Action::ExportData:
        request.zip = QDir(path).filePath(QStringLiteral("JiNX user data ") + stamp + QStringLiteral(".zip"));
        Start();
        return;
    case Action::ImportGame:
    case Action::ImportProfile: {
        request.zip = path;
        QStringList ids;
        u64 bytes = 0;
        if (const QString error = SaveData::Inspect(path, ids, bytes); !error.isEmpty() || ids.isEmpty()) {
            dialogs->showMessage(tr("Not a save ZIP"),
                                 error.isEmpty() ? tr("The ZIP has no game folders (folders named "
                                                      "by a program id).") : error);
            request = {};
            return;
        }
        const QString backups = FromPath(SaveData::BackupDir());
        if (request.action == Action::ImportGame) {
            const QString wanted = QString::fromStdString(fmt::format("{:016X}", request.program_id));
            if (!ids.contains(wanted)) {
                dialogs->showMessage(tr("Save of another game"),
                                     tr("This ZIP holds saves of %1, not of %2. Nothing was changed.")
                                         .arg(ids.join(QStringLiteral(", ")), request.game_title));
                request = {};
                return;
            }
            const bool has = SaveData::HasSave(request.program_id, request.user);
            request.ask_id = dialogs->askConfirm(
                tr("Import this save?"),
                has ? tr("The save of %1 for %2 is replaced by the one in the ZIP. The current save "
                         "is backed up to %3 first.").arg(request.game_title, request.user_name, backups)
                    : tr("%2 has no save of %1 yet; the one in the ZIP is used.")
                          .arg(request.game_title, request.user_name),
                tr("Import"), tr("Cancel"));
            return;
        }
        QStringList lines;
        int replaced = 0;
        for (const QString& id : ids) {
            const bool has = SaveData::HasSave(id.toULongLong(nullptr, 16), request.user);
            replaced += has ? 1 : 0;
            if (lines.size() < 8) {
                lines.push_back(GameName(id) + (has ? tr(" - replaces the current save") : QString{}));
            }
        }
        if (ids.size() > lines.size()) {
            lines.push_back(tr("and %n more", "", static_cast<int>(ids.size() - lines.size())));
        }
        request.ask_id = dialogs->askConfirm(
            tr("Import %n save(s)?", "", static_cast<int>(ids.size())),
            tr("For %1:").arg(request.user_name) + QLatin1Char('\n') + lines.join(QLatin1Char('\n')) +
                (replaced > 0 ? QLatin1Char('\n') + tr("Saves that are replaced are backed up to %1 first.").arg(backups)
                              : QString{}),
            tr("Import"), tr("Cancel"));
        return;
    }
    case Action::ImportData:
        request.zip = path;
        request.ask_id = dialogs->askConfirm(
            tr("Import user data?"),
            tr("Every JiNX setting (global, per game, controllers) is replaced by the ones in the "
               "ZIP. The current settings are backed up to %1 first. Saves are not changed.")
                .arg(FromPath(SaveData::UserDataBackupDir())),
            tr("Import"), tr("Cancel"));
        return;
    default:
        request = {};
        return;
    }
}

void Saves::OnAnswered(int id, bool accepted) {
    if (request.ask_id == 0 || id != request.ask_id) {
        return;
    }
    request.ask_id = 0;
    if (!accepted || GameProperties::RefuseWhileRunning()) {
        request = {};
        return;
    }
    Start();
}

void Saves::Start() {
    const Request r = request;
    request = {};
    switch (r.action) {
    case Action::ExportGame:
        Run(r.action, tr("Exporting the save"), true, [r](const SaveData::Progress& p) {
            return SaveData::ExportGame(r.program_id, r.user, r.zip, p);
        });
        break;
    case Action::ImportGame:
        Run(r.action, tr("Importing the save"), false, [r](const SaveData::Progress& p) {
            return SaveData::ImportGame(r.program_id, r.user, r.zip, p);
        });
        break;
    case Action::DeleteGame:
        Run(r.action, tr("Deleting the save"), false, [r](const SaveData::Progress& p) {
            return SaveData::DeleteGame(r.program_id, r.user, p);
        });
        break;
    case Action::ExportProfile:
        Run(r.action, tr("Exporting saves"), true, [r](const SaveData::Progress& p) {
            return SaveData::ExportUser(r.user, r.zip, p);
        });
        break;
    case Action::ImportProfile:
        Run(r.action, tr("Importing saves"), false, [r](const SaveData::Progress& p) {
            return SaveData::ImportUser(r.user, r.zip, p);
        });
        break;
    case Action::ExportData:
        Run(r.action, tr("Exporting user data"), true, [r](const SaveData::Progress& p) {
            return SaveData::ExportUserData(r.zip, p);
        });
        break;
    case Action::ImportData:
        Run(r.action, tr("Importing user data"), false, [r](const SaveData::Progress& p) {
            return SaveData::ImportUserData(r.zip, p);
        });
        break;
    case Action::None:
        break;
    }
}

/// Runs `job` on a worker thread behind the progress dialog; the result comes back on this thread.
void Saves::Run(Action action, const QString& title, bool cancellable,
                std::function<SaveData::Outcome(const SaveData::Progress&)> job) {
    is_busy = true;
    cancel_flag = false;
    running_cancellable = cancellable;
    emit changed();
    Dialogs::instance()->beginProgress(title, tr("Starting"), cancellable);

    QThread* thread = QThread::create([this, job = std::move(job), action] {
        int last_percent = -1;
        const SaveData::Progress progress = [this, &last_percent](u64 done, u64 total) {
            const int percent = total > 0 ? static_cast<int>(done * 100 / total) : -1;
            if (percent != last_percent) {
                last_percent = percent;
                QMetaObject::invokeMethod(
                    Dialogs::instance(),
                    [percent] {
                        Dialogs::instance()->updateProgress(percent < 0 ? -1.0 : percent / 100.0,
                                                            tr("%1 %").arg(std::max(percent, 0)));
                    },
                    Qt::QueuedConnection);
            }
            return cancel_flag.load();
        };
        SaveData::Outcome outcome;
        try {
            outcome = job(progress);
        } catch (const std::exception& e) {
            outcome = {};
            outcome.title = tr("Something went wrong");
            outcome.message = tr("The step stopped with an error: %1").arg(QString::fromUtf8(e.what()));
        }
        QMetaObject::invokeMethod(
            this, [this, outcome, action] { Finished(outcome, action); }, Qt::QueuedConnection);
    });
    worker = thread;
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void Saves::Finished(const SaveData::Outcome& outcome, Action action) {
    Dialogs::instance()->endProgress();
    is_busy = false;
    worker = nullptr;
    if (outcome.ok && action == Action::ImportData) {
        // The new settings file: load it into this process too (writes nothing)
        Config().ReloadSettingValues();
        Config().ReloadPathValues();
        GameLibrary::instance()->refresh();
    }
    Profiles::instance()->refresh(); // save sizes on the Profiles screens
    ++rev;
    emit changed();
    if (!outcome.cancelled) {
        Dialogs::instance()->showMessage(outcome.title, outcome.message);
    }
}

void Saves::join() {
    if (worker) {
        // Steam's "Exit game" must not wait for a long export; the ZIP's .part file is removed by
        // Zip::Pack when it stops. Imports and deletes are not stopped: they finish their swap.
        if (running_cancellable) {
            cancel_flag = true;
        }
        worker->wait();
    }
}

} // namespace JinxUi
