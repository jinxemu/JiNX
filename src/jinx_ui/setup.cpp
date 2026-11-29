// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <exception>
#include <utility>

#include <QFileInfo>
#include <QGuiApplication>
#include <QtConcurrent/QtConcurrentRun>
#include <QMetaObject>
#include <QThread>

#include "common/fs/path_util.h"
#include "content_finder/content_finder.h"
#include "dialogs.h"
#include "file_picker.h"
#include "game_folders.h"
#include "game_library.h"
#include "navigation.h"
#include "qt_common/config/uisettings.h"
#include "setup.h"

namespace JinxUi {

Setup::Setup(QObject* parent) : QObject(parent) {
    // Makes sure the config file is loaded (UISettings) before the first read
    GameFolders::instance();
    CI::RecoverInterrupted();
    connect(FilePicker::instance(), &FilePicker::picked, this, &Setup::OnPicked);
    connect(FilePicker::instance(), &FilePicker::cancelled, this, &Setup::OnCancelled);
    connect(Dialogs::instance(), &Dialogs::dismissed, this,
            [this](int id) { ask_dismissed = id == ask_id; });
    connect(Dialogs::instance(), &Dialogs::answered, this, &Setup::OnAnswered);
    connect(Dialogs::instance(), &Dialogs::progressCancelled, this,
            [this] { cancel_flag = true; });
    // Every scan reloads the keys and picks the firmware (a drive may have come or gone); the
    // scan also works out what is shown here, on its own thread
    connect(GameLibrary::instance(), &GameLibrary::scanFinished, this, [this] {
        refresh();
        if (open_after_scan) {
            open_after_scan = false;
            if (needed()) {
                Navigation::instance()->push(QStringLiteral("ScreenSetup"));
            }
        }
    });
    refresh();
}

bool Setup::needed() {
    refresh();
    // Before the first scan the keys and firmware found elsewhere are not known yet
    return GameLibrary::instance()->sourcesInUse().scanned &&
           !UISettings::values.touch_first_run_done.GetValue() &&
           (keys_state == Missing || firmware_state == Missing);
}

void Setup::openWhenNeeded() {
    if (GameLibrary::instance()->sourcesInUse().scanned) {
        if (needed()) {
            Navigation::instance()->push(QStringLiteral("ScreenSetup"));
        }
    } else {
        open_after_scan = true;
    }
}

void Setup::refresh() {
    // Nothing here reads a drive (a slow or sleeping disk would freeze the screen): what needs
    // that comes from the last Library scan. Before the first one, JiNX's own folders only.
    const LibrarySourcesInUse& in_use = GameLibrary::instance()->sourcesInUse();
    const CI::DataState state = in_use.scanned ? in_use.data : CI::Inspect(false);
    // Keys and firmware found elsewhere are used where they are: say where
    namespace CF = Jinx::ContentFinder;
    const CF::Env env = CF::ProcessEnv();
    const auto drives = CF::FindDrives(env); // the mount table only
    const auto where = [&](const QString& path) {
        return QString::fromStdString(CF::DescribeLocation(path.toStdString(), env, drives));
    };

    if (!state.keys_present) {
        keys_state = Missing;
        keys_detail = state.prod_keys ? tr("prod.keys is there, but the keys are not complete.")
                                      : tr("prod.keys is missing. JiNX also looks in EmuDeck, "
                                           "RetroDECK and other emulators' folders, at home and "
                                           "on every drive.");
    } else if (!state.keys_external.isEmpty()) {
        keys_state = Done;
        keys_detail = tr("Keys: %1.").arg(where(state.keys_external));
        if (!QFileInfo::exists(state.keys_external + QStringLiteral("/title.keys"))) {
            keys_detail += tr(" Not found (optional): title.keys.");
        }
        keys_detail += tr(" Used where they are; nothing is copied.");
    } else {
        keys_state = state.keys_shared ? Shared : Done;
        QStringList found{QStringLiteral("prod.keys")};
        QStringList absent;
        (state.title_keys ? found : absent) << QStringLiteral("title.keys");
        (state.retail_bin ? found : absent) << QStringLiteral("key_retail.bin");
        keys_detail = tr("Found: %1.").arg(found.join(QStringLiteral(", ")));
        if (!absent.isEmpty()) {
            keys_detail += tr(" Not found (optional): %1.").arg(absent.join(QStringLiteral(", ")));
        }
        if (state.keys_shared) {
            keys_detail += tr(" Shared with Eden.");
        }
    }

    if (!in_use.firmware_dir.isEmpty()) {
        firmware_state = Done;
        firmware_detail = tr("Firmware %1: %2.").arg(in_use.firmware_version, where(in_use.firmware_dir));
        firmware_detail += state.firmware_present
                               ? tr(" Newer than the firmware in JiNX's NAND, so it is used.")
                               : tr(" Used where it is; nothing is copied.");
    } else if (!state.firmware_present) {
        firmware_state = Missing;
        firmware_detail = tr("No firmware is installed.");
    } else {
        firmware_state = state.firmware_shared ? Shared : Done;
        firmware_detail = firmware_version.isEmpty() ? tr("Firmware is installed.")
                                                     : tr("Firmware %1 is installed.")
                                                           .arg(firmware_version);
        if (state.firmware_shared) {
            firmware_detail += tr(" Shared with Eden.");
        }
    }

    if (!in_use.found_firmware_zip.isEmpty()) {
        firmware_detail += QLatin1Char(' ') +
                           tr("A firmware ZIP is not read (%1): unpacking it would make a copy.")
                               .arg(where(in_use.found_firmware_zip));
    }

    ApplyOffers();

    const QStringList games = GameFolders::instance()->gamesPaths();
    games_state = games.isEmpty() ? Missing : Done;
    games_detail = games.isEmpty() ? tr("No games folder is set.")
                                   : tr("%n games folder(s) set.", nullptr, games.size());
    emit changed();
}

// ---- Found sources ----

/// Looks for keys and firmware elsewhere on the device, once per run, off the UI thread (it reads
/// drives). Called when the wizard opens, not at start: most launches never need the answer.
void Setup::ScanSources() {
    if (scan_started) {
        return;
    }
    scan_started = true;
    QPointer<Setup> self(this);
    (void)QtConcurrent::run([self] {
        CI::FoundSources found = CI::FindExistingSources();
        QMetaObject::invokeMethod(
            qApp,
            [self, found = std::move(found)] {
                if (self) {
                    self->found_sources = found;
                    self->refresh();
                }
            },
            Qt::QueuedConnection);
    });
}

/// Picks the offers from the scan result: the first source not tried and failed, and only for a
/// step that is still missing. Firmware is not offered before the keys are in (it needs them).
void Setup::ApplyOffers() {
    keys_offer.clear();
    firmware_offer.clear();
    keys_found_path.clear();
    firmware_found_path.clear();
    if (keys_state == Missing) {
        for (const QString& path : found_sources.keys_files) {
            if (!failed_sources.contains(path)) {
                keys_found_path = path;
                keys_offer = tr("Found keys in %1.").arg(QFileInfo(path).absolutePath());
                break;
            }
        }
    } else if (firmware_state == Missing) {
        for (const QString& path : found_sources.firmware_dirs) {
            if (!failed_sources.contains(path)) {
                firmware_found_path = path;
                firmware_offer = tr("Found firmware in %1.").arg(path);
                break;
            }
        }
    }
}

// ---- Picking ----

bool Setup::CheckIdle() {
    if (is_busy || pick_id != 0 || ask_id != 0) {
        Dialogs::instance()->showMessage(tr("Please wait"),
                                         tr("Another step is still running."));
        return false;
    }
    return true;
}

void Setup::Pick(Kind kind) {
    if (!CheckIdle()) {
        return;
    }
    pick_kind = kind;
    trying_source.clear();
    switch (kind) {
    case Kind::Keys:
        pick_id = FilePicker::instance()->pickFile(tr("Choose prod.keys"),
                                                    {QStringLiteral("keys")});
        break;
    case Kind::FirmwareZip:
        pick_id = FilePicker::instance()->pickFile(tr("Choose the firmware ZIP file"),
                                                    {QStringLiteral("zip")});
        break;
    case Kind::FirmwareFolder:
        pick_id = FilePicker::instance()->pickFolder(tr("Choose the folder with the firmware"));
        break;
    case Kind::Games:
        pick_id = FilePicker::instance()->pickFolder(tr("Choose a games folder"));
        break;
    case Kind::None:
        break;
    }
}

void Setup::pickKeys() {
    Pick(Kind::Keys);
}
void Setup::pickFirmwareZip() {
    Pick(Kind::FirmwareZip);
}
void Setup::pickFirmwareFolder() {
    Pick(Kind::FirmwareFolder);
}
void Setup::pickGamesFolder() {
    Pick(Kind::Games);
}

void Setup::useFoundKeys() {
    if (keys_found_path.isEmpty() || !CheckIdle()) {
        return;
    }
    trying_source = keys_found_path;
    AfterPick(Kind::Keys, keys_found_path);
}

void Setup::useFoundFirmware() {
    if (firmware_found_path.isEmpty() || !CheckIdle()) {
        return;
    }
    trying_source = firmware_found_path;
    AfterPick(Kind::FirmwareFolder, firmware_found_path);
}

void Setup::OnCancelled(int id) {
    if (id == pick_id && id != 0) {
        pick_id = 0;
        pick_kind = Kind::None;
    }
}

void Setup::OnPicked(int id, const QString& path) {
    if (id != pick_id || id == 0) {
        return;
    }
    const Kind kind = pick_kind;
    pick_id = 0;
    pick_kind = Kind::None;
    AfterPick(kind, path);
}

void Setup::AfterPick(Kind kind, const QString& path) {
    Dialogs* dialogs = Dialogs::instance();
    const CI::DataState state = CI::Inspect();
    ask_path = path;
    ask_kind = kind;
    ask_remove = false;
    ask_skip = false;

    switch (kind) {
    case Kind::Keys:
        if (!state.any_keys) {
            ask_kind = Kind::None;
            DoInstallKeys(path);
            return;
        }
        ask_id = dialogs->askConfirm(
            tr("Replace the keys?"),
            state.keys_shared
                ? tr("Keys are already installed in %1. That folder is shared with Eden, so the "
                     "new files replace the keys Eden uses too. Your old files are put back if "
                     "this fails.").arg(state.keys_where)
                : tr("Keys are already installed in %1. The new files replace them. Your old "
                     "files are put back if this fails.").arg(state.keys_where),
            tr("Replace"), tr("Keep"));
        return;
    case Kind::FirmwareZip:
    case Kind::FirmwareFolder:
        if (!state.keys_present) {
            ask_kind = Kind::None;
            dialogs->showMessage(tr("Keys first"),
                                 tr("Install your keys first. Firmware needs them."));
            return;
        }
        if (!state.firmware_present) {
            ask_kind = Kind::None;
            StartFirmware(path, kind == Kind::FirmwareZip);
            return;
        }
        ask_id = dialogs->askConfirm(
            tr("Replace the firmware?"),
            state.firmware_shared
                ? tr("Firmware is already installed in %1. That folder is shared with Eden, so "
                     "the new firmware replaces the one Eden uses too. The old firmware stays "
                     "until the new one is complete.").arg(state.nand_where)
                : tr("Firmware is already installed in %1. The new firmware replaces it. The old "
                     "firmware stays until the new one is complete.").arg(state.nand_where),
            tr("Replace"), tr("Keep"));
        return;
    case Kind::Games:
        ask_id = dialogs->askConfirm(
            tr("Scan subfolders?"),
            tr("Also look for games in the folders inside this one. This takes longer on big "
               "drives."),
            tr("Scan subfolders"), tr("This folder only"));
        return;
    case Kind::None:
        return;
    }
}

void Setup::OnAnswered(int id, bool accepted) {
    if (id != ask_id || id == 0) {
        return;
    }
    ask_id = 0;
    const Kind kind = ask_kind;
    ask_kind = Kind::None;
    if (!accepted) {
        trying_source.clear();
    }
    // Back on "Scan subfolders?" cancels; it is not "This folder only"
    const bool dismissed = std::exchange(ask_dismissed, false);

    if (ask_skip) {
        ask_skip = false;
        if (accepted) {
            skip_warned = true;
            wizard_page = 1;
            emit changed();
        }
        return;
    }
    if (ask_remove) {
        ask_remove = false;
        if (accepted) {
            StartRemoveFirmware();
        }
        return;
    }
    switch (kind) {
    case Kind::Keys:
        if (accepted) {
            DoInstallKeys(ask_path);
        }
        break;
    case Kind::FirmwareZip:
    case Kind::FirmwareFolder:
        if (accepted) {
            StartFirmware(ask_path, kind == Kind::FirmwareZip);
        }
        break;
    case Kind::Games: {
        if (dismissed) {
            break;
        }
        const QString error = GameFolders::instance()->addGamesFolder(ask_path, accepted);
        if (!error.isEmpty()) {
            Dialogs::instance()->showMessage(tr("Cannot add the folder"), error);
        }
        refresh();
        break;
    }
    case Kind::None:
        break;
    }
}

// ---- Install and remove ----

void Setup::DoInstallKeys(const QString& path) {
    // A few small files: the copy is quick, so it runs here
    Report(CI::InstallKeys(path));
}

void Setup::StartFirmware(const QString& source, bool is_zip) {
    Work(tr("Installing firmware"), true, [source, is_zip, this] {
        bool locked = false;
        return CI::InstallFirmware(
            source, is_zip,
            [this, &locked](double fraction, const QString& text, bool can_cancel) {
                // Once the swap starts, take the Cancel button away
                const bool lock = !can_cancel && !locked;
                locked = locked || lock;
                QMetaObject::invokeMethod(
                    Dialogs::instance(),
                    [fraction, text, lock] {
                        Dialogs* dialogs = Dialogs::instance();
                        if (lock) {
                            dialogs->beginProgress(tr("Installing firmware"), text, false);
                        }
                        dialogs->updateProgress(fraction, text);
                    },
                    Qt::QueuedConnection);
                return cancel_flag.load() || abort_flag.load();
            });
    });
}

void Setup::removeFirmware() {
    if (!CheckIdle()) {
        return;
    }
    const CI::DataState state = CI::Inspect();
    if (!state.firmware_present) {
        Dialogs::instance()->showMessage(tr("No firmware"), tr("No firmware is installed."));
        return;
    }
    ask_remove = true;
    ask_kind = Kind::None;
    ask_id = Dialogs::instance()->askConfirm(
        tr("Remove the firmware?"),
        state.firmware_shared
            ? tr("The firmware in %1 is shared with Eden, so Eden loses it too. Games that need it "
                 "will not start until you install it again.").arg(state.nand_where)
            : tr("The firmware in %1 is removed. Games that need it will not start until you "
                 "install it again.").arg(state.nand_where),
        tr("Remove"), tr("Keep"));
}

void Setup::StartRemoveFirmware() {
    Work(tr("Removing firmware"), false, [] { return CI::RemoveFirmware(); });
}

/// Runs `job` on a worker thread behind the progress dialog; the result comes back on this thread.
void Setup::Work(const QString& title, bool cancellable, std::function<CI::Outcome()> job) {
    is_busy = true;
    cancel_flag = false;
    emit changed();
    Dialogs::instance()->beginProgress(title, tr("Starting"), cancellable);

    QThread* thread = QThread::create([this, job = std::move(job)] {
        CI::Outcome outcome;
        try {
            outcome = job();
        } catch (const std::exception& e) {
            outcome = {};
            outcome.title = tr("Something went wrong");
            outcome.message = tr("The step stopped with an error: %1").arg(QString::fromUtf8(e.what()));
        } catch (...) {
            outcome = {};
            outcome.title = tr("Something went wrong");
            outcome.message = tr("The step stopped with an unknown error.");
        }
        QMetaObject::invokeMethod(
            this,
            [this, outcome] {
                Dialogs::instance()->endProgress();
                is_busy = false;
                worker = nullptr;
                if (!outcome.version.isEmpty()) {
                    firmware_version = outcome.version;
                }
                if (quit_requested) {
                    QGuiApplication::quit();
                    return;
                }
                Report(outcome);
            },
            Qt::QueuedConnection);
    });
    worker = thread;
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void Setup::Report(const CI::Outcome& outcome) {
    if (!outcome.ok && !outcome.cancelled && !trying_source.isEmpty()) {
        failed_sources.insert(trying_source); // do not offer a source that just failed
    }
    trying_source.clear();
    refresh();
    if (!outcome.cancelled) {
        // New keys or firmware can change which games read and how they are named
        GameLibrary::instance()->refresh();
        Dialogs::instance()->showMessage(outcome.title, outcome.message);
    }
}

// ---- Wizard ----

void Setup::next() {
    if (is_busy || ask_id != 0) {
        return;
    }
    refresh();
    const bool missing =
        keys_state == Missing || firmware_state == Missing || games_state == Missing;
    if (wizard_page != 0 || !missing || skip_warned) {
        wizard_page = 1;
        emit changed();
        return;
    }
    QStringList names;
    if (keys_state == Missing) {
        names << tr("keys");
    }
    if (firmware_state == Missing) {
        names << tr("firmware");
    }
    if (games_state == Missing) {
        names << tr("a games folder");
    }
    ask_skip = true;
    ask_kind = Kind::None;
    ask_id = Dialogs::instance()->askConfirm(
        tr("Skip these steps?"),
        tr("Still missing: %1. Games may not start until you add them. You can do it later "
           "from Manage Data.")
            .arg(names.join(QStringLiteral(", "))),
        tr("Skip"), tr("Go back"));
}

void Setup::openWizard() {
    wizard_active = true;
    wizard_page = 0;
    skip_warned = false;
    ScanSources();
    refresh();
}

void Setup::closeWizard() {
    wizard_active = false;
    wizard_page = 0;
    skip_warned = false;
}

bool Setup::handleBack() {
    if (is_busy) {
        return true; // no leaving while a step runs
    }
    if (wizard_active && wizard_page == 1) {
        back();
        return true;
    }
    return false;
}

void Setup::terminate() {
    if (!is_busy) {
        QGuiApplication::quit();
        return;
    }
    quit_requested = true;
    abort_flag = true;
}

void Setup::join() {
    if (worker) {
        worker->wait();
    }
}

void Setup::back() {
    if (wizard_page > 0) {
        wizard_page = 0;
        emit changed();
    }
}

void Setup::SetDone() {
    UISettings::values.touch_first_run_done.SetValue(true);
    GameFolders::SaveConfig();
}

void Setup::finish() {
    SetDone();
    wizard_page = 0;
    skip_warned = false;
    emit finished();
}

} // namespace JinxUi
