// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <exception>

#include <fmt/format.h>

#include <QDir>
#include <QHash>
#include <QLocale>
#include <QMetaObject>

#include "common/fs/fs_util.h"
#include "core/hle/service/acc/profile_adopt.h"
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

/// Where the game's saves are: on its drive when the game is on one (portable saves).
SaveData::Place GamePlace(const QString& titleId) {
    return SaveData::PlaceForGame(
        GameLibrary::instance()->detail(titleId).value(QStringLiteral("file")).toString());
}

} // namespace

Saves::Saves(QObject* parent) : QObject(parent) {
    connect(FilePicker::instance(), &FilePicker::picked, this, &Saves::OnPicked);
    connect(FilePicker::instance(), &FilePicker::cancelled, this, &Saves::OnCancelled);
    connect(Dialogs::instance(), &Dialogs::answered, this, &Saves::OnAnswered);
    connect(Dialogs::instance(), &Dialogs::edited, this, &Saves::OnChosen);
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
    const auto place = GamePlace(titleId);
    const u64 bytes = SaveData::DirSize(SaveData::GamePath(place, program_id, user));
    const bool has = SaveData::HasSave(place, program_id, user);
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
    const bool needs_game = action == Action::ExportGame || action == Action::ImportGame ||
                            action == Action::DeleteGame || action == Action::ChooseSave;
    if (needs_game) {
        request.program_id = GameProperties::ProgramId(titleId);
        request.game_title = gameTitle.isEmpty() ? titleId : gameTitle;
        if (request.program_id == 0) {
            request = {};
            return false;
        }
        request.place = GamePlace(titleId);
        request.game_file =
            GameLibrary::instance()->detail(titleId).value(QStringLiteral("file")).toString();
    }
    return true;
}

void Saves::exportGame(const QString& titleId, const QString& uuid, const QString& gameTitle) {
    if (!Begin(Action::ExportGame, titleId, uuid, gameTitle)) {
        return;
    }
    if (!SaveData::HasSave(request.place, request.program_id, request.user)) {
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
    request.choices = SaveData::ListChoices(request.place, request.program_id, request.user);
    if (request.choices.empty()) {
        Dialogs::instance()->showMessage(tr("No saves found"),
                                         tr("No save of %1 was found on this device.").arg(request.game_title));
        request = {};
        return;
    }
    int current = -1;
    request.labels = ChoiceLines(current);
    // Nothing starts checked: every copy to delete is the user's own tick
    request.choose_id = Dialogs::instance()->askChecks(
        tr("Delete saves"),
        tr("Check the copies of the save of %1 to delete. A save is backed up to a ZIP first; a "
           "backup you check is deleted for good.")
            .arg(request.game_title),
        request.labels, tr("Delete"));
}

/// One entry per listed copy: where (place, emulator, profile), then last saved, size, files,
/// "in use". `current` is set to the copy in use (-1: none).
QStringList Saves::ChoiceLines(int& current) const {
    // Profile names for the copies of other profiles (EmuDeck's Eden profile, an older one)
    QHash<QString, QString> names;
    for (const QVariant& u : Profiles::instance()->users()) {
        const QVariantMap map = u.toMap();
        const Common::UUID id = Profiles::ParseUuid(map.value(QStringLiteral("uuid")).toString());
        if (id.IsValid()) {
            names.insert(QString::fromStdString(Service::Account::SaveFolderName(id)),
                         map.value(QStringLiteral("name")).toString());
        }
    }
    const auto profile_name = [&names](const std::string& folder, const std::string& emulator_name) {
        const QString key = QString::fromStdString(folder);
        for (auto it = names.cbegin(); it != names.cend(); ++it) {
            if (it.key().startsWith(key, Qt::CaseInsensitive)) {
                return it.value(); // a backup ZIP names only the first 8 digits
            }
        }
        if (key == QLatin1String(Jinx::SaveSync::kDeviceProfile)) {
            return tr("no profile (device save)");
        }
        // EmuDeck's Eden profile and the like: the name in that emulator's profile file
        return emulator_name.empty() ? tr("profile %1").arg(key.left(8))
                                     : QString::fromStdString(emulator_name);
    };
    const auto capital = [](const std::string& text) {
        const QString q = QString::fromStdString(text);
        return q == QStringLiteral("JiNX") ? q : q.left(1).toUpper() + q.mid(1);
    };
    QStringList options;
    current = -1;
    for (int i = 0; i < static_cast<int>(request.choices.size()); ++i) {
        const auto& choice = request.choices[static_cast<std::size_t>(i)];
        const auto& c = choice.copy;
        QString where;
        if (c.where == "backup") {
            where = c.kind == Jinx::SaveSync::Candidate::Kind::BackupZip ? tr("Backup ZIP") : tr("Backup");
        } else {
            where = c.where == "internal storage" ? tr("Internal") : QString::fromStdString(c.where);
            if (!c.emulator.empty()) {
                where += QStringLiteral(" · ") + capital(c.emulator);
            }
            if (c.kind == Jinx::SaveSync::Candidate::Kind::Replaced) {
                where += QStringLiteral(" · ") + tr("replaced copy");
            }
        }
        if (c.other_profile) {
            where += QStringLiteral(" · ") + profile_name(c.profile, c.profile_name);
        }
        QString line = where + QLatin1Char('\n') +
                       tr("Last saved %1 · %2 · %n file(s)", "", choice.files)
                           .arg(QLocale().toString(choice.newest.toLocalTime(), QLocale::ShortFormat),
                                Bytes(choice.bytes));
        if (c.in_use) {
            line += QStringLiteral(" · ") + tr("in use");
            current = i;
        }
        options.push_back(line);
    }
    return options;
}

void Saves::chooseSave(const QString& titleId, const QString& uuid, const QString& gameTitle) {
    if (!Begin(Action::ChooseSave, titleId, uuid, gameTitle)) {
        return;
    }
    request.choices = SaveData::ListChoices(request.place, request.program_id, request.user);
    if (request.choices.empty()) {
        Dialogs::instance()->showMessage(tr("No saves found"),
                                         tr("No save of %1 was found on this device.").arg(request.game_title));
        request = {};
        return;
    }
    int current = 0;
    const QStringList options = ChoiceLines(current);
    current = std::max(current, 0);
    request.choose_id = Dialogs::instance()->askOptions(
        tr("Choose save"),
        tr("Every save of %1 found on this device. The chosen one replaces the save %2 uses now "
           "(on %3), which is backed up first, and is used even if it is older.")
            .arg(request.game_title, request.user_name, SaveData::DestinationText(request.game_file)),
        options, current);
}

void Saves::OnChosen(int id, const QVariant& value) {
    if (request.choose_id == 0 || id != request.choose_id) {
        return;
    }
    request.choose_id = 0;
    if (request.action == Action::DeleteGame) {
        AskDelete(value);
        return;
    }
    if (!value.isValid() || value.toInt() < 0 ||
        value.toInt() >= static_cast<int>(request.choices.size())) {
        request = {};
        return;
    }
    const int index = value.toInt();
    const auto& choice = request.choices[static_cast<std::size_t>(index)];
    if (choice.copy.in_use) {
        request = {}; // already the one in use: nothing to do
        return;
    }
    request.chosen = index;
    request.ask_id = Dialogs::instance()->askConfirm(
        tr("Use this save?"),
        tr("%1 for %2: the save last saved %3 (%4, %n file(s)) becomes the one in use. The save in "
           "use now is backed up first and kept.", "", choice.files)
            .arg(request.game_title, request.user_name,
                 QLocale().toString(choice.newest.toLocalTime(), QLocale::ShortFormat),
                 Bytes(choice.bytes)),
        tr("Use"), tr("Cancel"));
}

void Saves::AskDelete(const QVariant& value) {
    request.checked.clear();
    for (const QVariant& v : value.toList()) {
        const int i = v.toInt();
        if (i >= 0 && i < static_cast<int>(request.choices.size()) && !request.checked.contains(i)) {
            request.checked.push_back(i);
        }
    }
    if (!value.isValid() || request.checked.isEmpty()) {
        request = {};
        return;
    }
    using Kind = Jinx::SaveSync::Candidate::Kind;
    QStringList lines;
    bool backups = false;
    bool saves = false;
    bool in_use = false;
    for (const int i : request.checked) {
        const auto& c = request.choices[static_cast<std::size_t>(i)].copy;
        const bool is_backup = c.kind == Kind::Backup || c.kind == Kind::BackupZip;
        backups = backups || is_backup;
        saves = saves || !is_backup;
        in_use = in_use || c.in_use;
        lines.push_back(QStringLiteral("• ") + request.labels.at(i).section(QLatin1Char('\n'), 0, 0) +
                        QStringLiteral(" (") + request.labels.at(i).section(QLatin1Char('\n'), 1) +
                        QLatin1Char(')'));
    }
    QString text = tr("These copies of the save of %1 are deleted:").arg(request.game_title) +
                   QLatin1Char('\n') + lines.join(QLatin1Char('\n'));
    if (saves) {
        text += QStringLiteral("\n\n") + tr("Each save is backed up to a ZIP in %1 first, so it can be "
                                            "imported again.").arg(FromPath(SaveData::BackupDir()));
    }
    if (backups) {
        text += QStringLiteral("\n\n") + tr("The backups you checked are deleted for good. They cannot "
                                            "be recovered.");
    }
    if (in_use) {
        // The next start takes the newest of this profile's copies left in a save folder
        bool left = false;
        for (int i = 0; i < static_cast<int>(request.choices.size()); ++i) {
            const auto& c = request.choices[static_cast<std::size_t>(i)].copy;
            left = left || (!request.checked.contains(i) && c.kind == Kind::Save && !c.other_profile);
        }
        text += QStringLiteral("\n\n") +
                (left ? tr("One of them is the save the game uses now. Its next start uses the "
                           "newest copy that is left.")
                      : tr("One of them is the save the game uses now, and no other copy is left: "
                           "the game starts without a save."));
    }
    request.ask_id = Dialogs::instance()->askConfirm(
        tr("Delete %n copies?", "", static_cast<int>(request.checked.size())), text, tr("Delete"),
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
            const bool has = SaveData::HasSave(request.place, request.program_id, request.user);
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
            return SaveData::ExportGame(r.place, r.program_id, r.user, r.zip, p);
        });
        break;
    case Action::ImportGame:
        Run(r.action, tr("Importing the save"), false, [r](const SaveData::Progress& p) {
            return SaveData::ImportGame(r.place, r.program_id, r.user, r.zip, p);
        });
        break;
    case Action::DeleteGame:
        if (r.checked.isEmpty()) {
            break;
        }
        Run(r.action, tr("Deleting saves"), false, [r](const SaveData::Progress& p) {
            std::vector<std::pair<SaveData::SaveChoice, QString>> checked;
            for (const int i : r.checked) {
                checked.emplace_back(r.choices[static_cast<std::size_t>(i)], r.labels.at(i));
            }
            return SaveData::DeleteChosen(r.place, r.program_id, r.user, checked, p);
        });
        break;
    case Action::ChooseSave:
        if (r.chosen < 0 || r.chosen >= static_cast<int>(r.choices.size())) {
            break;
        }
        Run(r.action, tr("Putting the save in place"), false, [r](const SaveData::Progress& p) {
            return SaveData::UseChoice(r.game_file, r.program_id, r.user,
                                       r.choices[static_cast<std::size_t>(r.chosen)], p);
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
