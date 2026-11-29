// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dialogs.h"

#include <algorithm>
#include <cmath>

namespace JinxUi {

int Dialogs::enqueue(Request request) {
    const bool was_modal = modal();
    request.id = next_id++;
    const int id = request.id;
    queue.push_back(std::move(request));
    emit requestChanged();
    emit optionsChanged();
    notifyModal(was_modal);
    return id;
}

void Dialogs::notifyModal(bool was_modal) {
    if (was_modal != modal()) {
        emit modalChanged();
    }
}

int Dialogs::showMessage(const QString& title, const QString& text, const QString& buttonText) {
    return enqueue({0, false, title, text, buttonText, {}});
}

int Dialogs::askConfirm(const QString& title, const QString& text, const QString& acceptText,
                        const QString& rejectText) {
    return enqueue({0, true, title, text, acceptText, rejectText});
}

void Dialogs::answer(bool accepted) {
    if (queue.isEmpty()) {
        return;
    }
    const bool was_modal = modal();
    const Request done = queue.takeFirst();
    emit requestChanged();
    emit optionsChanged();
    if (done.editor == Editor::None) {
        emit answered(done.id, done.confirm ? accepted : true);
    } else {
        QVariant value;
        if (accepted) {
            switch (done.editor) {
            case Editor::Choice:
            case Editor::Options:
                value = done.choice;
                break;
            case Editor::Number:
                value = done.number;
                break;
            case Editor::Checks: {
                QVariantList list;
                for (const int i : done.checked) {
                    list.push_back(i);
                }
                value = list;
                break;
            }
            default:
                value = done.edit_text;
                break;
            }
        }
        // The Default button was the last change: tell the caller before the value arrives
        const bool at_default = done.editor == Editor::Number ? done.number == done.fallback
                                                              : done.edit_text == done.fallback_text;
        if (accepted && done.chose_default && at_default) {
            emit defaultChosen(done.id);
        }
        emit edited(done.id, value);
        emit answered(done.id, accepted);
    }
    notifyModal(was_modal);
}

int Dialogs::askChoice(const QString& title, const QStringList& options, int current) {
    Request request{0, true, title, {}, {}, tr("Cancel")};
    request.editor = Editor::Choice;
    request.options = options;
    request.choice = current;
    return enqueue(std::move(request));
}

int Dialogs::askNumber(const QString& title, const QString& text, qlonglong value, qlonglong min,
                       qlonglong max, qlonglong step, qlonglong fallback, const QString& unit) {
    Request request{0, true, title, text, tr("OK"), tr("Cancel")};
    request.editor = Editor::Number;
    request.min = min;
    request.max = std::max(min, max);
    request.step = std::max<qlonglong>(1, step);
    request.number = std::clamp(value, request.min, request.max);
    request.fallback = std::clamp(fallback, request.min, request.max);
    request.unit = unit;
    return enqueue(std::move(request));
}

int Dialogs::askText(const QString& title, const QString& text, const QString& value,
                     const QString& fallback) {
    Request request{0, true, title, text, tr("OK"), tr("Cancel")};
    request.editor = Editor::Text;
    request.edit_text = value;
    request.has_fallback_text = !fallback.isNull();
    request.fallback_text = fallback;
    return enqueue(std::move(request));
}

int Dialogs::askOptions(const QString& title, const QString& text, const QStringList& options,
                        int current) {
    Request request{0, true, title, text, tr("OK"), tr("Cancel")};
    request.editor = Editor::Options;
    request.options = options;
    request.choice = options.isEmpty() ? -1 : std::clamp(current, 0, static_cast<int>(options.size()) - 1);
    return enqueue(std::move(request));
}

int Dialogs::askChecks(const QString& title, const QString& text, const QStringList& options,
                       const QString& acceptText) {
    Request request{0, true, title, text, acceptText, tr("Cancel")};
    request.editor = Editor::Checks;
    request.options = options;
    return enqueue(std::move(request));
}

QVariantList Dialogs::editChecked() const {
    QVariantList out;
    if (!queue.isEmpty()) {
        for (const int i : queue.first().checked) {
            out.push_back(i);
        }
    }
    return out;
}

void Dialogs::toggleOption(int index) {
    if (queue.isEmpty() || queue.first().editor != Editor::Checks || index < 0 ||
        index >= queue.first().options.size()) {
        return;
    }
    QList<int>& checked = queue.first().checked;
    if (checked.contains(index)) {
        checked.removeAll(index);
    } else {
        checked.push_back(index);
        std::sort(checked.begin(), checked.end());
    }
    emit requestChanged();
}

QString Dialogs::editNumberText() const {
    if (queue.isEmpty()) {
        return {};
    }
    const Request& r = queue.first();
    return r.unit.isEmpty() ? QString::number(r.number)
                            : QStringLiteral("%1 %2").arg(r.number).arg(r.unit);
}

double Dialogs::editNumberFraction() const {
    if (queue.isEmpty() || queue.first().max <= queue.first().min) {
        return 0.0;
    }
    const Request& r = queue.first();
    return static_cast<double>(r.number - r.min) / static_cast<double>(r.max - r.min);
}

QString Dialogs::editRangeText() const {
    if (queue.isEmpty()) {
        return {};
    }
    const Request& r = queue.first();
    return tr("From %1 to %2").arg(r.min).arg(r.max);
}

void Dialogs::pickChoice(int index) {
    if (queue.isEmpty() || queue.first().editor != Editor::Choice) {
        return;
    }
    queue.first().choice = index;
    answer(true);
}

void Dialogs::selectOption(int index) {
    if (queue.isEmpty() || queue.first().editor != Editor::Options || index < 0 ||
        index >= queue.first().options.size() || queue.first().choice == index) {
        return;
    }
    queue.first().choice = index;
    emit requestChanged();
}

void Dialogs::stepNumber(int steps) {
    if (queue.isEmpty() || queue.first().editor != Editor::Number) {
        return;
    }
    Request& r = queue.first();
    r.number = std::clamp(r.number + steps * r.step, r.min, r.max);
    r.chose_default = false;
    emit requestChanged();
}

void Dialogs::setNumberFraction(double fraction) {
    if (queue.isEmpty() || queue.first().editor != Editor::Number) {
        return;
    }
    Request& r = queue.first();
    const double span = static_cast<double>(r.max - r.min);
    // Land on a multiple of the step, counted from the minimum
    const qlonglong steps = std::llround(std::clamp(fraction, 0.0, 1.0) * span / r.step);
    r.number = std::clamp(r.min + steps * r.step, r.min, r.max);
    r.chose_default = false;
    emit requestChanged();
}

void Dialogs::setNumberText(const QString& text) {
    if (queue.isEmpty() || queue.first().editor != Editor::Number) {
        return;
    }
    bool ok = false;
    const qlonglong value = text.trimmed().toLongLong(&ok);
    if (ok) {
        Request& r = queue.first();
        r.number = std::clamp(value, r.min, r.max);
        r.chose_default = false;
        emit requestChanged();
    }
}

void Dialogs::setNumberDefault() {
    if (!queue.isEmpty() && queue.first().editor == Editor::Number) {
        queue.first().number = queue.first().fallback;
        queue.first().chose_default = true;
        emit requestChanged();
    }
}

void Dialogs::setTextDefault() {
    if (!queue.isEmpty() && queue.first().editor == Editor::Text) {
        queue.first().edit_text = queue.first().fallback_text;
        queue.first().chose_default = true;
        emit requestChanged(); // the field shows the new text
    }
}

void Dialogs::setEditText(const QString& text) {
    if (!queue.isEmpty() && queue.first().editor == Editor::Text) {
        // The field echoes the default text back after the Default button; only typing counts
        if (text != queue.first().edit_text) {
            queue.first().chose_default = false;
        }
        queue.first().edit_text = text;
        // No requestChanged: the field already shows it, and rebinding would reset the cursor
    }
}

void Dialogs::beginProgress(const QString& title, const QString& text, bool cancellable) {
    const bool was_modal = modal();
    progress_active = true;
    progress_cancellable = cancellable;
    progress_value = -1.0;
    progress_title = title;
    progress_text = text;
    emit progressChanged();
    notifyModal(was_modal);
}

void Dialogs::updateProgress(double value, const QString& text) {
    if (!progress_active) {
        return;
    }
    progress_value = value;
    if (!text.isEmpty()) {
        progress_text = text;
    }
    emit progressChanged();
}

void Dialogs::endProgress() {
    if (!progress_active) {
        return;
    }
    const bool was_modal = modal();
    progress_active = false;
    emit progressChanged();
    notifyModal(was_modal);
}

void Dialogs::cancelProgress() {
    if (progress_active && progress_cancellable) {
        emit progressCancelled();
    }
}

bool Dialogs::handleBack() {
    if (progress_active) {
        cancelProgress();
        return true;
    }
    if (!queue.isEmpty()) {
        emit dismissed(queue.first().id);
        answer(false);
        return true;
    }
    return false;
}

} // namespace JinxUi
