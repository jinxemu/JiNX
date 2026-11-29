// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cmath>
#include <limits>

#include <QEvent>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimer>

#include "dialogs.h"
#include "gamepad_navigator.h"
#include "in_game_menu.h"
#include "navigation.h"
#include "setup.h"
#include "shell.h"

namespace JinxUi {

namespace {

bool IsCandidate(const QQuickItem* item) {
    return item->activeFocusOnTab() && item->isVisible() && item->isEnabled() &&
           item->width() > 0 && item->height() > 0;
}

void Collect(QQuickItem* root, QList<QQuickItem*>& out) {
    for (QQuickItem* child : root->childItems()) {
        if (!child->isVisible()) {
            continue;
        }
        if (IsCandidate(child)) {
            out.push_back(child);
        } else {
            Collect(child, out);
        }
    }
}

/// The last (topmost) visible item that sets `focusTrap: true`, e.g. an open dialog.
QQuickItem* FindTrap(QQuickItem* root) {
    QQuickItem* found = nullptr;
    for (QQuickItem* child : root->childItems()) {
        if (!child->isVisible()) {
            continue;
        }
        if (child->property("focusTrap").toBool()) {
            found = child;
        }
        if (QQuickItem* inner = FindTrap(child)) {
            found = inner;
        }
    }
    return found;
}

QList<QQuickItem*> Candidates(QQuickWindow* window) {
    QQuickItem* scope = window->contentItem();
    if (QQuickItem* trap = FindTrap(scope)) {
        scope = trap;
    }
    QList<QQuickItem*> out;
    Collect(scope, out);
    return out;
}

/// Items beyond this score are off-axis (another row or column): used only when nothing is aligned.
constexpr double kOffAxisPenalty = 1.0e6;

QRectF Bounds(const QQuickItem* item) {
    return item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
}

QPointF Center(const QQuickItem* item) {
    return item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
}

/// The focusable item that holds the active focus (a field's TextInput belongs to its scope).
QQuickItem* CurrentCandidate(QQuickWindow* window) {
    for (QQuickItem* item = window->activeFocusItem(); item; item = item->parentItem()) {
        if (item->activeFocusOnTab()) {
            return item;
        }
    }
    return nullptr;
}

void FocusItem(QQuickItem* item) {
    item->forceActiveFocus(Qt::TabFocusReason);
}

/// Up / down with nothing more to focus that way: the nearest item around `from` with a QML
/// function `scrollStep(direction)` (a dialog's long text) scrolls by a step (-1 up, 1 down).
/// Returns whether something scrolled.
bool ScrollAround(QQuickItem* from, int direction) {
    for (QQuickItem* item = from; item; item = item->parentItem()) {
        if (item->metaObject()->indexOfMethod("scrollStep(QVariant)") < 0) {
            continue;
        }
        QVariant moved;
        QMetaObject::invokeMethod(item, "scrollStep", Q_RETURN_ARG(QVariant, moved),
                                  Q_ARG(QVariant, QVariant(direction)));
        return moved.toBool();
    }
    return false;
}

/// Up from an item inside a view with a QML function `keepUp()` (the Library's grid and list):
/// the view may take the press itself (it scrolls to its top first) instead of letting the focus
/// leave it. Returns whether it did.
bool KeepUpAround(QQuickItem* from) {
    for (QQuickItem* item = from; item; item = item->parentItem()) {
        if (item->metaObject()->indexOfMethod("keepUp()") < 0) {
            continue;
        }
        QVariant kept;
        QMetaObject::invokeMethod(item, "keepUp", Q_RETURN_ARG(QVariant, kept));
        return kept.toBool();
    }
    return false;
}

} // namespace

Shell::Shell(QObject* parent) : QObject(parent) {
    gamepad = std::make_unique<GamepadNavigator>();
    connect(gamepad.get(), &GamepadNavigator::key, this, &Shell::SendKey);
    connect(gamepad.get(), &GamepadNavigator::gamepadChanged, this, &Shell::gamepadChanged);
    connect(Navigation::instance(), &Navigation::changed, this,
            [this] {
                has_last_focus = false; // a new screen starts at its first item
                QTimer::singleShot(0, this, [this] { SettleFocus(); });
            });
    connect(Dialogs::instance(), &Dialogs::modalChanged, this,
            [this] { QTimer::singleShot(0, this, [this] { SettleFocus(); }); });
}

Shell::~Shell() = default;

void Shell::configure(bool windowed_, bool demo_) {
    is_windowed = windowed_;
    is_demo = demo_;
}

QString Shell::gamepadName() const {
    return gamepad ? gamepad->Name() : QString{};
}

QVariantMap Shell::buttonLabels() const {
    return gamepad ? gamepad->Labels() : QVariantMap{};
}

void Shell::attachWindow(QQuickWindow* w) {
    window = w;
    w->installEventFilter(this);
    connect(w, &QQuickWindow::activeFocusItemChanged, this, [this] {
        if (!window) {
            return;
        }
        if (QQuickItem* item = CurrentCandidate(window)) {
            last_focus_center = Center(item);
            has_last_focus = true;
        } else {
            // The focused item went away (list reset, screen change)
            QTimer::singleShot(0, this, [this] { SettleFocus(); });
        }
    });
    QTimer::singleShot(0, this, [this] { SettleFocus(); });
}

void Shell::back() {
    if (!Dialogs::instance()->handleBack() && !Setup::instance()->handleBack() &&
        !InGameMenu::instance()->handleBack() && !BackInFocus()) {
        Navigation::instance()->pop();
    }
}

bool Shell::BackInFocus() {
    if (!window) {
        return false;
    }
    // The innermost item around the focus that takes B itself (the Library's game card: B goes
    // back to the grid, not one screen back)
    for (QQuickItem* item = window->activeFocusItem(); item; item = item->parentItem()) {
        if (item->property("takesBack").toBool()) {
            QMetaObject::invokeMethod(item, "back");
            return true;
        }
    }
    return false;
}

void Shell::quit() {
    if (Setup::instance()->busy()) {
        return; // a firmware step is running; Steam's stop signal is handled by Setup::terminate
    }
    QGuiApplication::quit();
}

void Shell::releaseGamepads() {
    if (gamepad) {
        gamepad->Stop();
    }
}

void Shell::resumeGamepads() {
    if (gamepad) {
        gamepad->Start();
    }
}

void Shell::SetFocusVisible(bool visible) {
    if (focus_visible != visible) {
        focus_visible = visible;
        emit focusVisibleChanged();
    }
}

void Shell::SendKey(int qt_key, bool pressed) {
    if (!window) {
        return;
    }
    QKeyEvent event(pressed ? QEvent::KeyPress : QEvent::KeyRelease, qt_key, Qt::NoModifier);
    QCoreApplication::sendEvent(window, &event);
}

bool Shell::eventFilter(QObject* watched, QEvent* event) {
    if (watched != window) {
        return false;
    }
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::TouchBegin:
        SetFocusVisible(false);
        return false;
    case QEvent::KeyPress:
    case QEvent::KeyRelease: {
        const auto* key_event = static_cast<QKeyEvent*>(event);
        const bool press = event->type() == QEvent::KeyPress;
        if (press) {
            SetFocusVisible(true);
        }
        if (key_event->key() == Qt::Key_Escape) {
            if (press && !key_event->isAutoRepeat()) {
                back();
            }
            return true;
        }
        Direction direction;
        switch (key_event->key()) {
        case Qt::Key_Left:
            direction = Direction::Left;
            break;
        case Qt::Key_Right:
            direction = Direction::Right;
            break;
        case Qt::Key_Up:
            direction = Direction::Up;
            break;
        case Qt::Key_Down:
            direction = Direction::Down;
            break;
        default:
            return false;
        }
        // Inside a text field, left and right move the cursor
        const bool in_text = window->activeFocusItem() &&
                             window->activeFocusItem()->inherits("QQuickTextInput");
        if (in_text && (direction == Direction::Left || direction == Direction::Right)) {
            return false;
        }
        if (press) {
            Move(direction);
        }
        return true;
    }
    default:
        return false;
    }
}

bool Shell::Move(Direction direction) {
    QList<QQuickItem*> items = Candidates(window);
    if (items.isEmpty()) {
        return false;
    }
    QQuickItem* current = CurrentCandidate(window);
    if (!current || !items.contains(current)) {
        SettleFocus();
        return true;
    }
    if (direction == Direction::Up && KeepUpAround(current)) {
        return true;
    }
    const QRectF from = Bounds(current);
    const QPointF from_center = from.center();
    const bool horizontal = direction == Direction::Left || direction == Direction::Right;
    QQuickItem* best = nullptr;
    double best_score = std::numeric_limits<double>::max();
    for (QQuickItem* item : items) {
        if (item == current) {
            continue;
        }
        const QRectF rect = Bounds(item);
        const QPointF d = rect.center() - from_center;
        double primary, secondary;
        switch (direction) {
        case Direction::Left:
            primary = -d.x();
            secondary = std::abs(d.y());
            break;
        case Direction::Right:
            primary = d.x();
            secondary = std::abs(d.y());
            break;
        case Direction::Up:
            primary = -d.y();
            secondary = std::abs(d.x());
            break;
        default:
            primary = d.y();
            secondary = std::abs(d.x());
            break;
        }
        if (primary < 1.0) {
            continue;
        }
        // Items in the same row (left / right) or column (up / down) always beat items in other
        // rows or columns; otherwise a wide field one row down could win over the next button.
        const double overlap = horizontal ? std::min(from.bottom(), rect.bottom()) -
                                                std::max(from.top(), rect.top())
                                          : std::min(from.right(), rect.right()) -
                                                std::max(from.left(), rect.left());
        const double smaller = horizontal ? std::min(from.height(), rect.height())
                                          : std::min(from.width(), rect.width());
        const bool aligned = overlap > 0.3 * smaller;
        const double score = aligned ? primary + 0.25 * secondary
                                     : kOffAxisPenalty + primary + 2.0 * secondary;
        if (score < best_score) {
            best_score = score;
            best = item;
        }
    }
    if (best) {
        FocusItem(best);
        return true;
    }
    if (direction == Direction::Up || direction == Direction::Down) {
        return ScrollAround(current, direction == Direction::Up ? -1 : 1);
    }
    return false;
}

void Shell::SettleFocus() {
    if (!window) {
        return;
    }
    const bool modal = Dialogs::instance()->modal();
    if (modal && !was_modal) {
        focus_before_modal = CurrentCandidate(window);
    }
    QList<QQuickItem*> items = Candidates(window);
    if (items.isEmpty()) {
        was_modal = modal;
        return;
    }
    QQuickItem* current = CurrentCandidate(window);
    if (!modal && was_modal && focus_before_modal && items.contains(focus_before_modal)) {
        FocusItem(focus_before_modal);
    } else if (!current || !items.contains(current)) {
        if (has_last_focus) {
            // Nearest to where the lost item was (the next row after a removal)
            FocusItem(*std::min_element(items.begin(), items.end(),
                                        [this](const QQuickItem* x, const QQuickItem* y) {
                                            return (Center(x) - last_focus_center).manhattanLength() <
                                                   (Center(y) - last_focus_center).manhattanLength();
                                        }));
        } else {
            // Reading order: top to bottom, then left to right
            std::sort(items.begin(), items.end(), [](const QQuickItem* a, const QQuickItem* b) {
                const QPointF ca = Center(a);
                const QPointF cb = Center(b);
                return std::abs(ca.y() - cb.y()) > 10.0 ? ca.y() < cb.y() : ca.x() < cb.x();
            });
            FocusItem(items.first());
        }
    }
    was_modal = modal;
}

} // namespace JinxUi
