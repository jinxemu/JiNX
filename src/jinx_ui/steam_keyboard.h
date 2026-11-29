// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

#include "singleton.h"

namespace JinxUi {

/// Opens Steam's on-screen keyboard for JiNX text fields. JiNX never draws a keyboard of its own.
/// Steam types into the focused field by sending ordinary key events.
class SteamKeyboard : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(Keyboard)
    QML_SINGLETON
    JINX_QML_SINGLETON(SteamKeyboard)

public:
    explicit SteamKeyboard(QObject* parent) : QObject(parent) {}

    /// Asks the running Steam client to show its keyboard next to `field` (the same request SDL
    /// sends on a Steam Deck). Unverified on a device: see docs/ports/1b-qml-shell.md.
    /// Returns whether the request could be sent.
    Q_INVOKABLE bool open(QQuickItem* field);
    /// Hides the keyboard again (when the field loses focus). Does nothing if it was not opened.
    Q_INVOKABLE void close();

private:
    bool is_open = false;
};

} // namespace JinxUi
