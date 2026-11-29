// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cstdio>
#include <optional>
#include <set>
#include <string_view>
#include <utility>

#include <QCoreApplication>
#include <QFile>
#include <QDebug>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#include <SDL3/SDL.h>
#include <QVariantMap>

#include "common/jinx_env.h"
#include "audio_core/sink/sink.h"
#include "audio_core/sink/sink_details.h"
#include "common/fs/path_util.h"
#include "common/settings.h"
#include "common/settings_common.h"
#include "common/settings_enums.h"
#include "common/settings_game_defaults.h"
#include "dialogs.h"
#include "file_picker.h"
#include "game_library.h"
#include "game_properties.h"
#include "in_game_menu.h"
#include "navigation.h"
#include "qt_common/config/qt_config.h"
#include "qt_common/config/shared_translation.h"
#include "settings_layout.h"
#include "settings_model.h"
#include "setup.h"
#include "ui_config.h"

namespace JinxUi {

namespace {

using Kind = SettingsModel::Kind;

/// A value in the setting's own string form, and the text shown for it.
using Choice = std::pair<QString, QString>;

QString Tr(const char* text) {
    return text ? QCoreApplication::translate("JinxUiSettings", text) : QString();
}

const ConfigurationShared::TranslationMap& Translations() {
    static const auto map = ConfigurationShared::InitializeTranslations(nullptr);
    return *map;
}

const ConfigurationShared::ComboboxTranslationMap& EnumChoices() {
    static const auto map = ConfigurationShared::ComboboxEnumeration(nullptr);
    return *map;
}

/// Enums the shared table leaves to the front end because the list depends on the machine (the
/// desktop one fills these in at run time). These two have a fixed list on Linux.
std::vector<Choice> LocalChoices(const std::string& key) {
    const auto number = [](auto value) { return QString::number(static_cast<int>(value)); };
    if (key == "use_vsync") {
        return {{number(Settings::VSyncMode::Immediate), Tr("Immediate")},
                {number(Settings::VSyncMode::Mailbox), Tr("Mailbox")},
                {number(Settings::VSyncMode::Fifo), Tr("FIFO (VSync)")},
                {number(Settings::VSyncMode::FifoRelaxed), Tr("FIFO Relaxed")}};
    }
    if (key == "gpu_log_level") {
        return {{number(Settings::GpuLogLevel::Off), Tr("Off")},
                {number(Settings::GpuLogLevel::Errors), Tr("Errors")},
                {number(Settings::GpuLogLevel::Standard), Tr("Standard")},
                {number(Settings::GpuLogLevel::Verbose), Tr("Verbose")},
                {number(Settings::GpuLogLevel::All), Tr("All")}};
    }
    return {};
}

QString SinkLabel(Settings::AudioEngine engine) {
    switch (engine) {
    case Settings::AudioEngine::Cubeb:
        return QStringLiteral("Cubeb");
    case Settings::AudioEngine::Sdl3:
        return QStringLiteral("SDL");
    case Settings::AudioEngine::Null:
        return Tr("Silent");
    default:
        return Tr("Auto");
    }
}

bool IsDynamic(const std::string& key) {
    return key == "output_engine" || key == "output_device" || key == "input_device";
}

/// Lists that depend on what the machine has. Asking for devices opens the audio system (and can
/// block on a slow or missing sound server), so the device lists are found on a worker thread when
/// the user opens the list, never while the screen is built. `engine` is read on the GUI thread.
std::vector<Choice> DynamicChoices(const std::string& key, Settings::AudioEngine engine) {
    std::vector<Choice> out;
    const auto add = [&out](const QString& value, const QString& label) {
        if (std::none_of(out.begin(), out.end(), [&](const Choice& c) { return c.first == value; })) {
            out.emplace_back(value, label);
        }
    };
    if (key == "output_engine") {
        add(QString::number(static_cast<int>(Settings::AudioEngine::Auto)), Tr("Auto"));
        for (const Settings::AudioEngine engine : AudioCore::Sink::GetSinkIDs()) {
            add(QString::number(static_cast<int>(engine)), SinkLabel(engine));
        }
    } else {
        add(QStringLiteral("auto"), Tr("Auto"));
        const bool capture = key == "input_device";
        // The sink starts SDL audio if it is not running. Stop it again afterwards, so the front
        // end does not keep a connection to the sound server (and an audio stream) open.
        const bool sdl_was_running = SDL_WasInit(SDL_INIT_AUDIO) != 0;
        for (const std::string& device : AudioCore::Sink::GetDeviceListForSink(engine, capture)) {
            add(QString::fromStdString(device), QString::fromStdString(device));
        }
        if (!sdl_was_running && SDL_WasInit(SDL_INIT_AUDIO)) {
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
        }
    }
    return out;
}

Common::FS::EdenPath PathOf(const QString& key) {
    using Common::FS::EdenPath;
    if (key == QLatin1String("path:nand")) {
        return EdenPath::NANDDir;
    }
    if (key == QLatin1String("path:sdmc")) {
        return EdenPath::SDMCDir;
    }
    if (key == QLatin1String("path:save")) {
        return EdenPath::SaveDir;
    }
    if (key == QLatin1String("path:load")) {
        return EdenPath::LoadDir;
    }
    return EdenPath::DumpDir;
}

QString KindName(Kind kind) {
    switch (kind) {
    case Kind::Header:
        return QStringLiteral("header");
    case Kind::Switch:
        return QStringLiteral("switch");
    case Kind::Choice:
        return QStringLiteral("choice");
    case Kind::Number:
        return QStringLiteral("number");
    case Kind::Text:
        return QStringLiteral("text");
    case Kind::Path:
        return QStringLiteral("path");
    case Kind::Link:
        break;
    }
    return QStringLiteral("link");
}

QString OneLine(QString text) {
    return text.replace(QLatin1Char('\n'), QLatin1Char(' ')).simplified();
}

} // namespace

struct SettingsModel::Item {
    Kind kind = Kind::Header;
    QString key; ///< the setting's label in qt-config.ini, "path:<name>" or "link:<screen>"
    QString label;
    QString hint;
    QString where; ///< "Screen - Section", for search results
    Settings::BasicSetting* setting = nullptr;
    qint64 min = 0;
    qint64 max = 0;
    qint64 step = 1;
    QString unit;
    std::vector<Choice> choices; ///< fixed lists; empty for dynamic ones
    bool dynamic = false;
};

struct SettingsModel::Pending {
    enum class Type { Choice, Number, Text, PathAsk, PathPick, SwitchAsk };
    int id;
    Type type;
    QString key;
    std::vector<QString> values; ///< for Choice: the value behind each entry shown
};

namespace {

using Item = SettingsModel::Item;

/// The screens a section id belongs to: the in-game menu's quick settings, or the usual ones
const std::vector<LayoutScreen>& ScreensFor(const QString& id) {
    return id == QLatin1String("quick") ? QuickSettingsScreens() : SettingsScreens();
}

/// Turns a layout row into an Item. Returns an empty string, or what is wrong with the row.
QString Resolve(const LayoutRow& row, Item& item) {
    item = {};
    item.key = QString::fromLatin1(row.key);
    if (item.key.startsWith(QLatin1String("link:")) || item.key.startsWith(QLatin1String("path:"))) {
        item.kind = item.key.startsWith(QLatin1String("link:")) ? Kind::Link : Kind::Path;
        item.label = Tr(row.label);
        item.hint = Tr(row.hint);
        return item.label.isEmpty() ? QStringLiteral("%1 has no label").arg(item.key) : QString();
    }

    const auto& by_key = Settings::values.linkage.by_key;
    const auto found = by_key.find(item.key.toStdString());
    if (found == by_key.end()) {
        return QStringLiteral("%1 is not a setting").arg(item.key);
    }
    Settings::BasicSetting* setting = found->second;
    switch (setting->GetCategory()) {
    case Settings::Category::Android:
    case Settings::Category::Overlay:
    case Settings::Category::GpuDriver:
        return QStringLiteral("%1 is an Android-only setting").arg(item.key);
    default:
        break;
    }
    if (!setting->Save()) {
        return QStringLiteral("%1 is never saved").arg(item.key);
    }
    item.setting = setting;

    // Text: the layout row first, else what the desktop front end shows for this setting
    QString shared_label;
    QString shared_hint;
    if (const auto text = Translations().find(setting->Id()); text != Translations().end()) {
        shared_label = text->second.first;
        shared_hint = text->second.second;
    }
    item.label = row.label ? Tr(row.label) : shared_label.trimmed();
    while (item.label.endsWith(QLatin1Char(':'))) {
        item.label.chop(1);
    }
    item.hint = row.hint ? Tr(row.hint) : OneLine(shared_hint);
    if (item.label.isEmpty()) {
        return QStringLiteral("%1 has no label").arg(item.key);
    }

    const std::string name = item.key.toStdString();
    const std::string_view type = setting->TypeId();
    if (type == "bool") {
        item.kind = Kind::Switch;
    } else if (IsDynamic(name)) {
        item.kind = Kind::Choice;
        item.dynamic = true;
    } else if (type == "string") {
        item.kind = Kind::Text;
    } else if (setting->IsEnum()) {
        item.kind = Kind::Choice;
        item.choices = LocalChoices(name);
        if (item.choices.empty()) {
            if (const auto list = EnumChoices().find(setting->EnumIndex()); list != EnumChoices().end()) {
                for (const auto& [value, label] : list->second) {
                    item.choices.emplace_back(QString::number(value), label);
                }
            }
        }
        if (item.choices.empty()) {
            return QStringLiteral("%1 has no list of choices").arg(item.key);
        }
    } else if (setting->IsIntegral()) {
        item.kind = Kind::Number;
        bool min_ok = false;
        bool max_ok = false;
        item.min = QString::fromStdString(setting->MinVal()).toLongLong(&min_ok);
        item.max = QString::fromStdString(setting->MaxVal()).toLongLong(&max_ok);
        if (!min_ok || !max_ok || item.max <= item.min) {
            item.min = 0;
            item.max = 0x7fffffff;
        }
        if (const RangeOverride* range = FindRangeOverride(row.key)) {
            item.min = range->min;
            item.max = range->max;
            item.step = range->step;
        }
        if (setting->Specialization() & Settings::Percentage) {
            item.unit = QStringLiteral("%");
        }
    } else {
        return QStringLiteral("%1 has a type the screens cannot show").arg(item.key);
    }
    return {};
}

/// The text shown for a row whose setting is `value` (its own string form).
QString ValueText(const Item& item, const QString& value) {
    switch (item.kind) {
    case Kind::Path:
        return QString::fromStdString(Common::FS::GetEdenPathString(PathOf(item.key)));
    case Kind::Number:
        return item.unit.isEmpty() ? value : QStringLiteral("%1 %2").arg(value, item.unit);
    case Kind::Text:
        return value.isEmpty() ? Tr("Not set") : value;
    case Kind::Choice: {
        if (item.dynamic) {
            if (item.key == QLatin1String("output_engine")) {
                for (const Choice& choice : DynamicChoices("output_engine", Settings::AudioEngine::Auto)) {
                    if (choice.first == value) {
                        return choice.second;
                    }
                }
            }
            return value == QLatin1String("auto") ? Tr("Auto") : value;
        }
        for (const Choice& choice : item.choices) {
            if (choice.first == value) {
                return choice.second;
            }
        }
        return value;
    }
    default:
        return {};
    }
}

} // namespace

SettingsModel::SettingsModel(QObject* parent) : QAbstractListModel(parent) {
    connect(Dialogs::instance(), &Dialogs::edited, this, &SettingsModel::OnEdited);
    connect(Dialogs::instance(), &Dialogs::answered, this, &SettingsModel::OnAnswered);
    connect(Dialogs::instance(), &Dialogs::defaultChosen, this, [this](int id) { default_id = id; });
    connect(FilePicker::instance(), &FilePicker::picked, this, &SettingsModel::OnPicked);
    connect(FilePicker::instance(), &FilePicker::cancelled, this, &SettingsModel::OnCancelled);
    connect(Dialogs::instance(), &Dialogs::progressCancelled, this, [this] {
        if (listing) { // only our own device search; other progress dialogs are not ours to end
            listing = false;
            ++listing_token;
            Dialogs::instance()->endProgress();
        }
    });
}

SettingsModel::~SettingsModel() = default;

int SettingsModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(shown.size());
}

QVariant SettingsModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= static_cast<int>(shown.size())) {
        return {};
    }
    const Item& item = all[shown[index.row()]];
    switch (role) {
    case KindRole:
        return KindName(item.kind);
    case LabelRole:
        return item.label;
    case HintRole:
        return item.hint;
    case ValueRole:
        return ValueText(item, Current(item.setting));
    case CheckedRole:
        return item.setting && item.kind == Kind::Switch && Current(item.setting) == QLatin1String("true");
    case LocationRole:
        return needle.trimmed().isEmpty() ? QString() : item.where;
    case SourceRole:
        if (!game_config || !item.setting) {
            return QString();
        }
        if (game_values.contains(item.setting->GetLabel())) {
            return tr("Set for this game");
        }
        return BuiltIn(item.setting).isEmpty() ? QString() : tr("JiNX default for this game");
    case RevertRole:
        if (!game_config || !item.setting || !game_values.contains(item.setting->GetLabel())) {
            return QString();
        }
        // The row falls back to the built-in value where there is one, not to the global one
        return BuiltIn(item.setting).isEmpty() ? tr("Use global") : tr("Use JiNX default");
    default:
        return {};
    }
}

QHash<int, QByteArray> SettingsModel::roleNames() const {
    return {{KindRole, "kind"},         {LabelRole, "label"},     {HintRole, "hint"},
            {ValueRole, "valueText"},   {CheckedRole, "checked"}, {LocationRole, "location"},
            {SourceRole, "source"},     {RevertRole, "revertText"}};
}

QString SettingsModel::title() const {
    for (const LayoutScreen& screen : ScreensFor(current)) {
        if (current == QLatin1String(screen.id)) {
            return Tr(screen.title);
        }
    }
    return tr("Settings");
}

QVariantList SettingsModel::sections() const {
    QVariantList out;
    for (const LayoutScreen& screen : SettingsScreens()) {
        // Per game: a screen with nothing a game's file can change is left out
        bool any = !game_config;
        for (const LayoutSection& section : screen.sections) {
            for (const LayoutRow& row : section.rows) {
                Item item;
                any = any || (Resolve(row, item).isEmpty() && Listed(item));
            }
        }
        if (!any) {
            continue;
        }
        out.push_back(QVariantMap{{QStringLiteral("id"), QString::fromLatin1(screen.id)},
                                  {QStringLiteral("title"), Tr(screen.title)},
                                  {QStringLiteral("summary"), Tr(screen.summary)}});
    }
    return out;
}

void SettingsModel::setSection(const QString& id) {
    // No early return when the id is unchanged: the root screen starts with an empty id and must
    // still read the file once
    current = id;
    device_cache.clear();
    // The file may have changed since the last screen: the emulator or the desktop front end
    Reload();
    Rebuild();
    emit sectionChanged();
}

void SettingsModel::setTitleId(const QString& id) {
    if (id == game_id) {
        return;
    }
    game_id = id;
    program_id = GameProperties::ProgramId(id);
    game_config = GameProperties::OpenSettingsFile(program_id);
    game_values.clear();
    device_cache.clear();
    Reload();
    Rebuild();
    emit titleIdChanged();
}

void SettingsModel::Reload() {
    Config().ReloadSettingValues();
    if (game_config) {
        game_values = game_config->ReadGameSettingValues();
    }
}

bool SettingsModel::Listed(const Item& item) const {
    // Folders and links are global only
    return !game_config || (item.setting && QtConfig::ReadsPerGame(*item.setting));
}

QString SettingsModel::BuiltIn(const Settings::BasicSetting* setting) const {
    if (!game_config || !setting) {
        return {};
    }
    const auto value = Settings::GameDefault(program_id, setting->GetLabel());
    return value ? QString::fromUtf8(value->data(), static_cast<qsizetype>(value->size())) : QString();
}

QString SettingsModel::Current(const Settings::BasicSetting* setting) const {
    if (!setting) {
        return {};
    }
    if (game_config) {
        // The game's own value, else what JiNX sets for this game when it starts, else global
        if (const auto own = game_values.find(setting->GetLabel()); own != game_values.end()) {
            return QString::fromStdString(own->second);
        }
        if (const QString built_in = BuiltIn(setting); !built_in.isEmpty()) {
            return built_in;
        }
    }
    return QString::fromStdString(setting->ToString());
}

void SettingsModel::setSearch(const QString& text) {
    if (text == needle) {
        return;
    }
    if (needle.trimmed().isEmpty()) {
        // A search starts: show what is in the file now, not what was read when the screen opened
        Reload();
    }
    needle = text;
    Rebuild();
    emit searchChanged();
}

void SettingsModel::Rebuild() {
    beginResetModel();
    all.clear();
    shown.clear();
    const QString lookup = needle.trimmed();
    for (const LayoutScreen& screen : ScreensFor(current)) {
        if (lookup.isEmpty() && current != QLatin1String(screen.id)) {
            continue;
        }
        for (const LayoutSection& section : screen.sections) {
            std::vector<Item> items;
            for (const LayoutRow& row : section.rows) {
                Item item;
                if (const QString error = Resolve(row, item); !error.isEmpty()) {
                    qWarning("Settings layout: %s", qPrintable(error));
                    continue;
                }
                if (!Listed(item)) {
                    continue;
                }
                item.where = section.header ? QStringLiteral("%1 - %2").arg(Tr(screen.title), Tr(section.header))
                                            : Tr(screen.title);
                if (lookup.isEmpty() ||
                    item.label.contains(lookup, Qt::CaseInsensitive) ||
                    item.hint.contains(lookup, Qt::CaseInsensitive)) {
                    items.push_back(std::move(item));
                }
            }
            if (items.empty()) {
                continue;
            }
            if (lookup.isEmpty() && section.header) {
                Item header;
                header.label = Tr(section.header);
                header.hint = Tr(section.note);
                all.push_back(std::move(header));
            }
            for (Item& item : items) {
                all.push_back(std::move(item));
            }
        }
    }
    for (int i = 0; i < static_cast<int>(all.size()); ++i) {
        if (Visible(i)) {
            shown.push_back(i);
        }
    }
    endResetModel();
    emit countChanged();
}

bool SettingsModel::Visible(int index) const {
    const Item& item = all[index];
    if (item.kind == Kind::Header) {
        // A header with nothing under it is hidden too
        for (int i = index + 1; i < static_cast<int>(all.size()) && all[i].kind != Kind::Header; ++i) {
            if (Visible(i)) {
                return true;
            }
        }
        return false;
    }
    if (!item.setting) {
        return true;
    }
    // The unsafe CPU options are only offered while the accuracy is Unsafe
    if (item.key.startsWith(QLatin1String("cpuopt_unsafe_")) &&
        Current(&Settings::values.cpu_accuracy) !=
            QString::number(static_cast<int>(Settings::CpuAccuracy::Unsafe))) {
        return false;
    }
    // A child (speed_limit) is hidden while the switch it belongs to (use_speed_limit) is off
    const Settings::BasicSetting* parent = item.setting->PairedSetting();
    return !parent || parent->TypeId() != "bool" || Current(parent) == QLatin1String("true");
}

void SettingsModel::UpdateVisibility() {
    int position = 0;
    for (int i = 0; i < static_cast<int>(all.size()); ++i) {
        const bool visible = Visible(i);
        const bool listed = position < static_cast<int>(shown.size()) && shown[position] == i;
        if (visible && !listed) {
            beginInsertRows({}, position, position);
            shown.insert(shown.begin() + position, i);
            endInsertRows();
            ++position;
        } else if (!visible && listed) {
            beginRemoveRows({}, position, position);
            shown.erase(shown.begin() + position);
            endRemoveRows();
        } else if (visible) {
            ++position;
        }
    }
    emit countChanged();
}

void SettingsModel::refresh() {
    Reload();
    device_cache.clear();
    UpdateVisibility();
    if (!shown.empty()) {
        emit dataChanged(index(0), index(static_cast<int>(shown.size()) - 1));
    }
}

void SettingsModel::Changed(const QString& key) {
    for (int i = 0; i < static_cast<int>(shown.size()); ++i) {
        if (all[shown[i]].key == key) {
            emit dataChanged(index(i), index(i));
            break;
        }
    }
    UpdateVisibility();
}

void SettingsModel::Apply(const QString& key, const QString& value) {
    const auto& by_key = Settings::values.linkage.by_key;
    const auto found = by_key.find(key.toStdString());
    if (found == by_key.end()) {
        return;
    }
    Settings::BasicSetting* setting = found->second;
    const QString before = Current(setting);
    // An empty text means the default: the config file reads an empty value as the default anyway
    Commit({{setting, value.toStdString()}});
    const bool engine_changed = key == QLatin1String("output_engine") && Current(setting) != before;
    if (engine_changed) {
        // The devices belong to an engine; the old names mean nothing to the new one
        std::vector<std::pair<Settings::BasicSetting*, std::string>> devices;
        for (Settings::BasicSetting* device :
             {static_cast<Settings::BasicSetting*>(&Settings::values.audio_output_device_id),
              static_cast<Settings::BasicSetting*>(&Settings::values.audio_input_device_id)}) {
            if (!game_config || QtConfig::ReadsPerGame(*device)) {
                devices.emplace_back(device, "auto");
            }
        }
        if (!devices.empty()) {
            Commit(devices);
        }
        device_cache.clear();
    }
    Changed(key);
    if (engine_changed) {
        Changed(QStringLiteral("output_device"));
        Changed(QStringLiteral("input_device"));
    }
    if (key == QLatin1String("ext_content_from_game_dirs")) {
        GameLibrary::instance()->refresh();
    }
}

void SettingsModel::Commit(const std::vector<std::pair<Settings::BasicSetting*, std::string>>& changes) {
    bool saved = false;
    if (game_config) {
        // The game reads its file when it starts; keep its settings as they were then (a live
        // screen hands the change to the game itself)
        if (!is_live && GameProperties::RefuseWhileRunning()) {
            return;
        }
        std::vector<std::pair<Settings::BasicSetting*, std::optional<std::string>>> values;
        for (const auto& [setting, value] : changes) {
            values.emplace_back(setting, value);
        }
        saved = game_config->SaveGameSettingValues(values);
        // What the file holds now, in the settings' own form (also after a failed save)
        game_values = game_config->ReadGameSettingValues();
    } else {
        std::vector<Settings::BasicSetting*> settings;
        for (const auto& [setting, value] : changes) {
            setting->LoadString(value);
            settings.push_back(setting);
        }
        saved = Config().SaveSettingValues(settings);
    }
    if (!saved) {
        Dialogs::instance()->showMessage(
            tr("Cannot save"),
            tr("The settings file could not be saved. Check that the disk is not full or read-only."));
    } else if (is_live) {
        std::vector<Settings::BasicSetting*> settings;
        for (const auto& change : changes) {
            settings.push_back(change.first);
        }
        SendLive(settings);
    }
}

void SettingsModel::setLive(bool on) {
    if (on != is_live) {
        is_live = on;
        emit liveChanged();
    }
}

void SettingsModel::SendLive(const std::vector<Settings::BasicSetting*>& settings) {
    for (Settings::BasicSetting* setting : settings) {
        if (!game_config) {
            InGameMenu::instance()->sendLive(0, setting, setting->ToString());
            continue;
        }
        // What the game falls back to: its own value, else the built-in one, else global
        std::optional<std::string> value;
        if (const auto own = game_values.find(setting->GetLabel()); own != game_values.end()) {
            value = own->second;
        } else if (const QString built_in = BuiltIn(setting); !built_in.isEmpty()) {
            value = built_in.toStdString();
        }
        InGameMenu::instance()->sendLive(program_id, setting, value);
    }
}

void SettingsModel::useGlobal(int row) {
    if (!game_config || row < 0 || row >= static_cast<int>(shown.size())) {
        return;
    }
    const Item item = all[shown[row]];
    Revert(item.setting);
}

void SettingsModel::Revert(Settings::BasicSetting* setting) {
    if (!game_config || !setting || !game_values.contains(setting->GetLabel())) {
        return;
    }
    if (!is_live && GameProperties::RefuseWhileRunning()) {
        return;
    }
    if (!game_config->SaveGameSettingValues({{setting, std::nullopt}})) {
        Dialogs::instance()->showMessage(
            tr("Cannot save"),
            tr("The settings file could not be saved. Check that the disk is not full or read-only."));
        game_values = game_config->ReadGameSettingValues();
    } else {
        game_values = game_config->ReadGameSettingValues();
        if (is_live) {
            SendLive({setting});
        }
    }
    Changed(QString::fromStdString(setting->GetLabel()));
}

QString SettingsModel::Fallback(const Settings::BasicSetting* setting) const {
    // Per game the Default button means "drop the game's value": show what the row falls back to
    if (game_config) {
        const QString built_in = BuiltIn(setting);
        return built_in.isEmpty() ? QString::fromStdString(setting->ToString()) : built_in;
    }
    return QString::fromStdString(setting->DefaultToString());
}

void SettingsModel::ApplyPath(const QString& key, const QString& path) {
    const QFileInfo info(path);
    if (!info.isDir() || !info.isWritable()) {
        Dialogs::instance()->showMessage(
            tr("Cannot use this folder"),
            tr("Choose a folder that exists and that JiNX is allowed to write to."));
        return;
    }
    // The save folder follows the NAND folder while it has never been set apart (an empty
    // save_directory in the file). Moving the NAND folder must not drag the saves along unseen, so
    // the save folder stays where it is: once the two differ, SaveDataStorageValues writes it out.
    Common::FS::SetEdenPath(PathOf(key), path.toStdString());
    if (!Config().SaveDataStorageOnly()) {
        Dialogs::instance()->showMessage(
            tr("Cannot save"),
            tr("The settings file could not be saved. Check that the disk is not full or read-only."));
    }
    Changed(key);
    // Keys, firmware and games may look different from the new place
    Setup::instance()->refresh();
    GameLibrary::instance()->refresh();
}

bool SettingsModel::NeedsConfirm(const Item& item) {
    QString text;
    if (item.key == QLatin1String("use_gdbstub")) {
        // core/debugger/debugger.cpp listens on address_v4::any(): every network interface
        text = tr("The debugger listens on every network interface of this device (port %1) and "
                  "accepts any connection, with no password. Anyone on your network could take "
                  "control of the game. Turn it on only on a network you trust.")
                   .arg(QString::fromStdString(Settings::values.gdbstub_port.ToString()));
    } else if (item.key.startsWith(QLatin1String("cpuopt_unsafe_"))) {
        text = tr("This option gives up accuracy to gain speed. It can crash games, break them, or "
                  "damage their data. Turn it on only if a game needs it.");
    } else {
        return false;
    }
    pending.reset(new Pending{Dialogs::instance()->askConfirm(item.label, text, tr("Turn on"), tr("Cancel")),
                              Pending::Type::SwitchAsk, item.key, {}});
    return true;
}

void SettingsModel::OpenChoice(const Item& item, std::vector<Choice> choices) {
    const QString now = Current(item.setting);
    QStringList labels;
    std::vector<QString> values;
    int current_index = -1;
    for (const Choice& choice : choices) {
        if (choice.first == now) {
            current_index = static_cast<int>(values.size());
        }
        values.push_back(choice.first);
        labels.push_back(choice.second);
    }
    pending.reset(new Pending{Dialogs::instance()->askChoice(item.label, labels, current_index),
                              Pending::Type::Choice, item.key, std::move(values)});
}

void SettingsModel::ListDevices(const Item& item) {
    if (const auto cached = device_cache.constFind(item.key); cached != device_cache.constEnd()) {
        OpenChoice(item, *cached);
        return;
    }
    listing = true;
    const int token = ++listing_token;
    Dialogs::instance()->beginProgress(tr("Looking for devices..."), tr("This can take a moment."), true);
    const std::string key = item.key.toStdString();
    const Settings::AudioEngine engine =
        static_cast<Settings::AudioEngine>(Current(&Settings::values.sink_id).toInt());
    auto* watcher = new QFutureWatcher<std::vector<Choice>>(this);
    connect(watcher, &QFutureWatcher<std::vector<Choice>>::finished, this, [this, watcher, token, item] {
        const std::vector<Choice> result = watcher->result();
        watcher->deleteLater();
        if (token != listing_token) {
            return; // cancelled meanwhile
        }
        listing = false;
        Dialogs::instance()->endProgress();
        device_cache.insert(item.key, result);
        OpenChoice(item, result);
    });
    watcher->setFuture(QtConcurrent::run([key, engine] { return DynamicChoices(key, engine); }));
}

void SettingsModel::activate(int row) {
    if (row < 0 || row >= static_cast<int>(shown.size())) {
        return;
    }
    // A copy: Apply() can change the list, and the row may be gone by the time it returns
    const Item item = all[shown[row]];
    Dialogs* dialogs = Dialogs::instance();
    switch (item.kind) {
    case Kind::Switch: {
        const bool on = Current(item.setting) == QLatin1String("true");
        if (!on && NeedsConfirm(item)) {
            break;
        }
        Apply(item.key, on ? QStringLiteral("false") : QStringLiteral("true"));
        break;
    }
    case Kind::Choice:
        if (item.key == QLatin1String("output_engine")) {
            OpenChoice(item, DynamicChoices("output_engine", Settings::AudioEngine::Auto));
        } else if (item.dynamic) {
            ListDevices(item);
        } else {
            std::vector<Choice> choices = item.choices;
            if (item.key == QLatin1String("backend")) {
                // Only Vulkan is of use on these devices; keep what is set so it can be changed back
                const QString vulkan = QString::number(static_cast<int>(Settings::RendererBackend::Vulkan));
                const QString now = Current(item.setting);
                std::erase_if(choices, [&](const Choice& c) { return c.first != vulkan && c.first != now; });
            }
            OpenChoice(item, std::move(choices));
        }
        break;
    case Kind::Number: {
        bool ok = false;
        const qint64 value = Current(item.setting).toLongLong(&ok);
        const qint64 fallback = Fallback(item.setting).toLongLong();
        pending.reset(new Pending{dialogs->askNumber(item.label, item.hint, ok ? value : item.min,
                                                     item.min, item.max, item.step, fallback, item.unit),
                                  Pending::Type::Number, item.key, {}});
        break;
    }
    case Kind::Text: {
        QString fallback = Fallback(item.setting);
        if (fallback.isNull()) {
            fallback = QStringLiteral(""); // an empty default, not "no default button"
        }
        pending.reset(new Pending{dialogs->askText(item.label, item.hint, Current(item.setting), fallback),
                                  Pending::Type::Text, item.key, {}});
        break;
    }
    case Kind::Path: {
        QString warning;
        if (item.key == QLatin1String("path:nand")) {
            warning = tr("Firmware, installed updates and DLC, and user profiles are kept in the NAND "
                         "folder. JiNX will not find them in the new folder: install them again or "
                         "move them yourself. Saves stay where they are.");
        } else if (item.key == QLatin1String("path:sdmc")) {
            warning = tr("Content on the emulated SD card will not be found in the new folder unless "
                         "you move it yourself.");
        } else {
            warning = tr("Files already in the old folder are not moved. Move them yourself, or they "
                         "will not be found.");
        }
        pending.reset(new Pending{
            dialogs->askConfirm(item.label, tr("Now: %1\n\n%2").arg(ValueText(item, {}), warning),
                                tr("Choose folder"), tr("Cancel")),
            Pending::Type::PathAsk, item.key, {}});
        break;
    }
    case Kind::Link:
        Navigation::instance()->push(item.key.mid(5));
        break;
    default:
        break;
    }
}

void SettingsModel::OnEdited(int id, const QVariant& value) {
    if (!pending || pending->id != id) {
        return;
    }
    const std::unique_ptr<Pending> done = std::move(pending);
    const bool chose_default = std::exchange(default_id, 0) == id;
    if (!value.isValid()) {
        return; // cancelled
    }
    if (chose_default && game_config &&
        (done->type == Pending::Type::Number || done->type == Pending::Type::Text)) {
        const auto found = Settings::values.linkage.by_key.find(done->key.toStdString());
        if (found != Settings::values.linkage.by_key.end()) {
            Revert(found->second);
            return;
        }
    }
    switch (done->type) {
    case Pending::Type::Choice: {
        const int chosen = value.toInt();
        if (chosen >= 0 && chosen < static_cast<int>(done->values.size())) {
            Apply(done->key, done->values[chosen]);
        }
        break;
    }
    case Pending::Type::Number:
        Apply(done->key, QString::number(value.toLongLong()));
        break;
    case Pending::Type::Text:
        Apply(done->key, value.toString());
        break;
    default:
        break;
    }
}

void SettingsModel::OnAnswered(int id, bool accepted) {
    if (!pending || pending->id != id) {
        return;
    }
    if (pending->type == Pending::Type::SwitchAsk) {
        const std::unique_ptr<Pending> done = std::move(pending);
        if (accepted) {
            Apply(done->key, QStringLiteral("true"));
        }
    } else if (pending->type == Pending::Type::PathAsk) {
        const std::unique_ptr<Pending> done = std::move(pending);
        if (accepted) {
            const QString start = QString::fromStdString(Common::FS::GetEdenPathString(PathOf(done->key)));
            pending.reset(new Pending{FilePicker::instance()->pickFolder(tr("Choose a folder"), start),
                                      Pending::Type::PathPick, done->key, {}});
        }
    }
}

void SettingsModel::OnPicked(int id, const QString& path) {
    if (!pending || pending->id != id || pending->type != Pending::Type::PathPick) {
        return;
    }
    const std::unique_ptr<Pending> done = std::move(pending);
    ApplyPath(done->key, path);
}

void SettingsModel::OnCancelled(int id) {
    if (pending && pending->id == id && pending->type == Pending::Type::PathPick) {
        pending.reset();
    }
}

void SettingsModel::resetAll() {
    if (game_config) {
        // The whole file goes: what is left is global and built-in values
        GameProperties::instance()->resetSettings(game_id);
        game_values = game_config->ReadGameSettingValues();
        UpdateVisibility();
        if (!shown.empty()) {
            emit dataChanged(index(0), index(static_cast<int>(shown.size()) - 1));
        }
        return;
    }
    std::vector<Settings::BasicSetting*> changed;
    std::set<Settings::BasicSetting*> seen;
    for (const LayoutScreen& screen : SettingsScreens()) {
        for (const LayoutSection& section : screen.sections) {
            for (const LayoutRow& row : section.rows) {
                Item item;
                if (Resolve(row, item).isEmpty() && item.setting && seen.insert(item.setting).second) {
                    item.setting->LoadString(""); // an empty string means the default
                    changed.push_back(item.setting);
                }
            }
        }
    }
    if (!Config().SaveSettingValues(changed)) {
        Dialogs::instance()->showMessage(
            tr("Cannot save"),
            tr("The settings file could not be saved. Check that the disk is not full or read-only."));
    }
    UpdateVisibility();
    if (!shown.empty()) {
        emit dataChanged(index(0), index(static_cast<int>(shown.size()) - 1));
    }
}

QStringList CheckSettingsLayout() {
    QStringList problems;
    std::set<std::string> laid_out;
    for (const LayoutScreen& screen : SettingsScreens()) {
        std::set<QString> keys;
        for (const LayoutSection& section : screen.sections) {
            for (const LayoutRow& row : section.rows) {
                Item item;
                if (const QString error = Resolve(row, item); !error.isEmpty()) {
                    problems.push_back(QStringLiteral("%1: %2").arg(QLatin1String(screen.id), error));
                }
                if (!keys.insert(QString::fromLatin1(row.key)).second) {
                    problems.push_back(QStringLiteral("%1: %2 is listed twice")
                                           .arg(QLatin1String(screen.id), QLatin1String(row.key)));
                }
                laid_out.insert(row.key);
            }
        }
    }

    // The in-game menu's quick settings: rows that resolve, and what that screen needs of them
    for (const LayoutScreen& screen : QuickSettingsScreens()) {
        for (const LayoutSection& section : screen.sections) {
            for (const LayoutRow& row : section.rows) {
                Item item;
                if (const QString error = Resolve(row, item); !error.isEmpty()) {
                    problems.push_back(QStringLiteral("%1: %2").arg(QLatin1String(screen.id), error));
                }
            }
        }
    }
    problems += CheckInGameMenu();

    // Built-in game settings: each must be one a game's file may change and a screen shows, and
    // its value must read back as written (the screens compare values as text)
    const auto& by_key = Settings::values.linkage.by_key;
    for (const u64 id : Settings::GamesWithDefaults()) {
        const QString game = QStringLiteral("built-in %1").arg(id, 16, 16, QLatin1Char('0')).toUpper();
        for (const std::string_view key : Settings::GameDefaultKeys(id)) {
            const std::string name{key};
            const auto found = by_key.find(name);
            if (found == by_key.end()) {
                problems.push_back(QStringLiteral("%1: %2 is not a setting").arg(game, QString::fromStdString(name)));
                continue;
            }
            Settings::BasicSetting* setting = found->second;
            if (!QtConfig::ReadsPerGame(*setting)) {
                problems.push_back(
                    QStringLiteral("%1: %2 is not a per-game setting").arg(game, QString::fromStdString(name)));
                continue;
            }
            if (!laid_out.contains(name)) {
                problems.push_back(
                    QStringLiteral("%1: %2 is on no settings screen").arg(game, QString::fromStdString(name)));
            }
            const std::string value{*Settings::GameDefault(id, key)};
            setting->SetGlobal(false);
            setting->LoadString(value);
            const std::string back = setting->ToString();
            setting->SetGlobal(true);
            if (back != value) {
                problems.push_back(QStringLiteral("%1: %2=%3 reads back as %4")
                                       .arg(game, QString::fromStdString(name),
                                            QString::fromStdString(value), QString::fromStdString(back)));
            }
        }
    }
    return problems;
}

QStringList CheckSettingsRoundTrip() {
    QStringList problems;
    QtConfig& config = Config();
    // This writes the real qt-config.ini: only against a scratch folder that the caller named
    const QByteArray scratch = QByteArray(Common::GetJinxEnv("JINX_CHECK_SCRATCH_DIR", "EDINX_CHECK_SCRATCH_DIR"));
    if (scratch.isEmpty() ||
        !QString::fromStdString(config.GetConfigFilePath()).startsWith(QString::fromLocal8Bit(scratch))) {
        problems.push_back(QStringLiteral("refusing to write %1: set JINX_CHECK_SCRATCH_DIR to a "
                                          "scratch folder that holds the config (e.g. HOME)")
                               .arg(QString::fromStdString(config.GetConfigFilePath())));
        return problems;
    }
    auto& speed = Settings::values.speed_limit;
    auto& multicore = Settings::values.use_multi_core;
    const u16 old_speed = speed.GetValue();
    const bool old_multicore = multicore.GetValue();

    speed.LoadString("123");
    multicore.LoadString(old_multicore ? "false" : "true");
    if (!config.SaveSettingValues({&speed, &multicore})) {
        problems.push_back(QStringLiteral("saving failed"));
    }

    // Where did the keys land? Same section the desktop front end writes them to.
    QFile file(QString::fromStdString(config.GetConfigFilePath()));
    if (file.open(QIODevice::ReadOnly)) {
        QString section;
        while (!file.atEnd()) {
            const QString line = QString::fromUtf8(file.readLine()).trimmed();
            if (line.startsWith(QLatin1Char('['))) {
                section = line;
            } else if (line.startsWith(QLatin1String("speed_limit")) ||
                       line.startsWith(QLatin1String("use_multi_core"))) {
                fprintf(stderr, "ini: %s %s\n", qPrintable(section), qPrintable(line));
            }
        }
    }

    speed.LoadString("");
    multicore.LoadString("");
    config.ReloadSettingValues();
    if (speed.GetValue() != 123) {
        problems.push_back(QStringLiteral("speed_limit did not come back from the file"));
    }
    if (multicore.GetValue() == old_multicore) {
        problems.push_back(QStringLiteral("use_multi_core did not come back from the file"));
    }

    speed.LoadString(std::to_string(old_speed));
    multicore.LoadString(old_multicore ? "true" : "false");
    if (!config.SaveSettingValues({&speed, &multicore})) {
        problems.push_back(QStringLiteral("restoring failed"));
    }
    return problems;
}

namespace {

/// The lines of an ini file that start with `prefix`, as "[section] line".
QStringList IniLines(const QString& path, const QString& prefix) {
    QStringList out;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return out;
    }
    QString section;
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        if (line.startsWith(QLatin1Char('['))) {
            section = line;
        } else if (line.startsWith(prefix)) {
            out.push_back(QStringLiteral("%1 %2").arg(section, line));
        }
    }
    return out;
}

/// Rows of every screen of `model` whose source text is `source`.
std::vector<std::pair<QString, int>> RowsWithSource(SettingsModel& model, const QString& source) {
    std::vector<std::pair<QString, int>> rows;
    for (const QVariant& entry : model.sections()) {
        model.setSection(entry.toMap().value(QStringLiteral("id")).toString());
        for (int row = 0; row < model.rowCount(); ++row) {
            if (model.data(model.index(row), SettingsModel::SourceRole).toString() == source) {
                rows.emplace_back(model.section(), row);
            }
        }
    }
    return rows;
}

} // namespace

QStringList CheckPerGameRoundTrip() {
    QStringList problems;
    const std::vector<u64> games = Settings::GamesWithDefaults();
    if (games.empty()) {
        return problems;
    }
    const u64 id = games.front();
    const QString title_id = QStringLiteral("%1").arg(id, 16, 16, QLatin1Char('0')).toUpper();
    const auto config = GameProperties::OpenSettingsFile(id);
    const QString path = QString::fromStdString(config->GetConfigFilePath());
    const QByteArray scratch = QByteArray(Common::GetJinxEnv("JINX_CHECK_SCRATCH_DIR", "EDINX_CHECK_SCRATCH_DIR"));
    if (scratch.isEmpty() || !path.startsWith(QString::fromLocal8Bit(scratch))) {
        problems.push_back(QStringLiteral("refusing to write %1: set JINX_CHECK_SCRATCH_DIR").arg(path));
        return problems;
    }
    if (QFile::exists(path)) {
        problems.push_back(QStringLiteral("%1 exists already; not touching it").arg(path));
        return problems;
    }

    // A value other than the built-in one, for the first built-in key that is a switch or a list
    const std::string key{Settings::GameDefaultKeys(id).front()};
    Settings::BasicSetting* setting = Settings::values.linkage.by_key.at(key);
    const std::string built_in{*Settings::GameDefault(id, key)};
    const std::string global_before = setting->ToString();
    const std::string own = built_in == "0" ? "1" : built_in == "false" ? "true" : "0";

    SettingsModel model;
    model.setTitleId(title_id);
    const QString builtin_text = SettingsModel::tr("JiNX default for this game");
    const QString own_text = SettingsModel::tr("Set for this game");
    const size_t expected = Settings::GameDefaultKeys(id).size();
    if (const size_t shown = RowsWithSource(model, builtin_text).size(); shown != expected) {
        problems.push_back(QStringLiteral("%1 rows show the built-in value, expected %2")
                               .arg(shown).arg(expected));
    }

    if (!config->SaveGameSettingValues({{setting, own}})) {
        problems.push_back(QStringLiteral("saving the game's value failed"));
    }
    const QString prefix = QString::fromStdString(key);
    const QStringList written = IniLines(path, prefix);
    for (const QString& line : written) {
        fprintf(stderr, "game ini: %s\n", qPrintable(line));
    }
    for (const QString& want : {QStringLiteral("%1\\use_global=false"), QStringLiteral("%1\\default=false"),
                                QStringLiteral("%1=%2")}) {
        const QString line = want.contains(QLatin1String("%2")) ? want.arg(prefix, QString::fromStdString(own))
                                                                : want.arg(prefix);
        if (!std::any_of(written.begin(), written.end(), [&](const QString& l) { return l.endsWith(line); })) {
            problems.push_back(QStringLiteral("the game's file has no %1").arg(line));
        }
    }
    if (setting->ToString() != global_before || !setting->UsingGlobal()) {
        problems.push_back(QStringLiteral("saving the game's value changed the global one"));
    }

    // The screen shows the game's value now, and "Use global" goes back to the built-in one
    const auto own_rows = RowsWithSource(model, own_text);
    if (own_rows.size() != 1) {
        problems.push_back(QStringLiteral("%1 rows show a value of the game, expected 1").arg(own_rows.size()));
    } else {
        model.setSection(own_rows.front().first);
        model.useGlobal(own_rows.front().second);
        if (const size_t shown = RowsWithSource(model, builtin_text).size(); shown != expected) {
            problems.push_back(QStringLiteral("after Use global %1 rows show the built-in value, expected %2")
                                   .arg(shown).arg(expected));
        }
        const QStringList reverted = IniLines(path, prefix);
        for (const QString& line : reverted) {
            fprintf(stderr, "game ini after Use global: %s\n", qPrintable(line));
        }
        if (reverted.size() != 1 || !reverted.front().endsWith(prefix + QStringLiteral("\\use_global=true"))) {
            problems.push_back(QStringLiteral("after Use global the file still holds a value"));
        }
    }

    model.resetAll();
    if (QFile::exists(path)) {
        problems.push_back(QStringLiteral("Reset left %1").arg(path));
    }
    return problems;
}

} // namespace JinxUi
