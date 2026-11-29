// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

#include "singleton.h"

namespace JinxUi {

/// Message, confirm and progress dialogs. This class holds the state (queue, text, progress);
/// DialogHost.qml only draws it. Call from the GUI thread, or through
/// QMetaObject::invokeMethod(..., Qt::QueuedConnection) from a worker thread.
class Dialogs : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    JINX_QML_SINGLETON(Dialogs)
    Q_PROPERTY(bool requestActive READ requestActive NOTIFY requestChanged)
    Q_PROPERTY(bool confirm READ isConfirm NOTIFY requestChanged)
    Q_PROPERTY(QString title READ title NOTIFY requestChanged)
    Q_PROPERTY(QString text READ text NOTIFY requestChanged)
    Q_PROPERTY(QString acceptText READ acceptText NOTIFY requestChanged)
    Q_PROPERTY(QString rejectText READ rejectText NOTIFY requestChanged)
    Q_PROPERTY(bool progressActive READ progressActive NOTIFY progressChanged)
    Q_PROPERTY(QString progressTitle READ progressTitle NOTIFY progressChanged)
    Q_PROPERTY(QString progressText READ progressText NOTIFY progressChanged)
    Q_PROPERTY(double progressValue READ progressValue NOTIFY progressChanged)
    Q_PROPERTY(bool progressCancellable READ progressCancellable NOTIFY progressChanged)
    /// What the top request asks for: 0 message / confirm, 1 a choice from a list, 2 a number,
    /// 3 a line of text, 4 one of a few options (radio buttons) under the text, then OK, 5 any
    /// number of options (check boxes) under the text, then the accept button. The `edit*`
    /// properties below belong to kinds 1 to 5.
    Q_PROPERTY(int editor READ editor NOTIFY requestChanged)
    /// Changes only when a request starts or ends, not on every step of a number
    Q_PROPERTY(QStringList editOptions READ editOptions NOTIFY optionsChanged)
    Q_PROPERTY(int editChoice READ editChoice NOTIFY requestChanged)
    /// Kind 5: the indexes of the checked options.
    Q_PROPERTY(QVariantList editChecked READ editChecked NOTIFY requestChanged)
    Q_PROPERTY(QString editNumberText READ editNumberText NOTIFY requestChanged)
    /// 0..1 position of the number between its minimum and maximum.
    Q_PROPERTY(double editNumberFraction READ editNumberFraction NOTIFY requestChanged)
    Q_PROPERTY(QString editRangeText READ editRangeText NOTIFY requestChanged)
    /// False when the number has no real limits (the bar and the big steps mean nothing then).
    Q_PROPERTY(bool editBounded READ editBounded NOTIFY requestChanged)
    /// True when the text request offers a Default button.
    Q_PROPERTY(bool editHasDefault READ editHasDefault NOTIFY requestChanged)
    Q_PROPERTY(QString editText READ editText NOTIFY requestChanged)
    /// True while any dialog is up; the rest of the screen cannot take focus then.
    Q_PROPERTY(bool modal READ modal NOTIFY modalChanged)

public:
    explicit Dialogs(QObject* parent) : QObject(parent) {}

    bool requestActive() const {
        return !queue.isEmpty();
    }
    bool isConfirm() const {
        return !queue.isEmpty() && queue.first().confirm;
    }
    QString title() const {
        return queue.isEmpty() ? QString{} : queue.first().title;
    }
    QString text() const {
        return queue.isEmpty() ? QString{} : queue.first().text;
    }
    QString acceptText() const {
        return queue.isEmpty() ? QString{} : queue.first().accept;
    }
    QString rejectText() const {
        return queue.isEmpty() ? QString{} : queue.first().reject;
    }
    int editor() const {
        return queue.isEmpty() ? 0 : static_cast<int>(queue.first().editor);
    }
    QStringList editOptions() const {
        return queue.isEmpty() ? QStringList{} : queue.first().options;
    }
    int editChoice() const {
        return queue.isEmpty() ? -1 : queue.first().choice;
    }
    QVariantList editChecked() const;
    QString editNumberText() const;
    double editNumberFraction() const;
    QString editRangeText() const;
    bool editBounded() const {
        return !queue.isEmpty() && queue.first().max - queue.first().min < 1000000000;
    }
    bool editHasDefault() const {
        return !queue.isEmpty() && queue.first().has_fallback_text;
    }
    QString editText() const {
        return queue.isEmpty() ? QString{} : queue.first().edit_text;
    }
    bool progressActive() const {
        return progress_active;
    }
    QString progressTitle() const {
        return progress_title;
    }
    QString progressText() const {
        return progress_text;
    }
    /// 0..1, or a negative number when the length is not known.
    double progressValue() const {
        return progress_value;
    }
    bool progressCancellable() const {
        return progress_cancellable;
    }
    bool modal() const {
        return requestActive() || progress_active;
    }

    /// Both return an id; `answered` carries it back. A message always answers with true.
    Q_INVOKABLE int showMessage(const QString& title, const QString& text,
                                const QString& buttonText = QStringLiteral("OK"));
    Q_INVOKABLE int askConfirm(const QString& title, const QString& text,
                               const QString& acceptText = QStringLiteral("Yes"),
                               const QString& rejectText = QStringLiteral("No"));
    /// Called by the dialog buttons.
    Q_INVOKABLE void answer(bool accepted);

    /// Ask for one of `options`; `edited` carries the chosen index (an int), or nothing when
    /// cancelled. `current` is marked, -1 marks none.
    Q_INVOKABLE int askChoice(const QString& title, const QStringList& options, int current);
    /// Ask for a whole number from `min` to `max`. `unit` follows the number ("%"), `fallback` is
    /// what the Default button sets. `edited` carries the number (a qlonglong).
    Q_INVOKABLE int askNumber(const QString& title, const QString& text, qlonglong value,
                              qlonglong min, qlonglong max, qlonglong step, qlonglong fallback,
                              const QString& unit = {});
    /// Ask for a line of text. `edited` carries the text (a QString).
    /// `fallback` is what the Default button sets; pass a null QString for no Default button.
    Q_INVOKABLE int askText(const QString& title, const QString& text, const QString& value,
                            const QString& fallback = {});
    /// Ask for one of a few `options`, shown as radio buttons under `text`, with OK and Cancel.
    /// `current` starts selected. `edited` carries the selected index (an int) after OK, or
    /// nothing when cancelled.
    Q_INVOKABLE int askOptions(const QString& title, const QString& text,
                               const QStringList& options, int current = 0);
    /// Ask for any number of `options`, shown as check boxes under `text`; none starts checked.
    /// The accept button (`acceptText`) works once one is checked. `edited` carries the checked
    /// indexes (a QVariantList of ints, in order) after accepting, or nothing when cancelled.
    Q_INVOKABLE int askChecks(const QString& title, const QString& text,
                              const QStringList& options, const QString& acceptText);
    /// Dialog buttons for the editors. `pickChoice` answers at once.
    Q_INVOKABLE void pickChoice(int index);
    /// Selects an option of `askOptions`; OK answers.
    Q_INVOKABLE void selectOption(int index);
    /// Checks or unchecks an option of `askChecks`.
    Q_INVOKABLE void toggleOption(int index);
    /// Moves the number by `steps` steps (negative goes down), staying inside its range.
    Q_INVOKABLE void stepNumber(int steps);
    /// Sets the number from where the bar was tapped (0..1).
    Q_INVOKABLE void setNumberFraction(double fraction);
    /// Sets the number from typed text; text that is not a number changes nothing.
    Q_INVOKABLE void setNumberText(const QString& text);
    Q_INVOKABLE void setNumberDefault();
    Q_INVOKABLE void setEditText(const QString& text);
    Q_INVOKABLE void setTextDefault();

    Q_INVOKABLE void beginProgress(const QString& title, const QString& text, bool cancellable);
    Q_INVOKABLE void updateProgress(double value, const QString& text = {});
    Q_INVOKABLE void endProgress();
    Q_INVOKABLE void cancelProgress();

    /// Escape / B: closes the top dialog. Returns false when no dialog was up.
    bool handleBack();

signals:
    void requestChanged();
    void optionsChanged();
    void progressChanged();
    void modalChanged();
    void answered(int id, bool accepted);
    /// An editor request ended: the value as described at askChoice / askNumber / askText, or an
    /// invalid QVariant when it was cancelled (B included).
    void edited(int id, const QVariant& value);
    /// Escape / B closed a message or confirm dialog. Emitted just before `answered(id, false)`,
    /// which still fires so existing callers keep working. A caller that must tell "No" from
    /// "cancel" remembers the id here and checks it in `answered`.
    void dismissed(int id);
    /// A number or text request was accepted with the value the Default button set (and nothing
    /// changed after it). Emitted just before `edited`, for a caller to whom "default" means more
    /// than the value (a game's settings: back to global).
    void defaultChosen(int id);
    void progressCancelled();

private:
    enum class Editor { None, Choice, Number, Text, Options, Checks };
    struct Request {
        int id;
        bool confirm;
        QString title;
        QString text;
        QString accept;
        QString reject;
        Editor editor = Editor::None;
        QStringList options;
        int choice = -1;
        QList<int> checked; ///< Checks: sorted
        qlonglong number = 0;
        qlonglong min = 0;
        qlonglong max = 0;
        qlonglong step = 1;
        qlonglong fallback = 0;
        QString unit;
        QString edit_text;
        QString fallback_text;
        bool has_fallback_text = false;
        bool chose_default = false; ///< the Default button was the last change
    };
    int enqueue(Request request);
    void notifyModal(bool was_modal);

    QList<Request> queue;
    int next_id = 1;
    bool progress_active = false;
    bool progress_cancellable = false;
    double progress_value = -1.0;
    QString progress_title;
    QString progress_text;
};

} // namespace JinxUi
