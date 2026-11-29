// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <SDL3/SDL.h>

#include <algorithm>
#include <iterator>
#include <set>

#include <QDebug>
#include <QStringList>
#include <Qt>

#include "common/steam_input.h"
#include "gamepad_navigator.h"

namespace JinxUi {

namespace {
constexpr int kFirstRepeatMs = 400;
constexpr int kRepeatMs = 110;
constexpr int kIdlePollMs = 33; // 8 ms only while a key is held, for smooth repeat
constexpr int kStickOn = 16000;
constexpr int kStickOff = 10000;
constexpr int kLeft = 0, kRight = 1, kUp = 2, kDown = 3;
constexpr int kStickKeys[4] = {Qt::Key_Left, Qt::Key_Right, Qt::Key_Up, Qt::Key_Down};

/// The face buttons and the front end action each one is (one table for the keys and the badges)
struct FaceButton {
    const char* action;
    SDL_GamepadButton button;
    int qt_key;
    const char* fallback; ///< the label when SDL does not know the pad: Xbox letters
};
constexpr FaceButton kFaceButtons[] = {
    {"accept", SDL_GAMEPAD_BUTTON_SOUTH, Qt::Key_Select, "A"},
    {"back", SDL_GAMEPAD_BUTTON_EAST, Qt::Key_Escape, "B"},
    {"menu", SDL_GAMEPAD_BUTTON_WEST, Qt::Key_Menu, "X"},
    {"details", SDL_GAMEPAD_BUTTON_NORTH, Qt::Key_Search, "Y"},
};

QString LabelName(SDL_GamepadButtonLabel label, const FaceButton& face) {
    switch (label) {
    case SDL_GAMEPAD_BUTTON_LABEL_A:
        return QStringLiteral("A");
    case SDL_GAMEPAD_BUTTON_LABEL_B:
        return QStringLiteral("B");
    case SDL_GAMEPAD_BUTTON_LABEL_X:
        return QStringLiteral("X");
    case SDL_GAMEPAD_BUTTON_LABEL_Y:
        return QStringLiteral("Y");
    case SDL_GAMEPAD_BUTTON_LABEL_CROSS:
        return QStringLiteral("cross");
    case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE:
        return QStringLiteral("circle");
    case SDL_GAMEPAD_BUTTON_LABEL_SQUARE:
        return QStringLiteral("square");
    case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE:
        return QStringLiteral("triangle");
    default:
        return QString::fromLatin1(face.fallback);
    }
}

QVariantMap LabelsForType(SDL_GamepadType type) {
    QVariantMap out;
    for (const FaceButton& face : kFaceButtons) {
        out.insert(QString::fromLatin1(face.action),
                   LabelName(SDL_GetGamepadButtonLabelForType(type, face.button), face));
    }
    return out;
}

int SwapFaceButton(int button) {
    switch (button) {
    case SDL_GAMEPAD_BUTTON_SOUTH:
        return SDL_GAMEPAD_BUTTON_EAST;
    case SDL_GAMEPAD_BUTTON_EAST:
        return SDL_GAMEPAD_BUTTON_SOUTH;
    case SDL_GAMEPAD_BUTTON_WEST:
        return SDL_GAMEPAD_BUTTON_NORTH;
    case SDL_GAMEPAD_BUTTON_NORTH:
        return SDL_GAMEPAD_BUTTON_WEST;
    default:
        return button;
    }
}

bool Repeats(int key) {
    return key == Qt::Key_Left || key == Qt::Key_Right || key == Qt::Key_Up ||
           key == Qt::Key_Down || key == Qt::Key_PageUp || key == Qt::Key_PageDown;
}
} // namespace

GamepadNavigator::GamepadNavigator(QObject* parent) : QObject(parent) {
    timer.setInterval(kIdlePollMs);
    connect(&timer, &QTimer::timeout, this, &GamepadNavigator::Poll);
    Start();
}

void GamepadNavigator::Start() {
    if (initialized) {
        return;
    }
    SDL_SetHint(SDL_HINT_APP_NAME, "JiNX");
    // SDL would turn SIGTERM / SIGINT into an event nobody reads here; leave them to Qt / default
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    // Under gamescope the window may not count as focused for SDL
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        qWarning() << "SDL gamepad init failed:" << SDL_GetError();
        return;
    }
    initialized = true;
    reversed_face_buttons = Common::Steam::NintendoButtonLayout().value_or(false);
    int count = 0;
    if (SDL_JoystickID* ids = SDL_GetGamepads(&count)) {
        for (int i = 0; i < count; ++i) {
            Open(ids[i]);
        }
        SDL_free(ids);
    }
    clock.start();
    timer.start();
    emit gamepadChanged();
}

GamepadNavigator::~GamepadNavigator() {
    Stop();
}

void GamepadNavigator::Stop() {
    timer.stop();
    held.clear();
    for (auto& [id, pad] : pads) {
        SDL_CloseGamepad(pad);
    }
    pads.clear();
    if (initialized) {
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        initialized = false;
    }
    emit gamepadChanged();
}

QString GamepadNavigator::Name() const {
    if (pads.empty()) {
        return {};
    }
    const char* name = SDL_GetGamepadName(pads.begin()->second);
    return name ? QString::fromUtf8(name) : QStringLiteral("Gamepad");
}

QVariantMap GamepadNavigator::Labels() const {
    if (pads.empty()) {
        return LabelsForType(SDL_GAMEPAD_TYPE_UNKNOWN);
    }
    const auto it = pads.find(last_pad);
    SDL_Gamepad* pad = it != pads.end() ? it->second : pads.begin()->second;
    QVariantMap out;
    for (const FaceButton& face : kFaceButtons) {
        out.insert(QString::fromLatin1(face.action),
                   LabelName(SDL_GetGamepadButtonLabel(pad, face.button), face));
    }
    return out;
}

QStringList GamepadNavigator::CheckLabels() {
    QStringList problems;
    std::set<int> buttons, keys;
    for (const FaceButton& face : kFaceButtons) {
        if (!buttons.insert(face.button).second || !keys.insert(face.qt_key).second) {
            problems << QStringLiteral("gamepad: action %1 shares its button or key")
                            .arg(QLatin1String(face.action));
        }
    }
    // What each kind of pad prints on the button of an action
    const struct {
        SDL_GamepadType type;
        const char* what;
        const char* accept;
        const char* details;
    } expected[] = {
        {SDL_GAMEPAD_TYPE_UNKNOWN, "no pad", "A", "Y"},
        {SDL_GAMEPAD_TYPE_XBOX360, "Xbox 360", "A", "Y"},
        {SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO, "Switch Pro", "B", "X"},
        {SDL_GAMEPAD_TYPE_PS5, "PS5", "cross", "triangle"},
    };
    for (const auto& e : expected) {
        const QVariantMap labels = LabelsForType(e.type);
        if (labels.value(QStringLiteral("accept")).toString() != QLatin1String(e.accept) ||
            labels.value(QStringLiteral("details")).toString() != QLatin1String(e.details)) {
            problems << QStringLiteral("gamepad: %1 labels are %2 / %3, expected %4 / %5")
                            .arg(QLatin1String(e.what),
                                 labels.value(QStringLiteral("accept")).toString(),
                                 labels.value(QStringLiteral("details")).toString(),
                                 QLatin1String(e.accept), QLatin1String(e.details));
        }
    }
    return problems;
}

void GamepadNavigator::Open(unsigned int id) {
    if (pads.count(id)) {
        return;
    }
    if (SDL_Gamepad* pad = SDL_OpenGamepad(id)) {
        pads[id] = pad;
        emit gamepadChanged();
    }
}

void GamepadNavigator::Close(unsigned int id) {
    const auto it = pads.find(id);
    if (it == pads.end()) {
        return;
    }
    SDL_CloseGamepad(it->second);
    pads.erase(it);
    // A pad that vanishes mid-press never sends the release
    for (const auto& [qt_key, due] : held) {
        emit key(qt_key, false);
    }
    held.clear();
    std::fill(std::begin(stick_dir), std::end(stick_dir), false);
    UpdatePollRate();
    emit gamepadChanged();
}

void GamepadNavigator::Poll() {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_EVENT_GAMEPAD_ADDED:
            Open(e.gdevice.which);
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            Close(e.gdevice.which);
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
            Used(e.gbutton.which);
            Button(e.gbutton.button, e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            Stick(e.gaxis.axis, e.gaxis.value);
            break;
        default:
            break;
        }
    }
    const qint64 now = clock.elapsed();
    for (auto& [qt_key, due] : held) {
        if (now >= due) {
            due = now + kRepeatMs;
            emit key(qt_key, true);
        }
    }
    UpdatePollRate();
}

void GamepadNavigator::Used(unsigned int id) {
    if (id != last_pad) {
        last_pad = id;
        emit gamepadChanged(); // the badges may change (another kind of pad)
    }
}

void GamepadNavigator::UpdatePollRate() {
    const int interval = held.empty() ? kIdlePollMs : 8;
    if (timer.interval() != interval) {
        timer.setInterval(interval);
    }
}

void GamepadNavigator::Press(int qt_key) {
    emit key(qt_key, true);
    if (Repeats(qt_key)) {
        held[qt_key] = clock.elapsed() + kFirstRepeatMs;
        UpdatePollRate();
    }
}

void GamepadNavigator::Release(int qt_key) {
    held.erase(qt_key);
    emit key(qt_key, false);
    UpdatePollRate();
}

void GamepadNavigator::Button(int sdl_button, bool down) {
    int qt_key = 0;
    switch (sdl_button) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP:
        qt_key = Qt::Key_Up;
        break;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
        qt_key = Qt::Key_Down;
        break;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
        qt_key = Qt::Key_Left;
        break;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
        qt_key = Qt::Key_Right;
        break;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
        qt_key = Qt::Key_PageUp;
        break;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
        qt_key = Qt::Key_PageDown;
        break;
    default:
        // Read on every press: the layout can change in Steam while this app stays open
        if (down) {
            reversed_face_buttons = Common::Steam::NintendoButtonLayout().value_or(false);
        }
        const int logical = reversed_face_buttons ? SwapFaceButton(sdl_button) : sdl_button;
        for (const FaceButton& face : kFaceButtons) {
            if (face.button == logical) {
                qt_key = face.qt_key;
            }
        }
        if (qt_key == 0) {
            return;
        }
        break;
    }
    down ? Press(qt_key) : Release(qt_key);
}

void GamepadNavigator::Stick(int axis, int value) {
    int neg, pos;
    if (axis == SDL_GAMEPAD_AXIS_LEFTX) {
        neg = kLeft;
        pos = kRight;
    } else if (axis == SDL_GAMEPAD_AXIS_LEFTY) {
        neg = kUp;
        pos = kDown;
    } else {
        return;
    }
    const auto update = [this](int dir, bool want) {
        // Hysteresis: on at kStickOn, off below kStickOff
        if (want == stick_dir[dir]) {
            return;
        }
        stick_dir[dir] = want;
        want ? Press(kStickKeys[dir]) : Release(kStickKeys[dir]);
    };
    update(neg, stick_dir[neg] ? value < -kStickOff : value < -kStickOn);
    update(pos, stick_dir[pos] ? value > kStickOff : value > kStickOn);
}

} // namespace JinxUi
