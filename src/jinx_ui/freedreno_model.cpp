// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include <QCoreApplication>
#include <QVariantMap>

#include "common/jinx_env.h"
#include "common/fs/fs_util.h"
#include "dialogs.h"
#include "freedreno_model.h"
#include "game_properties.h"

namespace JinxUi {

namespace Freedreno = FrontendCommon::Freedreno;

namespace {

struct Preset {
    const char* name;
    const char* description;
    Freedreno::Variables variables;
};

#define T(text) QT_TRANSLATE_NOOP("JinxUiFreedreno", text)

/// Eden's Android presets (FreedrenoPresets.kt), same variables.
const std::vector<Preset>& Presets() {
    static const std::vector<Preset> presets = {
        {T("None"), T("No variables: the driver's own defaults, for the best speed."), {}},
        {T("System memory"), T("Renders in system memory instead of on-chip memory (TU_DEBUG=sysmem). Slower, sometimes more stable."),
         {{"TU_DEBUG", "sysmem"}}},
        {T("No UBWC"), T("Turns off UBWC texture compression (TU_DEBUG=noubwc)."),
         {{"TU_DEBUG", "noubwc"}}},
        {T("No binning"), T("Turns off the binning pass (TU_DEBUG=nobin)."),
         {{"TU_DEBUG", "nobin"}}},
        {T("Capture command stream"), T("Writes the GPU command stream to files (FD_RD_DUMP). Large files, slow."),
         {{"FD_RD_DUMP", "enable"}}},
        {T("Capture first 100 frames"), T("Writes the command stream of frames 0 to 100 only."),
         {{"FD_RD_DUMP", "enable"}, {"FD_RD_DUMP_FRAMES", "0-100"}}},
        {T("Shader debugging"), T("Shader compiler debug options (IR3_SHADER_DEBUG=nouboopt,spillall)."),
         {{"IR3_SHADER_DEBUG", "nouboopt,spillall"}}},
        {T("GPU hang trace"), T("Traces GPU progress to find where it hangs (TU_BREADCRUMBS)."),
         {{"TU_BREADCRUMBS", "1"}}},
        {T("UBWC flag hint"), T("Developer feature: the TP UBWC flag hint (FD_DEV_FEATURES)."),
         {{"FD_DEV_FEATURES", "enable_tp_ubwc_flag_hint=1"}}},
    };
    return presets;
}

QString TrPreset(const char* text) {
    return QCoreApplication::translate("JinxUiFreedreno", text);
}

#undef T

QString Utf8(const std::string& text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

} // namespace

struct FreedrenoModel::Pending {
    enum class Type { Edit, AddName, AddValue, Preset, Clear, UseGlobal };
    int id = 0;
    Type type = Type::Edit;
    std::string name;
    int preset = -1;
};

FreedrenoModel::FreedrenoModel(QObject* parent) : QAbstractListModel(parent) {
    connect(Dialogs::instance(), &Dialogs::edited, this, &FreedrenoModel::OnEdited);
    connect(Dialogs::instance(), &Dialogs::answered, this, &FreedrenoModel::OnAnswered);
    Load();
}

FreedrenoModel::~FreedrenoModel() = default;

int FreedrenoModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(rows.size());
}

QVariant FreedrenoModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= static_cast<int>(rows.size())) {
        return {};
    }
    const auto& [name, value] = rows[index.row()];
    switch (role) {
    case NameRole:
        return Utf8(name);
    case ValueRole:
        return Utf8(value);
    case NoteRole:
        return JinxNote(name);
    default:
        return {};
    }
}

QHash<int, QByteArray> FreedrenoModel::roleNames() const {
    return {{NameRole, "name"}, {ValueRole, "value"}, {NoteRole, "note"}};
}

void FreedrenoModel::setTitleId(const QString& id) {
    if (id == game_id) {
        return;
    }
    game_id = id;
    program_id = GameProperties::ProgramId(id);
    Load();
}

QString FreedrenoModel::sourceText() const {
    if (perGame()) {
        return has_own ? tr("Set for this game") : tr("Global: this game uses the global variables");
    }
    return has_global ? QString{} : tr("No file yet");
}

QVariantList FreedrenoModel::presets() const {
    QVariantList out;
    for (const Preset& preset : Presets()) {
        QVariantMap entry;
        entry.insert(QStringLiteral("name"), TrPreset(preset.name));
        entry.insert(QStringLiteral("description"), TrPreset(preset.description));
        out.push_back(entry);
    }
    return out;
}

QString FreedrenoModel::JinxNote(const std::string& name) {
    switch (Freedreno::UsedByJinx(name)) {
    case Freedreno::JinxUse::ShaderDebug:
        return tr("JiNX adds \"nopreamble\" to this on Adreno 7xx GPUs (its own Turnip fix). Your flags are kept.");
    case Freedreno::JinxUse::VulkanLayers:
        return tr("JiNX removes the Steam VR layer (VK_LAYER_VALVE_fdm_injection) from this after your value is set. The rest of your value is kept.");
    case Freedreno::JinxUse::KeepVrLayer:
        return tr("Set to 1, this turns off JiNX's removal of the Steam VR layer, which can make games hang at start.");
    case Freedreno::JinxUse::Reserved:
        return tr("JiNX sets this itself. It is not applied.");
    case Freedreno::JinxUse::None:
        break;
    }
    return {};
}

void FreedrenoModel::Load() {
    beginResetModel();
    rows.clear();
    std::optional<Freedreno::Variables> global = Freedreno::Read(Freedreno::GlobalFile());
    has_global = global.has_value();
    std::optional<Freedreno::Variables> game;
    if (program_id != 0) {
        game = Freedreno::Read(Freedreno::GameFile(program_id));
    }
    has_own = game.has_value();
    const Freedreno::Variables& shown = has_own ? *game : global ? *global : Freedreno::Variables{};
    for (const auto& entry : shown) {
        rows.emplace_back(entry);
    }
    endResetModel();
    emit changed();
}

void FreedrenoModel::refresh() {
    Load();
}

void FreedrenoModel::Store(Freedreno::Variables next) {
    const auto file = program_id != 0 ? Freedreno::GameFile(program_id) : Freedreno::GlobalFile();
    if (!Freedreno::Write(file, next)) {
        Dialogs::instance()->showMessage(
            tr("Cannot save"),
            tr("%1 could not be saved. Check that the disk is not full or read-only.")
                .arg(QString::fromStdString(Common::FS::PathToUTF8String(file))));
    }
    Load();
}

void FreedrenoModel::edit(int row) {
    if (row < 0 || row >= static_cast<int>(rows.size())) {
        return;
    }
    const auto& [name, value] = rows[row];
    auto request = std::make_unique<Pending>();
    request->type = Pending::Type::Edit;
    request->name = name;
    request->id = Dialogs::instance()->askText(
        Utf8(name), tr("Applies from the next time a game starts."), Utf8(value));
    pending = std::move(request);
}

void FreedrenoModel::remove(int row) {
    if (row < 0 || row >= static_cast<int>(rows.size())) {
        return;
    }
    Freedreno::Variables next(rows.begin(), rows.end());
    next.erase(rows[row].first);
    Store(std::move(next));
}

void FreedrenoModel::add() {
    auto request = std::make_unique<Pending>();
    request->type = Pending::Type::AddName;
    request->id = Dialogs::instance()->askText(
        tr("Variable name"), tr("For example TU_DEBUG or FD_DEV_FEATURES. Letters, digits and _ only."),
        QString{});
    pending = std::move(request);
}

void FreedrenoModel::applyPreset(int index) {
    if (index < 0 || index >= static_cast<int>(Presets().size())) {
        return;
    }
    if (rows.empty()) {
        Store(Presets()[index].variables);
        return;
    }
    auto request = std::make_unique<Pending>();
    request->type = Pending::Type::Preset;
    request->preset = index;
    request->id = Dialogs::instance()->askConfirm(
        tr("Use \"%1\"?").arg(TrPreset(Presets()[index].name)),
        tr("The variables in the list are replaced by the preset's."), tr("Replace"), tr("Keep"));
    pending = std::move(request);
}

void FreedrenoModel::clearAll() {
    if (rows.empty()) {
        return;
    }
    auto request = std::make_unique<Pending>();
    request->type = Pending::Type::Clear;
    request->id = Dialogs::instance()->askConfirm(
        tr("Remove every variable?"),
        perGame() ? tr("This game then starts with no variables at all, not the global ones. Use \"Use global\" for those.")
                  : tr("Games then start with the driver's own defaults."),
        tr("Remove"), tr("Keep"));
    pending = std::move(request);
}

void FreedrenoModel::useGlobal() {
    if (!perGame() || !has_own) {
        return;
    }
    auto request = std::make_unique<Pending>();
    request->type = Pending::Type::UseGlobal;
    request->id = Dialogs::instance()->askConfirm(
        tr("Use the global variables?"),
        tr("This game's own variables are deleted. It then starts with the global ones."), tr("Use global"),
        tr("Keep"));
    pending = std::move(request);
}

void FreedrenoModel::OnAnswered(int id, bool accepted) {
    if (!pending || pending->id != id) {
        return;
    }
    const std::unique_ptr<Pending> done = std::move(pending);
    if (!accepted) {
        return;
    }
    switch (done->type) {
    case Pending::Type::Preset:
        Store(Presets()[done->preset].variables);
        break;
    case Pending::Type::Clear:
        Store({});
        break;
    case Pending::Type::UseGlobal:
        if (!Freedreno::Remove(Freedreno::GameFile(program_id))) {
            Dialogs::instance()->showMessage(tr("Cannot delete"),
                                             tr("This game's variables file could not be deleted."));
        }
        Load();
        break;
    default:
        break;
    }
}

void FreedrenoModel::OnEdited(int id, const QVariant& value) {
    if (!pending || pending->id != id) {
        return;
    }
    std::unique_ptr<Pending> done = std::move(pending);
    if (!value.isValid()) {
        return; // cancelled
    }
    const std::string text = value.toString().trimmed().toStdString();
    switch (done->type) {
    case Pending::Type::AddName: {
        if (!Freedreno::IsValidName(text)) {
            Dialogs::instance()->showMessage(
                tr("Not a variable name"),
                tr("A name has letters, digits and _ only, and does not start with a digit."));
            return;
        }
        if (Freedreno::UsedByJinx(text) == Freedreno::JinxUse::Reserved) {
            Dialogs::instance()->showMessage(tr("Not a variable name"), JinxNote(text));
            return;
        }
        QString current;
        for (const auto& [name, existing] : rows) {
            if (name == text) {
                current = Utf8(existing);
            }
        }
        const QString note = JinxNote(text);
        done->type = Pending::Type::AddValue;
        done->name = text;
        done->id = Dialogs::instance()->askText(
            Utf8(text), note.isEmpty() ? tr("Applies from the next time a game starts.") : note, current);
        pending = std::move(done);
        return;
    }
    case Pending::Type::Edit:
    case Pending::Type::AddValue: {
        // Kept as typed but for the ends: Mesa's lists never start or end with a space
        if (!Freedreno::IsValidValue(text)) {
            Dialogs::instance()->showMessage(tr("Cannot use this value"), tr("A value is one line of text."));
            return;
        }
        Freedreno::Variables next(rows.begin(), rows.end());
        next[done->name] = text;
        Store(std::move(next));
        return;
    }
    default:
        return;
    }
}

QStringList CheckFreedreno() {
    QStringList problems;
    const auto global = Freedreno::GlobalFile();
    const QString path = QString::fromStdString(Common::FS::PathToUTF8String(global));
    const QByteArray scratch = QByteArray(Common::GetJinxEnv("JINX_CHECK_SCRATCH_DIR", "EDINX_CHECK_SCRATCH_DIR"));
    if (scratch.isEmpty() || !path.startsWith(QString::fromLocal8Bit(scratch))) {
        problems.push_back(QStringLiteral("refusing to write %1: set JINX_CHECK_SCRATCH_DIR").arg(path));
        return problems;
    }
    constexpr u64 game = 0x0100000000ABC000ULL;
    const auto game_file = Freedreno::GameFile(game);
    std::error_code ec;
    if (std::filesystem::exists(global, ec) || std::filesystem::exists(game_file, ec)) {
        problems.push_back(QStringLiteral("%1 or the game's file exists already; not touching it").arg(path));
        return problems;
    }
    const auto expect = [&](bool ok, const QString& what) {
        if (!ok) {
            problems.push_back(what);
        }
    };

    // Names
    expect(Freedreno::IsValidName("TU_DEBUG") && Freedreno::IsValidName("_X1"), QStringLiteral("valid names refused"));
    expect(!Freedreno::IsValidName("") && !Freedreno::IsValidName("1A") && !Freedreno::IsValidName("A=B") &&
               !Freedreno::IsValidName("A B"),
           QStringLiteral("invalid names accepted"));
    expect(!Freedreno::IsValidValue("a\nb"), QStringLiteral("a line break in a value was accepted"));

    // Nothing written yet: no source
    expect(Freedreno::ForLaunch(game, false).source == Freedreno::Source::None,
           QStringLiteral("a source without any file"));

    // Global round trip, every name kept (also ones no list knows)
    const Freedreno::Variables global_values{{"TU_DEBUG", "sysmem,noubwc"},
                                             {"SOME_OTHER_NAME", "a b=c"},
                                             {"FD_DEV_FEATURES", "enable_tp_ubwc_flag_hint=1"}};
    expect(Freedreno::Write(global, global_values), QStringLiteral("writing the global file failed"));
    expect(Freedreno::Read(global) == global_values, QStringLiteral("the global file did not read back"));
    expect(!std::filesystem::exists(std::filesystem::path(global) += ".tmp", ec),
           QStringLiteral("a temporary file was left"));

    // Hand-written lines: comments, spaces around the name, CRLF, a line without '=', a bad name
    std::filesystem::create_directories(game_file.parent_path(), ec);
    {
        std::ofstream out(game_file.parent_path() / "hand.conf");
        out << "# comment\r\n  TU_DEBUG = nobin\r\nno equals sign\n1BAD=x\nEMPTY=\n";
    }
    const auto hand = Freedreno::Read(game_file.parent_path() / "hand.conf");
    expect(hand && hand->size() == 2 && hand->at("TU_DEBUG") == "nobin" && hand->at("EMPTY").empty(),
           QStringLiteral("hand-written lines read wrong"));
    std::filesystem::remove(game_file.parent_path() / "hand.conf", ec);

    // A game without a file uses the global one; with one, only its own; global-config start: global
    expect(Freedreno::ForLaunch(game, false).source == Freedreno::Source::Global,
           QStringLiteral("a game without a file did not use the global file"));
    const Freedreno::Variables game_values{{"TU_DEBUG", "nobin"}};
    expect(Freedreno::Write(game_file, game_values), QStringLiteral("writing the game's file failed"));
    const auto launch = Freedreno::ForLaunch(game, false);
    expect(launch.source == Freedreno::Source::Game && launch.variables == game_values,
           QStringLiteral("the game's own file was not used alone"));
    expect(Freedreno::ForLaunch(game, true).source == Freedreno::Source::Global,
           QStringLiteral("a global-settings start used the game's file"));
    // An empty game file means "none for this game", not "use global"
    expect(Freedreno::Write(game_file, {}), QStringLiteral("writing an empty game file failed"));
    const auto empty = Freedreno::ForLaunch(game, false);
    expect(empty.source == Freedreno::Source::Game && empty.variables.empty(),
           QStringLiteral("an empty game file fell back to global"));

    // The game process, as a Steam shortcut or the touch app starts it: --program-id first
    expect(Freedreno::Write(game_file, game_values), QStringLiteral("writing the game's file failed"));
    const auto applied_value = [] {
        const char* value = std::getenv("TU_DEBUG");
        return value ? std::string(value) : std::string("<unset>");
    };
    {
        char a0[] = "JiNX", a1[] = "--program-id", a2[] = "0100000000ABC000", a3[] = "-f", a4[] = "-g",
             a5[] = "/games/x.nsp";
        char* argv[] = {a0, a1, a2, a3, a4, a5, nullptr};
        unsetenv("TU_DEBUG");
        Freedreno::ApplyForGameProcess(6, argv, false);
        expect(applied_value() == "nobin", QStringLiteral("--program-id: the game's variable was not applied"));
        expect(std::getenv("SOME_OTHER_NAME") == nullptr,
               QStringLiteral("a global variable leaked into a game start"));
    }
    {
        char a0[] = "JiNX", a1[] = "--program-id=0100000000ABC000", a2[] = "-g", a3[] = "/games/x.nsp";
        char* argv[] = {a0, a1, a2, a3, nullptr};
        unsetenv("TU_DEBUG");
        Freedreno::ApplyForGameProcess(4, argv, false);
        expect(applied_value() == "nobin", QStringLiteral("--program-id=: the game's variable was not applied"));
    }
    {
        // An older shortcut: no id, only the global file
        char a0[] = "JiNX", a1[] = "-f", a2[] = "-g", a3[] = "/games/x.nsp";
        char* argv[] = {a0, a1, a2, a3, nullptr};
        unsetenv("TU_DEBUG");
        Freedreno::ApplyForGameProcess(4, argv, false);
        expect(applied_value() == "sysmem,noubwc",
               QStringLiteral("without --program-id the global file was not used"));
        // The environment form still works, and is removed again
        unsetenv("TU_DEBUG");
        setenv(Freedreno::PROGRAM_ID_ENV, "0100000000ABC000", 1);
        Freedreno::ApplyForGameProcess(4, argv, false);
        expect(applied_value() == "nobin", QStringLiteral("the environment program id was not used"));
        expect(std::getenv(Freedreno::PROGRAM_ID_ENV) == nullptr,
               QStringLiteral("the program id variable was left set"));
        // Reserved names are never applied
        expect(Freedreno::Write(global, {{Freedreno::PROGRAM_ID_ENV, "1"}}), QStringLiteral("writing failed"));
        Freedreno::ApplyForGameProcess(4, argv, true);
        expect(std::getenv(Freedreno::PROGRAM_ID_ENV) == nullptr, QStringLiteral("a reserved name was applied"));
    }
    unsetenv("TU_DEBUG");
    unsetenv("SOME_OTHER_NAME");
    unsetenv("FD_DEV_FEATURES");

    // Use global = the game's file is deleted
    expect(Freedreno::Remove(game_file) && !std::filesystem::exists(game_file, ec),
           QStringLiteral("deleting the game's file failed"));
    expect(Freedreno::Remove(global), QStringLiteral("deleting the global file failed"));
    std::filesystem::remove(game_file.parent_path(), ec);
    fprintf(stderr, "freedreno: global %s, game %s\n", qPrintable(path),
            Common::FS::PathToUTF8String(game_file).c_str());
    return problems;
}

} // namespace JinxUi
