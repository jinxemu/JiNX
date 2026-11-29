// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>
#include <optional>

#include <QImage>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include "common/uuid.h"
#include "singleton.h"

namespace JinxUi {

/// The backend of the Profiles screens (spec 2.9): the Switch users in profiles.dat, the one games
/// use, and their pictures. Every rule and every file write is here; QML draws `users` and calls
/// these functions, which ask the user first where needed.
///
/// Steam: a game started from Steam always runs as that Steam account's own profile (the emulator
/// makes it and selects it at launch, acc/steam_profile.cpp). This class never fights that: it
/// shows which profile Steam uses, does not let a tap pick another one while Steam picks, keeps a
/// free slot for the account's profile when it does not exist yet, and leaves the name and the
/// picture of Steam profiles to Steam (the emulator writes them again at every launch). The
/// `current_user` setting is only changed when JiNX runs without a Steam account.
class Profiles : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    JINX_QML_SINGLETON(Profiles)
    /// One map per profile: {uuid, name, avatar (image URL), current (games use it now),
    ///  steamName (the Steam account it belongs to, or empty), launch (the account that started
    ///  JiNX), editable (name and picture are not Steam's), saves (text)}
    Q_PROPERTY(QVariantList users READ users NOTIFY changed)
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    /// What Steam does with the profiles, empty when JiNX did not start from Steam.
    Q_PROPERTY(QString steamNote READ steamNote NOTIFY changed)
    Q_PROPERTY(bool canAdd READ canAdd NOTIFY changed)
    Q_PROPERTY(QString addHint READ addHint NOTIFY changed)
    Q_PROPERTY(int firmwareAvatarCount READ firmwareAvatarCount NOTIFY avatarsChanged)
    Q_PROPERTY(bool avatarsLoading READ avatarsLoading NOTIFY avatarsChanged)
    Q_PROPERTY(QString avatarsError READ avatarsError NOTIFY avatarsChanged)

public:
    explicit Profiles(QObject* parent);
    ~Profiles() override;

    QVariantList users() const {
        return user_list;
    }
    int revision() const {
        return rev;
    }
    QString steamNote() const {
        return steam_note;
    }
    bool canAdd() const {
        return can_add;
    }
    QString addHint() const {
        return add_hint;
    }
    int firmwareAvatarCount() const;
    bool avatarsLoading() const {
        return avatars_loading;
    }
    QString avatarsError() const {
        return avatars_error;
    }

    /// Reads profiles.dat, the settings and Steam's account list again.
    Q_INVOKABLE void refresh();
    /// The map of one profile (as in `users`), empty when it is gone.
    Q_INVOKABLE QVariantMap user(const QString& uuid) const;
    /// The profile games use now (its uuid), the default for every save action.
    Q_INVOKABLE QString currentUuid() const;
    /// Tap on a profile: makes it the one games use (or says why Steam decides).
    Q_INVOKABLE void select(const QString& uuid);
    /// Asks for a name, then for the profile ID (random, or typed to reach old saves).
    Q_INVOKABLE void add();
    Q_INVOKABLE void rename(const QString& uuid);
    /// Asks first.
    Q_INVOKABLE void remove(const QString& uuid);
    /// Picture from a PNG or JPEG file (touch file picker), scaled to 256 x 256.
    Q_INVOKABLE void pickPicture(const QString& uuid);
    /// Reads the avatar pictures of the installed firmware (needs keys) on a worker thread.
    Q_INVOKABLE void loadFirmwareAvatars();
    Q_INVOKABLE void setFirmwareAvatar(const QString& uuid, int index);
    /// Removes the picture file: the system's default picture is used.
    Q_INVOKABLE void resetPicture(const QString& uuid);

    /// The profile games use now; nullopt when there is no profiles.dat yet.
    static std::optional<Common::UUID> CurrentUser();
    /// Parses a profile ID typed by the user (32 hex digits, dashes allowed). Invalid when bad.
    static Common::UUID ParseUuid(const QString& text);
    /// A firmware avatar for the image provider (any thread). Null when not loaded.
    static QImage FirmwareAvatar(int index);
    /// A profile's picture file for the image provider (any thread). Null when there is none.
    static QImage UserPicture(const QString& uuid);

signals:
    void changed();
    void avatarsChanged();
    /// A new profile was made (QML opens its edit screen).
    void added(const QString& uuid);

private:
    struct Pending;

    void OnEdited(int id, const QVariant& value);
    void OnAnswered(int id, bool accepted);
    void OnPicked(int id, const QString& path);
    void Create(const Common::UUID& uuid, const QString& name);
    bool Editable(const Common::UUID& uuid, const QString& what);
    void PictureChanged();

    std::unique_ptr<Pending> pending;
    int pick_id = 0;
    QString pick_uuid;
    QVariantList user_list;
    QString steam_note;
    QString add_hint;
    bool can_add = false;
    bool avatars_loading = false;
    QString avatars_error;
    int rev = 0;
    int picture_rev = 0;
};

} // namespace JinxUi
