// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

#include <QAbstractListModel>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include "common/common_types.h"

class QtConfig;

namespace Settings {
class BasicSetting;
}

namespace JinxUi {

/// The rows of one settings screen (or of a search over all of them), built from the C++ settings
/// (`Settings::values.linkage`: type, range, default, enum members) and the layout tables in
/// settings_layout.cpp. QML only draws the rows and calls activate(); every decision is here.
///
/// Saving: every change is applied to `Settings::values` and written to qt-config.ini at once, and
/// only that key is written. The file is read again first, so a value the emulator or the desktop
/// front end changed in the meantime survives; for the key being changed the last writer wins.
///
/// Per-game mode (`titleId` set): only the settings a game's own file may change are shown. A row
/// shows the game's own value, else JiNX's built-in value for the game (settings_game_defaults),
/// else the global one, and says which. A change becomes the game's own value in
/// config/custom/<program id>.ini; "Use global" removes it again, and the row falls back to the
/// built-in value where there is one. `Settings::values` holds the global values all the time: a
/// game's value is put in only while it is written, so a global screen never sees it.
class SettingsModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    /// Which screen to show ("system", "graphics", ...). Setting it re-reads the file.
    Q_PROPERTY(QString section READ section WRITE setSection NOTIFY sectionChanged)
    /// Text to look for in every screen; when it is not empty `section` is ignored.
    Q_PROPERTY(QString search READ search WRITE setSearch NOTIFY searchChanged)
    /// The game (16 hex digits) whose own settings are shown; empty for the global settings.
    Q_PROPERTY(QString titleId READ titleId WRITE setTitleId NOTIFY titleIdChanged)
    Q_PROPERTY(bool perGame READ perGame NOTIFY titleIdChanged)
    Q_PROPERTY(QString title READ title NOTIFY sectionChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    /// Opened from the in-game menu: what is saved also reaches the running game (InGameMenu), and
    /// a game's own file may be written while it runs (the game never writes that file itself).
    Q_PROPERTY(bool live READ live WRITE setLive NOTIFY liveChanged)

public:
    enum Role {
        KindRole = Qt::UserRole + 1, ///< "header", "switch", "choice", "number", "text", "path", "link"
        LabelRole,
        HintRole,
        ValueRole, ///< the value as text, for every kind but "switch"
        CheckedRole, ///< "switch" only
        LocationRole, ///< the screen and section, shown in search results
        SourceRole,   ///< per game: where the value comes from ("Set for this game", ...)
        RevertRole,   ///< per game: the text of the button that drops the game's value, or empty
    };

    explicit SettingsModel(QObject* parent = nullptr);
    ~SettingsModel() override;

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString section() const {
        return current;
    }
    void setSection(const QString& id);
    QString search() const {
        return needle;
    }
    void setSearch(const QString& text);
    QString titleId() const {
        return game_id;
    }
    void setTitleId(const QString& id);
    bool perGame() const {
        return game_config != nullptr;
    }
    QString title() const;
    bool live() const {
        return is_live;
    }
    void setLive(bool on);

    /// The root list: [{id, title, summary}]. Per game, only screens with a per-game setting.
    Q_INVOKABLE QVariantList sections() const;
    /// Does what a tap on the row does: toggles a switch, or opens the dialog, picker or screen.
    Q_INVOKABLE void activate(int row);
    /// Reads the file again and rebuilds the rows. Call when the screen comes back.
    Q_INVOKABLE void refresh();
    /// Puts every setting on every screen back to its default (not folders). Per game: deletes
    /// the game's settings file. Ask first.
    Q_INVOKABLE void resetAll();
    /// Per game: drops the game's own value of a row (the "Use global" button, or X).
    Q_INVOKABLE void useGlobal(int row);

    enum class Kind { Header, Switch, Choice, Number, Text, Path, Link };
    struct Item;

signals:
    void sectionChanged();
    void searchChanged();
    void titleIdChanged();
    void countChanged();
    void liveChanged();

private:
    struct Pending;

    /// Reads the file(s) again: the global one, and per game the game's own.
    void Reload();
    void Rebuild();
    /// The row is shown on this screen (per game: only settings a game's file may change).
    bool Listed(const Item& item) const;
    /// What a setting is right now on this screen, in its own string form.
    QString Current(const Settings::BasicSetting* setting) const;
    /// Per game: the built-in value for this game, empty when there is none.
    QString BuiltIn(const Settings::BasicSetting* setting) const;
    /// Sets settings to values (their own string form; empty means the default) and saves them:
    /// to qt-config.ini, or per game as the game's own values. Reports a save failure.
    void Commit(const std::vector<std::pair<Settings::BasicSetting*, std::string>>& changes);
    /// Per game: drops the game's own value of a setting (back to built-in, else global).
    void Revert(Settings::BasicSetting* setting);
    /// Live screens: hands what was just saved to the running game.
    void SendLive(const std::vector<Settings::BasicSetting*>& settings);
    /// What a dialog's Default button sets: the default, or per game the value the row falls
    /// back to (choosing it drops the game's value).
    QString Fallback(const Settings::BasicSetting* setting) const;
    bool Visible(int index) const;
    void UpdateVisibility();
    void Changed(const QString& key);
    /// Opens the list of choices for a row.
    void OpenChoice(const Item& item, std::vector<std::pair<QString, QString>> choices);
    /// Finds the audio devices on a worker thread, then opens the list.
    void ListDevices(const Item& item);
    /// Applies a new value (the setting's own string form) and saves it. Reports a save failure.
    void Apply(const QString& key, const QString& value);
    /// Asks whether to turn an option on that needs a warning; returns false if no question is needed.
    bool NeedsConfirm(const Item& item);
    void ApplyPath(const QString& key, const QString& path);
    void OnEdited(int id, const QVariant& value);
    void OnAnswered(int id, bool accepted);
    void OnPicked(int id, const QString& path);
    void OnCancelled(int id);

    QString current;
    QString needle;
    QString game_id;
    u64 program_id = 0;
    std::unique_ptr<QtConfig> game_config; ///< per game only
    std::map<std::string, std::string> game_values; ///< per game: what the game's file sets
    int default_id = 0; ///< the dialog that was accepted with its Default button
    std::vector<Item> all;
    std::vector<int> shown; ///< indexes into `all`
    std::unique_ptr<Pending> pending;
    /// Audio devices already found since this screen was opened (key -> value and label)
    QHash<QString, std::vector<std::pair<QString, QString>>> device_cache;
    bool listing = false;   ///< a device search is running
    int listing_token = 0; ///< a device search whose token is not this one was cancelled
    bool is_live = false;
};

/// Problems in the layout tables, one line each: keys that are not settings, rows without text,
/// types the screens cannot show, built-in game settings that no per-game screen shows or whose
/// value does not read back. Empty when all is well. Run by `JiNX-ui --check-settings`.
QStringList CheckSettingsLayout();

/// Developer check of saving, run by `JiNX-ui --check-settings --roundtrip`: changes two
/// settings, saves them, reads the file again, prints where the keys landed (section and key), and
/// puts the old values back. Writes to the real qt-config.ini, so it refuses unless JINX_CHECK_SCRATCH_DIR is a prefix of
/// the config file's path (set HOME to a scratch folder and the variable to the same folder).
QStringList CheckSettingsRoundTrip();

/// Developer check of a game's own file, run with --roundtrip too: sets a value for a game that
/// has built-in settings, checks what the file holds (use_global=false, default=false, value),
/// puts it back on global and checks the built-in value shows again, then resets the file. Same
/// scratch-folder rule as CheckSettingsRoundTrip.
QStringList CheckPerGameRoundTrip();

} // namespace JinxUi
