// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QPointer>
#include <QProcess>

#include "jinx_ui/companion_offer_logic.h"
#include "singleton.h"

namespace JinxUi {

/// After a library scan, offers to install JiNX Companion on a device with two internal screens
/// when a game with a companion module (at its version) is found and the system's companion store
/// helper (docs/companion-store.md) says it is available and not installed. The rules are in
/// companion_offer_logic.h; the dialogs are the shared ones (Dialogs). One log line per decision.
class CompanionOffer : public QObject {
    Q_OBJECT
    JINX_QML_SINGLETON(CompanionOffer)

public:
    explicit CompanionOffer(QObject* parent);

private:
    void Evaluate();
    void Decide(Jinx::CompanionOffer::Inputs inputs);
    /// The reason not to show anything now (a game runs, another dialog or screen is up), or empty.
    QString Blocked() const;
    void Show(const Jinx::CompanionOffer::Game& game);
    void Install();
    void InstallLine(const QByteArray& line);
    void InstallEnded();

    Jinx::CompanionOffer::State LoadState() const;
    bool SaveState(const Jinx::CompanionOffer::State& state) const;

    QString helper;           ///< found at the last check
    bool checking = false;    ///< the helper's status runs
    int ask_id = -1;          ///< the offer dialog's id
    QPointer<QProcess> install;
    bool install_shown = false; ///< the install's progress is on screen (not cancelled)
    bool install_done = false;
    QByteArray install_buffer;
};

} // namespace JinxUi
