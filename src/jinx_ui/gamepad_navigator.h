// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <map>

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>

struct SDL_Gamepad;

namespace JinxUi {

/// Reads SDL gamepads (what Steam Input presents) and turns them into Qt key presses for the
/// front end. This is menu navigation only; games read their controllers through Eden's own
/// input_common once launched, so call Stop() before a game starts.
///   D-pad / left stick -> arrow keys (repeating)   A -> Key_Select   B -> Escape
///   X -> Key_Menu   Y -> Key_Search   L1 / R1 -> PageUp / PageDown
/// The face buttons are by position (A is the bottom one); Labels() says what the controller in
/// use prints on them, so the button badges of the front end match the pad in the hand.
class GamepadNavigator : public QObject {
    Q_OBJECT

public:
    explicit GamepadNavigator(QObject* parent = nullptr);
    ~GamepadNavigator() override;

    /// Opens SDL and the controllers again after Stop(). Does nothing while running.
    void Start();
    void Stop();
    QString Name() const;
    /// What the controller last used prints on the button of each front end action:
    /// {accept, back, menu, details} -> "A", "B", "X", "Y", or "cross", "circle", "square",
    /// "triangle" (drawn as shapes). Xbox letters when no controller is open.
    QVariantMap Labels() const;
    /// Self-check of the action table and the label names (no controller needed).
    static QStringList CheckLabels();

signals:
    void key(int qt_key, bool pressed);
    void gamepadChanged();

private:
    void Poll();
    void UpdatePollRate();
    void Open(unsigned int id);
    void Close(unsigned int id);
    void Used(unsigned int id);
    void Button(int sdl_button, bool down);
    void Stick(int axis, int value);
    void Press(int qt_key);
    void Release(int qt_key);

    std::map<unsigned int, SDL_Gamepad*> pads;
    unsigned int last_pad = 0; ///< the pad that sent the last button or stick event
    bool reversed_face_buttons = false; ///< Steam's Nintendo button layout is on
    std::map<int, qint64> held; ///< repeating keys -> time of the next repeat
    bool stick_dir[4] = {};     ///< left, right, up, down
    bool initialized = false;
    QTimer timer;
    QElapsedTimer clock;
};

} // namespace JinxUi
