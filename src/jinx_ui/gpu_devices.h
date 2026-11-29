// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include "singleton.h"

namespace JinxUi {

/// The backend of the GPU screen (spec 2.11 part A): the Vulkan devices this system has, and which
/// one renders (`vulkan_device`, an index into the driver's device list), globally or for one game.
///
/// The list is read once per run on a worker thread, from a bare Vulkan instance (no window, no
/// emulator). It is the same list, in the same order, the game process gets: both run with the
/// same environment, and the game's Freedreno variables are not set in this process.
class GpuDevices : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    JINX_QML_SINGLETON(GpuDevices)
    /// True while the list is being read.
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    /// [{index, name, driver, version, turnip}], in the driver's order.
    Q_PROPERTY(QVariantList devices READ devices NOTIFY changed)
    /// Why the list is empty, or empty text.
    Q_PROPERTY(QString error READ error NOTIFY changed)
    /// Changes after a choice was saved; QML reads state() again then.
    Q_PROPERTY(int revision READ revision NOTIFY changed)

public:
    explicit GpuDevices(QObject* parent);
    ~GpuDevices() override;

    bool loading() const {
        return is_loading;
    }
    QVariantList devices() const {
        return list;
    }
    QString error() const {
        return problem;
    }
    int revision() const {
        return rev;
    }

    /// Reads the list if it has not been read yet in this run.
    Q_INVOKABLE void load();

    /// What the screen shows, globally (empty titleId) or for one game:
    /// {perGame, own (the game sets its own device), selected (the index in use), globalIndex,
    ///  name (of the device in use, or text saying it is not there), missing (the index is past
    ///  the list), turnip (the device in use is Turnip), source (per game: where it comes from)}
    Q_INVOKABLE QVariantMap state(const QString& titleId);
    /// Makes `index` the device: the global one, or the game's own. Applies at the next game start.
    Q_INVOKABLE void select(const QString& titleId, int index);
    /// Per game: drops the game's own device, so it uses the global one again.
    Q_INVOKABLE void useGlobal(const QString& titleId);

    /// The device list as text, one line each, for `JiNX-ui --list-gpus`. Runs on this thread.
    static QStringList DescribeDevices(QString* error);

signals:
    void changed();

private:
    void Changed();

    bool is_loading = false;
    bool loaded = false;
    QVariantList list;
    QString problem;
    int rev = 0;
};

} // namespace JinxUi
