// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QDebug>

#include "common/jinx_env.h"
#include "navigation.h"
#include "setup.h"

namespace JinxUi {

Navigation::Navigation(QObject* parent) : QAbstractListModel(parent) {
    frame_log = QByteArray(Common::GetJinxEnv("JINX_UI_FRAME_LOG", "EDINX_TOUCH_FRAME_LOG")).toInt();
    since_change.start();
}

int Navigation::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(stack.size());
}

QVariant Navigation::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= stack.size()) {
        return {};
    }
    const Entry& e = stack[index.row()];
    switch (role) {
    case ScreenRole:
        return e.screen;
    case ArgsRole:
        return e.args;
    default:
        return {};
    }
}

QHash<int, QByteArray> Navigation::roleNames() const {
    return {{ScreenRole, "screen"}, {ArgsRole, "args"}};
}

void Navigation::push(const QString& screen, const QVariantMap& args) {
    Begin(QStringLiteral("push ") + screen);
    const int row = static_cast<int>(stack.size());
    beginInsertRows({}, row, row); // the new screen's loader is created and loaded in here
    stack.push_back({screen, args});
    endInsertRows();
    Changed(true);
}

bool Navigation::pop() {
    if (stack.size() <= 1 || Setup::instance()->busy()) { // no leaving while a firmware step runs
        return false;
    }
    Begin(QStringLiteral("pop ") + stack.back().screen);
    const int row = static_cast<int>(stack.size()) - 1;
    beginRemoveRows({}, row, row);
    stack.pop_back();
    endRemoveRows();
    Changed(false);
    return true;
}

void Navigation::popToRoot() {
    if (stack.size() <= 1) {
        return;
    }
    Begin(QStringLiteral("pop to root"));
    beginRemoveRows({}, 1, static_cast<int>(stack.size()) - 1);
    stack.erase(stack.begin() + 1, stack.end());
    endRemoveRows();
    Changed(false);
}

void Navigation::setRoot(const QString& screen, const QVariantMap& args) {
    Begin(QStringLiteral("root ") + screen);
    beginResetModel();
    stack.clear();
    stack.push_back({screen, args});
    endResetModel();
    Changed(false);
}

QString Navigation::screenAt(int index) const {
    return index >= 0 && index < stack.size() ? stack[index].screen : QString{};
}

QVariantMap Navigation::argsAt(int index) const {
    return index >= 0 && index < stack.size() ? stack[index].args : QVariantMap{};
}

void Navigation::logFrame(const QString& what) const {
    if (frame_log > 0) {
        qInfo().noquote() << QStringLiteral("frame log: +%1 ms %2")
                                 .arg(since_change.nsecsElapsed() / 1.0e6, 0, 'f', 1)
                                 .arg(what);
    }
}

void Navigation::Begin(const QString& what) {
    since_change.restart();
    logFrame(what);
}

void Navigation::Changed(bool push) {
    ++rev;
    last_push = push;
    logFrame(QStringLiteral("stack changed, depth %1").arg(stack.size()));
    emit changed();
}

} // namespace JinxUi
