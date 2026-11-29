// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>
#include <string>
#include <vector>

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariant>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include "singleton.h"

namespace JinxUi {

class InputSession;

/// The backend of the Controllers screen (spec 2.13): per player the connection, the controller
/// type, Auto-map, input profiles, Reset and the bindings; per game an input profile per player or
/// the global input. Everything is read from and written to the emulator's own files
/// (qt-config.ini, config/input/<profile>.ini, config/custom/<program id>.ini) at once, one player
/// at a time. Nothing is written until the user changes something, so a user who never opens the
/// screen keeps JiNX's first-run default (the first controller as Handheld, mapped when the first
/// game starts). SDL runs here only while "Press a button" or Auto-map runs (InputSession).
class Controllers : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    JINX_QML_SINGLETON(Controllers)
    /// Changes after anything was read or written; QML asks for rows() again then.
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    /// The player shown on the global screen, 0 to 7.
    Q_PROPERTY(int player READ player NOTIFY changed)
    /// "Press a button..." (or Auto-map looking for controllers) is up.
    Q_PROPERTY(bool capturing READ capturing NOTIFY captureChanged)
    Q_PROPERTY(QString captureTitle READ captureTitle NOTIFY captureChanged)
    Q_PROPERTY(QString captureText READ captureText NOTIFY captureChanged)
    /// Seconds left before the dialog gives up; negative while it is still getting ready.
    Q_PROPERTY(int captureSeconds READ captureSeconds NOTIFY captureChanged)
    /// The dialog maps a binding (it offers Clear); false while Auto-map looks for controllers.
    Q_PROPERTY(bool captureCanClear READ captureCanClear NOTIFY captureChanged)

public:
    explicit Controllers(QObject* parent);
    ~Controllers() override;

    int revision() const {
        return rev;
    }
    int player() const {
        return current_player;
    }
    bool capturing() const {
        return capture_active;
    }
    QString captureTitle() const {
        return capture_title;
    }
    QString captureText() const {
        return capture_text;
    }
    int captureSeconds() const {
        return capture_seconds;
    }
    bool captureCanClear() const {
        return capture_can_clear;
    }

    /// Reads the files again (another process may have changed them).
    Q_INVOKABLE void refresh();
    /// The rows of the screen: global (empty titleId) for the shown player, or the game's profile
    /// choice per player. Each row: {kind ("header", "link", "switch"), action, label, hint, value,
    /// checked}. activate() takes the row's action.
    Q_INVOKABLE QVariantList rows(const QString& titleId) const;
    Q_INVOKABLE void activate(const QString& titleId, const QString& action);
    /// Buttons of the "Press a button..." dialog. B on a controller is a binding there.
    Q_INVOKABLE void cancelCapture();
    Q_INVOKABLE void clearCapture();

signals:
    void changed();
    void captureChanged();

private:
    struct Pending;
    enum class Capture { None, Button, Stick, Motion, AutoMap };

    void OnEdited(int id, const QVariant& value);
    void OnAnswered(int id, bool accepted);
    void Changed();
    /// Reads every player of qt-config.ini into Settings::values.players.
    void Reload();
    /// Writes the shown player (and the Handheld slot for Player 1). False after telling the user.
    bool SavePlayer(int player);

    void SetConnected(int player, bool connected);
    void SetType(int player, int type);
    void LoadProfile(int player, const QString& name);
    void SaveProfile(int player, const QString& name, bool create);
    void DeleteProfile(const QString& name);
    void ResetPlayer(int player);
    void SetGameProfile(const QString& titleId, int player, const QString& name);
    /// Gives every game that uses this profile the profile's bindings as they are now.
    void RefreshGamesUsing(const QString& name);
    void AskNewProfileName(int player, const QString& suggestion);

    void BeginCapture(Capture kind, int index);
    void CaptureTick();
    /// Ends the dialog; applies `param` (a serialized ParamPackage) unless it is empty and
    /// `clear` is false.
    void EndCapture(const std::string& param, bool clear);
    void FinishAutoMap();
    void ApplyAutoMap(int device);
    void SetCaptureText(const QString& title, const QString& text, int seconds);

    std::unique_ptr<Pending> pending;
    std::unique_ptr<InputSession> session;
    QTimer capture_timer;
    QElapsedTimer capture_clock;
    Capture capture_kind = Capture::None;
    int capture_index = 0;
    bool capture_listening = false; ///< mapping started (every button was let go)
    bool capture_active = false;
    bool capture_can_clear = false;
    QString capture_title;
    QString capture_text;
    int capture_seconds = -1;
    /// Auto-map: the controllers found and their bindings, kept after the session is closed
    struct AutoMapDevice;
    std::vector<AutoMapDevice> found;

    int current_player = 0;
    bool input_set_up = true; ///< qt-config.ini has Player 1 input of its own (not first-run)
    int rev = 0;
};

/// Developer check of the screen's tables (every button, stick and motion of
/// common/settings_input.h is listed once). Needs no display.
QStringList CheckControllerLayout();
/// Writes the global and a game's controller keys and reads them back. Only against a scratch
/// HOME (JINX_CHECK_SCRATCH_DIR), like CheckSettingsRoundTrip.
QStringList CheckControllerRoundTrip();

} // namespace JinxUi
