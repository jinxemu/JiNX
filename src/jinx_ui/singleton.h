// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QCoreApplication>
#include <QJSEngine>
#include <QQmlEngine>

// One shared instance per backend class, owned by the application. Put it right after Q_OBJECT.
// The class needs a constructor taking a QObject* parent, and it must NOT be default constructible:
// QML prefers a default constructor over create() and would build a second, separate instance.
#define JINX_QML_SINGLETON(Class)                                                                 \
public:                                                                                            \
    static Class* instance() {                                                                     \
        static Class* self = new Class(QCoreApplication::instance());                              \
        return self;                                                                               \
    }                                                                                              \
    static Class* create(QQmlEngine*, QJSEngine*) {                                                \
        QJSEngine::setObjectOwnership(instance(), QJSEngine::CppOwnership);                        \
        return instance();                                                                         \
    }                                                                                              \
                                                                                                   \
private:
