// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>

#include <QObject>
#include <QPointer>
#include <QSet>
#include <QThread>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include "content_install.h"
#include "singleton.h"

namespace JinxUi {

namespace CI = ContentInstall;

/// First-run setup and the keys / firmware rows of "Manage Data". All rules live here; the QML
/// screens (ScreenSetup, ScreenManageData) only show the properties and call the pick functions.
///
/// JiNX shares Eden's keys and NAND by symlink after an import. That case reads as "done"
/// (state Shared). No function here replaces a folder or a symlink, and every call that would
/// overwrite keys or firmware that are already there asks the user first.
///
/// The user always supplies the files. Nothing is downloaded, bundled or looked up.
class Setup : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    JINX_QML_SINGLETON(Setup)
    /// State of each step: 0 = missing, 1 = done, 2 = done, shared with Eden
    Q_PROPERTY(int keysState READ keysState NOTIFY changed)
    Q_PROPERTY(QString keysDetail READ keysDetail NOTIFY changed)
    Q_PROPERTY(int firmwareState READ firmwareState NOTIFY changed)
    Q_PROPERTY(QString firmwareDetail READ firmwareDetail NOTIFY changed)
    Q_PROPERTY(int gamesState READ gamesState NOTIFY changed)
    Q_PROPERTY(QString gamesDetail READ gamesDetail NOTIFY changed)
    /// Keys / firmware found elsewhere on the device ("Found keys in <path>."), empty when none or
    /// when that step is already done. useFound*() installs them the same way a hand pick does.
    Q_PROPERTY(QString keysOffer READ keysOffer NOTIFY changed)
    Q_PROPERTY(QString firmwareOffer READ firmwareOffer NOTIFY changed)
    Q_PROPERTY(bool hasKeysOffer READ hasKeysOffer NOTIFY changed)
    Q_PROPERTY(bool hasFirmwareOffer READ hasFirmwareOffer NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    /// Wizard page: 0 = "Emulator data", 1 = "All set"
    Q_PROPERTY(int page READ page NOTIFY changed)

public:
    enum StepState { Missing = 0, Done = 1, Shared = 2 };
    Q_ENUM(StepState)

    explicit Setup(QObject* parent);

    /// True when the wizard should open at start: setup is not marked done and keys or firmware
    /// are missing. Keys and firmware that are already there (also Eden's, shared by symlink)
    /// make this false, so nobody who already set up Eden sees it.
    /// Always false before the first Library scan, which finds keys and firmware elsewhere.
    Q_INVOKABLE bool needed();
    /// Opens the wizard on top when needed(): now, or after the first Library scan.
    void openWhenNeeded();
    Q_INVOKABLE void refresh();

    Q_INVOKABLE void pickKeys();
    Q_INVOKABLE void pickFirmwareZip();
    Q_INVOKABLE void pickFirmwareFolder();
    Q_INVOKABLE void removeFirmware();
    Q_INVOKABLE void pickGamesFolder();
    Q_INVOKABLE void useFoundKeys();
    Q_INVOKABLE void useFoundFirmware();

    /// Wizard buttons. next() asks once before it leaves a page with missing steps.
    Q_INVOKABLE void next();
    Q_INVOKABLE void back();
    /// ScreenSetup calls these when it opens and closes: the wizard always starts on page 0.
    Q_INVOKABLE void openWizard();
    Q_INVOKABLE void closeWizard();
    /// Back / Escape: returns true when it was used here (a running install, or wizard page 1).
    bool handleBack();
    /// SIGINT / SIGTERM (Steam stops us): quits now, or after the running install has stopped
    /// safely (before its swap it is abandoned, during the swap it is finished first).
    void terminate();
    /// Waits for the worker thread. Call before main() returns.
    void join();
    /// "Get started": remembers that setup is done and emits finished().
    Q_INVOKABLE void finish();

    int keysState() const {
        return keys_state;
    }
    QString keysDetail() const {
        return keys_detail;
    }
    int firmwareState() const {
        return firmware_state;
    }
    QString firmwareDetail() const {
        return firmware_detail;
    }
    int gamesState() const {
        return games_state;
    }
    QString gamesDetail() const {
        return games_detail;
    }
    QString keysOffer() const {
        return keys_offer;
    }
    QString firmwareOffer() const {
        return firmware_offer;
    }
    bool hasKeysOffer() const {
        return !keys_offer.isEmpty();
    }
    bool hasFirmwareOffer() const {
        return !firmware_offer.isEmpty();
    }
    bool busy() const {
        return is_busy;
    }
    int page() const {
        return wizard_page;
    }

signals:
    void changed();
    /// The wizard is over; the screen goes back.
    void finished();

private:
    bool open_after_scan = false; ///< openWhenNeeded() before the first scan
    enum class Kind { None, Keys, FirmwareZip, FirmwareFolder, Games };

    void Pick(Kind kind);
    void OnPicked(int id, const QString& path);
    void OnCancelled(int id);
    void OnAnswered(int id, bool accepted);
    void AfterPick(Kind kind, const QString& path);
    bool CheckIdle();
    void DoInstallKeys(const QString& path);
    void StartFirmware(const QString& source, bool is_zip);
    void StartRemoveFirmware();
    void Work(const QString& title, bool cancellable,
              std::function<ContentInstall::Outcome()> job);
    void Report(const ContentInstall::Outcome& outcome);
    void SetDone();

    int keys_state = Missing;
    int firmware_state = Missing;
    int games_state = Missing;
    QString keys_detail;
    QString firmware_detail;
    QString games_detail;
    void ScanSources();
    void ApplyOffers();

    CI::FoundSources found_sources; ///< what the scan found, best first; scanned once per run
    bool scan_started = false;
    QSet<QString> failed_sources;   ///< sources whose install failed; not offered again this run
    QString trying_source;          ///< the offered source being installed now
    QString keys_offer;
    QString firmware_offer;
    QString keys_found_path;     ///< the prod.keys behind keys_offer
    QString firmware_found_path; ///< the folder behind firmware_offer
    QString firmware_version; ///< known after an install in this run
    bool is_busy = false;
    bool skip_warned = false;
    int wizard_page = 0;

    Kind pick_kind = Kind::None;
    int pick_id = 0;
    // The one question we wait on: its kind and the path it is about
    Kind ask_kind = Kind::None;
    int ask_id = 0;
    bool ask_remove = false;
    bool ask_skip = false;
    bool ask_dismissed = false;
    QString ask_path;
    std::atomic_bool cancel_flag{false};
    std::atomic_bool abort_flag{false}; ///< a quit was requested
    bool quit_requested = false;
    bool wizard_active = false;
    QPointer<QThread> worker;
};

} // namespace JinxUi
