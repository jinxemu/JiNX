// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <memory>

#include <QList>
#include <QString>
#include <QVector>

#include "common/common_types.h"
#include "qt_common/config/uisettings.h"

/// One update or DLC entry found for a game.
struct ScannedPatch {
    QString version;
    bool enabled = false;
};

/// One game as `--list-games` reports it and as the touch Library shows it.
struct ScannedGame {
    QString title_id; ///< 16 upper-case hex digits; the key games are de-duplicated on
    QString title;    ///< from the game's own metadata (NACP), trimmed
    QString version;  ///< empty when unknown
    QString file;     ///< absolute path of the file that holds the game
    QString format;   ///< lower-case file type: nsp, xci, nro, ...
    QString icon;     ///< PNG in the icon cache, empty when the game has none
    QList<ScannedPatch> updates;
    QList<ScannedPatch> dlc;
    bool requires_firmware = false; ///< needs firmware to run properly and none is installed
};

/**
 * The one game scanner: the game list of `JiNX --list-games` and of the touch Library both come
 * from here, so they cannot disagree about titles, icons or which copy of a game wins.
 *
 * Needs the configuration to be loaded first (a QtConfig). Needs no display. The core it builds is
 * never torn down in a front end that lives for the whole run, so keep the object for that long
 * (or leak it) and call Scan() from one thread only.
 */
class GameScanner {
public:
    GameScanner();
    ~GameScanner();

    /// False when the decryption keys were missing at the last check (construction or Scan()).
    bool KeysPresent() const;

    /// Same passes as the Qt game list: loose NCAs and packed updates / DLC first, then programs.
    /// The built-in entries SDMC / UserNAND / SysNAND list installed titles.
    /// The keys are checked again on every call (and reloaded if they were missing), so keys
    /// installed after the first scan are noticed; `keys_present` reports the result and an empty
    /// list comes back without them. `cancel`, if given, is polled between files: when it turns
    /// true the scan stops early and the (partial) result should be dropped.
    QList<ScannedGame> Scan(const QVector<UISettings::GameDir>& game_dirs,
                            bool* keys_present = nullptr,
                            const std::atomic_bool* cancel = nullptr);

    /// After a Scan(): the folder of the keys read in place from elsewhere on the device (empty:
    /// JiNX's own keys or none), and the firmware read in place and its version (empty: the
    /// NAND's or none).
    QString ExternalKeysDir() const;
    QString ExternalFirmwareDir() const;
    QString ExternalFirmwareVersion() const;

    /// Where the icon of a game is cached (the file may not exist).
    static QString IconPath(const QString& title_id);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
