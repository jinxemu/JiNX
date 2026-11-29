// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>
#include <vector>

#include <QCollator>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSettings>
#include <QStringBuilder>
#include <QtConcurrent/QtConcurrentRun>

#include "drive_watcher.h"
#include "frontend_common/play_time_manager.h"
#include "game_folders.h"
#include "game_launcher.h"
#include "game_library.h"
#include "common/fs/path_util.h"
#include "content_finder/content_finder.h"
#include "dialogs.h"
#include "save_sync/save_sync.h"
#include "qt_common/library_sources.h"

namespace JinxUi {

namespace {

constexpr double kMinScore = 0.03; ///< matches below this are not shown (same as Eden Android)

QSettings& Prefs() {
    static QSettings settings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("JiNX"),
                              QStringLiteral("JiNX"));
    return settings;
}

/// Jaccard similarity of the 2-letter shingles of both texts (Eden Android uses this for terms of
/// two or more letters).
double Jaccard(const QString& a, const QString& b) {
    const auto shingles = [](const QString& text) {
        std::set<QString> out;
        const QString flat = text.simplified();
        for (qsizetype i = 0; i + 2 <= flat.size(); ++i) {
            out.insert(flat.mid(i, 2));
        }
        return out;
    };
    const auto sa = shingles(a);
    const auto sb = shingles(b);
    if (sa.empty() || sb.empty()) {
        return 0.0;
    }
    size_t common = 0;
    for (const auto& s : sa) {
        common += sb.count(s);
    }
    return static_cast<double>(common) / static_cast<double>(sa.size() + sb.size() - common);
}

/// Jaro-Winkler similarity (Eden Android uses this for a one-letter term).
double JaroWinkler(const QString& a, const QString& b) {
    if (a == b) {
        return 1.0;
    }
    const qsizetype la = a.size(), lb = b.size();
    if (la == 0 || lb == 0) {
        return 0.0;
    }
    const qsizetype range = std::max<qsizetype>(std::max(la, lb) / 2 - 1, 0);
    std::vector<bool> used_a(static_cast<size_t>(la)), used_b(static_cast<size_t>(lb));
    double matches = 0;
    for (qsizetype i = 0; i < la; ++i) {
        const qsizetype from = std::max<qsizetype>(0, i - range);
        const qsizetype to = std::min(lb - 1, i + range);
        for (qsizetype j = from; j <= to; ++j) {
            if (!used_b[static_cast<size_t>(j)] && a[i] == b[j]) {
                used_a[static_cast<size_t>(i)] = used_b[static_cast<size_t>(j)] = true;
                matches += 1;
                break;
            }
        }
    }
    if (matches == 0) {
        return 0.0;
    }
    double swaps = 0;
    qsizetype k = 0;
    for (qsizetype i = 0; i < la; ++i) {
        if (used_a[static_cast<size_t>(i)]) {
            while (!used_b[static_cast<size_t>(k)]) {
                ++k;
            }
            if (a[i] != b[k]) {
                swaps += 1;
            }
            ++k;
        }
    }
    const double jaro = (matches / la + matches / lb + (matches - swaps / 2) / matches) / 3.0;
    if (jaro < 0.7) {
        return jaro;
    }
    int prefix = 0;
    while (prefix < 4 && prefix < la && prefix < lb && a[prefix] == b[prefix]) {
        ++prefix;
    }
    return jaro + 0.1 * prefix * (1.0 - jaro);
}

double Similarity(const QString& term, const QString& title) {
    return term.size() > 1 ? Jaccard(term, title) : JaroWinkler(term, title);
}

QString PlayTimeText(quint64 seconds) {
    if (seconds == 0) {
        return GameLibrary::tr("Not played yet");
    }
    const quint64 hours = seconds / 3600;
    const quint64 minutes = (seconds / 60) % 60;
    if (hours > 0) {
        return GameLibrary::tr("%1 h %2 min").arg(hours).arg(minutes);
    }
    if (minutes > 0) {
        return GameLibrary::tr("%1 min").arg(minutes);
    }
    return GameLibrary::tr("Under a minute");
}

QString IconUrl(const ScannedGame& game, const QString& revision) {
    if (game.icon.isEmpty()) {
        return {};
    }
    return QStringLiteral("image://gameicon/") % game.title_id % u'?' % revision;
}

/// How many DLC of a game are installed, switched on or not. The emulator lists all DLC of a game as
/// one entry whose version is the list of content numbers ("1, 4, 7").
int DlcCount(const QList<ScannedPatch>& dlc) {
    int count = 0;
    for (const ScannedPatch& p : dlc) {
        count += static_cast<int>(p.version.split(u',', Qt::SkipEmptyParts).size());
    }
    return count;
}

/// Runs on the pool thread. The scanner (and the core inside it) lives for the whole run.
/// Keys first, then firmware, then the games: the scanner reloads the keys (they may be on a
/// drive that came or went), its core picks the firmware, then the folders are scanned.
LibraryScan RunScan(QVector<UISettings::GameDir> dirs, const std::atomic_bool* cancel) {
    static GameScanner* scanner = new GameScanner();
    LibraryScan out;
    // The user's folders and the found ones (LibrarySources), each once
    const QList<ScannedGame> games = LibrarySources::WithoutRemoved(
        scanner->Scan(LibrarySources::ScanDirs(dirs), &out.keys_present, cancel), &out.removed);
    out.sources.keys_dir = scanner->ExternalKeysDir();
    out.sources.firmware_dir = scanner->ExternalFirmwareDir();
    out.sources.firmware_version = scanner->ExternalFirmwareVersion();
    // Setup's lines, here and not on the UI thread: finding firmware stats every drive
    out.sources.data = ContentInstall::Inspect();
    {
        namespace CF = Jinx::ContentFinder;
        const CF::Env env = CF::ProcessEnv();
        const auto found = CF::FindFirmware(
            env, CF::FindDrives(env),
            Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) / "system/Contents/registered");
        if (!found.dirs.empty()) {
            out.sources.found_firmware_dir = QString::fromStdString(found.dirs.front().string());
        }
        if (!found.zips.empty()) {
            out.sources.found_firmware_zip = QString::fromStdString(found.zips.front().string());
        }
    }
    out.sources.scanned = true;
    for (const ScannedGame& game : games) {
        LibraryEntry entry;
        const QFileInfo info(game.file);
        const QDateTime born = info.birthTime().isValid() ? info.birthTime() : info.lastModified();
        entry.added = born.toSecsSinceEpoch();
        entry.display_title = game.title.isEmpty() ? game.title_id : game.title;
        entry.lower_title = entry.display_title.toLower();
        entry.game = game;
        out.entries.append(entry);
    }
    return out;
}

} // namespace

QSettings& TouchPrefs() {
    return Prefs();
}

QList<ScannedGame> GameLibrary::scannedGames() const {
    QList<ScannedGame> out;
    out.reserve(entries.size());
    for (const LibraryEntry& e : entries) {
        out.push_back(e.game);
    }
    return out;
}

QHash<QString, QString> GameLibrary::gameFiles() const {
    QHash<QString, QString> out;
    for (const LibraryEntry& e : entries) {
        out.insert(e.game.title_id.toUpper(), e.game.file);
    }
    return out;
}

GameLibrary::GameLibrary(QObject* parent) : QAbstractListModel(parent) {
    GameFolders::instance(); // loads the configuration the scan reads
    pool.setMaxThreadCount(1);
    // The scanner's core belongs to one thread: keep that thread alive for the whole run
    pool.setExpiryTimeout(-1);
    sort_mode = std::clamp(Prefs().value(QStringLiteral("library/sort"), 0).toInt(), 0, 2);
    list_view = Prefs().value(QStringLiteral("library/list"), false).toBool();
    connect(&watcher, &QFutureWatcher<LibraryScan>::finished, this, &GameLibrary::OnScanDone);
    connect(GameLauncher::instance(), &GameLauncher::finished, this, [this] {
        ReloadPlayTimes(false);
        ShowSaveNotes();
        if (refresh_after_game) {
            refresh();
        }
    });
    // A drive came or went: its games, and keys or firmware on it, come or go with it
    connect(DriveWatcher::instance(), &DriveWatcher::changed, this, &GameLibrary::refresh);
    // Quit or Steam's exit signal during a scan must not wait for the scan to finish
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, [this] {
        quitting = true;
        cancel_flag = true;
    });
}

GameLibrary::~GameLibrary() {
    watcher.waitForFinished();
}

int GameLibrary::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(shown.size());
}

QVariant GameLibrary::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= shown.size()) {
        return {};
    }
    const LibraryEntry& e = entries[shown[index.row()]];
    switch (role) {
    case TitleIdRole:
        return e.game.title_id;
    case TitleRole:
        return e.display_title;
    case VersionRole:
        return e.game.version;
    case IconRole:
        // The revision makes QML load the icon again after a rescan wrote a new file
        return IconUrl(e.game, revision);
    case PlayTimeRole:
        return PlayTimeText(e.play_time);
    case FirmwareMissingRole:
        return e.game.requires_firmware;
    default:
        return {};
    }
}

QHash<int, QByteArray> GameLibrary::roleNames() const {
    return {{TitleIdRole, "titleId"},       {TitleRole, "title"},
            {VersionRole, "version"},       {IconRole, "icon"},
            {PlayTimeRole, "playTime"},     {FirmwareMissingRole, "firmwareMissing"}};
}

void GameLibrary::setSearchText(const QString& text) {
    if (search == text) {
        return;
    }
    search = text;
    emit searchTextChanged();
    Rebuild();
}

void GameLibrary::setSortMode(int mode) {
    mode = std::clamp(mode, 0, 2);
    if (sort_mode == mode) {
        return;
    }
    sort_mode = mode;
    Prefs().setValue(QStringLiteral("library/sort"), mode);
    emit sortModeChanged();
    Rebuild();
}

void GameLibrary::nextSort() {
    setSortMode((sort_mode + 1) % 3);
}

QString GameLibrary::sortName() const {
    switch (sort_mode) {
    case 1:
        return tr("Most played");
    case 2:
        return tr("Recently added");
    default:
        return tr("A to Z");
    }
}

void GameLibrary::setListView(bool list) {
    if (list_view == list) {
        return;
    }
    list_view = list;
    Prefs().setValue(QStringLiteral("library/list"), list);
    emit listViewChanged();
}

QString GameLibrary::FoldersSignature() const {
    QString sig;
    for (const auto& dir : UISettings::values.game_dirs) {
        sig += QString::fromStdString(dir.path) + (dir.deep_scan ? u'+' : u'-') + u'\n';
    }
    // Finding games on or off, hidden found folders and removed games change the list too
    sig += LibrarySources::AutoFoldersEnabled() ? QStringLiteral("auto\n") : QStringLiteral("-\n");
    sig += LibrarySources::HiddenAutoFolders().join(u'\n') + u'\n';
    sig += LibrarySources::RemovedGames().join(u'\n');
    return sig;
}

void GameLibrary::removeGame(const QString& titleId) {
    const LibraryEntry* e = Find(titleId);
    if (!e) {
        return;
    }
    LibrarySources::SetGameRemoved(e->game.file, true);
    refresh();
}

void GameLibrary::restoreGame(const QString& file) {
    LibrarySources::SetGameRemoved(file, false);
    refresh();
}

void GameLibrary::refreshIfNeeded() {
    if (!is_loaded || scanned_folders != FoldersSignature()) {
        refresh();
    }
}

void GameLibrary::refresh() {
    if (GameLauncher::instance()->running()) {
        refresh_after_game = true;
        return;
    }
    refresh_after_game = false;
    if (is_scanning) {
        rescan_pending = true; // run once more when this scan is done
        return;
    }
    cancel_flag = false;
    scanned_folders = FoldersSignature();
    is_scanning = true;
    emit scanningChanged();
    watcher.setFuture(QtConcurrent::run(&pool, RunScan, UISettings::values.game_dirs,
                                         static_cast<const std::atomic_bool*>(&cancel_flag)));
}

void GameLibrary::cancelScan() {
    cancel_flag = true;
}

void GameLibrary::OnScanDone() {
    LibraryScan result = watcher.result();
    if (cancel_flag) {
        // Cancelled: the partial result is dropped and the old list stays
        is_scanning = false;
        cancel_flag = false;
        emit scanningChanged();
        if (!quitting && !pending_launch.isEmpty()) {
            const QString id = std::exchange(pending_launch, QString{});
            launch(id, pending_global);
        }
        return;
    }
    keys_present = result.keys_present;
    entries = std::move(result.entries);
    removed_games = std::move(result.removed);
    sources_in_use = std::move(result.sources);
    by_id.clear();
    for (int i = 0; i < entries.size(); ++i) {
        by_id.insert(entries[i].game.title_id, i);
    }
    revision = QString::number(QDateTime::currentSecsSinceEpoch());
    is_scanning = false;
    is_loaded = true;
    ReloadPlayTimes(true);
    emit scanningChanged();
    emit scanFinished();
    GameFolders::instance()->NotifyHiddenGames();
    ShowSaveNotes();
    if (rescan_pending) {
        rescan_pending = false;
        refresh();
    }
}

void GameLibrary::reloadPlayTimes() {
    ReloadPlayTimes(false);
}

void GameLibrary::ReloadPlayTimes(bool rebuild) {
    // A running game owns the file; the game ending reloads it
    if (GameLauncher::instance()->running()) {
        return;
    }
    const auto database = PlayTime::PlayTimeManager::ReadDatabase();
    for (LibraryEntry& e : entries) {
        const auto it = database.find(e.game.title_id.toULongLong(nullptr, 16));
        e.play_time = it != database.end() ? it->second : 0;
    }
    if (rebuild || (sort_mode == 1 && search.simplified().isEmpty())) {
        Rebuild();
    } else if (!shown.isEmpty()) {
        emit dataChanged(index(0), index(static_cast<int>(shown.size()) - 1), {PlayTimeRole});
    }
}

void GameLibrary::Rebuild() {
    beginResetModel();
    shown.clear();
    const QString term = search.simplified().toLower();
    std::vector<double> score(static_cast<size_t>(entries.size()), 1.0);
    for (int i = 0; i < entries.size(); ++i) {
        if (!term.isEmpty()) {
            score[static_cast<size_t>(i)] = Similarity(term, entries[i].lower_title);
            if (score[static_cast<size_t>(i)] <= kMinScore) {
                continue;
            }
        }
        shown.append(i);
    }
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    const auto by_title = [&](int a, int b) {
        return collator.compare(entries[a].display_title, entries[b].display_title) < 0;
    };
    std::stable_sort(shown.begin(), shown.end(), [&](int a, int b) {
        if (!term.isEmpty() && score[static_cast<size_t>(a)] != score[static_cast<size_t>(b)]) {
            return score[static_cast<size_t>(a)] > score[static_cast<size_t>(b)];
        }
        if (term.isEmpty() && sort_mode == 1 && entries[a].play_time != entries[b].play_time) {
            return entries[a].play_time > entries[b].play_time;
        }
        if (term.isEmpty() && sort_mode == 2 && entries[a].added != entries[b].added) {
            return entries[a].added > entries[b].added;
        }
        return by_title(a, b);
    });
    endResetModel();
    emit countChanged();
}

void GameLibrary::ShowSaveNotes() {
    if (GameLauncher::instance()->running()) {
        return; // the runner may be writing a note right now; the game ending shows it
    }
    constexpr auto kSeen = "library/saveNotesSeen";
    const std::filesystem::path file =
        Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir) / "save-notes.json";
    const qulonglong seen = Prefs().value(QLatin1String(kSeen), 0).toULongLong();
    const auto read = Jinx::SaveSync::ReadNotes(file, seen);
    if (read.end != seen) {
        // Seen once it is shown: a note never comes back
        Prefs().setValue(QLatin1String(kSeen), static_cast<qulonglong>(read.end));
        Prefs().sync();
    }
    if (read.notes.empty()) {
        return;
    }
    const auto q = [](const std::string& text) { return QString::fromStdString(text); };
    QStringList lines;
    for (const auto& n : read.notes) {
        const QString id = q(n.title);
        QString name = id;
        for (const LibraryEntry& e : entries) {
            if (e.game.title_id.compare(id, Qt::CaseInsensitive) == 0) {
                name = e.display_title;
                break;
            }
        }
        const QString kept = q(n.backup.empty() ? n.replaced : n.backup);
        if (n.result == "copied") {
            lines << (kept.isEmpty()
                          ? tr("%1: the save from %2 is now on %3.").arg(name, q(n.from_where), q(n.to_where))
                          : tr("%1: a newer save from %2 replaced the one on %3. The old one is kept "
                               "in %4.")
                                .arg(name, q(n.from_where), q(n.to_where), kept));
        } else if (n.from_where.empty()) {
            lines << tr("%1: the save on %2 could not be read (%3). It was left as it is.")
                         .arg(name, q(n.to_where), q(n.error));
        } else {
            lines << tr("%1: a newer save on %2 could not be brought to %3 (%4). Nothing was "
                        "lost; the game used the save on %3.")
                         .arg(name, q(n.from_where), q(n.to_where), q(n.error));
        }
    }
    constexpr int kShown = 5;
    if (lines.size() > kShown) {
        const int more = static_cast<int>(lines.size()) - kShown;
        lines = lines.mid(0, kShown);
        lines << tr("and %n more", "", more);
    }
    Dialogs::instance()->showMessage(tr("Saves brought up to date"), lines.join(QStringLiteral("\n\n")));
}

const LibraryEntry* GameLibrary::Find(const QString& title_id) const {
    const auto it = by_id.find(title_id);
    return it == by_id.end() ? nullptr : &entries[it.value()];
}

QString GameLibrary::problem(const QString& titleId) {
    const LibraryEntry* e = Find(titleId);
    if (!e) {
        return tr("This game is not in the list any more.");
    }
    if (!QFile::exists(e->game.file)) {
        refresh();
        return tr("The file of this game is gone. The list is updating.");
    }
    return {};
}

bool GameLibrary::needsFirmware(const QString& titleId) const {
    const LibraryEntry* e = Find(titleId);
    return e && e->game.requires_firmware;
}

void GameLibrary::rememberFocus(const QString& titleId) {
    focus_id = titleId;
}

QString GameLibrary::takeFocusId() {
    return std::exchange(focus_id, QString{});
}

QString GameLibrary::titleIdAt(int row) const {
    return row >= 0 && row < shown.size() ? entries[shown[row]].game.title_id : QString{};
}

int GameLibrary::indexOf(const QString& titleId) const {
    for (int row = 0; row < shown.size(); ++row) {
        if (entries[shown[row]].game.title_id == titleId) {
            return row;
        }
    }
    return -1;
}

bool GameLibrary::launch(const QString& titleId, bool globalConfig) {
    const LibraryEntry* e = Find(titleId);
    if (!e) {
        return false;
    }
    if (is_scanning) {
        // Not while the core is busy scanning: stop the scan, then start the game
        pending_launch = titleId;
        pending_global = globalConfig;
        cancel_flag = true;
        return true;
    }
    focus_id = titleId; // the list gives the focus back to this game afterwards
    return GameLauncher::instance()->start(e->game.file, globalConfig, titleId);
}

QVariantMap GameLibrary::detail(const QString& titleId) const {
    const LibraryEntry* e = Find(titleId);
    if (!e) {
        return {};
    }
    const auto patches = [](const QList<ScannedPatch>& list) {
        QStringList out;
        for (const auto& p : list) {
            out << (p.enabled ? p.version : GameLibrary::tr("%1 (off)").arg(p.version));
        }
        return out;
    };
    return {{QStringLiteral("title"), e->display_title},
            {QStringLiteral("titleId"), e->game.title_id},
            {QStringLiteral("version"), e->game.version},
            {QStringLiteral("format"), e->game.format.toUpper()},
            {QStringLiteral("file"), e->game.file},
            {QStringLiteral("icon"), IconUrl(e->game, revision)},
            {QStringLiteral("playTime"), PlayTimeText(e->play_time)},
            {QStringLiteral("updates"), patches(e->game.updates)},
            {QStringLiteral("dlc"), patches(e->game.dlc)},
            {QStringLiteral("firmwareMissing"), e->game.requires_firmware}};
}

QVariantMap GameLibrary::card(const QString& titleId) const {
    const LibraryEntry* e = nullptr;
    for (const QString& id : {titleId, focus_id}) {
        if (!id.isEmpty() && indexOf(id) >= 0) {
            e = Find(id);
            break;
        }
    }
    if (!e && !shown.isEmpty()) {
        e = &entries[shown.first()];
    }
    if (!e) {
        return {};
    }
    return {{QStringLiteral("titleId"), e->game.title_id},
            {QStringLiteral("title"), e->display_title},
            {QStringLiteral("icon"), IconUrl(e->game, revision)},
            {QStringLiteral("version"), e->game.version},
            {QStringLiteral("dlcCount"), DlcCount(e->game.dlc)}};
}

LibraryLayout GameLibrary::Layout(int width, qreal target) {
    LibraryLayout out;
    // The column count the grid had before the card; its cells keep their size
    const int all = std::max(1, static_cast<int>(std::floor(width / (target * 3.2))));
    out.cell = width / all;
    if (all - 2 >= 2) {
        out.columns = all - 2;
        out.beside = true;
        out.card_width = width - out.columns * out.cell;
    } else {
        // Too narrow for two columns beside the card: the card becomes a strip above the grid
        out.columns = all;
        out.beside = false;
        out.card_width = width;
    }
    return out;
}

QVariantMap GameLibrary::layout(qreal width, qreal target) const {
    const LibraryLayout l = Layout(static_cast<int>(width), target);
    return {{QStringLiteral("columns"), l.columns},
            {QStringLiteral("cell"), l.cell},
            {QStringLiteral("beside"), l.beside},
            {QStringLiteral("cardWidth"), l.card_width}};
}

QStringList GameLibrary::CheckRules() {
    QStringList problems;
    // Layout: 1280 x 800 at scale 1 (content 1232 px, target 64): 6 columns before, 4 now, and the
    // card is as wide as the two given up
    const LibraryLayout wide = Layout(1232, 64);
    if (wide.columns != 4 || !wide.beside || wide.cell != 1232 / 6 || wide.card_width < 2 * wide.cell ||
        wide.columns * wide.cell + wide.card_width != 1232) {
        problems << QStringLiteral("library: layout at 1232 px is %1 columns of %2, card %3")
                        .arg(wide.columns).arg(wide.cell).arg(wide.card_width);
    }
    for (int width = 100; width <= 4000; width += 37) {
        const LibraryLayout l = Layout(width, 64);
        const int before = std::max(1, static_cast<int>(std::floor(width / (64 * 3.2))));
        const bool ok = l.beside ? l.columns == before - 2 && l.columns >= 2
                                 : l.columns == before && before - 2 < 2;
        if (!ok || l.cell != width / before) {
            problems << QStringLiteral("library: layout at %1 px breaks the rule (%2 columns, %3)")
                            .arg(width)
                            .arg(l.columns)
                            .arg(QLatin1String(l.beside ? "beside" : "strip"));
            break;
        }
    }
    // DLC count: every installed content number, switched on or not
    const int dlc = DlcCount({{QStringLiteral("1, 4, 12"), true}, {QStringLiteral("2"), false}});
    if (dlc != 4 || DlcCount({}) != 0) {
        problems << QStringLiteral("library: DLC count is %1, expected 4").arg(dlc);
    }
    // What the user reads: "Manage Data" and "Game Settings", never the old names
    const QString dir = QStringLiteral(":/qt/qml/JiNX/UI/");
    const struct {
        const char* file;
        const char* must;
    } texts[] = {
        {"ScreenLibrary.qml", "qsTr(\"Manage Data\")"},
        {"ScreenManageData.qml", "qsTr(\"Manage Data\")"},
        {"ScreenGameProperties.qml", "qsTr(\"Game Settings\")"},
        {"GameDetailCard.qml", "qsTr(\"Settings\")"},
        {"GameDetailCard.qml", "qsTr(\"Version: %1 | DLC: %2\")"},
    };
    for (const auto& t : texts) {
        QFile file(dir + QLatin1String(t.file));
        if (!file.open(QIODevice::ReadOnly)) {
            problems << QStringLiteral("library: %1 is not in the resources").arg(QLatin1String(t.file));
            continue;
        }
        if (!QString::fromUtf8(file.readAll()).contains(QLatin1String(t.must))) {
            problems << QStringLiteral("library: %1 does not say %2")
                            .arg(QLatin1String(t.file), QLatin1String(t.must));
        }
    }
    static const QRegularExpression kOld(
        QStringLiteral("qsTr\\(\"[^\"]*(Manage data|[Gg]ame properties|properties screen)"));
    QDirIterator it(dir, {QStringLiteral("*.qml")}, QDir::Files);
    while (it.hasNext()) {
        QFile file(it.next());
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QRegularExpressionMatch old = kOld.match(QString::fromUtf8(file.readAll()));
        if (old.hasMatch()) {
            problems << QStringLiteral("library: %1 still shows %2").arg(it.fileName(), old.captured(1));
        }
    }
    return problems;
}

} // namespace JinxUi
