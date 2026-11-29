// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <system_error>
#include <vector>

#include <fmt/format.h>
#include <QFutureWatcher>
#include <QRegularExpression>
#include <QtConcurrent/QtConcurrentRun>

#include "common/fs/fs_util.h"
#include "common/fs/path_util.h"
#include "common/settings.h"
#include "common/stb.h"
#include "common/steam_account.h"
#include "common/string_util.h"
#include "common/swap.h"
#include "core/file_sys/content_archive.h"
#include "core/file_sys/registered_cache.h"
#include "core/file_sys/romfs.h"
#include "core/file_sys/vfs/vfs_real.h"
#include "core/hle/service/acc/profile_manager.h"
#include "core/hle/service/acc/steam_profile.h"
#include "dialogs.h"
#include "file_picker.h"
#include "frontend_common/data_manager.h"
#include "game_launcher.h"
#include "game_properties.h"
#include "profiles.h"
#include "qt_common/config/qt_config.h"
#include "save_data.h"
#include "ui_config.h"

namespace JinxUi {

namespace fs = std::filesystem;
using Service::Account::ProfileManager;

namespace {

constexpr int AvatarSize = 256;

fs::path ProfilesFile() {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) /
           "system/save/8000000000000010/su/avators/profiles.dat";
}

bool HasProfilesFile() {
    std::error_code ec;
    return fs::is_regular_file(ProfilesFile(), ec);
}

QString NameOf(const ProfileManager& manager, const Common::UUID& uuid) {
    Service::Account::ProfileBase base{};
    if (!manager.GetProfileBase(uuid, base)) {
        return {};
    }
    return QString::fromStdString(Common::StringFromFixedZeroTerminatedBuffer(
        reinterpret_cast<const char*>(base.username.data()), base.username.size()));
}

/// What Steam left on this machine: the account that started JiNX and every account that
/// signed in here, as the profile UUID each one gets.
struct SteamInfo {
    std::optional<Common::Steam::LaunchAccount> launch;
    Common::UUID launch_uuid{};
    std::vector<std::pair<Common::UUID, QString>> accounts;

    QString AccountName(const Common::UUID& uuid) const {
        for (const auto& [id, name] : accounts) {
            if (id == uuid) {
                return name;
            }
        }
        return {};
    }
};

SteamInfo ReadSteam() {
    SteamInfo info;
    info.launch = Common::Steam::ResolveLaunchAccount(Common::Steam::ProcessEnv);
    if (info.launch) {
        info.launch_uuid = Common::Steam::ProfileUuidForSteamId(info.launch->steam_id);
        info.accounts.emplace_back(info.launch_uuid,
                                   QString::fromStdString(info.launch->persona_name));
    }
    for (const fs::path& root : Common::Steam::SteamRoots(Common::Steam::ProcessEnv)) {
        std::ifstream in(root / "config" / "loginusers.vdf", std::ios::binary);
        const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        for (const auto& user : Common::Steam::ParseLoginUsersVdf(text)) {
            const auto uuid = Common::Steam::ProfileUuidForSteamId(user.steam_id);
            if (info.AccountName(uuid).isEmpty()) {
                info.accounts.emplace_back(uuid, QString::fromStdString(user.persona_name));
            }
        }
    }
    return info;
}

/// The profile index the `current_user` setting names, as the emulator reads it.
std::optional<Common::UUID> ChosenUser(const ProfileManager& manager) {
    const auto index = static_cast<std::size_t>(
        std::clamp<int>(Settings::values.current_user.GetValue(), 0,
                        static_cast<int>(Service::Account::MAX_USERS) - 1));
    if (manager.UserExistsIndex(index)) {
        return manager.GetUser(index);
    }
    return manager.GetUser(0);
}

bool SaveCurrentUser(const ProfileManager& manager, const Common::UUID& uuid) {
    const auto index = manager.GetUserIndex(uuid);
    if (!index) {
        return false;
    }
    Settings::values.current_user = static_cast<s32>(*index);
    return Config().SaveSettingValues({&Settings::values.current_user});
}

/// Yaz0 (the firmware's avatar archives). Bounded: bad input gives an empty or short result.
std::vector<u8> DecompressYaz0(const std::vector<u8>& input) {
    if (input.size() < 16 || input[0] != 'Y' || input[1] != 'a' || input[2] != 'z' ||
        input[3] != '0') {
        return {};
    }
    const u32 length = (u32{input[4]} << 24) | (u32{input[5]} << 16) | (u32{input[6]} << 8) |
                       u32{input[7]};
    if (length > 16 * 1024 * 1024) {
        return {};
    }
    std::vector<u8> out(length);
    std::size_t in = 16;
    std::size_t pos = 0;
    u8 header = 0;
    int bits = 0;
    while (pos < length && in < input.size()) {
        if (bits == 0) {
            header = input[in++];
            bits = 8;
            continue;
        }
        const bool literal = (header & 0x80) != 0;
        header = static_cast<u8>(header << 1);
        --bits;
        if (literal) {
            if (in >= input.size()) {
                break;
            }
            out[pos++] = input[in++];
            continue;
        }
        if (in + 1 >= input.size()) {
            break;
        }
        const u8 b1 = input[in++];
        const u8 b2 = input[in++];
        const std::size_t dist = ((std::size_t{b1} & 0xF) << 8 | b2) + 1;
        std::size_t count = b1 >> 4;
        if (count == 0) {
            if (in >= input.size()) {
                break;
            }
            count = std::size_t{input[in++]} + 0x12;
        } else {
            count += 2;
        }
        if (dist > pos) {
            return {};
        }
        for (std::size_t i = 0; i < count && pos < length; ++i, ++pos) {
            out[pos] = out[pos - dist];
        }
    }
    return pos == length ? out : std::vector<u8>{};
}

std::mutex avatar_mutex;
std::vector<QImage> firmware_avatars; ///< guarded by avatar_mutex

struct AvatarLoad {
    std::vector<QImage> images;
    QString error;
};

/// The firmware's avatar archive (data title 010000000000080A), read straight from the NAND.
AvatarLoad LoadFirmwareAvatars() {
    constexpr u64 AvatarImageDataId = 0x010000000000080AULL;
    AvatarLoad out;
    auto vfs = std::make_shared<FileSys::RealVfsFilesystem>();
    const auto registered =
        Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) / "system/Contents/registered";
    auto dir = vfs->OpenDirectory(Common::FS::PathToUTF8String(registered), FileSys::OpenMode::Read);
    if (!dir) {
        out.error = QObject::tr("No firmware is installed. Install it in Manage Data to use its pictures.");
        return out;
    }
    FileSys::RegisteredCache cache(dir);
    const auto nca = cache.GetEntry(AvatarImageDataId, FileSys::ContentRecordType::Data);
    const auto romfs = nca ? nca->GetRomFS() : nullptr;
    const auto extracted = romfs ? FileSys::ExtractRomFS(romfs) : nullptr;
    const auto chara = extracted ? extracted->GetSubdirectory("chara") : nullptr;
    if (!chara) {
        out.error = QObject::tr("The firmware's pictures could not be read. Check that the keys "
                                "match the firmware.");
        return out;
    }
    for (const auto& file : chara->GetFiles()) {
        if (file->GetExtension() != "szs") {
            continue;
        }
        const auto pixels = DecompressYaz0(file->ReadAllBytes());
        if (pixels.size() != static_cast<std::size_t>(AvatarSize * AvatarSize * 4)) {
            continue;
        }
        QImage image(pixels.data(), AvatarSize, AvatarSize, QImage::Format_RGBA8888);
        // On white, like the Switch home menu draws them
        QImage flat(AvatarSize, AvatarSize, QImage::Format_RGB888);
        flat.fill(Qt::white);
        for (int y = 0; y < AvatarSize; ++y) {
            const uchar* src = image.constScanLine(y);
            uchar* dst = flat.scanLine(y);
            for (int x = 0; x < AvatarSize; ++x) {
                const int a = src[x * 4 + 3];
                for (int c = 0; c < 3; ++c) {
                    dst[x * 3 + c] = static_cast<uchar>((src[x * 4 + c] * a + 255 * (255 - a)) / 255);
                }
            }
        }
        out.images.push_back(flat);
    }
    if (out.images.empty()) {
        out.error = QObject::tr("The firmware has no avatar pictures.");
    }
    return out;
}

void AppendBytes(void* context, void* data, int size) {
    auto* out = static_cast<std::vector<u8>*>(context);
    const auto* bytes = static_cast<const u8*>(data);
    out->insert(out->end(), bytes, bytes + size);
}

/// Writes a 256 x 256 RGB picture as the profile's JPEG: temporary file, flush, rename.
bool WritePicture(const QImage& image, const fs::path& destination) {
    const QImage rgb = image.convertToFormat(QImage::Format_RGB888)
                           .scaled(AvatarSize, AvatarSize, Qt::IgnoreAspectRatio,
                                   Qt::SmoothTransformation);
    std::vector<u8> packed(static_cast<std::size_t>(AvatarSize * AvatarSize * 3));
    for (int y = 0; y < AvatarSize; ++y) {
        std::memcpy(packed.data() + static_cast<std::size_t>(y) * AvatarSize * 3,
                    rgb.constScanLine(y), AvatarSize * 3);
    }
    std::vector<u8> jpeg;
    if (!stbi_write_jpg_to_func(AppendBytes, &jpeg, AvatarSize, AvatarSize, 3, packed.data(), 90)) {
        return false;
    }
    std::error_code ec;
    fs::create_directories(destination.parent_path(), ec);
    const fs::path temp = fs::path{destination}.concat(".tmp");
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out.write(reinterpret_cast<const char*>(jpeg.data()),
                       static_cast<std::streamsize>(jpeg.size())) ||
            !out.flush()) {
            return false;
        }
    }
    Zip::SyncPath(QString::fromStdString(Common::FS::PathToUTF8String(temp)));
    fs::rename(temp, destination, ec);
    return !ec;
}

QString SummaryText(const Common::UUID& uuid) {
    const SaveData::Summary summary = SaveData::UserSummary(uuid);
    if (summary.games == 0) {
        return QObject::tr("No saves");
    }
    return QObject::tr("Saves of %n game(s), %1", "", summary.games)
        .arg(QString::fromStdString(FrontendCommon::DataManager::ReadableBytesSize(summary.bytes)));
}

} // namespace

struct Profiles::Pending {
    enum class Step { Name, IdChoice, IdText, Rename, Remove };
    Step step = Step::Name;
    int id = 0;
    QString uuid;
    QString name;
};

Profiles::Profiles(QObject* parent) : QObject(parent) {
    connect(Dialogs::instance(), &Dialogs::edited, this, &Profiles::OnEdited);
    connect(Dialogs::instance(), &Dialogs::answered, this, &Profiles::OnAnswered);
    connect(FilePicker::instance(), &FilePicker::picked, this, &Profiles::OnPicked);
    // A game launch may have made the Steam account's profile
    connect(GameLauncher::instance(), &GameLauncher::runningChanged, this, [this] {
        if (!GameLauncher::instance()->running()) {
            refresh();
        }
    });
}

Profiles::~Profiles() = default;

int Profiles::firmwareAvatarCount() const {
    std::scoped_lock lock(avatar_mutex);
    return static_cast<int>(firmware_avatars.size());
}

Common::UUID Profiles::ParseUuid(const QString& text) {
    QString hex = text.trimmed();
    hex.remove(QLatin1Char('-'));
    static const QRegularExpression pattern(QStringLiteral("^[0-9A-Fa-f]{32}$"));
    if (!pattern.match(hex).hasMatch()) {
        return Common::InvalidUUID;
    }
    return Common::UUID{hex.toLower().toStdString()};
}

std::optional<Common::UUID> Profiles::CurrentUser() {
    if (!HasProfilesFile()) {
        return std::nullopt;
    }
    Config();
    const ProfileManager manager;
    if (const auto launch = Common::Steam::ResolveLaunchAccount(Common::Steam::ProcessEnv)) {
        const auto uuid = Common::Steam::ProfileUuidForSteamId(launch->steam_id);
        if (manager.UserExists(uuid)) {
            return uuid;
        }
    }
    return ChosenUser(manager);
}

QString Profiles::currentUuid() const {
    const auto uuid = CurrentUser();
    return uuid ? QString::fromStdString(uuid->FormattedString()) : QString{};
}

void Profiles::refresh() {
    Config().ReloadSettingValues(); // the emulator may have changed current_user
    const SteamInfo steam = ReadSteam();
    user_list.clear();
    std::size_t count = 0;
    bool launch_exists = false;
    if (HasProfilesFile()) {
        const ProfileManager manager;
        count = manager.GetUserCount();
        launch_exists = steam.launch && manager.UserExists(steam.launch_uuid);
        const auto chosen = ChosenUser(manager);
        const Common::UUID current = launch_exists ? steam.launch_uuid : chosen.value_or(Common::InvalidUUID);
        for (const auto& uuid : manager.GetAllUsers()) {
            if (uuid.IsInvalid()) {
                continue;
            }
            const QString id = QString::fromStdString(uuid.FormattedString());
            const QString steam_name = steam.AccountName(uuid);
            QVariantMap map;
            map.insert(QStringLiteral("uuid"), id);
            map.insert(QStringLiteral("name"), NameOf(manager, uuid));
            map.insert(QStringLiteral("avatar"),
                       QStringLiteral("image://profileavatar/user/%1/%2").arg(id).arg(picture_rev));
            map.insert(QStringLiteral("current"), uuid == current);
            map.insert(QStringLiteral("steamName"), steam_name);
            map.insert(QStringLiteral("launch"), steam.launch && uuid == steam.launch_uuid);
            map.insert(QStringLiteral("editable"), steam_name.isEmpty());
            map.insert(QStringLiteral("saves"), SummaryText(uuid));
            user_list.push_back(map);
        }
    }

    // Keep a slot for the Steam account's own profile while it does not exist yet
    const std::size_t limit = Service::Account::MAX_USERS - (steam.launch && !launch_exists ? 1 : 0);
    can_add = count < limit;
    add_hint = can_add ? QString{}
               : count >= Service::Account::MAX_USERS
                   ? tr("All 8 profiles are used. Delete one to add another.")
                   : tr("The last free slot is kept for your Steam account's profile.");
    if (!steam.launch) {
        steam_note.clear();
    } else {
        const QString persona = QString::fromStdString(steam.launch->persona_name);
        if (launch_exists) {
            steam_note = tr("Started from Steam as %1. Games always use the profile marked "
                            "Steam; JiNX selects it each time a game starts.").arg(persona);
        } else if (count >= Service::Account::MAX_USERS) {
            steam_note = tr("Started from Steam as %1. JiNX makes a profile for this account "
                            "when a game starts, but all 8 profiles are used. Delete one to make "
                            "room.").arg(persona);
        } else {
            steam_note = tr("Started from Steam as %1. JiNX makes a profile for this account "
                            "when a game starts, and games use it.").arg(persona);
        }
    }
    ++rev;
    emit changed();
}

QVariantMap Profiles::user(const QString& uuid) const {
    for (const QVariant& entry : user_list) {
        const QVariantMap map = entry.toMap();
        if (map.value(QStringLiteral("uuid")).toString() == uuid) {
            return map;
        }
    }
    return {};
}

void Profiles::select(const QString& uuid) {
    const QVariantMap map = user(uuid);
    if (map.isEmpty() || map.value(QStringLiteral("current")).toBool() ||
        GameProperties::RefuseWhileRunning()) {
        return;
    }
    const SteamInfo steam = ReadSteam();
    if (steam.launch) {
        Dialogs::instance()->showMessage(
            tr("Steam chooses the profile"),
            tr("Games started by the Steam account %1 always use its own profile. To play as %2, "
               "start JiNX from that profile's Steam account, or from outside Steam.")
                .arg(QString::fromStdString(steam.launch->persona_name),
                     map.value(QStringLiteral("name")).toString()));
        return;
    }
    const ProfileManager manager;
    if (!SaveCurrentUser(manager, ParseUuid(uuid))) {
        Dialogs::instance()->showMessage(tr("Cannot change the profile"),
                                         tr("The settings file could not be saved."));
    }
    refresh();
}

void Profiles::add() {
    if (GameProperties::RefuseWhileRunning()) {
        return;
    }
    refresh();
    if (!can_add) {
        Dialogs::instance()->showMessage(tr("No free profile slot"), add_hint);
        return;
    }
    pending = std::make_unique<Pending>();
    pending->step = Pending::Step::Name;
    pending->id = Dialogs::instance()->askText(tr("New profile"), tr("Name, 1 to 32 characters."),
                                               QString{});
}

void Profiles::rename(const QString& uuid) {
    const QVariantMap map = user(uuid);
    if (map.isEmpty() || !Editable(ParseUuid(uuid), tr("name")) ||
        GameProperties::RefuseWhileRunning()) {
        return;
    }
    pending = std::make_unique<Pending>();
    pending->step = Pending::Step::Rename;
    pending->uuid = uuid;
    pending->id = Dialogs::instance()->askText(tr("Profile name"), tr("1 to 32 characters."),
                                               map.value(QStringLiteral("name")).toString());
}

void Profiles::remove(const QString& uuid) {
    const QVariantMap map = user(uuid);
    if (map.isEmpty() || GameProperties::RefuseWhileRunning()) {
        return;
    }
    const QString name = map.value(QStringLiteral("name")).toString();
    if (map.value(QStringLiteral("launch")).toBool()) {
        Dialogs::instance()->showMessage(
            tr("This is your Steam profile"),
            tr("JiNX started from the Steam account %1, which uses %2. It would make the profile "
               "again at the next game start.").arg(map.value(QStringLiteral("steamName")).toString(), name));
        return;
    }
    if (user_list.size() <= 1) {
        Dialogs::instance()->showMessage(tr("Cannot delete the last profile"),
                                         tr("Games need at least one profile."));
        return;
    }
    QString text = tr("%1 is removed. Its saves (%2) stay on the disk, but no game can reach them "
                      "until a profile with the same ID is added again (Add profile, then Type an "
                      "ID: %3). Export them first if you want a copy.")
                       .arg(name, map.value(QStringLiteral("saves")).toString(), uuid);
    if (!map.value(QStringLiteral("steamName")).toString().isEmpty()) {
        text += QLatin1Char(' ') + tr("JiNX makes it again when %1 starts a game from Steam.")
                                       .arg(map.value(QStringLiteral("steamName")).toString());
    }
    pending = std::make_unique<Pending>();
    pending->step = Pending::Step::Remove;
    pending->uuid = uuid;
    pending->id = Dialogs::instance()->askConfirm(tr("Delete %1?").arg(name), text, tr("Delete"),
                                                  tr("Keep"));
}

void Profiles::OnAnswered(int id, bool accepted) {
    if (!pending || pending->id != id || pending->step != Pending::Step::Remove) {
        return;
    }
    const std::unique_ptr<Pending> done = std::move(pending);
    if (!accepted || GameProperties::RefuseWhileRunning()) {
        return;
    }
    const Common::UUID uuid = ParseUuid(done->uuid);
    Config().ReloadSettingValues();
    ProfileManager manager;
    const auto chosen = ChosenUser(manager);
    if (!manager.RemoveUser(uuid)) {
        Dialogs::instance()->showMessage(tr("Cannot delete the profile"),
                                         tr("It is not in the profile list any more."));
        refresh();
        return;
    }
    // The setting is an index; keep it on the same profile, or move it off the deleted one
    Common::UUID keep = chosen && *chosen != uuid ? *chosen : Common::InvalidUUID;
    if (keep.IsInvalid()) {
        const SteamInfo steam = ReadSteam();
        keep = steam.launch && manager.UserExists(steam.launch_uuid) ? steam.launch_uuid
                                                                    : manager.GetUser(0).value_or(keep);
    }
    if (keep.IsValid() && !SaveCurrentUser(manager, keep)) {
        Dialogs::instance()->showMessage(tr("Profile deleted"),
                                         tr("The settings file could not be saved, so check which "
                                            "profile is selected."));
    }
    refresh();
}

void Profiles::OnEdited(int id, const QVariant& value) {
    if (!pending || pending->id != id) {
        return;
    }
    if (!value.isValid()) {
        pending.reset(); // cancelled: nothing changes
        return;
    }
    Dialogs* dialogs = Dialogs::instance();
    switch (pending->step) {
    case Pending::Step::Name:
    case Pending::Step::Rename: {
        const QString name = QString::fromStdString(
            Common::Steam::TruncateUtf8(value.toString().trimmed().toStdString(),
                                        Service::Account::profile_username_size));
        if (name.isEmpty()) {
            pending.reset();
            dialogs->showMessage(tr("No name"), tr("A profile needs a name."));
            return;
        }
        if (pending->step == Pending::Step::Rename) {
            const std::unique_ptr<Pending> done = std::move(pending);
            if (GameProperties::RefuseWhileRunning()) {
                return;
            }
            ProfileManager manager;
            Service::Account::ProfileBase base{};
            const Common::UUID uuid = ParseUuid(done->uuid);
            const std::string utf8 = name.toStdString();
            if (manager.GetProfileBase(uuid, base)) {
                base.username.fill(0);
                std::copy_n(utf8.begin(), std::min(utf8.size(), base.username.size()),
                            base.username.begin());
            }
            if (!manager.SetProfileBase(uuid, base)) {
                dialogs->showMessage(tr("Cannot rename the profile"),
                                     tr("The profile list could not be saved."));
            }
            refresh();
            return;
        }
        pending->name = name;
        pending->step = Pending::Step::IdChoice;
        pending->id = dialogs->askChoice(
            tr("Profile ID"), {tr("New random ID"), tr("Type an ID (to reach saves of an old profile)")}, 0);
        return;
    }
    case Pending::Step::IdChoice:
        if (value.toInt() == 0) {
            const std::unique_ptr<Pending> done = std::move(pending);
            Create(Common::UUID::MakeRandom(), done->name);
            return;
        }
        pending->step = Pending::Step::IdText;
        pending->id = dialogs->askText(
            tr("Profile ID"), tr("32 hex digits; dashes are allowed. Default makes a new random one."),
            QString{}, QString::fromStdString(Common::UUID::MakeRandom().FormattedString()));
        return;
    case Pending::Step::IdText: {
        const std::unique_ptr<Pending> done = std::move(pending);
        const Common::UUID uuid = ParseUuid(value.toString());
        if (uuid.IsInvalid()) {
            dialogs->showMessage(tr("Not a profile ID"),
                                 tr("A profile ID has 32 hex digits (0-9, a-f), not all zero."));
            return;
        }
        Create(uuid, done->name);
        return;
    }
    case Pending::Step::Remove:
        return;
    }
}

void Profiles::Create(const Common::UUID& uuid, const QString& name) {
    if (GameProperties::RefuseWhileRunning()) {
        return;
    }
    ProfileManager manager; // makes the system's default profile first if there is none
    if (manager.UserExists(uuid)) {
        Dialogs::instance()->showMessage(tr("Profile not added"),
                                         tr("A profile with this ID already exists."));
        return;
    }
    if (manager.CreateNewUser(uuid, name.toStdString()).IsError()) {
        Dialogs::instance()->showMessage(tr("Profile not added"),
                                         tr("All profile slots are used."));
        refresh();
        return;
    }
    manager.WriteUserSaveFile();
    if (!HasProfilesFile()) {
        Dialogs::instance()->showMessage(tr("Profile not saved"),
                                         tr("The profile list could not be written."));
    }
    refresh();
    emit added(QString::fromStdString(uuid.FormattedString()));
}

bool Profiles::Editable(const Common::UUID& uuid, const QString& what) {
    const SteamInfo steam = ReadSteam();
    const QString account = steam.AccountName(uuid);
    if (account.isEmpty()) {
        return true;
    }
    Dialogs::instance()->showMessage(
        tr("Set by Steam"),
        tr("This profile belongs to the Steam account %1. Its %2 follows the account, and JiNX "
           "sets it again each time a game starts.").arg(account, what));
    return false;
}

void Profiles::pickPicture(const QString& uuid) {
    if (!Editable(ParseUuid(uuid), tr("picture")) || GameProperties::RefuseWhileRunning()) {
        return;
    }
    pick_uuid = uuid;
    pick_id = FilePicker::instance()->pickFile(tr("Choose a picture"),
                                               {QStringLiteral("png"), QStringLiteral("jpg"),
                                                QStringLiteral("jpeg")});
}

void Profiles::OnPicked(int id, const QString& path) {
    if (id != pick_id) {
        return;
    }
    pick_id = 0;
    const Common::UUID uuid = ParseUuid(pick_uuid);
    if (uuid.IsInvalid() || GameProperties::RefuseWhileRunning()) {
        return;
    }
    if (!Service::Account::WriteProfileImage(Common::FS::ToU8String(path.toStdString()),
                                             Service::Account::ProfileImagePath(uuid))) {
        Dialogs::instance()->showMessage(tr("Picture not set"),
                                         tr("%1 is not a PNG or JPEG picture JiNX can read.").arg(path));
        return;
    }
    PictureChanged();
}

void Profiles::loadFirmwareAvatars() {
    if (avatars_loading || firmwareAvatarCount() > 0) {
        return;
    }
    avatars_loading = true;
    avatars_error.clear();
    emit avatarsChanged();
    auto* watcher = new QFutureWatcher<AvatarLoad>(this);
    connect(watcher, &QFutureWatcher<AvatarLoad>::finished, this, [this, watcher] {
        AvatarLoad result = watcher->result();
        watcher->deleteLater();
        {
            std::scoped_lock lock(avatar_mutex);
            firmware_avatars = std::move(result.images);
        }
        avatars_error = result.error;
        avatars_loading = false;
        emit avatarsChanged();
    });
    watcher->setFuture(QtConcurrent::run(LoadFirmwareAvatars));
}

void Profiles::setFirmwareAvatar(const QString& uuid, int index) {
    const QImage image = FirmwareAvatar(index);
    const Common::UUID id = ParseUuid(uuid);
    if (image.isNull() || id.IsInvalid() || !Editable(id, tr("picture")) ||
        GameProperties::RefuseWhileRunning()) {
        return;
    }
    if (!WritePicture(image, Service::Account::ProfileImagePath(id))) {
        Dialogs::instance()->showMessage(tr("Picture not set"),
                                         tr("The picture file could not be written."));
        return;
    }
    PictureChanged();
}

void Profiles::resetPicture(const QString& uuid) {
    const Common::UUID id = ParseUuid(uuid);
    if (id.IsInvalid() || !Editable(id, tr("picture")) || GameProperties::RefuseWhileRunning()) {
        return;
    }
    std::error_code ec;
    fs::remove(Service::Account::ProfileImagePath(id), ec);
    PictureChanged();
}

void Profiles::PictureChanged() {
    ++picture_rev; // a new image URL, so QML does not show the cached picture
    refresh();
}

QImage Profiles::FirmwareAvatar(int index) {
    std::scoped_lock lock(avatar_mutex);
    if (index < 0 || index >= static_cast<int>(firmware_avatars.size())) {
        return {};
    }
    return firmware_avatars[static_cast<std::size_t>(index)];
}

QImage Profiles::UserPicture(const QString& uuid) {
    const Common::UUID id = ParseUuid(uuid);
    if (id.IsInvalid()) {
        return {};
    }
    std::ifstream in(Service::Account::ProfileImagePath(id), std::ios::binary);
    const std::vector<u8> encoded{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    if (encoded.empty()) {
        return {};
    }
    // stb instead of Qt's image plugins: the JPEG plugin is not always bundled
    int width = 0, height = 0, channels = 0;
    u8* pixels = stbi_load_from_memory(encoded.data(), static_cast<int>(encoded.size()), &width,
                                       &height, &channels, STBI_rgb);
    if (pixels == nullptr) {
        return {};
    }
    QImage image(pixels, width, height, width * 3, QImage::Format_RGB888);
    QImage copy = image.copy();
    stbi_image_free(pixels);
    return copy;
}

} // namespace JinxUi
