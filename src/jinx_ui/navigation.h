// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QAbstractListModel>
#include <QElapsedTimer>
#include <QList>
#include <QString>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include "singleton.h"

namespace JinxUi {

/// Screen stack. Screens are named after their QML file ("ScreenHome" is ScreenHome.qml); QML only
/// shows what this class says is on the stack. It is a list model with one row per screen, so a
/// push or pop adds or removes one row and the screens below keep their QML items (an int model
/// would make the Repeater in Main.qml build every screen again on each change).
class Navigation : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    JINX_QML_SINGLETON(Navigation)
    Q_PROPERTY(int depth READ depth NOTIFY changed)
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(bool canPop READ canPop NOTIFY changed)
    /// True when the last change was a push (Main.qml keeps the screen below visible for a moment)
    Q_PROPERTY(bool lastPush READ lastPush NOTIFY changed)
    /// JINX_UI_FRAME_LOG=1: Main.qml logs each screen change, when its screen is loaded and
    /// the frames after it, to the touch log (measuring screen change gaps). =2 also load-checks
    /// every screen file, pushes and pops Game Settings and Manage Data over the Library a few
    /// times and then quits (a run with no device).
    Q_PROPERTY(bool frameLog READ frameLog CONSTANT)
    Q_PROPERTY(bool frameLogCycle READ frameLogCycle CONSTANT)

public:
    enum Role { ScreenRole = Qt::UserRole + 1, ArgsRole };

    explicit Navigation(QObject* parent);

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int depth() const {
        return static_cast<int>(stack.size());
    }
    int revision() const {
        return rev;
    }
    bool canPop() const {
        return stack.size() > 1;
    }
    bool lastPush() const {
        return last_push;
    }
    bool frameLog() const {
        return frame_log > 0;
    }
    bool frameLogCycle() const {
        return frame_log > 1;
    }

    Q_INVOKABLE void push(const QString& screen, const QVariantMap& args = {});
    /// Returns false when only the root screen is left.
    Q_INVOKABLE bool pop();
    Q_INVOKABLE void popToRoot();
    Q_INVOKABLE void setRoot(const QString& screen, const QVariantMap& args = {});
    Q_INVOKABLE QString screenAt(int index) const;
    Q_INVOKABLE QVariantMap argsAt(int index) const;
    /// One frame log line, with the time since the last stack change. Does nothing without the log.
    Q_INVOKABLE void logFrame(const QString& what) const;

signals:
    void changed();

private:
    struct Entry {
        QString screen;
        QVariantMap args;
    };
    /// Before a change: starts the frame log's clock
    void Begin(const QString& what);
    void Changed(bool push);

    QList<Entry> stack;
    int rev = 0;
    bool last_push = false;
    int frame_log = 0;
    QElapsedTimer since_change;
};

} // namespace JinxUi
