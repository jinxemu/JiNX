// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "steam_shortcuts/live_backend.h"

#include <signal.h>

#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <system_error>

#include "common/jinx_env.h"
#include "steam_shortcuts/steam_paths.h"

namespace Jinx::SteamShortcuts {

namespace {

constexpr uint32_t kNonSteamAppType = 1073741824; // app_type of a non-Steam shortcut
constexpr size_t kMaxArtBytes = 32 * 1024 * 1024;

int ResolvePort(int port) {
    if (port > 0) {
        return port;
    }
    if (const char* env = Common::GetJinxEnv("JINX_STEAM_DEVTOOLS_PORT", "EDINX_STEAM_DEVTOOLS_PORT")) {
        const int p = std::atoi(env);
        if (p > 0 && p < 65536) {
            return p;
        }
    }
    return Cdp::kDefaultPort;
}

std::string HomeDir() {
    const char* home = std::getenv("HOME");
    return home ? home : "";
}

// The places Steam's root can be (native and Flatpak).
std::vector<std::filesystem::path> SteamRoots() {
    const std::filesystem::path home = HomeDir();
    std::vector<std::filesystem::path> roots;
    for (const auto& p : {home / ".steam/steam", home / ".local/share/Steam",
                          home / ".var/app/com.valvesoftware.Steam/data/Steam"}) {
        std::error_code ec;
        if (!std::filesystem::is_directory(p, ec)) {
            continue;
        }
        const auto canon = std::filesystem::canonical(p, ec);
        const auto& key = ec ? p : canon;
        bool dup = false;
        for (const auto& r : roots) {
            dup = dup || r == key;
        }
        if (!dup) {
            roots.push_back(key);
        }
    }
    return roots;
}

// Steam's pid from ~/.steam/steam.pid when that process is alive, else 0.
long SteamPid() {
    std::ifstream f(std::filesystem::path(HomeDir()) / ".steam/steam.pid");
    long pid = 0;
    if (!(f >> pid) || pid <= 0) {
        return 0;
    }
    return kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM ? pid : 0;
}

std::optional<std::string> ReadFile(const std::string& path, size_t limit) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        return std::nullopt;
    }
    std::string data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (f.bad() || data.size() > limit) {
        return std::nullopt;
    }
    return data;
}

std::string RandomToken() {
    static constexpr char kHex[] = "0123456789abcdef";
    std::random_device rd;
    std::string token;
    for (int i = 0; i < 16; ++i) {
        token += kHex[rd() & 0xf];
    }
    return token;
}

std::string Num(uint32_t n) {
    return std::to_string(n);
}


std::string IdArray(const std::vector<uint32_t>& ids) {
    std::string out = "[";
    for (size_t i = 0; i < ids.size(); ++i) {
        out += (i ? ", " : "") + Num(ids[i]);
    }
    return out + "]";
}

// The user collections Steam matches with `name` (GetUserCollectionsByName: its own name
// comparison), the exact name and a static one first, in `named`.
constexpr const char* kFindNamed = R"JS(const cs = window.collectionStore;
if (!cs || typeof cs.NewUnsavedCollection !== "function") throw new Error("Steam's collectionStore is missing");
const named = typeof cs.GetUserCollectionsByName === "function"
    ? Array.from(cs.GetUserCollectionsByName(name) || [])
    : Array.from(cs.userCollections || []).filter((c) => c && String(c.displayName).toLowerCase() === name.toLowerCase());
const rank = (c) => (c.displayName === name ? 0 : 2) + (c.bIsDynamic ? 1 : 0);
named.sort((x, y) => rank(x) - rank(y));
)JS";

} // namespace

namespace LiveScripts {

int AssetType(ArtKind kind) {
    // Steam's ELibraryAssetType: Capsule 0, Hero 1, Logo 2, Header 3, Icon 4.
    switch (kind) {
    case ArtKind::Grid:
        return 0;
    case ArtKind::Hero:
        return 1;
    case ArtKind::Logo:
        return 2;
    case ArtKind::Wide:
        return 3;
    case ArtKind::Icon:
        return -1;
    }
    return -1;
}

std::string Wrap(std::string_view body) {
    std::string js =
        "(async () => {\n"
        "const A = window.SteamClient && window.SteamClient.Apps;\n"
        "if (!A) throw new Error(\"SteamClient.Apps is missing\");\n"
        "const need = (f) => { if (typeof A[f] !== \"function\") "
        "throw new Error(\"SteamClient.Apps.\" + f + \" is missing\"); };\n";
    js.append(body);
    js += "\n})()";
    return js;
}

std::string List(int details_timeout_ms) {
    std::string body = "const T = " + std::to_string(kNonSteamAppType) + ";\n";
    body += "const wait = " + std::to_string(details_timeout_ms) + ";\n";
    body += R"JS(const found = new Map();
const cs = window.collectionStore;
for (const c of [cs && cs.allAppsCollection, cs && cs.localGamesCollection, cs && cs.deckDesktopApps]) {
    for (const a of (c && c.allApps) || []) {
        if (a && a.app_type === T) found.set(a.appid >>> 0, a.display_name || "");
    }
}
// The collections leave out hidden shortcuts: ours would look deleted and come back twice.
// A complete source is needed: appStore's map of every app overview (hidden ones too; Steam
// of 11-2026 has no GetAllShortcuts), or GetAllShortcuts where Steam still has it.
let complete = false;
const map = window.appStore && window.appStore.m_mapApps;
if (map && typeof map.values === "function") {
    for (const a of map.values()) {
        if (a && a.app_type === T) {
            const id = a.appid >>> 0;
            if (id && !found.get(id)) found.set(id, a.display_name || "");
        }
    }
    complete = true;
}
if (typeof A.GetAllShortcuts === "function") {
    try {
        for (const s of (await A.GetAllShortcuts()) || []) {
            const id = Number(s && s.appid) >>> 0;
            if (id && !found.get(id)) found.set(id, (s.data && s.data.strAppName) || "");
        }
        complete = true;
    } catch (e) { /* appStore may still be complete */ }
}
if (!complete) throw new Error("Steam gives no complete list of shortcuts (appStore.m_mapApps and SteamClient.Apps.GetAllShortcuts are both missing)");
need("RegisterForAppDetails");
const details = (id) => new Promise((resolve) => {
    let reg = null, done = false;
    const finish = (d) => {
        if (done) return;
        done = true;
        clearTimeout(timer);
        try { if (reg && reg.unregister) reg.unregister(); } catch (e) { /* gone */ }
        resolve(d || null);
    };
    const timer = setTimeout(() => finish(null), wait);
    try {
        reg = A.RegisterForAppDetails(id, finish);
        if (done && reg && reg.unregister) reg.unregister();
    } catch (e) { finish(null); }
});
return await Promise.all([...found].map(async ([appid, name]) => {
    const d = await details(appid);
    if (!d) return { appid, name, details: false };
    return { appid, name: d.strDisplayName || name, exe: d.strShortcutExe || "",
             start_dir: d.strShortcutStartDir || "", launch_options: d.strLaunchOptions || "",
             details: true };
}));)JS";
    return Wrap(body);
}

std::string Add(const Shortcut& s) {
    std::string body;
    body += "const name = " + Cdp::Quote(s.name) + ";\n";
    body += "const exe = " + Cdp::Quote(UnquotePath(s.exe)) + ";\n";
    body += "const dir = " + Cdp::Quote(UnquotePath(s.start_dir)) + ";\n";
    body += "const opts = " + Cdp::Quote(s.launch_options) + ";\n";
    body += "const icon = " + Cdp::Quote(s.icon) + ";\n";
    body += R"JS(need("AddShortcut");
const appid = Number(await A.AddShortcut(name, exe, dir, opts)) >>> 0;
if (!appid) throw new Error("Steam did not make the shortcut");
// A new shortcut is named after its program at first.
try { if (typeof A.SetShortcutName === "function") A.SetShortcutName(appid, name); } catch (e) { /* kept */ }
try { if (opts && typeof A.SetShortcutLaunchOptions === "function") A.SetShortcutLaunchOptions(appid, opts); } catch (e) { /* kept */ }
try { if (icon && typeof A.SetShortcutIcon === "function") A.SetShortcutIcon(appid, icon); } catch (e) { /* kept */ }
return appid;)JS";
    return Wrap(body);
}

std::string Call(std::string_view method, uint32_t appid, std::string_view arg) {
    const std::string m = Cdp::Quote(method);
    return Wrap("need(" + m + ");\nawait A[" + m + "](" + Num(appid) + ", " + Cdp::Quote(arg) +
                ");\nreturn true;");
}

std::string Remove(uint32_t appid) {
    return Wrap("need(\"RemoveShortcut\");\nawait A.RemoveShortcut(" + Num(appid) +
                ");\nreturn true;");
}

std::string CurrentUser() {
    return R"JS((() => {
const u = window.App && window.App.m_CurrentUser;
const id = u && u.strSteamID;
if (!id) throw new Error("Steam does not say which account is signed in");
return String(id);
})())JS";
}

std::optional<uint32_t> ParseCurrentUser(const Json::Value& value) {
    if (!value.IsString() || value.string.empty() || value.string.size() > 20) {
        return std::nullopt;
    }
    uint64_t id = 0;
    for (const char c : value.string) {
        if (c < '0' || c > '9') {
            return std::nullopt;
        }
        id = id * 10 + static_cast<uint64_t>(c - '0');
    }
    if (id <= SteamId64Base || id - SteamId64Base > 0xffffffffull) {
        return std::nullopt;
    }
    return static_cast<uint32_t>(id - SteamId64Base);
}

std::string ArtChunk(std::string_view token, std::string_view chunk, bool first) {
    const std::string t = Cdp::Quote(token);
    std::string js = "(() => {\nconst s = (globalThis.__jinxArt = globalThis.__jinxArt || {});\n";
    if (first) {
        js += "s[" + t + "] = [];\n";
    }
    js += "if (!s[" + t + "]) throw new Error(\"the art upload was lost\");\n";
    js += "s[" + t + "].push(" + Cdp::Quote(chunk) + ");\nreturn true;\n})()";
    return js;
}

std::string ArtApply(std::string_view token, uint32_t appid, int asset_type) {
    const std::string t = Cdp::Quote(token);
    std::string body = "need(\"SetCustomArtworkForApp\");\n";
    body += "const s = globalThis.__jinxArt || {};\n";
    body += "const parts = s[" + t + "];\ndelete s[" + t + "];\n";
    body += "if (!parts) throw new Error(\"the art upload was lost\");\n";
    body += "await A.SetCustomArtworkForApp(" + Num(appid) + ", parts.join(\"\"), \"png\", " +
            std::to_string(asset_type) + ");\n";
    if (asset_type == AssetType(ArtKind::Logo)) {
        // A shortcut's custom logo shows blank until it has a position, so a logo without one
        // gets the one the SteamGridDB Decky plugin gives (src/hooks/useSGDB.tsx:147-151). A
        // position the user set stays. Not fatal: the logo itself is in.
        body += "const appid = " + Num(appid) + ";\n";
        body += R"JS(try {
    const ov = window.appStore && typeof window.appStore.GetAppOverviewByAppID === "function"
        ? window.appStore.GetAppOverviewByAppID(appid) : null;
    const ds = window.appDetailsStore;
    const has = ov && ds && typeof ds.GetCustomLogoPosition === "function" && ds.GetCustomLogoPosition(ov);
    if (!has && typeof A.SetCustomLogoPositionForApp === "function") {
        await A.SetCustomLogoPositionForApp(appid, JSON.stringify({ nVersion: 1, logoPosition:
            { pinnedPosition: "BottomLeft", nWidthPct: 50, nHeightPct: 50 } }));
    }
} catch (e) { /* the logo is set; only its position is missing */ }
)JS";
    }
    body += "return true;";
    return Wrap(body);
}

std::string ArtDrop(std::string_view token) {
    return "(() => { if (globalThis.__jinxArt) delete globalThis.__jinxArt[" +
           Cdp::Quote(token) + "]; return true; })()";
}

std::string EnsureCollection(std::string_view name, const std::vector<uint32_t>& add,
                             const std::vector<uint32_t>& remove, int wait_ms) {
    std::string body = "const name = " + Cdp::Quote(name) + ";\n";
    body += "const want = " + IdArray(add) + ";\n";
    body += "const drop = " + IdArray(remove) + ";\n";
    body += "const wait = " + std::to_string(wait_ms > 0 ? wait_ms : 0) + ";\n";
    body += kFindNamed;
    body += R"JS(const as = window.appStore;
const byId = as && typeof as.GetAppOverviewByAppID === "function";
const map = as && as.m_mapApps && typeof as.m_mapApps.get === "function" ? as.m_mapApps : null;
if (!byId && !map) throw new Error("Steam's appStore has no app overviews");
const overview = (id) => {
    try { return (byId ? as.GetAppOverviewByAppID(id) : map.get(id)) || null; } catch (e) { return null; }
};
// Saving a new collection deletes every user collection Steam matches with its name
// (CCollectionStore.SaveCollection), so any match is used and a new one is made only when
// nothing matches: never a second one, never one of the user's lost.
let c = named[0] || null;
if (c && c.bIsDynamic) throw new Error("it is a dynamic collection, which JiNX leaves alone");
const has = (id) => !!(c && c.apps && typeof c.apps.has === "function" && c.apps.has(id));
// A shortcut added a moment ago may have no app overview yet
let late = want.filter((id) => !has(id) && !overview(id));
for (const end = Date.now() + wait; late.length && Date.now() < end;) {
    await new Promise((r) => setTimeout(r, 100));
    late = late.filter((id) => !overview(id));
}
const ready = want.filter((id) => !has(id) && overview(id));
let created = false, added = 0, removed = 0;
if (!c) {
    if (!ready.length) return { id: "", created, added, removed, missing: late };
    // Static (no filter), filled with app overviews, then saved: MoonDeck's
    // getOrCreateCollection.ts and decky-frontend-lib's CCollectionStore types
    c = cs.NewUnsavedCollection(name, undefined, ready.map(overview));
    if (!c) throw new Error("Steam did not make the collection");
    await c.Save();
    created = true;
    added = ready.length;
} else {
    const dd = typeof c.AsDragDropCollection === "function" ? c.AsDragDropCollection() : null;
    if (!dd) throw new Error("Steam does not let apps be added to it");
    const manual = c.internalAddedList || c.m_setAddedManually;
    const listed = (id) => has(id) || !!(manual && typeof manual.has === "function" && manual.has(id));
    // A removed shortcut has no overview any more; Steam's CCollection.RemoveApps reads only .appid
    const out = drop.filter(listed).map((id) => overview(id) || { appid: id });
    if (ready.length) dd.AddApps(ready.map(overview));
    if (out.length) dd.RemoveApps(out);
    if (ready.length || out.length) await c.Save();
    added = ready.length;
    removed = out.length;
}
return { id: String(c.id || ""), created, added, removed, missing: want.filter((id) => !has(id)) };)JS";
    return Wrap(body);
}

std::string FindCollection(std::string_view name) {
    std::string js = "(() => {\nconst name = " + Cdp::Quote(name) + ";\n";
    js += kFindNamed;
    js += R"JS(const c = named[0];
if (!c) return null;
const apps = c.apps && typeof c.apps.size === "number" ? c.apps.size : (c.allApps || []).length;
return { id: String(c.id || ""), name: String(c.displayName || ""), apps, dynamic: !!c.bIsDynamic };
})())JS";
    return js;
}

bool ParseEnsureCollection(const Json::Value& value, std::string& reason) {
    reason.clear();
    const Json::Value* missing = value.Find("missing");
    if (!value.IsObject() || missing == nullptr || !missing->IsArray()) {
        reason = "Steam's answer came back in an unexpected shape";
        return false;
    }
    if (!missing->array.empty()) {
        const size_t n = missing->array.size();
        reason = std::to_string(n) + (n == 1 ? " shortcut is" : " shortcuts are") +
                 " not in it yet (Steam had no app overview for " + (n == 1 ? "it" : "them") +
                 " in time); the next sync adds " + (n == 1 ? "it" : "them");
        return false;
    }
    return true;
}

std::string QuotePath(std::string_view path) {
    if (path.size() >= 2 && path.front() == '"' && path.back() == '"') {
        return std::string(path);
    }
    return "\"" + std::string(path) + "\"";
}

std::string UnquotePath(std::string_view path) {
    if (path.size() >= 2 && path.front() == '"' && path.back() == '"') {
        path = path.substr(1, path.size() - 2);
    }
    return std::string(path);
}

std::optional<std::vector<Shortcut>> ParseList(const Json::Value& value, size_t& missing_details) {
    missing_details = 0;
    if (!value.IsArray()) {
        return std::nullopt;
    }
    std::vector<Shortcut> out;
    for (const auto& item : value.array) {
        if (!item.IsObject()) {
            return std::nullopt;
        }
        const double id = item.NumberOr("appid", 0);
        if (id <= 0 || id > 4294967295.0) {
            continue;
        }
        Shortcut s;
        s.appid = static_cast<uint32_t>(id);
        s.name = item.StringOr("name");
        s.exe = UnquotePath(item.StringOr("exe"));
        s.start_dir = UnquotePath(item.StringOr("start_dir"));
        s.launch_options = item.StringOr("launch_options");
        if (!item.BoolOr("details", false)) {
            ++missing_details;
            s.details_known = false;
        }
        out.push_back(std::move(s));
    }
    return out;
}

} // namespace LiveScripts

std::string DescribeUnreachable(int port) {
    if (SteamPid() == 0) {
        return "Steam is not running";
    }
    std::string where;
    for (const auto& root : SteamRoots()) {
        std::error_code ec;
        if (std::filesystem::exists(root / ".cef-enable-remote-debugging", ec)) {
            return "Steam is running and remote debugging is set up, but nothing answers on "
                   "127.0.0.1:" +
                   std::to_string(port) + "; restart Steam to turn it on";
        }
        if (where.empty()) {
            where = (root / ".cef-enable-remote-debugging").string();
        }
    }
    return "Steam is running without its DevTools port (127.0.0.1:" + std::to_string(port) +
           "); create the empty file " + (where.empty() ? "<Steam folder>/.cef-enable-remote-debugging" : where) +
           " (Decky Loader does the same) and restart Steam";
}

LiveBackend::LiveBackend(LiveOptions options_) : options(options_) {}

LiveBackend::~LiveBackend() = default;

bool LiveBackend::Fail(std::string why) {
    last_error = std::move(why);
    return false;
}

bool LiveBackend::Connect() {
    const Cdp::CancelScope scope(options.cancel);
    client.Close();
    const int port = ResolvePort(options.port);
    std::string error;
    const auto body = Cdp::HttpGet(port, "/json", options.connect_timeout_ms, error);
    if (!body) {
        if (Cdp::Cancelled()) {
            return Fail("cancelled");
        }
        if (error == "connection refused" || error == "connect failed" ||
            error == "connect timed out") {
            return Fail(DescribeUnreachable(port));
        }
        return Fail("Steam's DevTools port did not answer properly: " + error);
    }
    const auto target = Cdp::PickSharedContext(Cdp::ParseTargets(*body));
    if (!target) {
        return Fail("Steam's DevTools port is open but its shared page (SharedJSContext) is "
                    "missing; Steam may still be starting");
    }
    if (!client.Connect(port, target->ws_path, options.connect_timeout_ms)) {
        return Fail("could not open Steam's shared page over the DevTools port");
    }
    last_error.clear();
    return true;
}

std::optional<Json::Value> LiveBackend::Run(const std::string& script, int timeout_ms) {
    const Cdp::CancelScope scope(options.cancel);
    if (Cdp::Cancelled()) {
        Fail("cancelled");
        return std::nullopt;
    }
    if (!client.IsOpen() && !Connect()) {
        return std::nullopt;
    }
    auto result = client.Evaluate(script, timeout_ms);
    if (!result.value && !result.sent) {
        // The connection was gone before the call left (Steam's page reloaded): once more.
        if (!Connect()) {
            return std::nullopt;
        }
        result = client.Evaluate(script, timeout_ms);
    }
    if (!result.value) {
        Fail(Cdp::Cancelled()       ? "cancelled"
             : result.error.empty() ? "Steam did not answer"
                                    : result.error);
        return std::nullopt;
    }
    last_error.clear();
    return result.value;
}

bool LiveBackend::RunVoid(const std::string& script) {
    return Run(script, options.call_timeout_ms).has_value();
}

std::optional<std::vector<Shortcut>> LiveBackend::List() {
    const auto value = Run(LiveScripts::List(options.details_timeout_ms), options.list_timeout_ms);
    if (!value) {
        return std::nullopt;
    }
    size_t missing = 0;
    auto list = LiveScripts::ParseList(*value, missing);
    if (!list) {
        Fail("Steam's shortcut list came back in an unexpected shape");
        return std::nullopt;
    }
    if (missing > 0) {
        last_error = std::to_string(missing) + " shortcut(s) without details from Steam in time";
    }
    return list;
}

std::optional<uint32_t> LiveBackend::Add(const Shortcut& shortcut) {
    if (shortcut.name.empty() || shortcut.exe.empty()) {
        Fail("a shortcut needs a name and a program");
        return std::nullopt;
    }
    const auto value = Run(LiveScripts::Add(shortcut), options.call_timeout_ms);
    if (!value) {
        return std::nullopt;
    }
    if (value->type != Json::Value::Type::Number || value->number <= 0 ||
        value->number > 4294967295.0) {
        Fail("Steam returned no app id for the new shortcut");
        return std::nullopt;
    }
    return static_cast<uint32_t>(value->number);
}

bool LiveBackend::Rename(uint32_t appid, const std::string& name) {
    if (name.empty()) {
        return Fail("empty shortcut name");
    }
    return RunVoid(LiveScripts::Call("SetShortcutName", appid, name));
}

bool LiveBackend::SetLaunchOptions(uint32_t appid, const std::string& opts) {
    return RunVoid(LiveScripts::Call("SetShortcutLaunchOptions", appid, opts));
}

bool LiveBackend::SetExe(uint32_t appid, const std::string& exe) {
    if (exe.empty()) {
        return Fail("empty program path");
    }
    return RunVoid(LiveScripts::Call("SetShortcutExe", appid, LiveScripts::QuotePath(exe)));
}

bool LiveBackend::SetStartDir(uint32_t appid, const std::string& dir) {
    return RunVoid(LiveScripts::Call("SetShortcutStartDir", appid, LiveScripts::QuotePath(dir)));
}

bool LiveBackend::SetIcon(uint32_t appid, const std::string& path) {
    return RunVoid(LiveScripts::Call("SetShortcutIcon", appid, path));
}

bool LiveBackend::SetArt(uint32_t appid, ArtKind kind, const std::string& png_path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(png_path, ec)) {
        return Fail("art file not found: " + png_path);
    }
    if (kind == ArtKind::Icon) {
        return SetIcon(appid, png_path);
    }
    const auto data = ReadFile(png_path, kMaxArtBytes);
    if (!data) {
        return Fail("could not read the art file " + png_path);
    }
    if (data->compare(0, 8, "\x89PNG\r\n\x1a\n") != 0) {
        return Fail("not a PNG file: " + png_path);
    }
    const std::string b64 = Cdp::Base64(*data);
    const std::string token = RandomToken();
    const size_t chunk = options.art_chunk > 0 ? options.art_chunk : b64.size();
    for (size_t at = 0; at < b64.size(); at += chunk) {
        const std::string_view part = std::string_view(b64).substr(at, chunk);
        if (!Run(LiveScripts::ArtChunk(token, part, at == 0), options.call_timeout_ms)) {
            const std::string why = last_error;
            Run(LiveScripts::ArtDrop(token), options.connect_timeout_ms);
            return Fail(why);
        }
    }
    if (!Run(LiveScripts::ArtApply(token, appid, LiveScripts::AssetType(kind)),
             options.call_timeout_ms)) {
        const std::string why = last_error;
        Run(LiveScripts::ArtDrop(token), options.connect_timeout_ms);
        return Fail(why);
    }
    return true;
}

std::optional<uint32_t> LiveBackend::RunningAccountId() {
    const auto value = Run(LiveScripts::CurrentUser(), options.call_timeout_ms);
    if (!value) {
        return std::nullopt;
    }
    const auto id = LiveScripts::ParseCurrentUser(*value);
    if (!id) {
        Fail("Steam's signed-in account came back in an unexpected shape");
    }
    return id;
}

bool LiveBackend::Remove(uint32_t appid) {
    return RunVoid(LiveScripts::Remove(appid));
}

bool LiveBackend::EnsureCollection(const std::string& name, const std::vector<uint32_t>& add,
                                   const std::vector<uint32_t>& remove, std::string& reason) {
    if (name.empty()) {
        reason = "no collection name";
        return Fail(reason);
    }
    const auto value = Run(LiveScripts::EnsureCollection(name, add, remove, options.collection_wait_ms),
                           options.call_timeout_ms + options.collection_wait_ms);
    if (!value) {
        reason = last_error;
        return false;
    }
    if (!LiveScripts::ParseEnsureCollection(*value, reason)) {
        return Fail(reason);
    }
    return true;
}

std::optional<LiveBackend::CollectionInfo> LiveBackend::FindCollection(const std::string& name) {
    const auto value = Run(LiveScripts::FindCollection(name), options.call_timeout_ms);
    if (!value || value->IsNull()) {
        return std::nullopt;
    }
    if (!value->IsObject()) {
        Fail("Steam's collection came back in an unexpected shape");
        return std::nullopt;
    }
    CollectionInfo info;
    info.id = value->StringOr("id");
    info.name = value->StringOr("name");
    const double apps = value->NumberOr("apps", 0);
    info.apps = apps > 0 ? static_cast<size_t>(apps) : 0;
    info.dynamic = value->BoolOr("dynamic", false);
    return info;
}

} // namespace Jinx::SteamShortcuts
