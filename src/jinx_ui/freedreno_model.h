// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <QAbstractListModel>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include "common/common_types.h"
#include "frontend_common/freedreno_config.h"

namespace JinxUi {

/// The rows of the Freedreno / Turnip screen (spec 2.12): every variable in the file, whatever its
/// name (Eden's Android screen shows only eight known names, so any other one vanished from its
/// list; fix 7). The files and the rules are FrontendCommon::Freedreno; the game process applies
/// them when it starts.
///
/// Every change is written at once. Per game (`titleId` set) without a file of its own, the rows
/// are the global ones; the first change makes the game's own file from them, and "Use global"
/// deletes it again. Nothing here is refused while a game runs: the game read the file when it
/// started and never writes it, so a change applies from its next start.
class FreedrenoModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    /// The game (16 hex digits) whose variables are shown; empty for the global ones.
    Q_PROPERTY(QString titleId READ titleId WRITE setTitleId NOTIFY changed)
    Q_PROPERTY(bool perGame READ perGame NOTIFY changed)
    /// Per game: the game has a file of its own (else it uses the global one).
    Q_PROPERTY(bool own READ own NOTIFY changed)
    /// Where the rows come from, one line ("Global", "Set for this game", ...).
    Q_PROPERTY(QString sourceText READ sourceText NOTIFY changed)
    Q_PROPERTY(int count READ rowCount NOTIFY changed)
    /// [{name, description}]
    Q_PROPERTY(QVariantList presets READ presets CONSTANT)

public:
    enum Role {
        NameRole = Qt::UserRole + 1,
        ValueRole,
        NoteRole, ///< what JiNX itself does with this variable, or empty
    };

    explicit FreedrenoModel(QObject* parent = nullptr);
    ~FreedrenoModel() override;

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString titleId() const {
        return game_id;
    }
    void setTitleId(const QString& id);
    bool perGame() const {
        return program_id != 0;
    }
    bool own() const {
        return has_own;
    }
    QString sourceText() const;
    QVariantList presets() const;

    /// Reads the file(s) again. Call when the screen comes back.
    Q_INVOKABLE void refresh();
    /// Asks for a new value of a row (Steam keyboard).
    Q_INVOKABLE void edit(int row);
    /// Removes a row at once.
    Q_INVOKABLE void remove(int row);
    /// Asks for a name, then a value, and adds it (or replaces the value of that name).
    Q_INVOKABLE void add();
    /// Replaces every variable with the preset's. Asks first when that drops any.
    Q_INVOKABLE void applyPreset(int index);
    /// Removes every variable. Asks first.
    Q_INVOKABLE void clearAll();
    /// Per game: deletes the game's own file, so the global variables apply. Asks first.
    Q_INVOKABLE void useGlobal();

    /// What JiNX does with a variable in the game process, for the note under the row. Empty for
    /// a variable JiNX does not touch.
    static QString JinxNote(const std::string& name);

signals:
    void changed();

private:
    struct Pending;

    void Load();
    /// Writes `next` as the file being edited (the game's own one per game) and shows it.
    void Store(FrontendCommon::Freedreno::Variables next);
    void OnEdited(int id, const QVariant& value);
    void OnAnswered(int id, bool accepted);

    QString game_id;
    u64 program_id = 0;
    bool has_own = false;
    bool has_global = false;
    std::vector<std::pair<std::string, std::string>> rows;
    std::unique_ptr<Pending> pending;
};

/// Developer check of the files, run by `JiNX-ui --check-settings --freedreno`: writes,
/// reads back and resolves the global and a game's file (also an empty one and odd lines), checks
/// the names that are refused, and applies them the way the game process does. Same scratch-folder
/// rule as CheckSettingsRoundTrip (JINX_CHECK_SCRATCH_DIR).
QStringList CheckFreedreno();

} // namespace JinxUi
