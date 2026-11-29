// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <functional>

#include <QObject>
#include <QPointer>
#include <QString>
#include <QThread>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include "common/common_types.h"
#include "common/uuid.h"
#include "save_data.h"
#include "singleton.h"

namespace JinxUi {

/// Save data and user data actions for the screens (Game Settings, Profiles, Manage Data). Each
/// call asks what it needs (a folder, a ZIP, a confirmation), then runs SaveData on a worker thread
/// behind the progress dialog and says what happened, including where a backup went.
/// Nothing here writes while a game runs: the game owns its saves and the settings.
class Saves : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    JINX_QML_SINGLETON(Saves)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    /// Changes after an action ended; QML reads gameState() again then.
    Q_PROPERTY(int revision READ revision NOTIFY changed)

public:
    explicit Saves(QObject* parent);

    bool busy() const {
        return is_busy;
    }
    int revision() const {
        return rev;
    }

    /// One game's save for one profile (`uuid` empty = the profile games use now):
    /// {uuid, userName, has (bool), size (text), profiles (bool: any profile exists)}
    Q_INVOKABLE QVariantMap gameState(const QString& titleId, const QString& uuid);
    Q_INVOKABLE void exportGame(const QString& titleId, const QString& uuid, const QString& gameTitle);
    Q_INVOKABLE void importGame(const QString& titleId, const QString& uuid, const QString& gameTitle);
    Q_INVOKABLE void deleteGame(const QString& titleId, const QString& uuid, const QString& gameTitle);
    /// Lists every copy of the game's save on the device (save roots, other profiles, backups) to
    /// choose one; the chosen copy is put in place and wins until the game saves.
    Q_INVOKABLE void chooseSave(const QString& titleId, const QString& uuid, const QString& gameTitle);
    /// Every game's saves of one profile.
    Q_INVOKABLE void exportProfile(const QString& uuid);
    Q_INVOKABLE void importProfile(const QString& uuid);
    /// The config folder (spec 2.3).
    Q_INVOKABLE void exportUserData();
    Q_INVOKABLE void importUserData();

    /// Waits for the worker thread. Call before main() returns.
    void join();

signals:
    void changed();

private:
    enum class Action { None, ExportGame, ImportGame, DeleteGame, ChooseSave, ExportProfile,
                        ImportProfile, ExportData, ImportData };
    struct Request {
        Action action = Action::None;
        u64 program_id = 0;
        Common::UUID user{};
        QString user_name;
        QString game_title;
        QString zip;
        SaveData::Place place = SaveData::NandPlace(); ///< the game's saves (portable saves)
        QString game_file;
        std::vector<SaveData::SaveChoice> choices; ///< Choose save: the copies listed
        int chosen = -1;
        QList<int> checked; ///< Delete save: the checked copies (indexes into choices)
        QStringList labels; ///< the listed entries, for the confirmation and the result
        int choose_id = 0;
        int pick_id = 0;
        int ask_id = 0;
    };

    bool Begin(Action action, const QString& titleId, const QString& uuid, const QString& gameTitle);
    void OnPicked(int id, const QString& path);
    void OnCancelled(int id);
    void OnAnswered(int id, bool accepted);
    void OnChosen(int id, const QVariant& value);
    QStringList ChoiceLines(int& current) const;
    void AskDelete(const QVariant& value);
    void Start();
    void Run(Action action, const QString& title, bool cancellable,
             std::function<SaveData::Outcome(const SaveData::Progress&)> job);
    void Finished(const SaveData::Outcome& outcome, Action action);

    Request request;
    bool is_busy = false;
    int rev = 0;
    std::atomic_bool cancel_flag{false};
    bool running_cancellable = false; ///< the running action is an export (safe to stop)
    QPointer<QThread> worker;
};

} // namespace JinxUi
