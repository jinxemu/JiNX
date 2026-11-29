// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <filesystem>
#include <set>
#include <system_error>

#include <QCoreApplication>
#include <QFile>
#include <QKeySequence>

#include "common/jinx_env.h"
#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/param_package.h"
#include "common/settings.h"
#include "common/settings_input.h"
#include "controllers.h"
#include "dialogs.h"
#include "game_properties.h"
#include "input_common/main.h"
#include "input_session.h"
#include "qt_common/config/qt_config.h"
#include "ui_config.h"
#include "yuzu/configuration/input_profiles.h"
#ifdef __linux__
#include "input_common/drivers/deck_hid.h"
#endif

namespace JinxUi {

namespace {

using Settings::ControllerType;
namespace Button = Settings::NativeButton;
namespace Analog = Settings::NativeAnalog;
namespace Motion = Settings::NativeMotion;

constexpr int kPlayers = 8;             ///< Player 1 to 8 (index 8 is the Handheld slot)
constexpr std::size_t kHandheld = 8;
constexpr int kTickMs = 20;
constexpr int kListenMs = 5000;         ///< how long "Press a button" waits, like the desktop's 4 s
constexpr int kSettleMs = 300;          ///< events pumped before mapping starts (rest positions)
constexpr int kReleaseWaitMs = 3000;    ///< a stuck button does not block the dialog forever
constexpr int kAutoMapMinMs = 500;      ///< Auto-map: let the devices show up
constexpr int kAutoMapMaxMs = 2500;     ///< ... and the Deck HID node open (it opens on a thread)

/// Labels by the ids of common/settings_input.h, in the order the screen lists them. Every id
/// appears once (CheckControllerLayout); a renamed or removed id does not compile.
struct Named {
    int id;
    const char* label;
};
constexpr Named kButtons[] = {
    {Button::A, QT_TRANSLATE_NOOP("JinxUi::Controllers", "A")},
    {Button::B, QT_TRANSLATE_NOOP("JinxUi::Controllers", "B")},
    {Button::X, QT_TRANSLATE_NOOP("JinxUi::Controllers", "X")},
    {Button::Y, QT_TRANSLATE_NOOP("JinxUi::Controllers", "Y")},
    {Button::L, QT_TRANSLATE_NOOP("JinxUi::Controllers", "L")},
    {Button::R, QT_TRANSLATE_NOOP("JinxUi::Controllers", "R")},
    {Button::ZL, QT_TRANSLATE_NOOP("JinxUi::Controllers", "ZL")},
    {Button::ZR, QT_TRANSLATE_NOOP("JinxUi::Controllers", "ZR")},
    {Button::Plus, QT_TRANSLATE_NOOP("JinxUi::Controllers", "Plus (+)")},
    {Button::Minus, QT_TRANSLATE_NOOP("JinxUi::Controllers", "Minus (-)")},
    {Button::DUp, QT_TRANSLATE_NOOP("JinxUi::Controllers", "D-pad up")},
    {Button::DDown, QT_TRANSLATE_NOOP("JinxUi::Controllers", "D-pad down")},
    {Button::DLeft, QT_TRANSLATE_NOOP("JinxUi::Controllers", "D-pad left")},
    {Button::DRight, QT_TRANSLATE_NOOP("JinxUi::Controllers", "D-pad right")},
    {Button::LStick, QT_TRANSLATE_NOOP("JinxUi::Controllers", "Left stick press")},
    {Button::RStick, QT_TRANSLATE_NOOP("JinxUi::Controllers", "Right stick press")},
    {Button::Home, QT_TRANSLATE_NOOP("JinxUi::Controllers", "Home")},
    {Button::Screenshot, QT_TRANSLATE_NOOP("JinxUi::Controllers", "Capture")},
    {Button::SLLeft, QT_TRANSLATE_NOOP("JinxUi::Controllers", "SL (left Joy-Con)")},
    {Button::SRLeft, QT_TRANSLATE_NOOP("JinxUi::Controllers", "SR (left Joy-Con)")},
    {Button::SLRight, QT_TRANSLATE_NOOP("JinxUi::Controllers", "SL (right Joy-Con)")},
    {Button::SRRight, QT_TRANSLATE_NOOP("JinxUi::Controllers", "SR (right Joy-Con)")},
};
constexpr Named kSticks[] = {
    {Analog::LStick, QT_TRANSLATE_NOOP("JinxUi::Controllers", "Left stick")},
    {Analog::RStick, QT_TRANSLATE_NOOP("JinxUi::Controllers", "Right stick")},
};
constexpr Named kMotions[] = {
    {Motion::MotionLeft, QT_TRANSLATE_NOOP("JinxUi::Controllers", "Motion (left)")},
    {Motion::MotionRight, QT_TRANSLATE_NOOP("JinxUi::Controllers", "Motion (right)")},
};
constexpr Named kTypes[] = {
    {static_cast<int>(ControllerType::ProController), QT_TRANSLATE_NOOP("JinxUi::Controllers", "Pro Controller")},
    {static_cast<int>(ControllerType::DualJoyconDetached), QT_TRANSLATE_NOOP("JinxUi::Controllers", "Dual Joy-Cons")},
    {static_cast<int>(ControllerType::LeftJoycon), QT_TRANSLATE_NOOP("JinxUi::Controllers", "Left Joy-Con")},
    {static_cast<int>(ControllerType::RightJoycon), QT_TRANSLATE_NOOP("JinxUi::Controllers", "Right Joy-Con")},
    {static_cast<int>(ControllerType::Handheld), QT_TRANSLATE_NOOP("JinxUi::Controllers", "Handheld")},
    {static_cast<int>(ControllerType::GameCube), QT_TRANSLATE_NOOP("JinxUi::Controllers", "GameCube Controller")},
    // Only with "Allow all controller types" (as on the desktop)
    {static_cast<int>(ControllerType::Pokeball), QT_TRANSLATE_NOOP("JinxUi::Controllers", "Poke Ball Plus")},
    {static_cast<int>(ControllerType::NES), QT_TRANSLATE_NOOP("JinxUi::Controllers", "NES Controller")},
    {static_cast<int>(ControllerType::SNES), QT_TRANSLATE_NOOP("JinxUi::Controllers", "SNES Controller")},
    {static_cast<int>(ControllerType::N64), QT_TRANSLATE_NOOP("JinxUi::Controllers", "N64 Controller")},
    {static_cast<int>(ControllerType::SegaGenesis), QT_TRANSLATE_NOOP("JinxUi::Controllers", "Sega Genesis")},
};

QString T(const char* text) {
    return QCoreApplication::translate("JinxUi::Controllers", text);
}

std::vector<std::size_t> Slots(int player) {
    // Player 1 is stored twice, like the desktop settings and the first-run default do
    if (player == 0) {
        return {0, kHandheld};
    }
    return {static_cast<std::size_t>(player)};
}

Settings::PlayerInput& Global(std::size_t index) {
    return Settings::values.players.GetValue(true)[index];
}

bool IsHandheld(int player) {
    return player == 0 && Global(0).controller_type == ControllerType::Handheld;
}

/// What the player's buttons look like on this controller type (the desktop hides the same
/// groups, except that Capture is kept on full controllers: the default mapping binds it).
bool ShowsButton(ControllerType type, int id) {
    const bool sl_sr = id == Button::SLLeft || id == Button::SRLeft || id == Button::SLRight ||
                       id == Button::SRRight;
    switch (type) {
    case ControllerType::LeftJoycon:
        return id == Button::DLeft || id == Button::DUp || id == Button::DRight ||
               id == Button::DDown || id == Button::L || id == Button::ZL || id == Button::Minus ||
               id == Button::LStick || id == Button::Screenshot || id == Button::SLLeft ||
               id == Button::SRLeft;
    case ControllerType::RightJoycon:
        return id == Button::A || id == Button::B || id == Button::X || id == Button::Y ||
               id == Button::R || id == Button::ZR || id == Button::Plus || id == Button::RStick ||
               id == Button::Home || id == Button::SLRight || id == Button::SRRight;
    case ControllerType::DualJoyconDetached:
        return true;
    case ControllerType::GameCube:
        return !sl_sr && id != Button::Minus && id != Button::Screenshot;
    default:
        return !sl_sr;
    }
}

bool ShowsStick(ControllerType type, int id) {
    if (type == ControllerType::LeftJoycon) {
        return id == Analog::LStick;
    }
    if (type == ControllerType::RightJoycon) {
        return id == Analog::RStick;
    }
    return true;
}

bool ShowsMotion(ControllerType type, int id) {
    if (type == ControllerType::GameCube) {
        return false;
    }
    if (type == ControllerType::LeftJoycon) {
        return id == Motion::MotionLeft;
    }
    if (type == ControllerType::RightJoycon) {
        return id == Motion::MotionRight;
    }
    return true;
}

QString TypeName(ControllerType type) {
    for (const Named& named : kTypes) {
        if (named.id == static_cast<int>(type)) {
            return T(named.label);
        }
    }
    return T("Pro Controller");
}

/// The types a player can choose: Handheld for Player 1 only, the rare ones only when allowed.
std::vector<ControllerType> TypesFor(int player) {
    std::vector<ControllerType> out;
    for (const Named& named : kTypes) {
        const auto type = static_cast<ControllerType>(named.id);
        if (type == ControllerType::Handheld && player != 0) {
            continue;
        }
        if (named.id > static_cast<int>(ControllerType::GameCube) &&
            !Settings::values.enable_all_controllers.GetValue()) {
            continue;
        }
        out.push_back(type);
    }
    return out;
}

QString DirectionName(const std::string& direction) {
    if (direction == "up") {
        return T("up");
    }
    if (direction == "down") {
        return T("down");
    }
    if (direction == "left") {
        return T("left");
    }
    if (direction == "right") {
        return T("right");
    }
    return QString::fromStdString(direction);
}

/// A binding as text, from the stored parameters alone (no device needs to be open). SDL has no
/// names for raw buttons; the desktop shows the same numbers.
QString BindingText(const std::string& serialized) {
    const Common::ParamPackage param{serialized};
    const std::string engine = param.Get("engine", "");
    if (engine.empty()) {
        return T("Not set");
    }
    if (engine == "keyboard") {
        const QString key = QKeySequence(param.Get("code", 0)).toString();
        return T("Key %1").arg(key.isEmpty() ? QString::number(param.Get("code", 0)) : key);
    }
    if (engine == "analog_from_button") {
        QStringList parts;
        for (const char* dir : {"up", "down", "left", "right"}) {
            parts.push_back(BindingText(param.Get(dir, "")));
        }
        return parts.join(QStringLiteral(" / "));
    }
    QString text;
    if (param.Has("hat")) {
        text = T("Hat %1").arg(DirectionName(param.Get("direction", "")));
    } else if (param.Has("axis_x") && param.Has("axis_y") && param.Has("axis_z")) {
        text = T("Axes %1, %2, %3")
                   .arg(param.Get("axis_x", 0))
                   .arg(param.Get("axis_y", 0))
                   .arg(param.Get("axis_z", 0));
    } else if (param.Has("axis_x") && param.Has("axis_y")) {
        text = T("Axes %1, %2").arg(param.Get("axis_x", 0)).arg(param.Get("axis_y", 0));
    } else if (param.Has("axis")) {
        text = T("Axis %1%2")
                   .arg(param.Get("axis", 0))
                   .arg(param.Get("invert", "+") == "-" ? QStringLiteral("-") : QStringLiteral("+"));
    } else if (param.Has("motion")) {
        text = T("Motion %1").arg(param.Get("motion", 0));
    } else if (param.Has("button")) {
        text = T("Button %1").arg(param.Get("button", 0));
    } else {
        text = QString::fromStdString(engine);
    }
    if (engine == "deck_hid") {
        return T("Steam Deck HID: %1").arg(text);
    }
    if (engine == "joycon") {
        return T("Joy-Con: %1").arg(text);
    }
    if (engine == "gcpad") {
        return T("GameCube adapter: %1").arg(text);
    }
    if (engine == "cemuhookudp") {
        return T("UDP: %1").arg(text);
    }
    return text;
}

/// Inputs the dialog takes: controllers only (the front end feeds no keyboard or mouse to
/// input_common), and for motion also the motion-only engines.
bool Acceptable(const Common::ParamPackage& param, bool motion) {
    const std::string engine = param.Get("engine", "");
    if (engine == "sdl" || engine == "joycon" || engine == "gcpad") {
        return true;
    }
    return motion && (engine == "deck_hid" || engine == "cemuhookudp");
}

bool IsPad(const Common::ParamPackage& device) {
    const std::string engine = device.Get("engine", "");
    return engine == "sdl" || engine == "joycon" || engine == "gcpad";
}

QVariantMap Row(const QString& kind, const QString& action, const QString& label,
                const QString& hint = {}, const QString& value = {}, bool checked = false) {
    return {{QStringLiteral("kind"), kind},   {QStringLiteral("action"), action},
            {QStringLiteral("label"), label}, {QStringLiteral("hint"), hint},
            {QStringLiteral("value"), value}, {QStringLiteral("checked"), checked}};
}

QString SaveFailedText() {
    return T("The settings file could not be saved. Check that the disk is not full or read-only.");
}

} // namespace

struct Controllers::Pending {
    enum class What {
        Player,
        Type,
        LoadProfile,
        SaveConfirm,
        NewName,
        DeleteChoice,
        DeleteConfirm,
        Reset,
        AutoMapDevice,
        GameProfile,
    };
    int id = 0;
    What what = What::Player;
    int player = 0;
    QString name;
    QString title_id;
    QStringList options;
};

struct Controllers::AutoMapDevice {
    QString name;
    bool steam = false;
    InputCommon::ButtonMapping buttons;
    InputCommon::AnalogMapping analogs;
    InputCommon::MotionMapping motions;
};

Controllers::Controllers(QObject* parent) : QObject(parent) {
    connect(Dialogs::instance(), &Dialogs::edited, this, &Controllers::OnEdited);
    connect(Dialogs::instance(), &Dialogs::answered, this, &Controllers::OnAnswered);
    capture_timer.setInterval(kTickMs);
    connect(&capture_timer, &QTimer::timeout, this, &Controllers::CaptureTick);
}

Controllers::~Controllers() {
    capture_timer.stop();
    if (session) {
        session->Close(false); // application exit: the menus are going away too
    }
}

void Controllers::Changed() {
    ++rev;
    emit changed();
}

void Controllers::Reload() {
    Config().ReloadControlPlayerValues();
    input_set_up = QtConfig::HasInputConfig();
}

void Controllers::refresh() {
    Reload();
    Changed();
}

bool Controllers::SavePlayer(int player) {
    if (!Config().SaveControlPlayerValuesOnly(Slots(player))) {
        Dialogs::instance()->showMessage(tr("Cannot save"), SaveFailedText());
        Reload();
        Changed();
        return false;
    }
    input_set_up = QtConfig::HasInputConfig();
    Changed();
    return true;
}

QVariantList Controllers::rows(const QString& titleId) const {
    QVariantList out;
    if (!titleId.isEmpty()) {
        out.push_back(Row(QStringLiteral("header"), {}, tr("Input profile per player"),
                          tr("A player can use one of your saved input profiles in this game "
                             "instead of the global controllers. Profiles are made on Settings > "
                             "Controls > Controllers.")));
        std::vector<std::string> names(kPlayers);
        if (const auto config = GameProperties::OpenSettingsFile(GameProperties::ProgramId(titleId))) {
            names = config->ReadControlProfileNames();
        }
        InputProfiles profiles;
        const auto existing = profiles.GetInputProfileNames();
        for (int p = 0; p < kPlayers; ++p) {
            const std::string name = p < static_cast<int>(names.size()) ? names[p] : std::string{};
            QString value = tr("Use global");
            if (!name.empty()) {
                value = QString::fromStdString(name);
                if (std::find(existing.begin(), existing.end(), name) == existing.end()) {
                    value = tr("%1 (deleted, a copy is kept)").arg(value);
                }
            }
            out.push_back(Row(QStringLiteral("link"), QStringLiteral("game:%1").arg(p),
                              tr("Player %1").arg(p + 1), {}, value));
        }
        return out;
    }

    const int p = current_player;
    const Settings::PlayerInput& input = Global(static_cast<std::size_t>(p));
    const bool handheld = IsHandheld(p);
    // A Handheld Player 1 plays from the Handheld slot: show what the game reads
    const Settings::PlayerInput& bound = handheld ? Global(kHandheld) : input;
    const bool connected = bound.connected;
    const ControllerType type = input.controller_type;

    out.push_back(Row(QStringLiteral("link"), QStringLiteral("player"), tr("Player"), {},
                      tr("Player %1").arg(p + 1)));
    if (p == 0 && !input_set_up) {
        out.push_back(Row(QStringLiteral("header"), {}, tr("Not set up yet"),
                          tr("When the first game starts, JiNX maps the first controller it finds "
                             "as Handheld. Use Auto-map to do that now and then change it.")));
    }
    out.push_back(Row(QStringLiteral("switch"), QStringLiteral("connected"), tr("Connected"),
                      tr("The game sees this player's controller."), {}, connected));
    out.push_back(Row(QStringLiteral("link"), QStringLiteral("type"), tr("Controller type"), {},
                      TypeName(type)));
    out.push_back(Row(QStringLiteral("link"), QStringLiteral("automap"), tr("Auto-map"),
                      tr("Maps every button and both sticks from a connected controller, and motion "
                         "when it has it.")));
    out.push_back(Row(QStringLiteral("link"), QStringLiteral("profile"), tr("Input profile"),
                      tr("Load a saved profile into this player."),
                      input.profile_name.empty() ? tr("None")
                                                 : QString::fromStdString(input.profile_name)));
    out.push_back(Row(QStringLiteral("link"), QStringLiteral("save"), tr("Save to profile"),
                      tr("Keeps this player's bindings as a profile, for other players or games.")));
    out.push_back(Row(QStringLiteral("link"), QStringLiteral("new"), tr("New profile")));
    out.push_back(Row(QStringLiteral("link"), QStringLiteral("delete"), tr("Delete a profile")));
    out.push_back(Row(QStringLiteral("link"), QStringLiteral("reset"), tr("Reset"),
                      p == 0 ? tr("Back to JiNX's default: the first controller as Handheld, "
                                  "mapped when the next game starts.")
                             : tr("Back to the defaults: not connected.")));

    out.push_back(Row(QStringLiteral("header"), {}, tr("Buttons"), tr("Tap a button to change it.")));
    for (const Named& named : kButtons) {
        if (ShowsButton(type, named.id)) {
            out.push_back(Row(QStringLiteral("link"), QStringLiteral("button:%1").arg(named.id),
                              T(named.label), {}, BindingText(bound.buttons[named.id])));
        }
    }
    out.push_back(Row(QStringLiteral("header"), {}, tr("Sticks")));
    for (const Named& named : kSticks) {
        if (ShowsStick(type, named.id)) {
            out.push_back(Row(QStringLiteral("link"), QStringLiteral("stick:%1").arg(named.id),
                              T(named.label), {}, BindingText(bound.analogs[named.id])));
        }
    }
    bool any_motion = false;
    for (const Named& named : kMotions) {
        any_motion = any_motion || ShowsMotion(type, named.id);
    }
    if (any_motion) {
        out.push_back(Row(QStringLiteral("header"), {}, tr("Motion")));
        for (const Named& named : kMotions) {
            if (ShowsMotion(type, named.id)) {
                out.push_back(Row(QStringLiteral("link"), QStringLiteral("motion:%1").arg(named.id),
                                  T(named.label), {}, BindingText(bound.motions[named.id])));
            }
        }
    }
    return out;
}

void Controllers::activate(const QString& titleId, const QString& action) {
    if (capture_active) {
        return;
    }
    Dialogs* dialogs = Dialogs::instance();
    const int p = current_player;
    if (action == QLatin1String("player")) {
        QStringList options;
        for (int i = 0; i < kPlayers; ++i) {
            const bool handheld = IsHandheld(i);
            const bool on = handheld ? Global(kHandheld).connected : Global(i).connected;
            options.push_back(tr("Player %1: %2, %3")
                                  .arg(i + 1)
                                  .arg(TypeName(Global(i).controller_type))
                                  .arg(on ? tr("connected") : tr("off")));
        }
        pending.reset(new Pending{dialogs->askChoice(tr("Player"), options, p),
                                  Pending::What::Player, p});
        return;
    }
    if (action.startsWith(QLatin1String("game:"))) {
        if (GameProperties::RefuseWhileRunning()) {
            return;
        }
        InputProfiles profiles;
        QStringList options{tr("Use global")};
        for (const auto& name : profiles.GetInputProfileNames()) {
            options.push_back(QString::fromStdString(name));
        }
        if (options.size() == 1) {
            dialogs->showMessage(tr("No input profiles"),
                                 tr("Make one first: Settings > Controls > Controllers, then New "
                                    "profile."));
            return;
        }
        const int player = action.mid(5).toInt();
        int current = 0;
        if (const auto config = GameProperties::OpenSettingsFile(GameProperties::ProgramId(titleId))) {
            const auto names = config->ReadControlProfileNames();
            if (player < static_cast<int>(names.size()) && !names[player].empty()) {
                current = std::max(0, static_cast<int>(options.indexOf(
                                          QString::fromStdString(names[player]))));
            }
        }
        pending.reset(new Pending{dialogs->askChoice(tr("Player %1 in this game").arg(player + 1),
                                                     options, current),
                                  Pending::What::GameProfile, player, {}, titleId, options});
        return;
    }
    // Everything below writes the global file, which a running game reads and writes
    if (GameProperties::RefuseWhileRunning()) {
        return;
    }
    if (action == QLatin1String("connected")) {
        const bool on = IsHandheld(p) ? Global(kHandheld).connected : Global(p).connected;
        SetConnected(p, !on);
    } else if (action == QLatin1String("type")) {
        QStringList options;
        int current = -1;
        const auto types = TypesFor(p);
        for (std::size_t i = 0; i < types.size(); ++i) {
            options.push_back(TypeName(types[i]));
            if (types[i] == Global(p).controller_type) {
                current = static_cast<int>(i);
            }
        }
        pending.reset(new Pending{dialogs->askChoice(tr("Controller type"), options, current),
                                  Pending::What::Type, p});
    } else if (action == QLatin1String("automap")) {
        BeginCapture(Capture::AutoMap, 0);
    } else if (action == QLatin1String("profile")) {
        InputProfiles profiles;
        QStringList options;
        for (const auto& name : profiles.GetInputProfileNames()) {
            options.push_back(QString::fromStdString(name));
        }
        if (options.isEmpty()) {
            dialogs->showMessage(tr("No input profiles"),
                                 tr("Use New profile to keep this player's bindings as one."));
            return;
        }
        pending.reset(new Pending{
            dialogs->askChoice(tr("Load a profile"), options,
                               static_cast<int>(options.indexOf(
                                   QString::fromStdString(Global(p).profile_name)))),
            Pending::What::LoadProfile, p, {}, {}, options});
    } else if (action == QLatin1String("save")) {
        const QString name = QString::fromStdString(Global(p).profile_name);
        InputProfiles profiles;
        const auto names = profiles.GetInputProfileNames();
        if (name.isEmpty() ||
            std::find(names.begin(), names.end(), name.toStdString()) == names.end()) {
            AskNewProfileName(p, {});
            return;
        }
        pending.reset(new Pending{
            dialogs->askConfirm(tr("Save to \"%1\"?").arg(name),
                                tr("The profile gets Player %1's bindings. Games that use it get "
                                   "them too.")
                                    .arg(p + 1),
                                tr("Save"), tr("Cancel")),
            Pending::What::SaveConfirm, p, name});
    } else if (action == QLatin1String("new")) {
        AskNewProfileName(p, {});
    } else if (action == QLatin1String("delete")) {
        InputProfiles profiles;
        QStringList options;
        for (const auto& name : profiles.GetInputProfileNames()) {
            options.push_back(QString::fromStdString(name));
        }
        if (options.isEmpty()) {
            dialogs->showMessage(tr("No input profiles"), tr("There is no profile to delete."));
            return;
        }
        pending.reset(new Pending{dialogs->askChoice(tr("Delete a profile"), options, -1),
                                  Pending::What::DeleteChoice, p, {}, {}, options});
    } else if (action == QLatin1String("reset")) {
        pending.reset(new Pending{
            dialogs->askConfirm(tr("Reset Player %1?").arg(p + 1),
                                p == 0 ? tr("Player 1's controller settings are removed. When the "
                                            "next game starts, JiNX maps the first controller "
                                            "as Handheld again.")
                                       : tr("This player's controller settings are removed; it is "
                                            "not connected then."),
                                tr("Reset"), tr("Keep")),
            Pending::What::Reset, p});
    } else if (action.startsWith(QLatin1String("button:"))) {
        BeginCapture(Capture::Button, action.mid(7).toInt());
    } else if (action.startsWith(QLatin1String("stick:"))) {
        BeginCapture(Capture::Stick, action.mid(6).toInt());
    } else if (action.startsWith(QLatin1String("motion:"))) {
        BeginCapture(Capture::Motion, action.mid(7).toInt());
    }
}

void Controllers::AskNewProfileName(int player, const QString& suggestion) {
    pending.reset(new Pending{
        Dialogs::instance()->askText(tr("New profile"),
                                     tr("A name for Player %1's bindings. Not allowed: "
                                        "< > : ; \" / \\ | , . ! ? *")
                                         .arg(player + 1),
                                     suggestion),
        Pending::What::NewName, player});
}

void Controllers::OnEdited(int id, const QVariant& value) {
    if (!pending || pending->id != id) {
        return;
    }
    const std::unique_ptr<Pending> done = std::move(pending);
    if (!value.isValid()) {
        return; // cancelled
    }
    // Another process may have changed the file while the dialog was up
    Reload();
    switch (done->what) {
    case Pending::What::Player:
        current_player = std::clamp(value.toInt(), 0, kPlayers - 1);
        Changed();
        break;
    case Pending::What::Type: {
        const auto types = TypesFor(done->player);
        const int index = value.toInt();
        if (index >= 0 && index < static_cast<int>(types.size())) {
            SetType(done->player, static_cast<int>(types[index]));
        }
        break;
    }
    case Pending::What::LoadProfile:
        LoadProfile(done->player, done->options.value(value.toInt()));
        break;
    case Pending::What::NewName: {
        const QString name = value.toString().trimmed();
        if (name.isEmpty() || !InputProfiles::IsProfileNameValid(name.toStdString())) {
            Dialogs::instance()->showMessage(
                tr("Choose another name"),
                tr("A profile name cannot be empty or use any of < > : ; \" / \\ | , . ! ? *"));
            return;
        }
        InputProfiles profiles;
        const auto names = profiles.GetInputProfileNames();
        if (std::find(names.begin(), names.end(), name.toStdString()) != names.end()) {
            Dialogs::instance()->showMessage(
                tr("Choose another name"),
                tr("There is a profile called \"%1\" already. Load it and use Save to profile to "
                   "change it.")
                    .arg(name));
            return;
        }
        SaveProfile(done->player, name, true);
        break;
    }
    case Pending::What::DeleteChoice: {
        const QString name = done->options.value(value.toInt());
        if (name.isEmpty()) {
            return;
        }
        pending.reset(new Pending{
            Dialogs::instance()->askConfirm(
                tr("Delete \"%1\"?").arg(name),
                tr("The profile file is deleted. Players keep their bindings, and games that use "
                   "it keep their copy."),
                tr("Delete"), tr("Keep")),
            Pending::What::DeleteConfirm, done->player, name});
        break;
    }
    case Pending::What::AutoMapDevice:
        ApplyAutoMap(value.toInt());
        break;
    case Pending::What::GameProfile: {
        const int index = value.toInt();
        SetGameProfile(done->title_id, done->player, index <= 0 ? QString{} : done->options.value(index));
        break;
    }
    default:
        break;
    }
}

void Controllers::OnAnswered(int id, bool accepted) {
    if (!pending || pending->id != id) {
        return;
    }
    const std::unique_ptr<Pending> done = std::move(pending);
    if (!accepted || GameProperties::RefuseWhileRunning()) {
        return;
    }
    Reload();
    switch (done->what) {
    case Pending::What::SaveConfirm:
        SaveProfile(done->player, done->name, false);
        break;
    case Pending::What::DeleteConfirm:
        DeleteProfile(done->name);
        break;
    case Pending::What::Reset:
        ResetPlayer(done->player);
        break;
    default:
        break;
    }
}

void Controllers::SetConnected(int player, bool connected) {
    Reload();
    if (IsHandheld(player)) {
        Global(kHandheld).connected = connected;
        Global(0).connected = false;
    } else {
        Global(player).connected = connected;
        if (player == 0) {
            Global(kHandheld).connected = false;
        }
    }
    SavePlayer(player);
}

void Controllers::SetType(int player, int type) {
    const auto new_type = static_cast<ControllerType>(type);
    const bool was_handheld = IsHandheld(player);
    const bool connected = was_handheld ? Global(kHandheld).connected : Global(player).connected;
    Global(player).controller_type = new_type;
    if (player == 0) {
        // Handheld lives in the Handheld slot: Player 1 itself is disconnected then, as the
        // first-run default stores it
        auto& handheld = Global(kHandheld);
        handheld.controller_type = ControllerType::Handheld;
        if (new_type == ControllerType::Handheld) {
            handheld.buttons = Global(0).buttons;
            handheld.analogs = Global(0).analogs;
            handheld.motions = Global(0).motions;
            handheld.connected = connected;
            Global(0).connected = false;
        } else {
            handheld.connected = false;
            Global(0).connected = connected;
        }
    }
    if (!SavePlayer(player)) {
        return;
    }
    if (player == 0 && new_type == ControllerType::Handheld) {
        // The emulator forces this anyway when Player 1 is Handheld; keep the file in step
        Settings::values.use_docked_mode.SetValue(Settings::ConsoleMode::Handheld);
        if (!Config().SaveSettingValues({&Settings::values.use_docked_mode})) {
            Dialogs::instance()->showMessage(tr("Cannot save"), SaveFailedText());
        }
    }
}

void Controllers::LoadProfile(int player, const QString& name) {
    if (name.isEmpty()) {
        return;
    }
    InputProfiles profiles;
    if (!profiles.LoadProfile(name.toStdString(), static_cast<std::size_t>(player))) {
        Dialogs::instance()->showMessage(tr("Cannot load the profile"),
                                         tr("The profile \"%1\" is gone or cannot be read.").arg(name));
        Reload();
        Changed();
        return;
    }
    Global(player).profile_name = name.toStdString();
    if (player == 0) {
        auto& handheld = Global(kHandheld);
        handheld.buttons = Global(0).buttons;
        handheld.analogs = Global(0).analogs;
        handheld.motions = Global(0).motions;
    }
    SavePlayer(player);
}

void Controllers::SaveProfile(int player, const QString& name, bool create) {
    InputProfiles profiles;
    const std::string profile = name.toStdString();
    const bool saved = create ? profiles.CreateProfile(profile, static_cast<std::size_t>(player))
                              : profiles.SaveProfile(profile, static_cast<std::size_t>(player));
    if (!saved) {
        Dialogs::instance()->showMessage(tr("Cannot save the profile"), SaveFailedText());
        return;
    }
    Global(player).profile_name = profile;
    if (SavePlayer(player)) {
        RefreshGamesUsing(name);
    }
}

void Controllers::DeleteProfile(const QString& name) {
    InputProfiles profiles;
    if (!profiles.DeleteProfile(name.toStdString())) {
        Dialogs::instance()->showMessage(tr("Cannot delete the profile"),
                                         tr("The profile file could not be removed."));
        return;
    }
    // Players that came from it keep their bindings but no longer name it
    for (int p = 0; p < kPlayers; ++p) {
        if (Global(p).profile_name == name.toStdString()) {
            Global(p).profile_name.clear();
            SavePlayer(p);
        }
    }
    Changed();
}

void Controllers::ResetPlayer(int player) {
    // With the keys gone the emulator uses its defaults, and for Player 1 the first-run default
    // applies again at the next game start (QtConfig::HasInputConfig is false then)
    if (!Config().RemoveControlPlayerValues(Slots(player))) {
        Dialogs::instance()->showMessage(tr("Cannot save"), SaveFailedText());
    }
    Reload();
    Changed();
}

namespace {

/// Gives a game's file this player's profile (like the desktop's per-game input page: the
/// profile's bindings are copied into the game's file), or the global input for an empty name.
bool WriteGameProfile(QtConfig& game, InputProfiles& profiles, int player, const std::string& name) {
    if (name.empty()) {
        return game.RemoveControlPlayerValues(Slots(player));
    }
    // The global player is the base (type, colors); the profile brings the bindings
    Config().ReloadControlPlayerValues();
    auto& players = Settings::values.players;
    const auto global = players.GetValue(true);
    players.SetGlobal(false);
    auto& custom = players.GetValue();
    custom[player] = global[player];
    const bool loaded = profiles.LoadProfile(name, static_cast<std::size_t>(player));
    custom[player].profile_name = name;
    custom[player].connected = true;
    if (player == 0) {
        // Handheld goes to the Handheld slot, as in the global file; else that slot is written
        // disconnected (with no key of its own the game would take the global Handheld slot)
        auto& handheld = custom[kHandheld];
        handheld = custom[0];
        handheld.controller_type = ControllerType::Handheld;
        if (custom[0].controller_type == ControllerType::Handheld) {
            custom[0].connected = false;
        } else {
            handheld.connected = false;
        }
    }
    players.SetGlobal(true);
    return loaded && game.SaveControlPlayerValuesOnly(Slots(player));
}

} // namespace

void Controllers::SetGameProfile(const QString& titleId, int player, const QString& name) {
    const auto config = GameProperties::OpenSettingsFile(GameProperties::ProgramId(titleId));
    if (!config || GameProperties::RefuseWhileRunning()) {
        return;
    }
    InputProfiles profiles;
    if (!WriteGameProfile(*config, profiles, player, name.toStdString())) {
        Dialogs::instance()->showMessage(tr("Cannot save"), SaveFailedText());
    }
    Reload();
    Changed();
    GameProperties::instance()->changed();
}

void Controllers::RefreshGamesUsing(const QString& name) {
    const auto custom_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "custom";
    std::error_code ec;
    InputProfiles profiles;
    const std::string profile = name.toStdString();
    bool failed = false;
    for (auto it = std::filesystem::directory_iterator(custom_dir, ec);
         !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
        if (it->path().extension() != ".ini") {
            continue;
        }
        const auto config =
            QtConfig::OpenGameFile(Common::FS::PathToUTF8String(it->path().stem()));
        const auto names = config->ReadControlProfileNames();
        for (int p = 0; p < kPlayers && p < static_cast<int>(names.size()); ++p) {
            if (names[p] == profile) {
                failed = !WriteGameProfile(*config, profiles, p, profile) || failed;
            }
        }
    }
    Reload();
    if (failed) {
        Dialogs::instance()->showMessage(
            tr("Some games were not updated"),
            tr("A game's settings file could not be saved; it keeps the profile's old bindings."));
    }
}

// "Press a button..." and Auto-map

void Controllers::SetCaptureText(const QString& title, const QString& text, int seconds) {
    capture_title = title;
    capture_text = text;
    capture_seconds = seconds;
    emit captureChanged();
}

void Controllers::BeginCapture(Capture kind, int index) {
    if (capture_active) {
        return;
    }
    capture_kind = kind;
    capture_index = index;
    capture_listening = false;
    capture_active = true;
    capture_can_clear = kind != Capture::AutoMap;
    found.clear();

    QString title;
    QString text;
    switch (kind) {
    case Capture::Button:
        for (const Named& named : kButtons) {
            if (named.id == index) {
                title = tr("Press a button for %1").arg(T(named.label));
            }
        }
        text = tr("Press the button (or pull the trigger) on the controller.");
        break;
    case Capture::Stick:
        title = tr("Move the stick for %1").arg(T(kSticks[std::clamp(index, 0, 1)].label));
        text = tr("Move the stick to the right, then up. To swap the axes, move it up first.");
        break;
    case Capture::Motion:
        title = tr("Shake the controller for %1").arg(T(kMotions[std::clamp(index, 0, 1)].label));
        text = tr("Shake or turn the controller that has the motion sensors.");
        break;
    case Capture::AutoMap:
        title = tr("Looking for controllers");
        text = tr("Keep the controllers you want to use switched on.");
        break;
    case Capture::None:
        break;
    }
    SetCaptureText(title, text, -1);
    // Not from inside the key press that got here: that came from menu navigation's SDL loop,
    // which this closes
    QTimer::singleShot(0, this, [this] {
        if (!capture_active) {
            return;
        }
        session = std::make_unique<InputSession>();
        capture_clock.start();
        capture_timer.start();
    });
}

void Controllers::CaptureTick() {
    if (!session) {
        return;
    }
    session->Pump();
    const qint64 elapsed = capture_clock.elapsed();

    if (capture_kind == Capture::AutoMap) {
        if (elapsed < kAutoMapMinMs) {
            return;
        }
#ifdef INPUT_COMMON_HAS_DECK_HID
        bool deck_listed = false;
        for (const auto& device : session->Input().GetInputDevices()) {
            deck_listed = deck_listed || device.Get("engine", "") == "deck_hid";
        }
        // The Deck HID engine opens its node on a thread; wait for it within the budget
        if (!deck_listed && elapsed < kAutoMapMaxMs && InputCommon::DeckHidNodeAvailable()) {
            return;
        }
#endif
        FinishAutoMap();
        return;
    }

    if (!capture_listening) {
        // Let the rest positions arrive, and wait until the button that opened this is let go
        if (elapsed < kSettleMs || (session->AnyButtonHeld() && elapsed < kReleaseWaitMs)) {
            return;
        }
        using InputCommon::Polling::InputType;
        session->Input().BeginMapping(capture_kind == Capture::Button  ? InputType::Button
                                      : capture_kind == Capture::Stick ? InputType::Stick
                                                                       : InputType::Motion);
        capture_listening = true;
        capture_clock.restart();
        SetCaptureText(capture_title, capture_text, kListenMs / 1000);
        return;
    }

    for (Common::ParamPackage param = session->Input().GetNextInput(); param.Has("engine");
         param = session->Input().GetNextInput()) {
        if (!Acceptable(param, capture_kind == Capture::Motion)) {
            continue;
        }
        if (capture_kind == Capture::Stick) {
            // A stick takes two axes; a button pressed meanwhile is not a stick
            if (!param.Has("axis_x") || !param.Has("axis_y")) {
                continue;
            }
            // Same correction as the desktop for pads whose axes run the other way
            if (session->Input().IsStickInverted(param)) {
                const char* axis = capture_index == Analog::LStick ? "invert_x" : "invert_y";
                param.Set(axis, param.Get(axis, "+") == "-" ? "+" : "-");
            }
        }
        EndCapture(param.Serialize(), false);
        return;
    }
    const int left = static_cast<int>((kListenMs - elapsed + 999) / 1000);
    if (left <= 0) {
        EndCapture({}, false);
    } else if (left != capture_seconds) {
        SetCaptureText(capture_title, capture_text, left);
    }
}

void Controllers::EndCapture(const std::string& param, bool clear) {
    capture_timer.stop();
    if (session) {
        session->Close();
        session.reset();
    }
    const Capture kind = capture_kind;
    capture_kind = Capture::None;
    capture_active = false;
    SetCaptureText({}, {}, -1);
    if (kind == Capture::None || kind == Capture::AutoMap || (param.empty() && !clear)) {
        return;
    }
    if (GameProperties::RefuseWhileRunning()) {
        return;
    }
    Reload();
    const int p = current_player;
    for (const std::size_t slot : Slots(p)) {
        auto& input = Global(slot);
        switch (kind) {
        case Capture::Button:
            input.buttons[std::clamp(capture_index, 0, Button::NumButtons - 1)] = param;
            break;
        case Capture::Stick: {
            auto& stick = input.analogs[std::clamp(capture_index, 0, Analog::NumAnalogs - 1)];
            if (param.empty()) {
                stick.clear();
                break;
            }
            // Keep the modifier and range the stick had
            Common::ParamPackage merged{param};
            const Common::ParamPackage old{stick};
            if (old.Has("modifier")) {
                merged.Set("modifier", old.Get("modifier", ""));
            }
            stick = merged.Serialize();
            break;
        }
        case Capture::Motion:
            input.motions[std::clamp(capture_index, 0, Motion::NumMotions - 1)] = param;
            break;
        default:
            break;
        }
    }
    SavePlayer(p);
}

void Controllers::cancelCapture() {
    if (capture_active) {
        EndCapture({}, false);
    }
}

void Controllers::clearCapture() {
    if (capture_active && capture_can_clear) {
        EndCapture({}, true);
    }
}

void Controllers::FinishAutoMap() {
    // Same rules as the first-run default (MainWindow::ApplyDefaultController): single SDL pads,
    // Steam's virtual pad first, motion from the Deck HID engine when the pad has none
    InputCommon::InputSubsystem& input = session->Input();
    const auto devices = input.GetInputDevices();
    InputCommon::MotionMapping deck_motion;
    for (const auto& device : devices) {
        if (device.Get("engine", "") == "deck_hid") {
            deck_motion = input.GetMotionMappingForDevice(device);
            break;
        }
    }
    for (const auto& device : devices) {
        if (!IsPad(device) || device.Has("guid2")) {
            continue;
        }
        AutoMapDevice entry;
        entry.name = QString::fromStdString(device.Get("display", ""));
        entry.steam = entry.name.contains(QLatin1String("Steam"));
        entry.buttons = input.GetButtonMappingForDevice(device);
        entry.analogs = input.GetAnalogMappingForDevice(device);
        entry.motions = input.GetMotionMappingForDevice(device);
        if (entry.motions.empty()) {
            entry.motions = deck_motion;
        }
        if (!entry.buttons.empty()) {
            found.push_back(std::move(entry));
        }
    }
    // Steam's pad on top: it is the one the first-run default takes
    std::stable_sort(found.begin(), found.end(),
                     [](const AutoMapDevice& a, const AutoMapDevice& b) { return a.steam > b.steam; });

    // The controllers go back to the menus before anything is asked
    capture_timer.stop();
    session->Close();
    session.reset();
    capture_kind = Capture::None;
    capture_active = false;
    SetCaptureText({}, {}, -1);

    if (found.empty()) {
        Dialogs::instance()->showMessage(tr("No controller found"),
                                         tr("Connect a controller (or check that Steam Input "
                                            "is on for JiNX) and try again."));
        return;
    }
    if (found.size() == 1) {
        ApplyAutoMap(0);
        return;
    }
    QStringList names;
    for (const AutoMapDevice& device : found) {
        names.push_back(device.name);
    }
    pending.reset(new Pending{Dialogs::instance()->askChoice(tr("Map from which controller?"),
                                                             names, 0),
                              Pending::What::AutoMapDevice, current_player});
}

void Controllers::ApplyAutoMap(int device) {
    if (device < 0 || device >= static_cast<int>(found.size()) ||
        GameProperties::RefuseWhileRunning()) {
        return;
    }
    const AutoMapDevice& chosen = found[device];
    Reload();
    const int p = current_player;
    // A Player 1 that was never set up becomes Handheld, like the first-run default
    if (p == 0 && !input_set_up) {
        Global(0).controller_type = ControllerType::Handheld;
    }
    const bool handheld = IsHandheld(p);
    for (const std::size_t slot : Slots(p)) {
        auto& input = Global(slot);
        if (slot == kHandheld) {
            input.controller_type = ControllerType::Handheld;
        }
        for (const auto& [id, param] : chosen.buttons) {
            input.buttons[id] = param.Serialize();
        }
        for (const auto& [id, param] : chosen.analogs) {
            input.analogs[id] = param.Serialize();
        }
        for (const auto& [id, param] : chosen.motions) {
            input.motions[id] = param.Serialize();
        }
    }
    if (handheld) {
        Global(kHandheld).connected = true;
        Global(0).connected = false;
    } else {
        Global(p).connected = true;
    }
    found.clear();
    if (SavePlayer(p) && handheld) {
        Settings::values.use_docked_mode.SetValue(Settings::ConsoleMode::Handheld);
        if (!Config().SaveSettingValues({&Settings::values.use_docked_mode})) {
            Dialogs::instance()->showMessage(tr("Cannot save"), SaveFailedText());
        }
    }
}

// Developer checks

QStringList CheckControllerLayout() {
    QStringList problems;
    const auto check = [&problems](const char* what, auto& table, int count) {
        std::set<int> seen;
        for (const Named& named : table) {
            if (named.id < 0 || named.id >= count || !seen.insert(named.id).second) {
                problems.push_back(QStringLiteral("controllers: %1 id %2 is out of range or listed twice")
                                       .arg(QLatin1String(what))
                                       .arg(named.id));
            }
        }
        if (static_cast<int>(seen.size()) != count) {
            problems.push_back(QStringLiteral("controllers: %1 lists %2 of %3")
                                   .arg(QLatin1String(what))
                                   .arg(seen.size())
                                   .arg(count));
        }
    };
    check("button", kButtons, Button::NumButtons);
    check("stick", kSticks, Analog::NumAnalogs);
    check("motion", kMotions, Motion::NumMotions);
    // Every type shows at least one binding; Player 1 can be Handheld, the others cannot
    for (const Named& type : kTypes) {
        const auto t = static_cast<ControllerType>(type.id);
        bool any = false;
        for (const Named& named : kButtons) {
            any = any || ShowsButton(t, named.id);
        }
        if (!any) {
            problems.push_back(QStringLiteral("controllers: type %1 shows no button").arg(type.id));
        }
    }
    const auto p1 = TypesFor(0);
    const auto p2 = TypesFor(1);
    if (std::find(p1.begin(), p1.end(), ControllerType::Handheld) == p1.end() ||
        std::find(p2.begin(), p2.end(), ControllerType::Handheld) != p2.end()) {
        problems.push_back(QStringLiteral("controllers: Handheld must be Player 1 only"));
    }
    return problems;
}

QStringList CheckControllerRoundTrip() {
    QStringList problems;
    QtConfig& config = Config();
    const QByteArray scratch = QByteArray(Common::GetJinxEnv("JINX_CHECK_SCRATCH_DIR", "EDINX_CHECK_SCRATCH_DIR"));
    if (scratch.isEmpty() ||
        !QString::fromStdString(config.GetConfigFilePath()).startsWith(QString::fromLocal8Bit(scratch))) {
        problems.push_back(QStringLiteral("controllers: refusing to write %1 outside JINX_CHECK_SCRATCH_DIR")
                               .arg(QString::fromStdString(config.GetConfigFilePath())));
        return problems;
    }
    const auto fail = [&problems](const QString& what) {
        problems.push_back(QStringLiteral("controllers: %1").arg(what));
    };

    // A file the front end wrote without touching the controllers is not set up
    config.RemoveControlPlayerValues({0, 1, 2, 3, 4, 5, 6, 7, kHandheld, 9});
    config.ReloadControlPlayerValues();
    config.SaveAllValues();
    if (QtConfig::HasInputConfig()) {
        fail(QStringLiteral("built-in keyboard bindings count as set up"));
    }

    // Player 1 as Handheld with an SDL binding: set up, and it reads back
    config.ReloadControlPlayerValues();
    const std::string binding = "engine:sdl,guid:0300000000000000,port:0,pad:0,button:3";
    for (const std::size_t slot : Slots(0)) {
        Global(slot).controller_type = ControllerType::Handheld;
        Global(slot).buttons[Button::A] = binding;
    }
    Global(0).connected = false;
    Global(kHandheld).connected = true;
    if (!config.SaveControlPlayerValuesOnly(Slots(0))) {
        fail(QStringLiteral("saving Player 1 failed"));
    }
    if (!QtConfig::HasInputConfig()) {
        fail(QStringLiteral("a saved Player 1 does not count as set up"));
    }
    Global(0).buttons[Button::A].clear();
    config.ReloadControlPlayerValues();
    if (Global(0).buttons[Button::A] != binding || Global(kHandheld).buttons[Button::A] != binding ||
        Global(0).controller_type != ControllerType::Handheld || !Global(kHandheld).connected) {
        fail(QStringLiteral("Player 1 did not read back as written"));
    }

    // A profile, given to a game, then taken back
    InputProfiles profiles;
    profiles.DeleteProfile("JiNX-check");
    if (!profiles.CreateProfile("JiNX-check", 0)) {
        fail(QStringLiteral("creating a profile failed"));
    }
    const auto game = QtConfig::OpenGameFile("0100EDC0EDC00000");
    if (!WriteGameProfile(*game, profiles, 0, "JiNX-check")) {
        fail(QStringLiteral("giving a game a profile failed"));
    }
    auto names = game->ReadControlProfileNames();
    if (names.empty() || names[0] != "JiNX-check") {
        fail(QStringLiteral("the game's profile did not read back"));
    }
    auto& players = Settings::values.players;
    game->ReloadControlPlayerValues();
    players.SetGlobal(false);
    if (players.GetValue()[0].buttons[Button::A] != binding ||
        players.GetValue()[kHandheld].buttons[Button::A] != binding) {
        fail(QStringLiteral("the game's bindings are not the profile's"));
    }
    players.SetGlobal(true);
    if (!WriteGameProfile(*game, profiles, 0, {})) {
        fail(QStringLiteral("putting a game back on the global input failed"));
    }
    names = game->ReadControlProfileNames();
    if (!names.empty() && !names[0].empty()) {
        fail(QStringLiteral("the game still names a profile"));
    }
    QFile file(QString::fromStdString(game->GetConfigFilePath()));
    if (file.open(QIODevice::ReadOnly) && file.readAll().contains("player_0_")) {
        fail(QStringLiteral("the game's file still has Player 1 keys"));
    }
    profiles.DeleteProfile("JiNX-check");

    // Reset: the first-run default applies again
    if (!config.RemoveControlPlayerValues(Slots(0)) || QtConfig::HasInputConfig()) {
        fail(QStringLiteral("reset left Player 1 set up"));
    }
    config.ReloadControlPlayerValues();
    return problems;
}

} // namespace JinxUi
