// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <functional>
#include <map>
#include <memory>

#include <QObject>
#include <QPointer>
#include <QString>
#include <QThread>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

#include "singleton.h"

namespace JinxUi {

/// Game settings > Move: the game, with its update and DLC files, to internal storage, the SD
/// card or another drive, or into the standard folder (Emulation/roms/switch) of the storage it
/// is on. The rules and the move are in src/game_move; this class asks (Dialogs), runs the work
/// on a worker thread, shows the progress, and afterwards makes the Library, the stored paths
/// and (through the rescan) the Steam shortcut follow the game. Per-game settings, saves and
/// play time are kept by title id and need nothing.
class GameMover : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    JINX_QML_SINGLETON(GameMover)
    /// Looking at the game's files or moving them; a game must not start then.
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
    explicit GameMover(QObject* parent);
    ~GameMover() override;

    bool busy() const {
        return is_busy;
    }

    /// The Move row of Game settings: looks at where the game and its add-ons are, then asks
    /// where to, asks again before it starts (and about files already there), and moves.
    Q_INVOKABLE void start(const QString& titleId);

    /// At start: a move that a crash, a kill or a power cut cut short (its journal is still
    /// there, and no other JiNX holds the move lock) is finished or put back, on a worker
    /// thread; a short note says so. When a card the move used is out (or another card is in
    /// its place) nothing is touched, the note names the card, and it is tried again whenever
    /// drives change.
    void RecoverAtStart();

    /// At quit: stops a move (it puts back what it moved) and waits for it.
    void join();

    /// A game start of `file` (title id `titleId`) must wait: a move of that game runs, here or
    /// in another JiNX process. Returns the message to show, else an empty string.
    static QString BlocksStart(const QString& titleId, const QString& file);

    struct Survey;
    struct Outcome;

signals:
    void busyChanged();

private:
    void SetBusy(bool on);
    void Choose(std::shared_ptr<Survey> survey);
    void Confirm(std::shared_ptr<Survey> survey, int choice);
    void AskClash(std::shared_ptr<Survey> survey, int choice);
    void Run(std::shared_ptr<Survey> survey, int choice, bool replace);
    void Finish(std::shared_ptr<Survey> survey, int choice, std::shared_ptr<Outcome> outcome);
    /// `work` on a worker thread, then `done` on the GUI thread; `progress` ends the progress
    /// dialog the caller opened.
    void Work(bool progress, std::function<void()> work, std::function<void()> done);

    bool is_busy = false;
    bool recovery_pending = false; ///< a journal waits for a card that is out
    bool recover_again = false;    ///< a recovery was asked for while other work ran
    std::atomic_bool cancel_flag{false};
    QPointer<QThread> worker;
    std::map<int, std::function<void(bool)>> confirms;
    std::map<int, std::function<void(const QVariant&)>> edits;
};

} // namespace JinxUi
