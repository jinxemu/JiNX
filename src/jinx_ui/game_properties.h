// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>

#include <QObject>
#include <QString>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include "common/common_types.h"
#include "singleton.h"

class QtConfig;

namespace JinxUi {

/// The backend of the Game Settings screen (spec 2.5): play time, the game's shader cache, and
/// the game's own settings file (config/custom/<program id>.ini). Every file operation and every
/// rule is here; QML asks the user first and shows what state() says.
class GameProperties : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    JINX_QML_SINGLETON(GameProperties)
    /// Changes after anything here changed a file; QML reads state() again then.
    Q_PROPERTY(int revision READ revision NOTIFY changed)

public:
    explicit GameProperties(QObject* parent);
    ~GameProperties() override;

    int revision() const {
        return rev;
    }

    /// What the screen shows for one game:
    /// {perGame (bool: the game can have settings of its own), ownSettings (int: how many it sets),
    ///  settingsFile (bool: its file exists), builtIn (bool: JiNX has built-in settings for it),
    ///  shaderSize (text), hasShaders (bool), playTime (text, h:mm:ss)}
    Q_INVOKABLE QVariantMap state(const QString& titleId);
    /// True when the game's file sets at least one setting (Start then asks which settings to use).
    Q_INVOKABLE bool hasOwnSettings(const QString& titleId);
    /// Asks for hours, minutes and seconds, then writes the play time. Not while a game runs.
    Q_INVOKABLE void editPlayTime(const QString& titleId);
    /// These three do it at once: ask first.
    Q_INVOKABLE void resetPlayTime(const QString& titleId);
    Q_INVOKABLE void clearShaderCache(const QString& titleId);
    /// Deletes the game's settings file: every setting goes back to global (or built-in).
    Q_INVOKABLE void resetSettings(const QString& titleId);

    /// The program id of a Library title id (16 hex digits); 0 when it is none.
    static u64 ProgramId(const QString& titleId);
    /// The game's settings file, opened without reading or writing it. Null for program id 0.
    static std::unique_ptr<QtConfig> OpenSettingsFile(u64 program_id);
    /// True (and says so) while a game runs: it reads these files at start and writes some of them.
    static bool RefuseWhileRunning();

signals:
    void changed();

private:
    struct Pending;

    void OnEdited(int id, const QVariant& value);
    void AskPlayTimePart();
    void SetPlayTime(u64 program_id, u64 seconds);
    void Changed();

    std::unique_ptr<Pending> pending;
    int rev = 0;
};

} // namespace JinxUi
