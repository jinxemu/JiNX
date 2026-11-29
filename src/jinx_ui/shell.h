// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>

#include <QObject>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include "singleton.h"

namespace JinxUi {

class GamepadNavigator;

/// Window-level behavior of the front end: gamepad keys, D-pad focus movement, the "show the focus
/// ring" rule, Escape / B. QML items only mark themselves focusable (`activeFocusOnTab: true`) and
/// draw FocusRing; this class decides where focus goes.
class Shell : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    JINX_QML_SINGLETON(Shell)
    /// True after the last input was a key or gamepad, false after a touch or mouse press.
    Q_PROPERTY(bool focusVisible READ focusVisible NOTIFY focusVisibleChanged)
    Q_PROPERTY(bool windowed READ windowed CONSTANT)
    Q_PROPERTY(bool demo READ demo CONSTANT)
    Q_PROPERTY(QString gamepadName READ gamepadName NOTIFY gamepadChanged)
    /// What the controller in use prints on each action's button (GamepadNavigator::Labels):
    /// {accept, back, menu, details}, for the button badges.
    Q_PROPERTY(QVariantMap buttonLabels READ buttonLabels NOTIFY gamepadChanged)

public:
    explicit Shell(QObject* parent);
    ~Shell() override;

    void configure(bool windowed, bool demo);
    bool focusVisible() const {
        return focus_visible;
    }
    bool windowed() const {
        return is_windowed;
    }
    bool demo() const {
        return is_demo;
    }
    QString gamepadName() const;
    QVariantMap buttonLabels() const;

    /// Called once by Main.qml with its window.
    Q_INVOKABLE void attachWindow(QQuickWindow* window);
    /// Escape / B: closes a dialog, else lets an item around the focus with `takesBack: true` handle
    /// it (its `back()` function), else goes one screen back.
    Q_INVOKABLE void back();
    Q_INVOKABLE void quit();
    /// Stops reading controllers for menus. Call before handing the controller to a game.
    Q_INVOKABLE void releaseGamepads();
    /// Reads controllers for menus again, after the game that had them has ended.
    Q_INVOKABLE void resumeGamepads();

signals:
    void focusVisibleChanged();
    void gamepadChanged();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    enum class Direction { Left, Right, Up, Down };

    void SetFocusVisible(bool visible);
    void SendKey(int qt_key, bool pressed);
    bool Move(Direction direction);
    bool BackInFocus();
    /// Keeps focus on a valid item after screens or dialogs change.
    void SettleFocus();

    QPointer<QQuickWindow> window;
    QPointer<QQuickItem> focus_before_modal;
    std::unique_ptr<GamepadNavigator> gamepad;
    bool focus_visible = false;
    bool is_windowed = false;
    bool is_demo = false;
    bool was_modal = false;
    /// Where the focused item was last seen (scene coordinates): when it is destroyed, e.g. by a
    /// list reset, focus goes to the item nearest to this spot.
    QPointF last_focus_center;
    bool has_last_focus = false;
};

} // namespace JinxUi
