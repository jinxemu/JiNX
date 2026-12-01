// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* BotW 1.9.0 companion module.
   Pushes live game state to the JiNX companion service "edx:cmp" (schema botw/1) and carries out a few player
   actions through the game's own code paths. Inert on any other build, on a real Switch and without the service.
   The BOTWCMP log lines (actions, results, steps) and the read-only hooks P1/P2 are part of the module. */
#include "lib.hpp"
#include "lib/hook/inline.hpp"
#include "lib/hook/trampoline.hpp"

#include "companion-client/companion_client.hpp"
#include "game.hpp"
#include "logic.hpp"

#include <cstdint>
#include <cstring>
#include <type_traits>
#include <utility>
#include <new>


using namespace botwcmp;
namespace G = botwcmp::game;
namespace off = botwcmp::game::off;

#define PLOG(...) Logging.Log(__VA_ARGS__)

namespace {

/* ================================================================== constants */
constexpr int kMaxItems = 450;
constexpr size_t kStateBufSize = 128 * 1024;
constexpr size_t kSmallBufSize = 4096;
constexpr uint64_t kProgramId = 0x01007EF00011E000ull;
constexpr char kHello[] =
    R"({"schema":"botw/1","module":{"name":"botw-companion","version":"0.1.0","gameVersion":"1.9.0"}})";
constexpr int kPinSlots = 200;

/* ================================================================== time (CPU virtual counter, no kernel call) */
inline uint64_t Cnt() { uint64_t v; asm volatile("isb; mrs %0, cntvct_el0" : "=r"(v)); return v; }
inline uint64_t Frq() { uint64_t v; asm volatile("mrs %0, cntfrq_el0" : "=r"(v)); return v ? v : 19200000; }
uint64_t g_freq = 19200000, g_t0 = 0;
uint64_t Ms(uint64_t ms) { return g_freq / 1000 * ms; }

/* ================================================================== state */
alignas(edinx_companion::Client) uint8_t g_clientStorage[sizeof(edinx_companion::Client)];
edinx_companion::Client* g_client = nullptr;

char g_stateBuf[kStateBufSize];
char g_cmdBuf[edinx_companion::CommandBufferSize];
char g_smallBuf[kSmallBufSize];
JsonWriter g_sw(g_stateBuf, sizeof g_stateBuf);
JsonWriter g_rw(g_smallBuf, sizeof g_smallBuf);

bool g_active = false;    /* service open, hooks installed */
uint64_t g_frame = 0;
uint32_t g_clients = 0;
uint64_t g_seq = 0;
bool g_fullPending = true;
bool g_afterLoad = false;
bool g_loading = false;
/* load tracking (logic.hpp): the run state is no load signal */
LoadTracker g_load;
[[maybe_unused]] bool g_h2Ok = false;   /* the UI-calc hook H2 is installed: the eat op groups and the menu path run there */
[[maybe_unused]] bool g_pinEntryOk = false;   /* the entry words of PlaceBySlot and the two commit functions matched (checked once at start) */
[[maybe_unused]] bool g_visibleEntryOk = true;   /* the entry words of the visible-path calls matched; false = always the silent path */
[[maybe_unused]] bool g_menuEntryOk = true;            /* menu entry words matched (checked once at start); false = the menu-open path answers busy / in_menu */
bool g_callsOk = false;               /* this frame: game functions may be called (player, no event, no load) */
float g_prevPos[3] = {};
bool g_prevPosValid = false;
uintptr_t g_prevPlayer = 0;
bool g_overflowLogged = false;
bool g_popErrLogged = false;

/* ---- scanned inventory ---- */
struct ScanItem {
    uintptr_t ptr;
    ItemFields f;
    char key[176];
    uint64_t keyHash;
    uint32_t actions;
    int32_t held;
    ItemTags tags;   /* kept for the per-condition eat log line */
    bool confirm;    /* The game's menu would ask before this eat */
    bool hasEffect;  /* The `effect` object is pushed for type 8 and for type 7 with CanUse and hearts > 0 */
    FoodEffect fx;
};
ScanItem g_items[kMaxItems];
int g_itemN = 0;
uintptr_t g_held[5];
uint8_t g_heldB8[5], g_heldB9[5];
PlayerGates g_gates;
int32_t g_slotsMax[3];
bool g_slotsOk[3];
uint64_t g_invHash = 0;

/* ---- scanned map ---- */
/* the points table JiNX sends after the hello (empty until then: no points) */
botw_points::Table g_table;
bool g_tableTried = false;
int FoundCount() { return g_table.count + g_table.extraCount; }
Tri g_ptUnlocked[botw_points::kMaxPoints];
Tri g_ptCleared[botw_points::kMaxPoints];
Tri g_towerFlag[15];
/* Discovered = Location_<key> s32 > 0, for the travel points (index < count) and the other drawn points (extra) */
static_assert(botw_points::kMaxFound <= LocWatch::kMax, "LocWatch too small for the points table");
static_assert(botw_points::kMaxPoints <= PointTracker::kMax, "PointTracker too small for the points table");
Tri g_discovered[botw_points::kMaxFound];
uint64_t g_foundHash = 0;
uint64_t g_lastFoundScanFrame = ~0ull;
const char* FoundId(int i) { return i < g_table.count ? g_table.points[i].id : g_table.extra[i - g_table.count].id; }
const char* FoundFlag(int i) { return i < g_table.count ? g_table.points[i].foundFlag : g_table.extra[i - g_table.count].foundFlag; }
LocWatch g_locWatch;
bool g_locFirst[botw_points::kMaxFound];   /* first point id that uses a flag (the Divine Beast records share one) */
bool g_locInit = false, g_locDumped = false;
struct Pin { int32_t kind; float x, z; };
Pin g_pins[kPinSlots];
/* entries the game's map draws besides user pins and stamps; rebuilt by every map scan from plain memory reads */
enum class MapCat : uint8_t { Death, Guide, Challenge, Medallion };
struct Extra { MapCat cat; int32_t idx, kind; float x, z; };
constexpr int kExtraCap = 96;
Extra g_extra[kExtraCap];
int g_extraN = 0;
int g_pinN = 0;
bool g_pinsValid = false;
uint32_t g_pinsMax = 0;
uint64_t g_mapHash = 0;

/* ---- pushed-state trackers ---- */
ItemTracker g_itemTrack;
PointTracker g_pointTrack;
PlayerRate g_playerRate;
uint64_t g_lastStatusHash = 0, g_lastInvHash = 0, g_lastMapHash = 0;
bool g_haveStatus = false, g_haveInv = false, g_haveMap = false;

/* ================================================================== helpers */
uint64_t HashStr(const char* s) { return FnvStr(s); }
[[maybe_unused]] const char* Bit(bool b) { return b ? "1" : "0"; }

bool PushState(const JsonWriter& w) {
    if (!w.Ok()) return false;
    uint32_t clients = 0;
    const auto rc = g_client->PushState(w.Data(), w.Size(), &clients);
    return rc == 0;
}
void PushSmall() {
    if (!g_rw.Ok()) return;
    uint32_t clients = 0;
    g_client->PushResult(g_rw.Data(), g_rw.Size(), &clients);
}

/* ================================================================== scans */
/* Effect source. Cooked dishes (CookResult) and an unknown tag: the pouch fields (+0x80 hearts, +0x84 seconds, +0x8c id,
   +0x90 level). Roasted/boiled type 8 (not CookResult): Food_ReadRawEffect (ActorInfo). Raw type 7 with CanUse:
   Food_ReadHearts. The two game reads fill only a local array / return a number and depend on the item NAME
   only, so each name is read once and cached. */
struct NameFx { uint64_t hash; int id, hearts, level, duration; };
NameFx g_nameFx[192];
int g_nameFxN = 0;
bool NameEffect(const G::Objects& o, uintptr_t item, const ItemFields& f, NameFx& out) {
    const uint64_t h = HashStr(f.name) * 31 + (uint64_t)f.type;
    for (int i = 0; i < g_nameFxN; i++) if (g_nameFx[i].hash == h) { out = g_nameFx[i]; return true; }
    if (g_nameFxN >= 192 || !o.actorInfo || !item) return false;   /* full or no ActorInfo yet: not read, nothing shown */
    NameFx r{h, -1, 0, 0, 0};
    const uintptr_t nameObj = G::NameObject(item);
    if (f.type == 7) {
        r.hearts = G::FoodReadHeartsCall(nameObj);
    } else {
        int32_t out7[7] = {-1, 0, 0, 0, 0, 0, 0};
        G::FoodReadRawEffectCall(nameObj, out7);
        float f5 = 0;
        std::memcpy(&f5, &out7[5], 4);
        r.id = out7[0];
        r.level = out7[1];
        r.hearts = out7[2];
        r.duration = Finite(f5) ? (int)RoundF(f5 / 30.0f) : 0;   /* out[5] is frames */
    }
    if (r.hearts < 0) r.hearts = 0;
    g_nameFx[g_nameFxN++] = r;
    out = r;
    return true;
}
/* "Full" reads, once per scan and only when an item needs them. Life: Food_IsLifeFull(g_FoodTable). Stamina: HUD current (UiMgr + 0x54) equals the
   HUD maximum (+ 0x50) within the game's 0.01 epsilon. */
int g_lifeFull = -1, g_stamFull = -1;   /* -1 = not read this scan, 2 = unreadable */
bool LifeFull(bool* v) {
    if (g_lifeFull == -1) { bool f = false; g_lifeFull = G::FoodLifeFull(&f) ? (f ? 1 : 0) : 2; }
    *v = g_lifeFull == 1;
    return g_lifeFull != 2;
}
bool StaminaFull(const G::Objects& o) {
    if (g_stamFull == -1) {
        float cur = 0, mx = 0;
        const bool ok = o.ui && G::Rd<float>(o.ui + 0x54, cur) && G::Rd<float>(o.ui + 0x50, mx) && Finite(cur) && Finite(mx);
        g_stamFull = ok ? ((cur - mx <= 0.01f && mx - cur <= 0.01f) ? 1 : 0) : 2;
    }
    return g_stamFull == 1;
}
void ComputeConfirm(const G::Objects& o, ScanItem& s) {
    s.confirm = false;
    if (!s.hasEffect || !EatConfirmPossible(s.fx.typeId, s.fx.hearts)) return;
    bool lf = false;
    if (!LifeFull(&lf)) lf = false;   /* unreadable: no confirm flag */
    s.confirm = EatNeedsConfirm(s.fx.typeId, s.fx.hearts, lf, s.fx.typeId == 14 && StaminaFull(o));
}
void ComputeEffect(const G::Objects& o, ScanItem& s) {
    s.hasEffect = false;
    s.fx = FoodEffect{};
    const ItemFields& f = s.f;
    if (f.type == 8) {
        int id = (int)RoundF(f.f8c), hearts = f.f80 > 0 ? f.f80 : 0, level = (int)RoundF(f.f90), dur = f.f84;
        if (s.tags.cookResult == Tri::False) {
            NameFx r;
            id = -1; hearts = 0; level = 0; dur = 0;
            if (NameEffect(o, s.ptr, f, r)) { id = r.id; hearts = r.hearts; level = r.level; dur = r.duration; }
        }
        s.fx = MakeFoodEffect(id, hearts, level, dur);
        s.hasEffect = true;
    } else if (f.type == 7 && s.tags.canUse == Tri::True) {
        NameFx r;
        if (NameEffect(o, s.ptr, f, r) && r.hearts > 0) { s.fx = MakeFoodEffect(-1, r.hearts, 0, 0); s.hasEffect = true; }
    }
}
void ScanInventory(const G::Objects& o) {
    g_itemN = 0;
    g_lifeFull = g_stamFull = -1;
    G::ReadGates(o, g_gates);
    G::ReadHeld(o, g_held, g_heldB8, g_heldB9);
    static const char* const slotFlags[3] = {"WeaponPorchStockNum", "BowPorchStockNum", "ShieldPorchStockNum"};
    for (int i = 0; i < 3; i++) g_slotsOk[i] = G::FlagS32(o, slotFlags[i], &g_slotsMax[i]);

    uint64_t h = FnvU64(0x494e56, 0xcbf29ce484222325ull);
    if (o.pmdm) {
        const uintptr_t header = o.pmdm + 0x68;
        uintptr_t node = G::Ptr(o.pmdm + 0x70);
        for (int steps = 0; node && node != header && steps < 450; steps++) {
            const uintptr_t item = node - 8;
            const uintptr_t next = G::Ptr(node + 8);
            ScanItem& s = g_items[g_itemN];
            bool inInv = false;
            if (G::ReadItem(item, s.f, &inInv) && inInv && CategoryIndex(s.f.type) >= 0 && g_itemN < kMaxItems) {
                s.ptr = item;
                const size_t n = ItemKeyPrefix(s.f, s.key, sizeof s.key);
                if (n) {
                    int ord = 1;
                    for (int j = 0; j < g_itemN; j++)
                        if (KeyHasPrefix(g_items[j].key, s.key, n)) ord++;
                    if (ItemKeyFinish(s.key, n, sizeof s.key, ord)) {
                        s.keyHash = HashStr(s.key);
                        ItemTags tags;
                        G::ReadTags(o, s.f, tags);
                        s.tags = tags;
                        ComputeEffect(o, s);
                        ComputeConfirm(o, s);
                        s.actions = ActionsFor(s.f, tags, g_gates);
                        s.held = 0;
                        for (int k = 0; k < 5; k++) if (g_held[k] == item) s.held++;
                        h = FnvStr(s.key, h);
                        h = Fnv1a(&s.f, sizeof s.f, h);
                        h = FnvU64(((uint64_t)s.actions << 32) | (uint32_t)s.held | (s.confirm ? 0x100000000000000ull : 0), h);
                        g_itemN++;
                    }
                }
            }
            node = next;
        }
    }
    for (int i = 0; i < 3; i++) h = FnvU64(g_slotsOk[i] ? (uint64_t)(uint32_t)g_slotsMax[i] : ~0ull, h);
    for (int k = 0; k < 5; k++) {
        int idx = -1;
        for (int j = 0; j < g_itemN; j++) if (g_items[j].ptr == g_held[k]) { idx = j; break; }
        h = FnvU64((uint64_t)(int64_t)idx, h);
    }
    g_invHash = h;
}

[[maybe_unused]] const ScanItem* FindByKey(const char* key) {
    for (int i = 0; i < g_itemN; i++)
        if (StrEq(g_items[i].key, key)) return &g_items[i];
    return nullptr;
}
const ScanItem* FindByPtr(uintptr_t p) {
    for (int i = 0; i < g_itemN; i++)
        if (g_items[i].ptr == p) return &g_items[i];
    return nullptr;
}

/* Reads every found flag once per frame (a flag getter call: callers hold a game-calls-allowed frame). The result is cached
   in g_discovered between scans. Logs a changed raw value and, once, the Great Plateau shrines and the towers. */
void ScanFound(const G::Objects& o) {
    if (g_lastFoundScanFrame == g_frame) return;
    g_lastFoundScanFrame = g_frame;
    uint64_t h = 0xcbf29ce484222325ull;
    if (!g_locInit) {
        g_locInit = true;
        g_locWatch.Clear();
        for (int i = 0; i < FoundCount(); i++) {
            g_locFirst[i] = FoundFlag(i) != nullptr;
            for (int j = 0; j < i && g_locFirst[i]; j++)
                if (FoundFlag(j) && StrEq(FoundFlag(i), FoundFlag(j))) g_locFirst[i] = false;
        }
    }
    int32_t raw[botw_points::kMaxFound];
    bool rawOk[botw_points::kMaxFound];
    for (int i = 0; i < FoundCount(); i++) {
        int32_t v = 0;
        bool ok = false;
        if (FoundFlag(i)) ok = G::FlagS32(o, FoundFlag(i), &v);
        g_discovered[i] = DiscoveredFromLocation(ok, v);
        raw[i] = v;
        rawOk[i] = ok;
        int32_t old = 0;
        if (g_locFirst[i] && g_locWatch.Observe(i, ok, v, &old))
            PLOG("BOTWCMP loc %s %s %d->%d pos=%lld,%lld,%lld%s", FoundId(i), FoundFlag(i), old, v,
                 (long long)RoundF(g_prevPos[0] * 10), (long long)RoundF(g_prevPos[1] * 10), (long long)RoundF(g_prevPos[2] * 10),
                 g_prevPosValid ? "" : " (position unknown)");
    }
    g_foundHash = HashDiscovered(g_discovered, FoundCount(), h);
    if (!g_locDumped) {
        g_locDumped = true;   /* once, at the first scan after the game is loaded */
        static const char* const kPlateau[] = {"Dungeon009", "Dungeon038", "Dungeon041", "Dungeon065"};   /* Owa Daim, Oman Au, Ja Baij, Keh Namut */
        int bad = 0;
        for (int i = 0; i < g_table.count; i++) {
            bool want = g_table.points[i].kind == botw_points::Kind::Tower;
            for (const char* p : kPlateau) if (StrEq(g_table.points[i].id, p)) want = true;
            if (want) {
                if (rawOk[i]) PLOG("BOTWCMP locdump %s %s=%d", g_table.points[i].id, g_table.points[i].foundFlag, raw[i]);
                else PLOG("BOTWCMP locdump %s %s=?", g_table.points[i].id, g_table.points[i].foundFlag ? g_table.points[i].foundFlag : "-");
            }
        }
        for (int i = 0; i < FoundCount(); i++) {   /* the name rule against the table's SaveFlag names */
            char name[64];
            if (FoundFlag(i) && (!FoundFlagName(FoundId(i), name, sizeof name) || !StrEq(name, FoundFlag(i)))) bad++;
        }
        PLOG("BOTWCMP locdump done points=%d flag_name_mismatch=%d", FoundCount(), bad);
    }
}

/* icon lists inside MapIconMgr are {s32 count @+0, s32 cap @+4, ptr @+8}; an icon has s32 kind +0x1c, f32 x +0x28, f32 z +0x30, u32 flags +0x3c (bit 4 = visible) */
bool ReadIcon(uintptr_t icon, int32_t wantKind, float* x, float* z, bool* visible) {
    int32_t kind = 0;
    uint32_t flags = 0;
    if (!icon || !G::Rd<int32_t>(icon + 0x1c, kind) || kind != wantKind || !G::Rd<uint32_t>(icon + 0x3c, flags)) return false;
    if (!G::Rd<float>(icon + 0x28, *x) || !G::Rd<float>(icon + 0x30, *z) || !Finite(*x) || !Finite(*z)) return false;
    *visible = (flags & 0x10) != 0;
    return true;
}
/* Visible icons of one list appended to g_extra; n = list count, vis = visible ones, mask = visible bits of the first 32 elements. */
void ReadIconList(uintptr_t mgr, uintptr_t arrOff, int32_t kind, int cap, MapCat cat, bool append, int* n, int* vis, uint32_t* mask) {
    int32_t count = 0;
    *n = 0; *vis = 0;
    if (mask) *mask = 0;
    const uintptr_t p = mgr ? G::Ptr(mgr + arrOff + 8) : 0;
    if (!mgr || !p || !G::Rd<int32_t>(mgr + arrOff, count) || count < 0) return;
    *n = count;
    for (int i = 0; i < count && i < cap; i++) {
        float x = 0, z = 0;
        bool v = false;
        if (!ReadIcon(G::Ptr(p + 8ull * i), kind, &x, &z, &v) || !v) continue;
        (*vis)++;
        if (mask && i < 32) *mask |= 1u << i;
        if (append && g_extraN < kExtraCap) g_extra[g_extraN++] = Extra{cat, i, kind, x, z};
    }
}
/* the Travel Medallion: placed byte mgr + 0x4b8, icon Ptr(mgr + 0x480) */
bool ReadMedallion(uintptr_t mgr, float* x, float* z, bool* vis, bool* placed) {
    uint8_t pl = 0;
    *placed = mgr && G::Rd<uint8_t>(mgr + 0x4b8, pl) && pl != 0;
    *vis = false;
    return *placed && ReadIcon(G::Ptr(mgr + 0x480), 42, x, z, vis);
}
bool ReadDeath(int32_t* count, float* x, float* y, float* z) {
    const uintptr_t d = G::Ptr(G::Base() + off::DeathMarkerInfoSlot);
    *count = 0;
    return d && G::Rd<int32_t>(d + 0x38, *count) && G::Rd<float>(d + 0x28, *x) && G::Rd<float>(d + 0x2c, *y) && G::Rd<float>(d + 0x30, *z);
}
void ReadExtras(const G::Objects& o) {
    g_extraN = 0;
    int32_t dc = 0;
    float dx = 0, dy = 0, dz = 0;
    if (ReadDeath(&dc, &dx, &dy, &dz) && dc >= 1 && Finite(dx) && Finite(dz)) g_extra[g_extraN++] = Extra{MapCat::Death, 0, 24, dx, dz};
    int n = 0, vis = 0;
    ReadIconList(o.mapIcon, 0x448, 22, 16, MapCat::Guide, true, &n, &vis, nullptr);
    ReadIconList(o.mapIcon, 0x390, 21, 64, MapCat::Challenge, true, &n, &vis, nullptr);
    float mx = 0, mz = 0;
    bool mv = false, mp = false;
    if (ReadMedallion(o.mapIcon, &mx, &mz, &mv, &mp) && g_extraN < kExtraCap) g_extra[g_extraN++] = Extra{MapCat::Medallion, 0, 42, mx, mz};
}

void ReadUserPins(const G::Objects& o) {
    /* pins: skipped this frame (previous list kept) when GdtMgr+0xc18 bit 15 is set, the handle is unreadable or its
       top byte (prefix, 0 in normal play) is not 0: an unset cache (e.g. all ones) must not become an array index */
    uint32_t gflags = 0, handle = 0;
    if (o.gdt && G::Rd<uint32_t>(o.gdt + 0xc18, gflags) && !(gflags & 0x8000) &&
        G::Rd<uint32_t>(G::Base() + off::PinPositionArrayHandle, handle) && (handle >> 24) == 0) {
        const uint32_t arrayIndex = handle & 0xffffff;
        int n = 0;
        bool ok = true;
        for (int i = 0; i < kPinSlots; i++) {
            int32_t kind = -1;
            if (!G::FlagS32Elem(o, "MapApp_MapIconNo", i, &kind)) { ok = false; break; }
            if (kind < 0) continue;
            float pos[3];
            if (!G::FlagVec3Elem(o, arrayIndex, i, pos)) { ok = false; break; }
            if (pos[0] == -100000.0f || kind < 27 || kind > 41) continue;   /* stamps 27..36, pins 37..41 */
            g_pins[n++] = Pin{kind, pos[0], pos[2]};
        }
        if (ok) { g_pinN = n; g_pinsValid = true; }
    }
}

void ScanMap(const G::Objects& o) {
    uint64_t h = 0xcbf29ce484222325ull;
    ScanFound(o);
    for (int i = 0; i < g_table.count; i++) {
        g_ptUnlocked[i] = G::FlagTri(o, g_table.points[i].unlockFlag);
        g_ptCleared[i] = g_table.points[i].clearFlag ? G::FlagTri(o, g_table.points[i].clearFlag) : Tri::Unknown;
        h = FnvU64(((uint64_t)g_ptUnlocked[i] << 8) | (uint64_t)g_ptCleared[i], h);
    }
    char name[16];
    for (int t = 0; t < 15; t++) {
        snprintf(name, sizeof name, "MapTower_%02d", t + 1);
        g_towerFlag[t] = G::FlagTri(o, name);
        h = FnvU64((uint64_t)g_towerFlag[t], h);
    }
    ReadUserPins(o);
    ReadExtras(o);
    if (g_pinsValid) {
        h = FnvU64((uint64_t)g_pinN, h);
        for (int i = 0; i < g_pinN; i++) {
            h = FnvU64((uint64_t)(uint32_t)g_pins[i].kind, h);
            h = FnvU64((uint64_t)RoundF(g_pins[i].x * 10.0f), h);
            h = FnvU64((uint64_t)RoundF(g_pins[i].z * 10.0f), h);
        }
    }
    h = FnvU64((uint64_t)g_extraN, h);
    for (int i = 0; i < g_extraN; i++) {
        h = FnvU64(((uint64_t)g_extra[i].cat << 32) | (uint32_t)g_extra[i].idx, h);
        h = FnvU64((uint64_t)RoundF(g_extra[i].x * 10.0f), h);
        h = FnvU64((uint64_t)RoundF(g_extra[i].z * 10.0f), h);
    }
    uint32_t pm = 0;
    g_pinsMax = (o.mapIcon && G::Rd<uint32_t>(o.mapIcon + 0x6d0, pm) && pm >= 1 && pm <= 200) ? pm : 0;
    h = FnvU64(g_foundHash, h);
    g_mapHash = FnvU64(g_pinsMax, h);
}

/* ================================================================== section writers */
struct PlayerVals {
    PlayerSample s;
    float m02, m22;
    char mapType[32], mapName[32];
    const char* area;
};
bool ReadPlayer(const G::Objects& o, PlayerVals& p) {
    p.s.valid = false;
    p.mapType[0] = p.mapName[0] = 0;
    G::ReadCStr(G::Ptr(G::Base() + off::MapTypeString + 8), p.mapType, sizeof p.mapType);
    G::ReadCStr(G::Ptr(G::Base() + off::MapNameString + 8), p.mapName, sizeof p.mapName);
    p.area = AreaFor(p.mapType[0] ? p.mapType : nullptr, p.mapName);
    if (!o.player) return false;
    const uintptr_t a = o.player;
    if (!G::Rd<float>(a + 0x3a4, p.s.x) || !G::Rd<float>(a + 0x3b4, p.s.y) || !G::Rd<float>(a + 0x3c4, p.s.z) ||
        !G::Rd<float>(a + 0x3a0, p.m02) || !G::Rd<float>(a + 0x3c0, p.m22))
        return false;
    if (!Finite(p.s.x) || !Finite(p.s.y) || !Finite(p.s.z)) return false;
    p.s.facing = FacingDeg(p.m02, p.m22);
    p.s.valid = true;
    return true;
}
void WritePlayer(JsonWriter& w, const PlayerVals& p) {
    w.Key("player");
    w.BeginObject();
    w.KFloat("x", p.s.x, 1);
    w.KFloat("y", p.s.y, 1);
    w.KFloat("z", p.s.z, 1);
    w.KInt("facing", p.s.facing);
    if (p.area) w.KStr("area", p.area);
    w.EndObject();
}

TravelInputs TravelCommon(const G::Objects& o, const char* blocker) {
    TravelInputs t;
    t.gameplayBlocker = blocker;
    t.mapGate = !blocker && G::MapGate(o);
    if (blocker) return t;   /* no game calls outside gameplay; check 1 answers busy */
    t.hasSlate = G::FlagTri(o, "IsGet_PortableUnit");
    if (!blocker) {
        bool wp = true;
        G::CallBoolNoArgs(off::WarpProhibited, &wp);
        t.warpProhibited = wp ? Tri::True : Tri::False;
    }
    uint8_t b31 = 0xff, b32 = 0xff;
    t.uiBit64c31_4 = !(o.ui && G::Rd<uint8_t>(o.ui + 0x64c31, b31)) || (b31 & 0x10);
    t.uiBit64c32_5 = !(o.ui && G::Rd<uint8_t>(o.ui + 0x64c32, b32)) || (b32 & 0x20);
    t.sheikPadDemo = G::FlagTri(o, "IsRunSheikPadMenuDemo");
    t.telescopeDemo = G::FlagTri(o, "IsRunFirstTelescopeDemo");
    t.pairEmpty = o.ui && G::Ptr(o.ui + 0x650a8) == 0 && G::Ptr(o.ui + 0x650b0) == 0 &&
                  G::Readable(o.ui + 0x650a8, 16);
    t.worldPaused = G::WorldPaused() != 0;
    return t;
}

struct StatusVals {
    bool hOk, hmOk, stOk, smOk, rOk, xOk;
    int32_t hearts, heartsMax, rupees, extraHearts;
    float stamina, staminaMax;
    bool canWarp, busy;
};
void ReadStatus(const G::Objects& o, const char* blocker, StatusVals& s) {
    s = StatusVals{};
    s.hOk = o.ui && G::Rd<int32_t>(o.ui + 0x48, s.hearts);
    s.hmOk = o.ui && G::Rd<int32_t>(o.ui + 0x4c, s.heartsMax);
    /* Yellow hearts = s32 at player + 0x1ffc; hearts/heartsMax become the red part. Any failure keeps the raw values and no extraHearts. */
    int32_t xe = 0;
    HeartsSplit hs{};
    if (s.hOk && s.hmOk && o.player && G::Rd<int32_t>(o.player + 0x1ffc, xe) && SplitHearts(s.hearts, s.heartsMax, xe, &hs)) {
        s.hearts = hs.hearts;
        s.heartsMax = hs.heartsMax;
        s.extraHearts = hs.extraHearts;
        s.xOk = true;
    }
    /* the player's 0x186c stays at 1000000, PlayerInfo + 0xa4 follows the wheel */
    float st = 0;
    s.stOk = o.playerInfo && G::Rd<float>(o.playerInfo + 0xa4, st) && StaminaWheels(st, &s.stamina);
    float smax = 0, sadd = 0;
    s.smOk = G::FlagF32(o, "StaminaMax", &smax) && G::FlagF32(o, "Item_EnergyMaxAdd", &sadd) && Finite(smax + sadd);
    s.staminaMax = (smax + sadd) / 1000.0f;
    s.rOk = G::FlagS32(o, "CurrentRupee", &s.rupees);
    s.canWarp = TravelPrecheck(TravelCommon(o, blocker), true).status == nullptr;
    s.busy = blocker != nullptr;
}
uint64_t HashStatus(const StatusVals& s) {
    uint64_t h = 0xcbf29ce484222325ull;
    h = FnvU64(s.hOk ? (uint32_t)s.hearts : ~0ull, h);
    h = FnvU64(s.hmOk ? (uint32_t)s.heartsMax : ~0ull, h);
    h = FnvU64(s.xOk ? (uint32_t)s.extraHearts : ~0ull, h);
    h = FnvU64(s.stOk ? (uint64_t)RoundF(s.stamina * 1000.0f) : ~0ull, h);
    h = FnvU64(s.smOk ? (uint64_t)RoundF(s.staminaMax * 1000.0f) : ~0ull, h);
    h = FnvU64(s.rOk ? (uint32_t)s.rupees : ~0ull, h);
    h = FnvU64((s.canWarp ? 1 : 0) | (s.busy ? 2 : 0), h);
    return h;
}
void WriteStatus(JsonWriter& w, const StatusVals& s) {
    w.Key("status");
    w.BeginObject();
    if (s.hOk) w.KInt("hearts", s.hearts);
    if (s.hmOk) w.KInt("heartsMax", s.heartsMax);
    if (s.xOk) w.KInt("extraHearts", s.extraHearts);
    if (s.stOk) w.KFloat("stamina", s.stamina, 3);
    if (s.smOk) w.KFloat("staminaMax", s.staminaMax, 3);
    if (s.rOk) w.KInt("rupees", s.rupees);
    w.KBool("inCombat", false);
    w.KBool("canWarp", s.canWarp);
    w.KBool("busy", s.busy);
    w.EndObject();
}

void WriteItem(JsonWriter& w, const ScanItem& s) {
    const ItemFields& f = s.f;
    w.BeginObject();
    w.KStr("key", s.key);
    /* "name" is left out on purpose: the app's service fills the display name from items.json by the internal
       name in the key (app PROTOCOL.md, "Item"); a sent name would be kept and show the internal name. */
    w.KStr("category", CategoryFor(f.type));
    w.KInt("count", ItemCount(f));
    if (f.type == 0 || f.type == 1 || f.type == 3) {
        w.Key("durability");
        w.BeginObject();
        w.KInt("value", f.value / 100);
        w.EndObject();
        if (f.f88 != 0) {
            w.Key("modifier");
            w.BeginObject();
            w.KStr("kind", "unknown");
            w.KInt("value", f.f80);
            w.KInt("flags", f.f88);
            w.EndObject();
        }
    }
    if (s.hasEffect) WriteEffect(w, s.fx);
    if (s.confirm) w.KBool("confirm", true);   /* the app asks the player; this is never a refusal */
    w.KBool("equipped", f.equipped);
    w.Key("actions");
    const uint32_t offered = OfferedActionsFor(s.actions, EatEnabledForItem(s.f.type, s.f.name, s.tags));
    WriteActions(w, offered);
    WriteLabels(w, offered, EatWord(s.tags));   /* the game's own button words */
    if (s.confirm && s.hasEffect && ConfirmText(s.fx.typeId)) w.KStr("confirmText", ConfirmText(s.fx.typeId));
    w.EndObject();
}
void WriteInventory(JsonWriter& w) {
    w.Key("inventory");
    w.BeginObject();
    w.Key("categories");
    w.BeginArray();
    for (int c = 0; c < kCategoryCount; c++) {
        w.BeginObject();
        w.KStr("id", kCategoryIds[c]);
        if (c <= 3 && c != 2) {
            const int si = c == 0 ? 0 : (c == 1 ? 1 : 2);
            if (g_slotsOk[si]) w.KInt("slotsMax", g_slotsMax[si]);
        }
        w.Key("items");
        w.BeginArray();
        for (int i = 0; i < g_itemN; i++)
            if (CategoryIndex(g_items[i].f.type) == c) WriteItem(w, g_items[i]);
        w.EndArray();
        w.EndObject();
    }
    w.EndArray();
    w.Key("held");
    w.BeginArray();
    for (int k = 0; k < 5; k++) {
        if (!g_held[k]) continue;
        bool dup = false;
        for (int j = 0; j < k; j++) if (g_held[j] == g_held[k]) dup = true;
        if (dup) continue;
        const ScanItem* s = FindByPtr(g_held[k]);
        if (!s) continue;   /* held pointer not in the pouch list: left out */
        int n = 0;
        for (int j = 0; j < 5; j++) if (g_held[j] == g_held[k]) n++;
        w.BeginObject();
        w.KStr("item", s->key);
        w.KInt("count", n);
        w.EndObject();
    }
    w.EndArray();
    w.EndObject();
}
void WriteMap(JsonWriter& w) {
    w.Key("map");
    w.BeginObject();
    w.Key("bounds");
    w.BeginArray();
    w.Int(-6000); w.Int(-5000); w.Int(6000); w.Int(5000);
    w.EndArray();
    w.Key("points");
    w.BeginArray();
    for (int i = 0; i < g_table.count; i++) {
        w.BeginObject();
        w.KStr("id", g_table.points[i].id);
        if (g_ptUnlocked[i] != Tri::Unknown) w.KBool("unlocked", g_ptUnlocked[i] == Tri::True);
        if (g_discovered[i] != Tri::Unknown) w.KBool("discovered", g_discovered[i] == Tri::True);
        w.KBool("travel", true);
        if (g_table.points[i].clearFlag && g_ptCleared[i] != Tri::Unknown) w.KBool("cleared", g_ptCleared[i] == Tri::True);
        w.EndObject();
    }
    /* the other drawn points: flag-only, `discovered` alone; left out while the flag is unreadable */
    for (int i = g_table.count; i < FoundCount(); i++) {
        if (g_discovered[i] == Tri::Unknown) continue;
        w.BeginObject();
        w.KStr("id", FoundId(i));
        w.KBool("discovered", g_discovered[i] == Tri::True);
        w.EndObject();
    }
    w.EndArray();
    if (g_pinsValid || g_extraN > 0) {
        /* user pins and stamps (id pin:<kind>:x:z, icon = color or stamp_<n>), then the game's own entries (fixed: not removable from the app):
           death:x:z, guide:<i>:x:z, challenge:<i>:x:z, medallion:0:x:z */
        w.Key("pins");
        w.BeginArray();
        char id[64], icon[24], pre[16];
        for (int i = 0; g_pinsValid && i < g_pinN; i++) {
            const Pin& p = g_pins[i];
            snprintf(pre, sizeof pre, "pin:%d", (int)p.kind);
            MapEntryId(id, sizeof id, pre, -1, p.x, p.z);
            PinIconName(p.kind, icon, sizeof icon);
            w.BeginObject();
            w.KStr("id", id);
            w.KStr("icon", icon);
            w.KInt("kind", p.kind);
            w.KFloat("x", p.x, 1);
            w.KFloat("z", p.z, 1);
            w.EndObject();
        }
        for (int i = 0; i < g_extraN; i++) {
            const Extra& e = g_extra[i];
            const char* name = e.cat == MapCat::Death ? "death" : e.cat == MapCat::Guide ? "guide" : e.cat == MapCat::Challenge ? "challenge" : "medallion";
            MapEntryId(id, sizeof id, name, e.cat == MapCat::Death ? -1 : e.idx, e.x, e.z);
            w.BeginObject();
            w.KStr("id", id);
            w.KStr("icon", name);
            w.KInt("kind", e.kind);
            w.KFloat("x", e.x, 1);
            w.KFloat("z", e.z, 1);
            w.KBool("fixed", true);
            if (e.cat == MapCat::Medallion) w.KBool("placed", true);
            w.EndObject();
        }
        w.EndArray();
    }
    if (g_pinsMax) w.KInt("pinsMax", g_pinsMax);
    w.Key("regions");
    w.BeginArray();
    char rid[8];
    for (int t = 0; t < 15; t++) {
        snprintf(rid, sizeof rid, "rg:%02d", t + 1);
        w.BeginObject();
        w.KStr("id", rid);
        if (g_towerFlag[t] != Tri::Unknown) w.KBool("revealed", g_towerFlag[t] == Tri::True);
        w.EndObject();
    }
    w.EndArray();
    w.EndObject();
}

/* ================================================================== state push */
uint64_t g_lastInvScanFrame = ~0ull, g_lastMapScanFrame = ~0ull;

void BuildAndPush(const G::Objects& o, const char* blocker, uint64_t now) {
    const bool full = g_fullPending;
    PlayerVals pv;
    ReadPlayer(o, pv);
    bool doPlayer = full ? pv.s.valid : g_playerRate.ShouldPush(pv.s, now, Ms(100));

    StatusVals sv;
    bool doStatus = false;
    uint64_t sh = 0;
    if (full || EveryN(g_frame, 6)) {
        ReadStatus(o, blocker, sv);
        sh = HashStatus(sv);
        doStatus = full || !g_haveStatus || sh != g_lastStatusHash;
    }
    bool doInv = false;
    if (full || EveryN(g_frame, 10)) {
        if (g_lastInvScanFrame != g_frame) { ScanInventory(o); g_lastInvScanFrame = g_frame; }
        doInv = full || !g_haveInv || g_invHash != g_lastInvHash;
    }
    bool doMap = false;
    if (full || EveryN(g_frame, 30)) {
        if (g_lastMapScanFrame != g_frame) { ScanMap(o); g_lastMapScanFrame = g_frame; }
        doMap = full || !g_haveMap || g_mapHash != g_lastMapHash;
    }
    if (!doPlayer && !doStatus && !doInv && !doMap) return;

    const uint64_t seq = g_seq + 1;
    JsonWriter& w = g_sw;
    w.Reset();
    w.BeginObject();
    w.KInt("v", 1);
    w.KStr("type", "state");
    w.KStr("schema", "botw/1");
    w.KInt("seq", (int64_t)seq);
    w.KBool("full", full);
    w.Key("payload");
    w.BeginObject();
    if (doPlayer && pv.s.valid) WritePlayer(w, pv);
    if (doStatus) WriteStatus(w, sv);
    if (doMap) WriteMap(w);
    if (doInv) WriteInventory(w);
    w.EndObject();
    w.EndObject();
    if (w.Overflow()) {
        if (!g_overflowLogged) { Logging.Log("BOTWCMP state too large (over %u bytes), not sent", (unsigned)kStateBufSize); g_overflowLogged = true; }
        return;
    }
    if (!PushState(w)) return;
    g_seq = seq;
    if (full) g_fullPending = false;
    if (doPlayer && pv.s.valid) g_playerRate.Pushed(pv.s, now);
    if (doStatus) { g_lastStatusHash = sh; g_haveStatus = true; }
    if (doInv) {
        g_lastInvHash = g_invHash;
        g_haveInv = true;
        g_itemTrack.BeginBuild();
        for (int i = 0; i < g_itemN; i++)
            g_itemTrack.Observe(g_items[i].keyHash, ItemCount(g_items[i].f), g_items[i].f.equipped, g_items[i].held, seq);
        g_itemTrack.EndBuild();
    }
    if (doMap) {
        g_lastMapHash = g_mapHash;
        g_haveMap = true;
        for (int i = 0; i < g_table.count; i++)
            if (g_ptUnlocked[i] != Tri::Unknown) g_pointTrack.Observe(i, g_ptUnlocked[i] == Tri::True, seq);
    }
}

/* ================================================================== commands and actions (12, 8) */
enum class Step : uint8_t {
    Idle,
    Act, Verify, Trigger, EatHearts, Menu, PinVerify,              /* menu-free item action: one group per frame, the check, the menu-closed trigger */
    TravelPair, TravelEvent, TravelLoad,
};
struct Run {
    Step step = Step::Idle;
    Command cmd;
    uint32_t action = 0;      /* kAct* bit, or 0 for travel */
    uint64_t tStart = 0, tStep = 0;
    /* item */
    uintptr_t target = 0;
    char targetName[64] = {};
    int32_t type = -1;
    int32_t beforeCount = 0, beforeHeld = 0;
    bool beforeEquipped = false;
    Plan plan;
    int group = 0;
    bool mutated = false;     /* a group already changed the game */
    int holdWanted = 1, holdDone = 0;
    uint64_t lastGroupFrame = 0;
    /* eat (raw type 7) */
    int eatHearts = 0, eatTotal = 0, heartsBefore = 0, heartsMax = 0;
    bool heartsKnown = false;
    /* eat, the effect rules (see kEat*Confirmed) */
    EatKind eatKind = EatKind::Raw7;
    int32_t eatOut[7] = {-1, 0, 0, 0, 0, 0, 0};
    bool eatCleared = false;
    /* item action with the pause menu open: the menu-free recipe plus the game's own cell / mark / record calls, run in H2 */
    bool menu = false;
    /* pin_place / pin_remove */
    int32_t pinKind = 0, pinBefore = 0;
    bool pinRemove = false;
    float pinX = 0, pinZ = 0;
    /* visible path: the game's own handler for a cell on the shown tab; no tab paging, no button injection, the cursor stays on the cell */
    int mPhase = 0, mFocusTries = 0, mUnitsLeft = 0;
    int32_t mTab = -1, mSlot = -1, mCursorId = 0;
    EatFlagCheck expect[6];   /* flags the applied case must show within 1 s */
    int expectN = 0;          /* flag expectations: informational (the derived fields decide) */
    BuffFieldSet fields[3];   /* base + derived fields of the dish's own buff */
    int fieldsN = 0;
    int derivedN = 0;         /* sets whose derived level/time decide pass/fail */
    float fieldLevel = 0, fieldTime = 0;
    /* travel */
    int point = -1;
    uintptr_t pairMap = 0, pairPos = 0, ui = 0;
};
Run g_run;

void Finish(const char* status, const char* reason, const char* message) {
    WriteResult(g_rw, g_run.cmd, status, reason, message);
    PushSmall();
    PLOG("BOTWCMP result id=%s status=%s reason=%s message=%s", g_run.cmd.id, status, reason ? reason : "-",
         message ? message : "-");
    g_fullPending = true;
    g_run.step = Step::Idle;
}
void Reply(const Command& c, const char* status, const char* reason, const char* message) {
    WriteResult(g_rw, c, status, reason, message);
    PushSmall();
    PLOG("BOTWCMP result id=%s status=%s reason=%s message=%s", c.id, status, reason ? reason : "-", message ? message : "-");
    g_fullPending = true;
}

void MoLogAct(const G::Objects& o, uint32_t bit, const char* name);   /* `mo` log lines */
void MoArm();
void ArmPost(uint64_t now);   /* log: state samples right after an item action and 1 s later */
void LogTrig(const G::Objects& o, const char* tag);          /* log: the trigger reads */
void ArmTrigLog(int which, uint64_t now);                    /* log: the 1 frame / 1 s samples after a trigger call */

/* Menu log line. Every read is memory-map checked (G::Rd); n/a when it fails. Once per item command. */
[[maybe_unused]] void LogMenuLine(const G::Objects& o, unsigned long long t) {
    char v[10][16];
    auto I = [&](int k, uintptr_t a) { int32_t x = 0; if (a && G::Rd<int32_t>(a, x)) snprintf(v[k], sizeof v[k], "%d", x); else CopyStr(v[k], sizeof v[k], "n/a"); };
    const uintptr_t S = G::Screen(o, G::kScreenPause);
    I(0, o.ui ? o.ui + 0x64c24 : 0); I(1, o.ui ? o.ui + 0x64c28 : 0); I(2, o.ui ? o.ui + 0x64c2c : 0);
    I(3, S ? S + 0x3630 : 0); I(4, S ? S + 0x365c : 0); I(5, S ? S + 0x3660 : 0); I(6, S ? S + 0x3650 : 0); I(7, S ? S + 0x3664 : 0);
    I(8, S ? S + 0x3a10 : 0);
    uint64_t f30 = 0;
    char f30s[24];
    if (o.ui && G::Rd<uint64_t>(o.ui + 0x64c30, f30)) snprintf(f30s, sizeof f30s, "0x%llx", (unsigned long long)f30); else CopyStr(f30s, sizeof f30s, "n/a");
    char inp[8];
    uint64_t owner = 0;
    uint32_t w = 0;
    if (S && G::Rd<uint64_t>(S + 0x38, owner) && owner && G::Rd<uint32_t>(owner + 0x38, w)) snprintf(inp, sizeof inp, "%u", (w >> 1) & 1u); else CopyStr(inp, sizeof inp, "n/a");
    Logging.Log("BOTWCMP t=%llu menu mode=%s target=%s phase=%s f30=%s s46=%d pm=%s tab=%s/%s cur=%s/%s inp=%s p57=%d p60=%d cat=%s",
                t, v[0], v[1], v[2], f30s, S ? 1 : 0, v[3], v[4], v[5], v[6], v[7], inp, G::Screen(o, 57) ? 1 : 0, G::Screen(o, 60) ? 1 : 0, v[8]);
}

Tri HoldxNow() {
    const uintptr_t hx = G::Ptr(G::Base() + off::HeldItemManagerSlot);
    if (!hx) return Tri::Unknown;
    bool word = false;
    if (G::HoldxWordSet(&word) && word) return Tri::True;   /* heldMgr + 0xa78 bit 0 set = a trashed unit would be lost */
    bool v = true;
    G::CallBool1(off::HoldxFlagTest, hx, &v);
    return v ? Tri::True : Tri::False;
}

/* menu gate inputs, read from the game */
const char* MenuBlocker(const G::Objects& o) {
    MenuGateIn gi;
    const GameplayInputs gp = G::Gameplay(o);
    gi.uiMgr = o.ui != 0;
    gi.pauseMode = gp.pauseMode;
    gi.phase = gp.subState;
    gi.eventRunning = !gp.evtMgr || gp.eventRunning || gp.eventLockBit;
    const uintptr_t S = G::Screen(o, G::kScreenPause);
    gi.screen46 = S != 0;
    gi.popupPresent = G::Screen(o, 57) != 0;
    gi.confirmPresent = G::Screen(o, 60) != 0;
    return MenuActionBlocker(gi);
}

bool FindTabSlot(const G::Objects& o, uintptr_t target, int32_t* tabOut, int32_t* slotOut);
/* the cell of a pane: panel with [+0x130] == tab; k with s32 [panel + 0xc78 + 4k] == slot; cursor id = s32 [panel + 0x134] + k */
bool CellFor(uintptr_t S, int32_t tab, int32_t slot, int32_t* cursorId) {
    for (int p = 0; p < 3; p++) {
        const uintptr_t panel = G::Ptr(S + 0x3a18 + 8ull * p);
        uint32_t pt = 0;
        int32_t base = 0;
        if (!panel || !G::Rd<uint32_t>(panel + 0x130, pt) || (int32_t)pt != tab || !G::Rd<int32_t>(panel + 0x134, base)) continue;
        for (int k = 0; k < 20; k++) {
            int32_t sl = -1;
            if (G::Rd<int32_t>(panel + 0xc78 + 4ull * k, sl) && sl == slot) { *cursorId = base + k; return true; }
        }
    }
    return false;
}

/* One line per item command for the menu gate. at = which exit applies: a = blocker other than in_menu, or in_menu without
   calls/ui/pmdm; b = MenuBlocker answered; c = no H2; d = InvGate refused (menu-free path); ok = no gate refused. */
void LogItemGate(const G::Objects& o, const char* blocker, const char* at, const char* mb) {
    const GameplayInputs gp = G::Gameplay(o);
    const uintptr_t S = G::Screen(o, G::kScreenPause);
    int32_t pm = 0;
    if (S) G::Rd<int32_t>(S + 0x3630, pm);
    Logging.Log("BOTWCMP act gate blocker=%s callsOk=%d ui=%d pmdm=%d h2=%d mode=%u phase=%u s46=%d popup57=%d confirm60=%d pm=%d evt=%d mb=%s at=%s",
                blocker ? blocker : "-", g_callsOk ? 1 : 0, o.ui ? 1 : 0, o.pmdm ? 1 : 0, g_h2Ok ? 1 : 0, gp.pauseMode, gp.subState, S ? 1 : 0,
                G::Screen(o, 57) ? 1 : 0, G::Screen(o, 60) ? 1 : 0, pm, (!gp.evtMgr || gp.eventRunning || gp.eventLockBit) ? 1 : 0, mb ? mb : "-", at);
}

void StartItem(const G::Objects& o, const char* blocker, uint32_t bit, uint64_t now) {
    LogMenuLine(o, (unsigned long long)((now - g_t0) / g_freq));   /* once per item command */
    const Command& c = g_run.cmd;
    if (!c.hasItem) { Finish("error", nullptr, "Missing item."); return; }
    if (!c.hasBasedOn) { Finish("error", nullptr, "Missing basedOn."); return; }
    const uint64_t kh = HashStr(c.item);
    if (ItemStaleTracked(c.basedOn, g_seq, g_itemTrack.Find(kh))) { Finish("stale", nullptr, nullptr); return; }
    bool menuMode = false;   /* the inventory is open and settled (menu gate): the menu-free recipe plus the cell / mark / record patches */
    if (blocker && StrEq(blocker, "in_menu") && g_callsOk && o.ui && o.pmdm) {
        const char* mb = MenuBlocker(o);
        if (mb) { LogItemGate(o, blocker, "b", mb); Finish("busy", mb, nullptr); return; }
        if (!g_h2Ok || !g_menuEntryOk) { LogItemGate(o, blocker, "c", mb); Finish("busy", "in_menu", nullptr); return; }
        menuMode = true;
    } else if (blocker) {
        LogItemGate(o, blocker, "a", nullptr);
        Finish("busy", blocker, nullptr);
        return;
    }
    if (!o.pmdm || !o.ui || !g_callsOk) { Finish("busy", "unknown", nullptr); return; }
    ScanInventory(o);
    g_lastInvScanFrame = g_frame;
    const ScanItem* s = FindByKey(c.item);
    ItemNow now_{s != nullptr, s ? ItemCount(s->f) : 0, s ? s->f.equipped : false, s ? s->held : 0};
    if (ItemStale(c.basedOn, g_seq, g_itemTrack.Find(kh), now_)) { Finish("stale", nullptr, nullptr); return; }
    if (bit == kActEat && !EatEnabledForItem(s->f.type, s->f.name, s->tags)) { Finish("refused", "unknown", kEatNotEnabledMessage); return; }
    if (!(s->actions & bit)) {
        const char* r = RefuseReasonForItem(bit, s->f, g_gates);
        Finish("refused", r, StrEq(r, "hands_full") ? "You can't hold any more." : nullptr);
        return;
    }
    int n = 1;
    if (bit == kActHold && c.hasCount) {
        if (!c.countValid || c.count < 1 || c.count > 5) { Finish("error", nullptr, "Bad count."); return; }
        n = (int)c.count;
    }
    if (menuMode && bit == kActEquip && s->f.type == 2) { Finish("refused", "unknown", "Close the menu to equip arrows."); return; }   /* no queue */
    if (bit == kActHold) {   /* the game does not check the capacity, a unit would be lost */
        n = HoldUnits(n, g_gates.heldUsed, ItemCount(s->f));
        if (n < 1) { Finish("refused", "hands_full", "You can't hold any more."); return; }
    }
    if (!menuMode && !G::InvGate(o)) { LogItemGate(o, blocker, "d", nullptr); Finish("busy", "in_menu", nullptr); return; }   /* the game's "inventory may open here" test */

    /* the notify (and both hold calls) dereference H + 0x48 without a test: refuse before the first call */
    if (ActionNeedsHolder(bit, s->f.equipped) && !G::HolderUsable(o)) {
        PLOG("BOTWCMP act refused: hold manager 0x%llx player-holder 0x%llx", (unsigned long long)o.holdMgr,
             (unsigned long long)(o.holdMgr ? G::Ptr(o.holdMgr + 0x48) : 0));
        Finish("busy", "unknown", kNoHolderMessage);
        return;
    }
    BuildPlan(bit, s->f.type, s->f.equipped, n, &g_run.plan, EatKindOf(s->f.type, s->f.name, s->tags), EatConfirms{}, menuMode);
    if (g_run.plan.n == 0) { Finish("refused", "unknown", "Not supported for this item."); return; }
    g_run.action = bit;
    g_run.target = s->ptr;
    g_run.type = s->f.type;
    g_run.eatKind = EatKindOf(s->f.type, s->f.name, s->tags);
    CopyStr(g_run.targetName, sizeof g_run.targetName, s->f.name);
    g_run.beforeCount = ItemCount(s->f);
    g_run.beforeEquipped = s->f.equipped;
    g_run.beforeHeld = s->held;
    g_run.holdWanted = n;
    g_run.holdDone = 0;
    g_run.expectN = 0;
    g_run.fieldsN = g_run.derivedN = 0;
    if (bit == kActEat) {   /* hearts save flag and the HUD maximum before the eat (verify: flag + total within 1 s) */
        int32_t hv = 0, hm = 0;
        g_run.heartsKnown = G::FlagS32(o, "CurrentHart", &hv) && o.ui && G::Rd<int32_t>(o.ui + 0x4c, hm);
        g_run.heartsBefore = hv;
        g_run.heartsMax = hm;
    }
    g_run.tStart = now;
    g_run.group = 0;
    g_run.mutated = false;
    g_run.lastGroupFrame = g_frame;   /* the first group runs next frame, after a fresh re-read */
    g_run.menu = menuMode;
    g_run.step = Step::Act;
    g_run.mPhase = 0; g_run.mFocusTries = 0; g_run.mUnitsLeft = n > 1 ? n - 1 : 0;
    if (menuMode) {   /* visible path only for an item on the shown, settled tab whose cell is on screen; else the silent path */
        bool visible = false;
        int32_t tab = -1, slot = -1, cid = 0, center = -1, target = -1;
        float soff = 0.0f / 0.0f;
        const uintptr_t S = G::Screen(o, G::kScreenPause);
        if (S) {
            G::Rd<int32_t>(S + 0x365c, center);
            G::Rd<int32_t>(S + 0x3660, target);
            G::Rd<float>(S + 0x3668, soff);
        }
        const bool found = g_visibleEntryOk && S && FindTabSlot(o, s->ptr, &tab, &slot) && CellFor(S, tab, slot, &cid);
        visible = MenuPathVisible(tab, center, target, Finite(soff) ? soff : 0.0f / 0.0f, found);
        if (visible) { g_run.mTab = tab; g_run.mSlot = slot; g_run.mCursorId = cid; g_run.step = Step::Menu; }
        Logging.Log("BOTWCMP menu path=%s action=%u item=%s tab=%d center=%d target=%d off_x100=%lld cell=%d visible_calls=%d", visible ? "visible" : "silent", bit, s->f.name, tab,
                    center, target, Finite(soff) ? (long long)RoundF(soff * 100.0f) : 0ll, found ? 1 : 0, g_visibleEntryOk ? 1 : 0);
        MoLogAct(o, bit, s->f.name);
    }
    PLOG("BOTWCMP act start menu=%d action=%u item=%s type=%d count=%d equipped=%s held=%d units=%d groups=%d", menuMode ? 1 : 0, bit, s->f.name,
         s->f.type, g_run.beforeCount, Bit(s->f.equipped), g_run.beforeHeld, n, g_run.plan.n);
}

/* ---- pin_place / pin_remove. H1, gameplay gate only (no menus, no events, no loads), the game's own place / commit calls. ---- */
bool PinUserList(const G::Objects& o) { ReadUserPins(o); return g_pinsValid; }
bool PinPresent(int32_t kind, float x, float z) {
    for (int i = 0; i < g_pinN; i++)
        if (g_pins[i].kind == kind && g_pins[i].x - x < 1.5f && x - g_pins[i].x < 1.5f && g_pins[i].z - z < 1.5f && z - g_pins[i].z < 1.5f) return true;
    return false;
}
int StampsUsed() { int n = 0; for (int i = 0; i < g_pinN; i++) if (g_pins[i].kind >= 27 && g_pins[i].kind <= 36) n++; return n; }
void StartPin(const G::Objects& o, const char* blocker, bool place, uint64_t now) {
    const Command& c = g_run.cmd;
    if (blocker) { Finish("busy", blocker, nullptr); return; }   /* gameplay only: not in menus, cutscenes, loads */
    if (!g_callsOk || !o.mapIcon) { Finish("busy", "unknown", nullptr); return; }
    if (!g_pinEntryOk) { Finish("refused", "unknown", "Pins can't be changed from the app on this build."); return; }
    if (!PinUserList(o)) { Finish("busy", "unknown", "The map is not ready."); return; }
    g_run.pinBefore = g_pinN;
    g_run.tStart = now;
    g_run.pinRemove = !place;
    if (place) {
        if (!c.hasX || !c.hasZ || !(c.x > -6000.0 && c.x < 6000.0 && c.z > -5000.0 && c.z < 5000.0)) { Finish("error", nullptr, "Bad position."); return; }
        int32_t kind = 0;
        PinReq rq = PinRequestFromIcon(c.hasIcon ? c.icon : "pin", &kind);
        if (rq == PinReq::Bad) { Finish("refused", "unknown", "That map icon can't be placed from the app."); return; }
        if (rq == PinReq::AnyPin) {
            bool used[5] = {};
            for (int i = 0; i < g_pinN; i++) if (g_pins[i].kind >= 37 && g_pins[i].kind <= 41) used[g_pins[i].kind - 37] = true;
            const int free = FirstFreePinColor(used);
            if (free < 0) { Finish("refused", "pin_limit", "All five pins are placed."); return; }
            kind = 37 + free;
        }
        const int slot = PinSlotForKind(kind);
        if (slot < 0) { Finish("refused", "unknown", "That stamp can't be placed from the app."); return; }
        if (kind >= 27 && kind <= 36 && StampsUsed() >= kStampCap) { Finish("refused", "pin_limit", "The map can't hold more stamps."); return; }
        g_run.pinKind = kind;
        g_run.pinX = (float)c.x;
        g_run.pinZ = (float)c.z;
        G::MapPlaceBySlotCall(o.mapIcon, slot, g_run.pinX, g_run.pinZ);
        PLOG("BOTWCMP mapx place slot=%d kind=%d pos=%lld,%lld used_before=%d", slot, kind, (long long)RoundF(g_run.pinX), (long long)RoundF(g_run.pinZ), g_run.pinBefore);
    } else {
        if (!c.hasPin) { Finish("error", nullptr, "Missing pin."); return; }
        int found = -1;
        char id[64], pre[16];
        for (int i = 0; i < g_pinN; i++) {
            snprintf(pre, sizeof pre, "pin:%d", (int)g_pins[i].kind);
            MapEntryId(id, sizeof id, pre, -1, g_pins[i].x, g_pins[i].z);
            if (StrEq(id, c.pin)) { found = i; break; }
        }
        if (found < 0) { Finish("stale", nullptr, nullptr); return; }
        const Pin& p = g_pins[found];
        uintptr_t icon = 0;
        if (p.kind >= 37 && p.kind <= 41) {
            const uintptr_t arr = G::Ptr(o.mapIcon + 0x660);
            icon = arr ? G::Ptr(arr + 8ull * (uint32_t)(p.kind - 37)) : 0;
        } else {
            int n = 0, vis = 0;
            (void)vis;
            const uintptr_t arr = G::Ptr(o.mapIcon + 0x618);
            int32_t count = 0;
            G::Rd<int32_t>(o.mapIcon + 0x610, count);
            n = count;
            for (int i = 0; arr && i < n && i < 128 && !icon; i++) {
                const uintptr_t cand = G::Ptr(arr + 8ull * i);
                float x = 0, z = 0;
                bool v = false;
                if (ReadIcon(cand, p.kind, &x, &z, &v) && v && x - p.x < 0.5f && p.x - x < 0.5f && z - p.z < 0.5f && p.z - z < 0.5f) icon = cand;
            }
        }
        float ix = 0, iz = 0;
        bool iv = false;
        if (!icon || !ReadIcon(icon, p.kind, &ix, &iz, &iv) || !iv) { Finish("refused", "unknown", "The game's map has no such icon right now."); return; }
        g_run.pinKind = p.kind;
        g_run.pinX = p.x;
        g_run.pinZ = p.z;
        if (!G::MapIconHideCall(icon, p.kind <= 36)) { Finish("refused", "unknown", "Pins can't be removed from the app on this build."); return; }
        PLOG("BOTWCMP mapx remove kind=%d pos=%lld,%lld icon=0x%llx used_before=%d", p.kind, (long long)RoundF(p.x), (long long)RoundF(p.z), (unsigned long long)icon, g_run.pinBefore);
    }
    g_run.mutated = true;
    g_run.step = Step::PinVerify;
}
void StepPin(const G::Objects& o, uint64_t now) {
    ReadUserPins(o);
    const bool there = PinPresent(g_run.pinKind, g_run.pinX, g_run.pinZ);
    if (g_run.pinRemove ? !there : there) {
        PLOG("BOTWCMP mapx %s verified kind=%d used=%d (before %d)", g_run.pinRemove ? "remove" : "place", g_run.pinKind, g_pinN, g_run.pinBefore);
        Finish("done", nullptr, nullptr);
        return;
    }
    if (now - g_run.tStart > Ms(1000)) {
        PLOG("BOTWCMP mapx %s NOT seen in the save arrays kind=%d used=%d (before %d)", g_run.pinRemove ? "remove" : "place", g_run.pinKind, g_pinN, g_run.pinBefore);
        Finish("refused", "unknown", g_run.pinRemove ? "The game did not remove it." : "The game did not place it.");
    }
}

void StartTravel(const G::Objects& o, const char* blocker, uint64_t now) {
    const Command& c = g_run.cmd;
    if (!c.hasPoint) { Finish("error", nullptr, "Missing point."); return; }
    if (!c.hasBasedOn) { Finish("error", nullptr, "Missing basedOn."); return; }
    if (c.basedOn < 0 || (uint64_t)c.basedOn > g_seq) { Finish("stale", nullptr, nullptr); return; }
    int idx = -1;
    for (int i = 0; i < g_table.count; i++) if (StrEq(g_table.points[i].id, c.point)) { idx = i; break; }
    if (idx < 0) { Finish("error", nullptr, "Unknown point."); return; }
    /* no game calls outside gameplay: pre-check 1 answers busy anyway */
    const Tri unl = blocker ? Tri::Unknown : G::FlagTri(o, g_table.points[idx].unlockFlag);
    if (PointStale(c.basedOn, g_seq, g_pointTrack, idx, unl)) { Finish("stale", nullptr, nullptr); return; }

    TravelInputs t = TravelCommon(o, blocker);
    t.pointKnown = true;
    t.unlocked = unl;
    const Verdict v = TravelPrecheck(t, false);
    if (v.status) { Finish(v.status, v.reason, v.message); return; }
    if (!G::Writable(o.ui + 0x650a8, 16)) { Finish("error", nullptr, "Module fault."); return; }

    /* 8, execution 1: position name first, then map name (same H1 call as the last pre-check) */
    g_run.pairPos = reinterpret_cast<uintptr_t>(g_table.points[idx].warpPos);
    g_run.pairMap = reinterpret_cast<uintptr_t>(g_table.points[idx].warpMap);
    g_run.ui = o.ui;
    g_run.point = idx;
    *reinterpret_cast<volatile uint64_t*>(o.ui + 0x650b0) = g_run.pairPos;
    *reinterpret_cast<volatile uint64_t*>(o.ui + 0x650a8) = g_run.pairMap;
    g_run.tStart = g_run.tStep = now;
    g_run.step = Step::TravelPair;
    PLOG("BOTWCMP travel %s map=%s pos=%s", g_table.points[idx].id, g_table.points[idx].warpMap, g_table.points[idx].warpPos);
}

/* Undo only the module's own write. */
void UndoPair() {
    if (!g_run.ui || !G::Writable(g_run.ui + 0x650a8, 16)) return;
    volatile uint64_t* m = reinterpret_cast<volatile uint64_t*>(g_run.ui + 0x650a8);
    volatile uint64_t* p = reinterpret_cast<volatile uint64_t*>(g_run.ui + 0x650b0);
    if (*m == g_run.pairMap && *p == g_run.pairPos) { *m = 0; *p = 0; }
}

void StepTravel(const G::Objects& o, const char* blocker, uint64_t now) {
    switch (g_run.step) {
    case Step::TravelPair: {
        const uint64_t m = G::Ptr(g_run.ui + 0x650a8), p = G::Ptr(g_run.ui + 0x650b0);
        if (m == g_run.pairMap && p == g_run.pairPos) {
            if (G::PauseMode(o) != 0 || G::WorldPaused() != 0) { UndoPair(); Finish("busy", "in_menu", nullptr); return; }
            /* Not consumed and the game left gameplay (an event, a load, a menu state): the game clears the pair
               itself when it issues the warp, so a pair still set here is ours and must not fire later. */
            if (blocker && (StrEq(blocker, "loading") || StrEq(blocker, "in_cutscene") || StrEq(blocker, "in_menu"))) {
                UndoPair();
                Finish("busy", blocker, nullptr);
                return;
            }
            if (now - g_run.tStart > Ms(15000)) { UndoPair(); Finish("timeout", nullptr, nullptr); return; }
        } else if (m == 0 && p == 0) {
            g_run.step = Step::TravelEvent;
            g_run.tStep = now;
        } else if (now - g_run.tStart > Ms(15000)) {
            UndoPair();
            Finish("timeout", nullptr, nullptr);
        }
        return;
    }
    case Step::TravelEvent: {
        uint64_t ev = 0;
        if (o.evt && G::Rd<uint64_t>(o.evt + 0x1d2b8, ev) && ev != 0) {
            /* pair consumed and the warp event started (evt=1 for the whole warp): the load is tracked from here */
            g_load.ArmTravel(now);
            g_run.step = Step::TravelLoad;
            g_run.tStep = now;
            return;
        }
        if (g_load.Active()) { g_run.step = Step::TravelLoad; g_run.tStep = now; return; }   /* jump seen first */
        if (now - g_run.tStep > Ms(2000)) Finish("timeout", nullptr, nullptr);
        return;
    }
    case Step::TravelLoad:
        /* done = the pair was consumed, the event started, and the player is back in gameplay. A shrine
           travel takes ~22 s (warp event, load, arrival event), so the limit is 60 s. */
        if (!g_load.Active() && !blocker) { Finish("done", nullptr, nullptr); return; }
        if (now - g_run.tStep > Ms(60000)) Finish("timeout", nullptr, nullptr);
        return;
    default:
        return;
    }
}

/* ---- item action helpers ---- */
bool FindTabSlot(const G::Objects& o, uintptr_t target, int32_t* tabOut, int32_t* slotOut) {
    for (int32_t tab = 0; tab < 50; tab++) {
        int32_t type = -1;
        if (!G::Rd<int32_t>(o.pmdm + 0x443c0 + 4ull * tab, type) || type == -1) continue;
        const int32_t n = G::TabCount(o, tab);
        for (int32_t sl = 0; sl < n && sl < 64; sl++)
            if (G::TabItem(o, tab, sl) == target) { *tabOut = tab; *slotOut = sl; return true; }
    }
    return false;
}

/* The equipped pouch item of a type (4 head, 5 upper, 6 lower), 0 when none. Direct list walk, no tag calls. */
uintptr_t EquippedOfType(const G::Objects& o, int type, int32_t* value) {
    if (!o.pmdm) return 0;
    const uintptr_t header = o.pmdm + 0x68;
    uintptr_t node = G::Ptr(o.pmdm + 0x70);
    for (int steps = 0; node && node != header && steps < 450; steps++) {
        const uintptr_t item = node - 8;
        ItemFields f{};
        bool inInv = false;
        if (G::ReadItem(item, f, &inInv) && inInv && f.equipped && f.type == type) { *value = f.value; return item; }
        node = G::Ptr(node + 8);
    }
    return 0;
}

/* head model: both head and upper equipped and the hood test true -> hood-up creation, else the normal model,
   a missing head gets the default armor. */
void ArmorHead(const G::Objects& o, uintptr_t x) {
    int32_t hv = 0, uv = 0;
    const uintptr_t head = EquippedOfType(o, 4, &hv), upper = EquippedOfType(o, 5, &uv);
    if (head && upper) {
        const uint64_t t = G::HeadHoodTest(G::NameObject(head), G::NameObject(upper));
        PLOG("BOTWCMP step fn=head_hood_test head=0x%llx upper=0x%llx ret=%llu", (unsigned long long)head,
             (unsigned long long)upper, (unsigned long long)t);
        if (t) {
            const uint64_t r = G::HeadHoodCreate(x, G::NameObject(head), hv);
            PLOG("BOTWCMP step fn=head_hood_create x=0x%llx head=0x%llx value=%d ret=0x%llx", (unsigned long long)x,
                 (unsigned long long)head, hv, (unsigned long long)r);
            return;
        }
    }
    if (head) {
        const uint64_t r = G::ModelForItem(head);
        PLOG("BOTWCMP step fn=model_item slot=head item=0x%llx ret=%llu", (unsigned long long)head, (unsigned long long)r);
    } else {
        const uint64_t r = G::DefaultArmor(x, 3);
        PLOG("BOTWCMP step fn=default_armor x=0x%llx slot=3 ret=0x%llx", (unsigned long long)x, (unsigned long long)r);
    }
}
/* armor models: lower, upper, then head and upper together. */
void ArmorResync(const G::Objects& o, uintptr_t x) {
    static const int kSlots[2] = {6, 5};
    for (int k = 0; k < 2; k++) {
        int32_t v = 0;
        const uintptr_t it = EquippedOfType(o, kSlots[k], &v);
        if (it) {
            const uint64_t r = G::ModelForItem(it);
            PLOG("BOTWCMP step fn=model_item slot=%s item=0x%llx ret=%llu", k == 0 ? "lower" : "upper", (unsigned long long)it,
                 (unsigned long long)r);
        } else {
            const uint64_t r = G::DefaultArmor(x, k == 0 ? 5 : 4);
            PLOG("BOTWCMP step fn=default_armor x=0x%llx slot=%d ret=0x%llx", (unsigned long long)x, k == 0 ? 5 : 4,
                 (unsigned long long)r);
        }
    }
    ArmorHead(o, x);
}

/* Stop an item action. Part way through a hold with units taken, the pouch check decides (done "Held m."). */
void VerifyAndReport(const G::Objects& o);
void ActFail(const G::Objects& o, const char* status, const char* reason, const char* message) {
    if (g_run.action == kActHold && g_run.holdDone > 0) { VerifyAndReport(o); return; }
    if (g_run.mutated && !message) message = "Stopped part way.";
    Finish(status, reason, message);
}

/* after EVERY setter / reset: return value, immediate read-back (read_ok), lock byte, flags18, phase. A failed read prints "unreadable". */
bool g_inH2 = false;   /* which hook runs the eat calls */
const char* g_blockerNow = nullptr;   /* the blocker H1 computed this frame, for the group H2 runs */
uint64_t g_h2Frame = ~0ull;
struct SimpleBuff { int id; uintptr_t method, intSetter, floatSetter; const char* levelFlag; const char* timeFlag; };
constexpr SimpleBuff kSimpleBuffs[] = {
    {4, off::PlayerAddHeatResist, 0xd37520, 0xd37540, "Item_HotLevelAdd", "Item_HotLevelAddTime"},
    {5, off::PlayerAddColdResist, 0xd37450, 0xd37420, "Item_ColdResistLevelAdd", "Item_ColdLevelAddTime"},
    {6, off::PlayerAddShockResist, 0xd374b0, 0xd374d0, "Item_ElectricLevelAdd", "Item_ElectricLevelAddTime"},
    {10, off::PlayerAddAttackBuff, 0xd37350, 0xd37370, "Item_AttackRate", "Item_AttackTime"},
    {11, off::PlayerAddDefenseBuff, 0xd37470, 0xd37490, "Item_DefenceRate", "Item_DefenceTime"},
    {12, off::PlayerAddStealthBuff, 0xd37580, 0xd375a0, "Item_NoiseRate", "Item_NoiseTime"},
    {16, off::PlayerAddFlameGuard, 0xd373a0, 0xd373c0, "Item_BurnLevelAdd", "Item_BurnLevelAddTime"},
};
void EatSetLog(const G::Objects& o, const char* kind, uintptr_t fn, uint64_t ret, const char* flag, bool f32, float want) {
    char rb[40];
    bool readOk = false;
    if (flag) {
        int32_t iv = 0;
        float fv = 0;
        if (f32) { readOk = G::FlagF32(o, flag, &fv); if (readOk) snprintf(rb, sizeof rb, "%lld", (long long)RoundF(fv * 1000.0f)); }
        else { readOk = G::FlagS32(o, flag, &iv); if (readOk) snprintf(rb, sizeof rb, "%d", iv); }
    }
    if (!readOk) snprintf(rb, sizeof rb, "unreadable");
    uint8_t lk = 0;
    uint32_t f18 = 0;
    const bool lkOk = G::GdtLockByte(&lk), f18Ok = G::GdtFlags18(&f18);
    PLOG("BOTWCMP step %s fn=0x%llx flag=%s ret=%llu readback%s=%s(read_ok=%d) want%s=%lld lockbyte=%s%u flags18=%s%u phase=%s", kind, (unsigned long long)fn,
         flag ? flag : "-", (unsigned long long)ret, f32 ? "_x1000" : "", rb, readOk ? 1 : 0, f32 ? "_x1000" : "", (long long)RoundF(want * (f32 ? 1000.0f : 1.0f)),
         lkOk ? "" : "unreadable:", lk, f18Ok ? "" : "unreadable:", f18, g_inH2 ? "H2" : "H1");
}
bool EatSetI(const G::Objects& o, uintptr_t fn, int32_t v, const char* flag) {
    const uint64_t r = G::GdtSetInt(fn, v);
    EatSetLog(o, "set", fn, r, flag, false, (float)v);
    return EatSetAccepted(r);
}
bool EatSetF(const G::Objects& o, uintptr_t fn, float v, const char* flag) {
    const uint64_t r = G::GdtSetFloat(fn, v);
    EatSetLog(o, "set", fn, r, flag, true, v);
    return EatSetAccepted(r);
}
/* base + derived fields of the dish's own buff (replaces the speed-only player_fields log) */
BuffFieldSet g_logSets[3];
int g_logN = 0, g_logId = 0;
void EatPlayerFields(const char* when, uintptr_t player) {
    for (int i = 0; i < g_logN; i++) {
        const BuffFieldSet& f = g_logSets[i];
        char bl[28], bt[28], dl[28], dt[28];
        auto rd = [&](int offv, bool f32, char* out) {
            if (!offv) { snprintf(out, 28, "-"); return; }
            if (f32) { float v = 0; if (player && G::Rd<float>(player + offv, v)) snprintf(out, 28, "%lldf", (long long)RoundF(v * 1000.0f)); else snprintf(out, 28, "unreadable"); }
            else { int32_t v = 0; if (player && G::Rd<int32_t>(player + offv, v)) snprintf(out, 28, "%d", v); else snprintf(out, 28, "unreadable"); }
        };
        rd(f.baseLevel, f.levelF32, bl); rd(f.baseTime, true, bt); rd(f.derLevel, f.levelF32, dl); rd(f.derTime, true, dt);
        PLOG("BOTWCMP eat player_fields %s id=%d set=%d base_level=%s base_time_x1000=%s derived_level=%s derived_time_x1000=%s phase=%s", when, g_logId, i, bl, bt, dl, dt,
             g_inH2 ? "H2" : "H1");
    }
}
uint64_t g_eatFieldsDue = 0;
uintptr_t g_eatFieldsPlayer = 0;
const char* const kEatRefusedMessage = "The game could not apply the effect right now.";

/* the buff case of the last effect read. Every setter is checked; one refused setter stops the eat BEFORE the heal
   and the use call (the item is not consumed). */
void EatApplyBuff(const G::Objects& o) {
    int32_t* out = g_run.eatOut;
    const int id = out[0];
    float f4 = 0, f5 = 0;
    std::memcpy(&f4, &out[4], 4);
    std::memcpy(&f5, &out[5], 4);
    if (!o.player) return;
    bool ok = true;
    /* Player_Add* (base fields) -> Player_RefreshFoodEffects(p, false) ONCE (derived fields) -> the flag setters; never for id 14 */
    g_logN = EatBuffFields(id, g_logSets);
    g_logId = id;
    g_eatFieldsPlayer = o.player;
    bool added = false;
    auto arm = [&]() {
        added = true;
        EatPlayerFields("after_add", o.player);
        if (EatNeedsRefresh(id) && !g_run.menu) {   /* with the menu open the close message runs Player_RefreshFoodEffects(p, false) itself */
            G::PlayerRefreshFoodEffectsCall(o.player);
            PLOG("BOTWCMP step fn=refresh_food_effects player=0x%llx apply=0 phase=%s", (unsigned long long)o.player, g_inH2 ? "H2" : "H1");
            EatPlayerFields("after_refresh", o.player);
        }
        g_eatFieldsDue = Cnt() + Ms(1000);
    };
    switch (EatBuffCase(id)) {
    case BuffCase::MaxLife: {
        uint32_t field = 0;
        if (!G::Rd<uint32_t>(G::FoodTable() + 0x54, field) || EatMaxLifeSkip(field, out[3])) { PLOG("BOTWCMP step fn=buff id=2 skipped (table field %u)", field); break; }
        const int32_t conv = G::FoodConvertMaxLifeAddCall(out[3]);
        out[3] = conv;
        G::PlayerAddMaxLifeCall(o.player, conv);
        arm();
        ok &= EatSetI(o, 0xd37560, conv, "Item_LifeMaxAdd");
        ok &= EatSetF(o, 0xd37570, 0.0f, "Item_LifeMaxAddTime");
        g_run.expectN = EatExpectedFlags(2, 0, 0.0f, conv, 0.0f, false, g_run.expect);
        PLOG("BOTWCMP step fn=buff id=2 max_life_add=%d", conv);
        break;
    }
    case BuffCase::Simple:
        for (const SimpleBuff& b : kSimpleBuffs) {
            if (b.id != id) continue;
            G::PlayerBuffCall(b.method, o.player, out[1], f5);
            arm();
            ok &= EatSetI(o, b.intSetter, out[1], b.levelFlag);
            ok &= EatSetF(o, b.floatSetter, f5, b.timeFlag);
            g_run.expectN = EatExpectedFlags(id, out[1], f5, 0, 0.0f, false, g_run.expect);
            PLOG("BOTWCMP step fn=buff id=%d level=%d duration=%lld", id, out[1], (long long)RoundF(f5));
        }
        break;
    case BuffCase::Speed: {
        const uintptr_t m[3] = {off::PlayerAddSpeedBuff, off::PlayerAddSpeedBuff2, off::PlayerAddSpeedBuff3};
        for (uintptr_t fn : m) G::PlayerBuffCall(fn, o.player, out[1], f5);
        arm();
        ok &= EatSetI(o, 0xd37600, out[1], "Item_VelRate");      ok &= EatSetF(o, 0xd37620, f5, "Item_VelTime");
        ok &= EatSetI(o, 0xd375c0, out[1], "Item_SwimVelRate");  ok &= EatSetF(o, 0xd375e0, f5, "Item_SwimVelTime");
        ok &= EatSetI(o, 0xd373e0, out[1], "Item_ClimbVelRate"); ok &= EatSetF(o, 0xd37400, f5, "Item_ClimbVelTime");
        g_run.expectN = EatExpectedFlags(13, out[1], f5, 0, 0.0f, false, g_run.expect);
        PLOG("BOTWCMP step fn=buff id=13 level=%d duration=%lld", out[1], (long long)RoundF(f5));
        break;
    }
    case BuffCase::RestoreStamina:
        G::PlayerRestoreStaminaCall(o.player, f4);
        PLOG("BOTWCMP step fn=buff id=14 restore_stamina_x1000=%lld", (long long)RoundF(f4 * 1000.0f));
        break;
    case BuffCase::ExtraStamina: {   /* the current value is the Item_EnergyMaxAdd flag instead of the info panel */
        float cur = 0;
        const bool known = G::FlagF32(o, "Item_EnergyMaxAdd", &cur) && Finite(cur);
        if (EatExtraStaminaChoice(known, cur, f4) == ExtraStamina::Raise) {
            G::PlayerAddMaxStaminaCall(o.player, f4);
            arm();
            ok &= EatSetF(o, 0xd374f0, f4, "Item_EnergyMaxAdd");
            ok &= EatSetF(o, 0xd37500, 0.0f, "Item_EnergyMaxAddTime");
            g_run.expectN = EatExpectedFlags(15, 0, 0.0f, 0, f4, true, g_run.expect);
            PLOG("BOTWCMP step fn=buff id=15 raise x1000=%lld", (long long)RoundF(f4 * 1000.0f));
        } else {
            G::PlayerRefillStaminaFullCall(o.player);
            PLOG("BOTWCMP step fn=buff id=15 refill only (current known=%d)", known ? 1 : 0);
        }
        break;
    }
    case BuffCase::None: break;
    }
    if (added) {   /* the derived fields decide pass/fail; only the timed buffs have an expected level and time */
        g_run.fieldsN = g_logN;
        std::memcpy(g_run.fields, g_logSets, sizeof g_logSets);
        g_run.derivedN = 0;
        for (int i = 0; i < g_logN; i++) if (!g_run.menu && EatDerivedVerifiable(g_logSets[i])) g_run.derivedN++;   /* menu: derived fields appear at menu close */
        g_run.fieldLevel = (float)out[1];
        g_run.fieldTime = f5;
        if (id == 2) { g_run.fieldLevel = (float)out[3]; g_run.fieldTime = 0.0f; }   /* quarter hearts of extra (the converted amount) */
        if (id == 15) { g_run.fieldLevel = f4; g_run.fieldTime = 0.0f; }          /* units of 1/1000 wheel */
    }
    if (!ok) {   /* safety: report refused BEFORE PouchMgr_UseItem; the item is not consumed */
        PLOG("BOTWCMP step eat refused: a buff setter returned 0 (phase %s)", g_inH2 ? "H2" : "H1");
        g_run.expectN = 0;
        g_run.derivedN = 0;
        ActFail(o, "refused", "unknown", kEatRefusedMessage);
    }
}

/* the game's own cell refresh after a count change (menu open). */
void MenuCellPatch(const G::Objects& o, int32_t tab, int32_t slot) {
    const uintptr_t S = G::Screen(o, G::kScreenPause);
    if (!S) { PLOG("BOTWCMP step fn=pause_refresh_cell skipped (no pause screen)"); return; }
    G::CellInfo ci;
    G::MenuRefreshCell(o, S, tab, slot, &ci);
    PLOG("BOTWCMP step fn=pause_refresh_cell S=0x%llx tab=%d slot=%d panel=%d k=%d cell_before=%d has=%d count=%d%s", (unsigned long long)S, tab, slot, ci.panel, ci.k,
         ci.before, ci.has ? 1 : 0, ci.count, ci.k < 0 ? " (no cell shows the slot)" : "");
}
/* equip marks on every non-null panel; armor marks for the panel that shows the tab (armor = types 4 to 6) */
void MenuMarks(uintptr_t S, int32_t tab) {
    const int n = G::MenuRefreshAllEquipMarks(S);
    PLOG("BOTWCMP step fn=panel_refresh_equip_marks panels=%d", n);
    if (g_run.type >= 4 && g_run.type <= 6) {
        const int idx = G::MenuRefreshArmorMarks(S, tab);
        PLOG("BOTWCMP step fn=pause_refresh_armor_marks tab=%d panel=%d", tab, idx);
    }
}

/* One op of a group. Every game call is logged: function, arguments by name, return. */
void RunOp(const G::Objects& o, Op op, int32_t tab, int32_t slot, const ItemFields& f) {
    const uintptr_t x = G::EquipMgr();
    switch (op) {
    case Op::PmdmEquip: {
        const uint64_t r = G::PmdmEquip(o, tab, slot);
        PLOG("BOTWCMP step fn=pmdm_equip pmdm=0x%llx tab=%d slot=%d ret=0x%llx", (unsigned long long)o.pmdm, tab, slot,
             (unsigned long long)r);
        break;
    }
    case Op::PmdmUnequip: {
        const uint64_t r = G::PmdmUnequip(o, tab, slot);
        PLOG("BOTWCMP step fn=pmdm_unequip pmdm=0x%llx tab=%d slot=%d ret=0x%llx", (unsigned long long)o.pmdm, tab, slot,
             (unsigned long long)r);
        break;
    }
    case Op::MenuEquip: {   /* record, pouch call, marks; the models follow at menu close */
        const uintptr_t S = G::Screen(o, G::kScreenPause);
        if (!S || !o.player) { ActFail(o, "busy", "unknown", nullptr); return; }
        const uint64_t r1 = G::MenuRecordEquip(S, g_run.target);
        PLOG("BOTWCMP step fn=pause_record_equip S=0x%llx item=0x%llx ret=0x%llx", (unsigned long long)S, (unsigned long long)g_run.target, (unsigned long long)r1);
        const uint64_t r2 = G::PmdmEquip(o, tab, slot);
        PLOG("BOTWCMP step fn=pmdm_equip pmdm=0x%llx tab=%d slot=%d ret=0x%llx", (unsigned long long)o.pmdm, tab, slot, (unsigned long long)r2);
        MenuMarks(S, tab);
        break;
    }
    case Op::MenuUnequip: {
        const uintptr_t S = G::Screen(o, G::kScreenPause);
        if (!S || !o.player) { ActFail(o, "busy", "unknown", nullptr); return; }
        const uint64_t r1 = G::PmdmUnequip(o, tab, slot);
        PLOG("BOTWCMP step fn=pmdm_unequip pmdm=0x%llx tab=%d slot=%d ret=0x%llx", (unsigned long long)o.pmdm, tab, slot, (unsigned long long)r1);
        const uint64_t r2 = G::MenuRecordUnequip(S, g_run.target);
        PLOG("BOTWCMP step fn=pause_record_unequip S=0x%llx item=0x%llx ret=0x%llx", (unsigned long long)S, (unsigned long long)g_run.target, (unsigned long long)r2);
        MenuMarks(S, tab);
        break;
    }
    case Op::PmdmTrash: {
        if (g_run.action == kActHold) g_run.holdDone++;   /* one unit per trash (nothing else per unit) */
        float x0 = 0, y0 = 0, z0 = 0, x1 = 0, y1 = 0, z1 = 0;
        const bool p0 = G::PlayerPos(o, &x0, &y0, &z0);
        const uint64_t r = G::PmdmTrash(o, tab, slot);
        const bool p1 = G::PlayerPos(o, &x1, &y1, &z1);
        PLOG("BOTWCMP step fn=pmdm_trash pmdm=0x%llx tab=%d slot=%d ret=0x%llx player=%lld,%lld,%lld -> %lld,%lld,%lld pos_ok=%s/%s",
             (unsigned long long)o.pmdm, tab, slot, (unsigned long long)r, (long long)RoundF(x0 * 10), (long long)RoundF(y0 * 10),
             (long long)RoundF(z0 * 10), (long long)RoundF(x1 * 10), (long long)RoundF(y1 * 10), (long long)RoundF(z1 * 10),
             Bit(p0), Bit(p1));
        if (g_run.menu) MenuCellPatch(o, tab, slot);
        break;
    }
    case Op::ModelEquip: {
        if (!x) { PLOG("BOTWCMP step fn=model_equip skipped (no equipment manager)"); break; }
        if (g_run.type >= 4 && g_run.type <= 6) { ArmorResync(o, x); break; }
        const uint64_t r = G::ModelForItem(g_run.target);
        PLOG("BOTWCMP step fn=model_item slot=%d item=0x%llx ret=%llu", ModelSlotForType(g_run.type),
             (unsigned long long)g_run.target, (unsigned long long)r);
        break;
    }
    case Op::ModelUnequip: {
        if (!x) { PLOG("BOTWCMP step fn=model_unequip skipped (no equipment manager)"); break; }
        const int slotM = ModelSlotForType(g_run.type);
        if (g_run.type >= 4 && g_run.type <= 6) {
            const uint64_t r = G::DefaultArmor(x, slotM);
            PLOG("BOTWCMP step fn=default_armor x=0x%llx slot=%d ret=0x%llx", (unsigned long long)x, slotM, (unsigned long long)r);
            if (slotM != 3) ArmorHead(o, x);   /* the head variant depends on the upper piece */
            break;
        }
        const uintptr_t nm = G::DefaultName(o, g_run.type);
        if (o.player) {
            const uint64_t r = G::PlayerUnequipModel(o.player, nm);
            PLOG("BOTWCMP step fn=player_unequip player=0x%llx name=0x%llx a2=0x1e a3=-1 ret=0x%llx", (unsigned long long)o.player,
                 (unsigned long long)nm, (unsigned long long)r);
        }
        const uint64_t r2 = G::ModelRelease(x, slotM);
        PLOG("BOTWCMP step fn=model_release x=0x%llx slot=%d ret=0x%llx", (unsigned long long)x, slotM, (unsigned long long)r2);
        break;
    }
    case Op::EatReadHearts: {
        g_run.eatHearts = G::FoodReadHeartsCall(G::NameObject(g_run.target));
        PLOG("BOTWCMP step fn=food_read_hearts name=0x%llx ret=%d", (unsigned long long)G::NameObject(g_run.target), g_run.eatHearts);
        break;
    }
    case Op::EatConvert: {
        int32_t conv = 0;
        if (g_run.eatHearts > 0) conv = G::FoodHeartBonusCall(g_run.eatHearts);
        if (conv < 0) { ActFail(o, "busy", "unknown", nullptr); return; }   /* nothing changed yet: the use call comes later */
        g_run.eatTotal = EatHealTotal(g_run.eatHearts, conv);
        PLOG("BOTWCMP step fn=food_heart_bonus hearts=%d ret=%d total=%d%s", g_run.eatHearts, conv, g_run.eatTotal,
             g_run.eatHearts > 0 ? "" : " (not called: hearts == 0)");
        break;
    }
    case Op::EatHeal: {
        if (g_run.eatTotal > 0 && o.player) {
            G::PlayerHealCall(o.player, g_run.eatTotal);
            PLOG("BOTWCMP step fn=player_heal player=0x%llx total=%d ret=void", (unsigned long long)o.player, g_run.eatTotal);
        } else {
            PLOG("BOTWCMP step fn=player_heal skipped (total=%d)", g_run.eatTotal);
        }
        break;
    }
    case Op::PouchUse: {
        G::PouchUseItemCall(o, tab, slot, 1);
        PLOG("BOTWCMP step fn=pouch_use_item pmdm=0x%llx tab=%d slot=%d count=1 ret=void", (unsigned long long)o.pmdm, tab, slot);
        if (g_run.menu) MenuCellPatch(o, tab, slot);   /* same H2 step, right after the pouch call */
        break;
    }
    case Op::EatReadOut: {   /* the effect read; refuse here (nothing changed yet) when the case is not confirmed */
        int32_t out[7] = {-1, 0, 0, 0, 0, 0, 0};
        if (g_run.eatKind == EatKind::Raw8) G::FoodReadRawEffectCall(G::NameObject(g_run.target), out);
        else G::FoodReadCookedEffectCall(g_run.target, out);
        std::memcpy(g_run.eatOut, out, sizeof out);
        float f4 = 0, f5 = 0;
        std::memcpy(&f4, &out[4], 4);
        std::memcpy(&f5, &out[5], 4);
        PLOG("BOTWCMP step fn=food_read_out kind=%d out=[%d,%d,%d,%d,%lld,%lld,%d] (floats x1000)", (int)g_run.eatKind, out[0], out[1], out[2], out[3],
             (long long)RoundF(f4 * 1000.0f), (long long)RoundF(f5 * 1000.0f), out[6]);
        const EatDecision d = EatDecide(g_run.eatKind, out[0]);
        float cur15 = 0;
        if (d != EatDecision::Refuse && EatBuffCase(out[0]) == BuffCase::ExtraStamina && !(G::FlagF32(o, "Item_EnergyMaxAdd", &cur15) && Finite(cur15))) {
            ActFail(o, "refused", "unknown", kEatNotEnabledMessage);   /* refuse only when the stand-in flag cannot be read */
            return;
        }
        if (d == EatDecision::Refuse || !Finite(f4) || !Finite(f5) || ((out[2] >= 1 || EatBuffCase(out[0]) == BuffCase::MaxLife) && !G::FoodTable())) {
            ActFail(o, "refused", "unknown", kEatNotEnabledMessage);
            return;
        }
        break;
    }
    case Op::EatStats: {   /* type 8 only; optional */
        G::StatsIncrement();
        PLOG("BOTWCMP step fn=stats_increment counter=13 add=1");
        break;
    }
    case Op::EatClear: {
        float f5 = 0;
        std::memcpy(&f5, &g_run.eatOut[5], 4);
        if (!o.player || !EatNeedsClear(g_run.eatOut[0], f5)) { PLOG("BOTWCMP step fn=clear_food_effects skipped"); break; }
        G::PlayerClearFoodEffectsCall(o.player, true);
        bool resetRefused = false;
        for (uintptr_t rf : off::GdtFoodResetSetters) {
            const uint64_t rr = G::GdtResetOne(rf);
            uint8_t lk = 0;
            uint32_t f18 = 0;
            const bool lkOk = G::GdtLockByte(&lk), f18Ok = G::GdtFlags18(&f18);
            PLOG("BOTWCMP step reset fn=0x%llx ret=%llu lockbyte=%s%u flags18=%s%u phase=%s", (unsigned long long)rf, (unsigned long long)rr, lkOk ? "" : "unreadable:", lk,
                 f18Ok ? "" : "unreadable:", f18, g_inH2 ? "H2" : "H1");
            if (EatResetRefused(rr, lkOk, lk, f18Ok, f18)) resetRefused = true;
        }
        if (resetRefused) { g_run.mutated = true; ActFail(o, "refused", "unknown", kEatRefusedMessage); return; }
        g_run.eatCleared = true;
        PLOG("BOTWCMP step fn=clear_food_effects player=0x%llx all=1 + 20 flag resets", (unsigned long long)o.player);
        break;
    }
    case Op::EatBuff: {
        EatApplyBuff(o);
        break;
    }
    case Op::EatHealOut: {   /*  */
        const int32_t out2 = g_run.eatOut[2];
        int32_t conv = 0;
        if (out2 >= 1) conv = G::FoodHeartBonusCall(out2);
        if (conv < 0) { ActFail(o, "busy", "unknown", nullptr); return; }
        const int total = EatOutHealTotal(out2, conv);
        if (g_run.eatOut[3] != 0 && g_run.eatOut[0] != 2) PLOG("BOTWCMP step note out[3]=%d is nonzero for effect id %d (not added to the heal)", g_run.eatOut[3], g_run.eatOut[0]);
        g_run.eatHearts = out2;
        g_run.eatTotal = total > 0 ? total : 0;
        if (total >= 0 && o.player) {
            G::PlayerHealCall(o.player, total);
            PLOG("BOTWCMP step fn=player_heal player=0x%llx total=%d (out2=%d out3=%d clamp=%d)", (unsigned long long)o.player, total, out2,
                 g_run.eatOut[3], conv);
        } else {
            PLOG("BOTWCMP step fn=player_heal skipped (out2=%d)", out2);
        }
        break;
    }
    case Op::EatSound: {   /* after the effect replica */
        if (!o.player || !o.actorInfo) break;
        auto tag = [&](uint32_t crc) { bool v = false; return G::TagTest(o, g_run.targetName, crc, &v) && v; };
        const bool cook = tag(G::kTagCookResult) || tag(G::kTagCookedLike);
        const uint32_t msg = EatMessageKind(g_run.targetName, g_run.eatKind == EatKind::Fairy, tag(G::kTagDrinkItem), tag(G::kTagBizarre),
                                            tag(G::kTagSkewer), cook);
        int n = 0;
        const char* const* keys = EatSoundKeys(msg, &n);
        const char* used = G::PlayEatSoundKeys(o.player, keys, n);
        PLOG("BOTWCMP step fn=eat_sound msg=0x%x key=%s", msg, used ? used : "none (silent)");
        break;
    }
    case Op::UiRequest: {
        const uint32_t v = (g_run.type >= 4 && g_run.type <= 6) ? 1 : 0;
        G::UiRequest(v);
        PLOG("BOTWCMP step fn=ui_request bit=%u ret=void", v);
        break;
    }
    }
}

/* One group per frame, from the frame hook. */
void StepAct(const G::Objects& o, const char* blocker, uint64_t now) {
    if (now - g_run.tStart > Ms(5000)) { ActFail(o, "timeout", nullptr, nullptr); return; }
    if (g_frame == g_run.lastGroupFrame) return;   /* one group per frame */
    if (g_run.menu) {   /* the menu gate instead of the gameplay blocker; the menu closing part way ends the action with what was done */
        const char* mb = MenuBlocker(o);
        if (mb) { if (g_run.mutated) g_run.step = Step::Verify; else Finish("busy", mb, nullptr); return; }
        blocker = nullptr;
    }
    if (blocker) { ActFail(o, "busy", blocker, nullptr); return; }
    if (!g_callsOk || !o.pmdm) { ActFail(o, "busy", "unknown", nullptr); return; }
    const Group& g = g_run.plan.g[g_run.group];
    /* no notification, never a wait on H + 500 bit 2. Hold needs H (the message sender is H + 0x198). */
    if ((g_run.action == kActHold) && !G::HolderUsable(o)) { ActFail(o, "busy", "unknown", kNoHolderMessage); return; }
    const bool first = g_run.group == 0;

    /* re-read the item just before calling */
    ItemFields f{};
    bool inInv = false;
    if (g.hold) {
        uintptr_t held[5]; uint8_t b8[5], b9[5];
        G::ReadHeld(o, held, b8, b9);
        int used = 0;
        for (int i = 0; i < 5; i++) if (held[i]) used++;
        const int hc = G::HeldCount(o);
        if (hc > used) used = hc;
        const bool readOk = G::ReadItem(g_run.target, f, &inInv) && inInv && StrEq(f.name, g_run.targetName);
        if (!readOk || !HoldUnitOk(used, ItemCount(f), HoldxNow())) {
            PLOG("BOTWCMP act hold stops: used=%d readOk=%s count=%d done=%d", used, Bit(readOk), readOk ? ItemCount(f) : -1,
                 g_run.holdDone);
            if (g_run.holdDone == 0) { Finish("refused", used >= 5 ? "hands_full" : "unknown", used >= 5 ? "You can't hold any more." : nullptr); return; }
            g_run.step = Step::Verify;
            return;
        }
    }
    if (g.checkAction) {
        ScanInventory(o);
        g_lastInvScanFrame = g_frame;
        const ScanItem* s = first ? FindByKey(g_run.cmd.item) : FindByPtr(g_run.target);
        const bool found = s != nullptr;
        const bool samePtr = found && s->ptr == g_run.target && StrEq(s->f.name, g_run.targetName);
        const ItemNow nowv{found, found ? ItemCount(s->f) : 0, found ? s->f.equipped : false, found ? s->held : 0};
        const bool sameState = !first || (nowv.count == g_run.beforeCount && nowv.equipped == g_run.beforeEquipped &&
                                          nowv.held == g_run.beforeHeld);
        const Recheck rc = RecheckItem(found, samePtr, true, sameState, found ? s->actions : 0, g_run.action);
        if (rc == Recheck::Stale) { ActFail(o, "stale", nullptr, nullptr); return; }
        if (rc == Recheck::Refused) {
            const char* r = RefuseReasonForItem(g_run.action, s->f, g_gates);
            ActFail(o, "refused", r, StrEq(r, "hands_full") ? "You can't hold any more." : nullptr);
            return;
        }
        f = s->f;
    }
    if (!g.hold && !g.checkAction && g.ops[0] != Op::EatSound) {   /* the sound group runs after the use call: the item may be gone */
        if (!G::ReadItem(g_run.target, f, &inInv) || !inInv) { ActFail(o, "stale", nullptr, nullptr); return; }
    }

    int32_t tab = -1, slot = -1;
    bool needSlot = false;
    for (int i = 0; i < g.n; i++)
        if (g.ops[i] == Op::MenuEquip || g.ops[i] == Op::MenuUnequip || g.ops[i] == Op::PmdmEquip || g.ops[i] == Op::PmdmUnequip || g.ops[i] == Op::PmdmTrash || g.ops[i] == Op::PouchUse) needSlot = true;
    if (needSlot && !FindTabSlot(o, g_run.target, &tab, &slot)) {
        ActFail(o, first ? "stale" : "error", nullptr, first ? nullptr : "Item not found.");
        return;
    }
    PLOG("BOTWCMP act group=%d/%d action=%u item=%s tab=%d slot=%d", g_run.group + 1, g_run.plan.n, g_run.action,
         g_run.targetName, tab, slot);
    for (int i = 0; i < g.n; i++) {
        RunOp(o, g.ops[i], tab, slot, f);
        if (g_run.step == Step::Idle) return;   /* an op stopped the action: run nothing after it */
    }
    g_run.mutated = true;
    g_run.lastGroupFrame = g_frame;
    g_run.group++;
    if (g_run.group >= g_run.plan.n) g_run.step = Step::Verify;
}

/* ---- trigger ---- */
Trigger g_trig;
char g_pendingMsg[40];
bool g_hasPendingMsg = false;
uint64_t NowMs(uint64_t now) { return (now - g_t0) / (g_freq / 1000); }
bool SlotState(uintptr_t x, int slot, uint32_t* st) { return x && G::Rd<uint32_t>(x + 0x98 + 0x68ull * slot + 0x50, *st); }
bool AnySlotLoaded(uintptr_t x) {
    for (int s = 0; s < 6; s++) { uint32_t st = 0; if (SlotState(x, s, &st) && st == 2) return true; }
    return false;
}
/* verify of an equip/unequip/drop: the type's X slot(s) back to state 0 (armor: slots 3..5). An equip also
   needs a change in the player's equipment word (player + 0xc98) since the trigger began. The record names are NOT
   used (request records); they are only logged. */
int g_heldCountAtBegin = 0;
uint32_t g_c98Before = 0;
bool g_c98Changed = false;
bool SlotsBackToZero(const G::Objects& o) {
    (void)o;
    const uintptr_t x = G::EquipMgr();
    if (!x) return false;
    const bool armor = g_run.type >= 4 && g_run.type <= 6;
    const int slot = ModelSlotForType(g_run.type);
    for (int s = armor ? 3 : slot; s <= (armor ? 5 : slot); s++) { uint32_t st = 1; if (!SlotState(x, s, &st) || st != 0) return false; }
    return true;
}
bool TriggerVerified(const G::Objects& o) {
    if (!o.player) return false;
    /* the loaded model was taken (X slot back to 0). player + 0xc98 is logged only: weapon equips never change it */
    return SlotsBackToZero(o);
}
void StepTrigger(const G::Objects& o, const char* blocker, uint64_t now) {
    const bool hold = g_run.action == kActHold;
    Trigger::In in{};
    in.frame = g_frame;
    in.nowMs = NowMs(now);
    uint32_t c98 = 0;
    if (o.player && G::Rd<uint32_t>(o.player + 0xc98, c98) && c98 != g_c98Before) g_c98Changed = true;
    if (hold) {
        /* hold verify: bag handle (heldMgr + 0x300), state bit 0x10 (a78), every registered entry's byte == 1, player + 0xd11
           == 1, and the held count unchanged since the last unit */
        uint8_t d11 = 0;
        const bool dOk = o.player && G::Rd<uint8_t>(o.player + 0xd11, d11);
        uintptr_t held[5]; uint8_t entryByte[5], b9[5];
        G::ReadHeld(o, held, entryByte, b9);
        int count = 0;
        bool bytesOne = true;
        for (int i = 0; i < 5; i++) if (held[i]) { count++; if (entryByte[i] != 1) bytesOne = false; }
        const uintptr_t mgr = G::HeldMgr();
        uint64_t handle = 0, a78 = 0;
        const bool mOk = mgr && G::Rd<uint64_t>(mgr + 0x300, handle) && G::Rd<uint64_t>(mgr + 0xa78, a78);
        in.verified = mOk && handle != 0 && (a78 & 0x10) && count > 0 && bytesOne && dOk && d11 == 1 && count == g_heldCountAtBegin;
        HoldSpawnInputs hs;
        if (g_callsOk && o.ui && o.player) {
            PlayerGates gs;
            G::ReadGates(o, gs);
            bool word = false;
            hs.pauseMode = G::PauseMode(o);
            hs.gameplay = blocker == nullptr;
            hs.player = true;
            hs.heldMgr = G::HeldMgr() != 0;   /* the real held manager, not the menu preview H */
            hs.holdxClear = G::HoldxWordSet(&word) ? (word ? Tri::False : Tri::True) : Tri::Unknown;
            hs.busyHold = gs.busyHold;
        }
        in.ready = HoldSpawnReady(hs);
    } else {
        in.verified = TriggerVerified(o);
        in.anySlotLoaded = AnySlotLoaded(G::EquipMgr());
        TriggerInputs ti;
        if (g_callsOk && o.ui && o.player) {
            PlayerGates gs;
            G::ReadGates(o, gs);
            ti.pauseMode = G::PauseMode(o);
            ti.worldPaused = G::WorldPaused() != 0;
            ti.gameplay = blocker == nullptr;
            ti.wlock = gs.wlock; ti.busyDrop = gs.busyDrop; ti.busyHold = gs.busyHold; ti.ms = gs.ms; ti.s11 = gs.s11;
            ti.otherAction = false;   /* this run is the only module action */
        }
        in.ready = TriggerReady(ti);
    }
    switch (g_trig.Step(in)) {
    case Trigger::Do::SendClosed:
        LogTrig(o, "msg-before");
        G::MenuClosed(o.ui, kMenuClosedMsg);
        PLOG("BOTWCMP step fn=menu_closed ui=0x%llx id=0x%x ret=void", (unsigned long long)o.ui, kMenuClosedMsg);
        ArmTrigLog(0, now);
        break;
    case Trigger::Do::SendHold: {
        LogTrig(o, "hold-before");
        G::SpawnHeldActors(o);   /* once: the Trigger never returns SendHold twice */
        PLOG("BOTWCMP step fn=spawn_held_actors pmdm=0x%llx ret=void", (unsigned long long)o.pmdm);
        ArmTrigLog(2, now);
        break;
    }
    case Trigger::Do::CallConsumer:
        LogTrig(o, "cons-before");
        G::ConsumeEquipment(o.player);
        PLOG("BOTWCMP step fn=consume_equipment player=0x%llx ret=void", (unsigned long long)o.player);
        ArmTrigLog(1, now);
        break;
    case Trigger::Do::Finish: {
        static char out[96];
        const char* m = g_hasPendingMsg ? g_pendingMsg : nullptr;
        const Trigger::Outcome r = g_trig.Result();
        PLOG("BOTWCMP act trigger outcome=%d sent=%s consumer=%s c98_changed=%s", (int)r, Bit(g_trig.Sent()), Bit(g_trig.ConsumerCalled()),
             Bit(g_c98Changed));
        if (r == Trigger::Outcome::HoldNotStarted) {
            PLOG("BOTWCMP HOLD NOT STARTED: 1 s after 0xd9a67c the bag / entry bytes / player+0xd11 did not all show the hold");
            Finish("refused", "unknown", "The game did not start the hold.");
            break;
        }
        if (r == Trigger::Outcome::ShowsLater) m = kShowsLaterMessage;
        else if (r == Trigger::Outcome::HoldNeedsMenu) {
            PLOG("BOTWCMP HOLD WAITING: the 12.14 preconditions never held for 2 s; the units stay registered, done with the menu message");
            if (m) { snprintf(out, sizeof out, "%s %s", m, kHoldNeedsMenuMessage); m = out; }
            else m = kHoldNeedsMenuMessage;
        }
        Finish("done", nullptr, m);
        break;
    }
    default: break;
    }
}

void VerifyAndReport(const G::Objects& o) {
    ScanInventory(o);
    g_lastInvScanFrame = g_frame;
    /* Compare by the item itself (pouch pointer + name), not by key: removing one of two twins renumbers "n:k". */
    const ScanItem* s = FindByPtr(g_run.target);
    if (s && !StrEq(s->f.name, g_run.targetName)) s = nullptr;   /* slot reused by another item: the target is gone */
    bool ok = false;
    const char* msg = nullptr;
    static char held[24];
    switch (g_run.action) {
    case kActDrop:
    case kActEat:
        ok = !s || ItemCount(s->f) < g_run.beforeCount;
        break;
    case kActEquip: ok = s && s->f.equipped; break;
    case kActUnequip: ok = s && !s->f.equipped; break;
    case kActHold: {
        int heldNow = 0;
        for (int k = 0; k < 5; k++) if (g_held[k] == g_run.target) heldNow++;
        const int m = heldNow - g_run.beforeHeld;
        ok = m >= 1;
        if (ok && m < g_run.holdWanted) { snprintf(held, sizeof held, "Held %d.", m); msg = held; }
        break;
    }
    default: break;
    }
    PLOG("BOTWCMP act verify action=%u ok=%s pouch_item=%s count=%d equipped=%s", g_run.action, Bit(ok), s ? "present" : "gone",
         s ? ItemCount(s->f) : 0, s ? Bit(s->f.equipped) : "-");
    if (g_run.mutated) ArmPost(Cnt());
    if (!ok) { Finish("refused", "unknown", "The game did not change the item."); return; }
    if (g_run.menu) { MoArm(); Finish("done", nullptr, msg); return; }   /* models, held actors and buffs follow at menu close (the game's own sync) */
    if (g_run.action == kActEat && g_run.derivedN > 0) {   /* the case's flags within 1 s; CurrentHart lags, never used */
        g_run.tStep = Cnt();
        g_run.step = Step::EatHearts;
        return;
    }
    /* the pouch is right; the player takes the loaded models / held items on the game's "menu closed" message */
    if (ActionNeedsTrigger(g_run.action, g_run.type, g_run.beforeEquipped) && o.player && o.ui &&
        (g_run.action == kActHold || G::EquipMgr())) {
        g_hasPendingMsg = msg != nullptr;
        if (msg) CopyStr(g_pendingMsg, sizeof g_pendingMsg, msg);
        g_heldCountAtBegin = g_gates.heldUsed;
        g_c98Changed = false;
        g_c98Before = 0;
        if (o.player) G::Rd<uint32_t>(o.player + 0xc98, g_c98Before);
        g_trig.Begin(g_run.action == kActHold, g_run.lastGroupFrame, NowMs(Cnt()));
        g_run.step = Step::Trigger;
        return;
    }
    Finish("done", nullptr, msg);
}

void StepEatHearts(const G::Objects& o, uint64_t now) {   /* verifies the DERIVED fields of the dish's buff; name kept from the old step */
    const uint64_t elapsed = (now - g_run.tStep) / (g_freq / 1000);
    bool allOk = true;
    for (int i = 0; i < g_run.fieldsN; i++) {
        const BuffFieldSet& f = g_run.fields[i];
        if (!EatDerivedVerifiable(f)) continue;
        float lv = 0, tm = 0;
        int32_t li = 0;
        const bool a = o.player && (f.levelF32 ? G::Rd<float>(o.player + f.derLevel, lv) : G::Rd<int32_t>(o.player + f.derLevel, li));
        const bool b = o.player && G::Rd<float>(o.player + f.derTime, tm);
        if (!f.levelF32) lv = (float)li;
        if (!a || !b) { PLOG("BOTWCMP act eat derived set=%d unreadable", i); continue; }   /* unreadable never mismatches */
        if (!EatDerivedPass(f, lv, tm, g_run.fieldLevel, g_run.fieldTime)) {
            allOk = false;
            if (elapsed >= 1000) PLOG("BOTWCMP act eat derived mismatch set=%d level=%d want=%d time_x1000=%lld want<=%lld", i, (int)lv, (int)g_run.fieldLevel,
                                      (long long)RoundF(tm * 1000.0f), (long long)RoundF(g_run.fieldTime * 1000.0f));
        }
    }
    if (allOk || elapsed >= 1000) {   /* the flags follow the derived fields one frame later: informational */
        for (int i = 0; i < g_run.expectN; i++) {
            const EatFlagCheck& c = g_run.expect[i];
            float v = 0;
            int32_t iv = 0;
            const bool readable = c.f32 ? G::FlagF32(o, c.name, &v) : G::FlagS32(o, c.name, &iv);
            if (!c.f32) v = (float)iv;
            PLOG("BOTWCMP act eat flag %s=%s%lld want_x1000=%lld", c.name, readable ? "" : "unreadable:", readable ? (long long)RoundF(v * 1000.0f) : 0ll,
                 (long long)RoundF(c.expect * 1000.0f));
        }
    }
    if (allOk) { PLOG("BOTWCMP act eat derived ok"); Finish("done", nullptr, nullptr); return; }
    if (elapsed < 1000) return;
    Finish("refused", "unknown", "The game did not apply the effect.");
}

/* ---- visible path (the game's menu handlers without any tab paging): focus the cell the menu already shows, check the focus, call the game's
   handler. The cursor and tab stay where the game leaves them. Run from H2, one step per frame. ---- */
enum MenuPhase { MP_Focus = 0, MP_FocusCheck, MP_Exec, MP_HoldMore, MP_Done };
void MenuStep(const G::Objects& o) {
    if (Cnt() - g_run.tStart > Ms(8000)) { Finish("error", nullptr, "The menu action timed out."); return; }
    const uintptr_t S = G::Screen(o, G::kScreenPause);
    if (!S || G::PauseMode(o) != 1) {   /* the player closed the menu: check what happened */
        if (g_run.mutated) { g_run.step = Step::Verify; return; }
        Finish("busy", "in_menu", nullptr);
        return;
    }
    switch (g_run.mPhase) {
    case MP_Focus: {
        const char* mb = MenuBlocker(o);
        if (mb) { Finish("busy", mb, nullptr); return; }
        int32_t center = -1, target = -1, id = 0;
        float soff = 0.0f / 0.0f;
        G::Rd<int32_t>(S + 0x365c, center);
        G::Rd<int32_t>(S + 0x3660, target);
        G::Rd<float>(S + 0x3668, soff);
        if (!MenuPathVisible(g_run.mTab, center, target, Finite(soff) ? soff : 0.0f / 0.0f, CellFor(S, g_run.mTab, g_run.mSlot, &id))) {
            Finish("busy", "in_menu", nullptr);   /* the user moved to another tab since the command: no paging, no silent switch part way */
            return;
        }
        g_run.mCursorId = id;
        G::MenuMoveCursorCall(S, id);
        PLOG("BOTWCMP step fn=move_cursor S=0x%llx id=%d", (unsigned long long)S, id);
        g_run.mPhase = MP_FocusCheck;
        return;
    }
    case MP_FocusCheck: {
        const uintptr_t sel = G::Ptr(S + 0x3648);
        const int32_t cur = G::RdOr<int32_t>(S + 0x3650, -1);
        if (sel == g_run.target && cur == g_run.mCursorId) { g_run.mPhase = MP_Exec; return; }
        if (g_run.mFocusTries++ < 1) { g_run.mPhase = MP_Focus; return; }
        Finish("error", nullptr, "Could not focus the item.");
        return;
    }
    case MP_Exec: {
        ScanInventory(o);
        g_lastInvScanFrame = g_frame;
        const ScanItem* s = FindByPtr(g_run.target);
        if (!s || !StrEq(s->f.name, g_run.targetName)) { Finish("stale", nullptr, nullptr); return; }
        if (!(s->actions & g_run.action) || (g_run.action == kActEat && !EatEnabledForItem(s->f.type, s->f.name, s->tags))) {
            const char* rr = RefuseReasonForItem(g_run.action, s->f, g_gates);
            Finish("refused", rr, nullptr);
            return;
        }
        const char* mb = MenuBlocker(o);
        if (mb) { Finish("busy", mb, nullptr); return; }
        g_run.mutated = true;
        switch (g_run.action) {
        case kActEat: {
            static char nm[64];
            CopyStr(nm, sizeof nm, g_run.targetName);   /* a copy: the pouch item may be gone after the handler */
            G::MenuEatCall(S, nm);
            PLOG("BOTWCMP step fn=menu_eat S=0x%llx item=%s", (unsigned long long)S, nm);
            break;
        }
        case kActEquip: G::MenuEquipCall(S, true); PLOG("BOTWCMP step fn=menu_equip S=0x%llx", (unsigned long long)S); break;
        case kActUnequip: G::MenuEquipCall(S, false); PLOG("BOTWCMP step fn=menu_unequip S=0x%llx", (unsigned long long)S); break;
        case kActDrop: G::MenuDropCall(S); PLOG("BOTWCMP step fn=menu_drop S=0x%llx", (unsigned long long)S); break;
        case kActHold:
            G::MenuHoldStartCall(S);
            G::MenuHoldUnitCall(S);
            g_run.holdDone = 1;
            PLOG("BOTWCMP step fn=menu_hold S=0x%llx unit 1", (unsigned long long)S);
            break;
        default: break;
        }
        g_run.mPhase = (g_run.action == kActHold && g_run.mUnitsLeft > 0) ? MP_HoldMore : MP_Done;
        return;
    }
    case MP_HoldMore: {   /* one more unit per frame, only while the game still has room and the stack has units */
        uintptr_t held[5]; uint8_t b8[5], b9[5];
        G::ReadHeld(o, held, b8, b9);
        int used = 0;
        for (int i = 0; i < 5; i++) if (held[i]) used++;
        const int hc = G::HeldCount(o);
        if (hc > used) used = hc;
        ItemFields f{};
        bool inInv = false;
        const bool readOk = G::ReadItem(g_run.target, f, &inInv) && inInv && StrEq(f.name, g_run.targetName);
        if (g_run.mUnitsLeft > 0 && readOk && HoldUnitOk(used, ItemCount(f), HoldxNow())) {
            G::MenuHoldUnitCall(S);
            g_run.mUnitsLeft--;
            g_run.holdDone++;
            return;
        }
        g_run.mPhase = MP_Done;
        return;
    }
    case MP_Done: g_run.step = Step::Verify; return;   /* a frame after the handler; the cursor and the tab are left as the game has them */
    default: Finish("error", nullptr, "Menu action state."); return;
    }
}

/* ---- `mo` log lines (one set per menu-open action: `mo act` at the start, `mo after +2` / `+30` frames after the end, `mo close` at the
   first frame with UiMgr + 0x64c24 == 0). Log only; bounded: one action at a time, disarmed after the close line or 1200 frames. ---- */
struct MoState {
    bool armed = false, startedLogged = false;
    uint64_t endFrame = 0;
    int stage = 0;               /* 0: waiting for +2, 1: waiting for +30, 2: none left */
    bool closeLogged = false;
    uint32_t bit = 0;
    int panel = -1, k = -1;
    int32_t tab = -1, slot = -1;
    char name[64] = {};
    uint64_t rec[12] = {};       /* S + 0x3bf8: six records (item pointer, flag) as 12 words, last snapshot with the menu open */
    bool recOk = false;
} g_mo;
const char* MoActName(uint32_t bit) {
    return bit == kActEat ? "eat" : bit == kActDrop ? "drop" : bit == kActHold ? "hold" : bit == kActEquip ? "equip" : bit == kActUnequip ? "unequip" : "?";
}
void MoSel(uintptr_t S, char* sel, char* selvalid, char* cursor, size_t cap) {
    const uintptr_t p = S ? G::Ptr(S + 0x3648) : 0;
    uint8_t v = 0;
    if (S) snprintf(sel, cap, "0x%llx", (unsigned long long)p); else CopyStr(sel, cap, "n/a");
    if (p && G::Rd<uint8_t>(p + 0x25, v)) snprintf(selvalid, cap, "%u", v); else CopyStr(selvalid, cap, "n/a");
    int32_t c = 0;
    if (S && G::Rd<int32_t>(S + 0x3650, c)) snprintf(cursor, cap, "%d", c); else CopyStr(cursor, cap, "n/a");
}
void MoFlag(const G::Objects& o, const char* name, char* out, size_t cap) {
    int32_t i = 0;
    float f = 0;
    if (G::FlagS32(o, name, &i)) snprintf(out, cap, "%d", i);
    else if (G::FlagF32(o, name, &f) && Finite(f)) snprintf(out, cap, "%lldf", (long long)RoundF(f * 1000.0f));
    else CopyStr(out, cap, "n/a");
}
void MoFlags(const G::Objects& o, char* out, size_t cap) {
    char a[20], b[20], c[20];
    MoFlag(o, "Item_AttackRate", a, sizeof a); MoFlag(o, "Item_DefenceRate", b, sizeof b); MoFlag(o, "Item_LifeMaxAdd", c, sizeof c);
    snprintf(out, cap, "%s,%s,%s", a, b, c);
}
void MoLogAct(const G::Objects& o, uint32_t bit, const char* name) {
    g_mo = MoState{};
    const uintptr_t S = G::Screen(o, G::kScreenPause);
    int32_t tab = -1, slot = -1;
    G::CellInfo ci;
    int32_t count = -1;
    bool has = false;
    if (S && o.pmdm && FindTabSlot(o, g_run.target, &tab, &slot)) {
        G::MenuCellFind(S, tab, slot, &ci);
        has = (G::PouchSlotHas(o, tab, slot));
        count = G::PouchSlotCountOf(o, tab, slot);
    }
    g_mo.bit = bit; g_mo.panel = ci.panel; g_mo.k = ci.k; g_mo.tab = tab; g_mo.slot = slot;
    CopyStr(g_mo.name, sizeof g_mo.name, name);
    char sel[24], sv[24], cur[24];
    MoSel(S, sel, sv, cur, sizeof sel);
    uint32_t phase = 0;
    if (o.ui) G::Rd<uint32_t>(o.ui + 0x64c2c, phase);
    Logging.Log("BOTWCMP t=%llu mo act=%s item=%s tab=%d slot=%d panel=%d k=%d cell_before=%d has=%d count=%d sel=%s selvalid=%s cursor=%s phase=%u",
                (unsigned long long)((Cnt() - g_t0) / g_freq), MoActName(bit), name, tab, slot, ci.panel, ci.k, ci.before, has ? 1 : 0, count, sel, sv, cur, phase);
}
void MoArm() {
    if (g_mo.name[0] == 0) return;
    g_mo.armed = true;
    g_mo.endFrame = g_frame;
}
void MoTick(const G::Objects& o) {
    if (!g_mo.armed) return;
    const uint64_t since = g_frame - g_mo.endFrame;
    if (since > 1200) { g_mo.armed = false; return; }
    int32_t mode = -1;
    const bool modeOk = o.ui && G::Rd<int32_t>(o.ui + 0x64c24, mode);
    const uintptr_t S = G::Screen(o, G::kScreenPause);
    if (modeOk && mode != 0 && S) {   /* last snapshot of the screen's equip records while the menu is open */
        bool ok = true;
        for (int i = 0; i < 12; i++) ok &= G::Rd<uint64_t>(S + 0x3bf8 + 8ull * i, g_mo.rec[i]);
        g_mo.recOk = ok;
    }
    auto after = [&](unsigned f) {
        char cell[16] = "n/a", sel[24], sv[24], cur[24], fi[16] = "n/a", hp[40] = "n/a", fl[64];
        const uintptr_t panel = (S && g_mo.panel >= 0) ? G::Ptr(S + 0x3a18 + 8ull * g_mo.panel) : 0;
        int32_t cv = 0;
        if (panel && g_mo.k >= 0 && G::Rd<int32_t>(panel + 0xc78 + 4ull * g_mo.k, cv)) snprintf(cell, sizeof cell, "%d", cv);
        if (panel) {   /* focus list entry 0 (log only; the layout is read as: pointer at panel + 0xcc8 + 0x10, u32 at +0x28) */
            const uintptr_t e0 = G::Ptr(panel + 0xcc8 + 0x10);
            uint32_t fv = 0;
            if (e0 && G::Rd<uint32_t>(e0 + 0x28, fv)) snprintf(fi, sizeof fi, "%u", fv);
        }
        MoSel(S, sel, sv, cur, sizeof sel);
        int32_t h = 0, hm = 0;
        if (o.ui && G::Rd<int32_t>(o.ui + 0x48, h) && G::Rd<int32_t>(o.ui + 0x4c, hm)) snprintf(hp, sizeof hp, "%d/%d", h, hm);
        MoFlags(o, fl, sizeof fl);
        Logging.Log("BOTWCMP t=%llu mo after +%u cell=%s sel=%s selvalid=%s cursor=%s focusidx=%s hp=%s buffflags=%s", (unsigned long long)((Cnt() - g_t0) / g_freq), f, cell,
                    sel, sv, cur, fi, hp, fl);
    };
    if (g_mo.stage == 0 && since >= 2) { after(2); g_mo.stage = 1; }
    if (g_mo.stage == 1 && since >= 30) { after(30); g_mo.stage = 2; }
    if (!g_mo.closeLogged && modeOk && mode == 0) {
        g_mo.closeLogged = true;
        char rec[260] = "n/a", der[60] = "n/a", fl[64];
        if (g_mo.recOk) {
            size_t n = 0;
            rec[0] = 0;
            for (int i = 0; i < 12 && n + 20 < sizeof rec; i += 2) n += (size_t)snprintf(rec + n, sizeof rec - n, "%s0x%llx/%llx", i ? "," : "", (unsigned long long)g_mo.rec[i],
                                                                                         (unsigned long long)g_mo.rec[i + 1]);
        }
        uint32_t a = 0, b = 0, c = 0;
        if (o.player && G::Rd<uint32_t>(o.player + 0x2004, a) && G::Rd<uint32_t>(o.player + 0x2008, b) && G::Rd<uint32_t>(o.player + 0x1ffc, c))
            snprintf(der, sizeof der, "0x%x,0x%x,0x%x", a, b, c);
        MoFlags(o, fl, sizeof fl);
        Logging.Log("BOTWCMP t=%llu mo close rec=%s 7800005=n/a derived=%s flags=%s", (unsigned long long)((Cnt() - g_t0) / g_freq), rec, der, fl);
    }
    if (g_mo.stage >= 2 && g_mo.closeLogged) g_mo.armed = false;
}

void StepItem(const G::Objects& o, const char* blocker, uint64_t now) {
    if (g_run.step == Step::Act) { if (!((g_run.action == kActEat || g_run.menu) && g_h2Ok)) StepAct(o, blocker, now); }   /* eat groups and every menu-open action run in H2 */
    else if (g_run.step == Step::Verify) VerifyAndReport(o);
    else if (g_run.step == Step::Trigger) StepTrigger(o, blocker, now);
    else if (g_run.step == Step::EatHearts) StepEatHearts(o, now);
    else if (g_run.step == Step::PinVerify) StepPin(o, now);
}

/* JiNX's points table: accepted once (the strings must not move under a running action); a bad one leaves the module
   without points, as before it came. */
void LoadPointsTable(size_t size) {
    if (g_tableTried) { PLOG("BOTWCMP points table: another one ignored"); return; }
    g_tableTried = true;
    const char* why = "";
    if (!botw_points::ParseTable(g_cmdBuf, size, &g_table, &why)) {
        Logging.Log("BOTWCMP points table refused (%s): no points", why);
        return;
    }
    g_locInit = false;
    g_locDumped = false;
    g_pointTrack.Clear();
    g_fullPending = true;
    Logging.Log("BOTWCMP points table: %d travel points, %d other points", g_table.count, g_table.extraCount);
}

void HandleMessage(const G::Objects& o, const char* blocker, uint64_t now, size_t size) {
    if (botw_points::IsTableMessage(g_cmdBuf, size)) { LoadPointsTable(size); return; }
    Command c;
    if (!ParseCommand(g_cmdBuf, size, &c)) {
        PLOG("BOTWCMP dropped a message that is not a JSON object (%u bytes)", (unsigned)size);
        return;
    }
    if (StrEq(c.type, "hello")) { g_fullPending = true; return; }
    if (!StrEq(c.type, "command")) return;

    if (g_run.step != Step::Idle) { Reply(c, "busy", nullptr, "Another action is running."); return; }
    WriteAck(g_rw, c);
    PushSmall();
    g_run = Run{};
    g_run.cmd = c;
    if (!c.hasAction) { Finish("error", nullptr, "Malformed command."); return; }
    if (StrEq(c.action, "pin_place") || StrEq(c.action, "pin_remove")) {
        StartPin(o, blocker, StrEq(c.action, "pin_place"), now);
        return;
    }
    if (StrEq(c.action, "travel")) { StartTravel(o, blocker, now); return; }
    const uint32_t bit = ActionBit(c.action);
    if (!bit) { Finish("error", nullptr, "Unknown action."); return; }
    StartItem(o, blocker, bit, now);
}

/* ================================================================== log lines */
[[maybe_unused]] uint64_t g_lastProbe = 0;
uint32_t g_prevMode = 0xFFFFFFFFu, g_prevSub = 0xFFFFFFFFu;
uint64_t g_probeInvHash = 0;
uintptr_t g_probeHeld[5] = {};
uint8_t g_probeB8[5] = {}, g_probeB9[5] = {};
bool g_probeHeldInit = false;

long long X1000(float f) { return (long long)RoundF(f * 1000.0f); }

/* logged flags: try s32, then f32 (their types are not known) */
void ProbeNum(const G::Objects& o, const char* name, char* out, size_t cap) {
    int32_t i = 0;
    float f = 0;
    if (G::FlagS32(o, name, &i)) snprintf(out, cap, "%d", i);
    else if (G::FlagF32(o, name, &f)) snprintf(out, cap, "%lldf", X1000(f));
    else snprintf(out, cap, "n/a");
}
void ProbeF(const G::Objects& o, const char* name, char* out, size_t cap) {
    float f = 0;
    int32_t i = 0;
    if (G::FlagF32(o, name, &f)) snprintf(out, cap, "%lld", X1000(f));
    else if (G::FlagS32(o, name, &i)) snprintf(out, cap, "%di", i);
    else snprintf(out, cap, "n/a");
}
void RdF(uintptr_t a, char* out, size_t cap) {
    float f = 0;
    if (a && G::Rd<float>(a, f) && Finite(f)) snprintf(out, cap, "%lld", X1000(f));
    else snprintf(out, cap, "n/a");
}
void RdI(uintptr_t a, char* out, size_t cap) {
    int32_t v = 0;
    if (a && G::Rd<int32_t>(a, v)) snprintf(out, cap, "%d", v);
    else snprintf(out, cap, "n/a");
}

/* `mapx` log lines: once per second, plus on change (guide visibility, stamps/pins). Plain memory reads only. */
[[maybe_unused]] void ProbeMapx(const G::Objects& o, unsigned long long t) {
    static uint32_t s_guideMask = 0xffffffffu;
    static uint64_t s_userHash = 0;
    static bool s_userInit = false;
    int32_t dc = 0;
    float dx = 0, dy = 0, dz = 0;
    char death[64], medal[96], user[32], sp[32], pp[32];
    if (ReadDeath(&dc, &dx, &dy, &dz) && Finite(dx) && Finite(dy) && Finite(dz))
        snprintf(death, sizeof death, "%d@%lld,%lld,%lld", dc, (long long)RoundF(dx * 10), (long long)RoundF(dy * 10), (long long)RoundF(dz * 10));
    else CopyStr(death, sizeof death, "n/a");
    float mx = 0, mz = 0;
    bool mv = false, mp = false;
    const bool mOk = ReadMedallion(o.mapIcon, &mx, &mz, &mv, &mp);
    const Tri got = G::FlagTri(o, "IsGet_Obj_WarpDLC");
    if (mOk) snprintf(medal, sizeof medal, "%d/%c@%lld,%lld/vis=%d", mp ? 1 : 0, got == Tri::True ? '1' : got == Tri::False ? '0' : '?', (long long)RoundF(mx * 10), (long long)RoundF(mz * 10), mv ? 1 : 0);
    else snprintf(medal, sizeof medal, "%d/%c@n/a/vis=n/a", mp ? 1 : 0, got == Tri::True ? '1' : got == Tri::False ? '0' : '?');
    int gn = 0, gv = 0, cn = 0, cv = 0;
    uint32_t gmask = 0;
    ReadIconList(o.mapIcon, 0x448, 22, 16, MapCat::Guide, false, &gn, &gv, &gmask);
    ReadIconList(o.mapIcon, 0x390, 21, 64, MapCat::Challenge, false, &cn, &cv, nullptr);
    char a[16], b[16];
    RdI(o.mapIcon ? o.mapIcon + 0x6b0 : 0, a, sizeof a); RdI(o.mapIcon ? o.mapIcon + 0x6d0 : 0, b, sizeof b); snprintf(user, sizeof user, "%s/%s", a, b);
    RdI(o.mapIcon ? o.mapIcon + 0x610 : 0, a, sizeof a); RdI(o.mapIcon ? o.mapIcon + 0x614 : 0, b, sizeof b); snprintf(sp, sizeof sp, "%s/%s", a, b);
    RdI(o.mapIcon ? o.mapIcon + 0x658 : 0, a, sizeof a); RdI(o.mapIcon ? o.mapIcon + 0x65c : 0, b, sizeof b); snprintf(pp, sizeof pp, "%s/%s", a, b);
    Logging.Log("BOTWCMP t=%llu mapx death=%s medal=%s mgr=0x%llx guide=%d/%d chall=%d/%d user=%s stampPool=%s pinPool=%s", t, death, medal, (unsigned long long)o.mapIcon, gv, gn, cv,
                cn, user, sp, pp);
    if (o.mapIcon && s_guideMask != 0xffffffffu && gmask != s_guideMask) {
        const uintptr_t p = G::Ptr(o.mapIcon + 0x448 + 8);
        for (int i = 0; i < 16 && i < gn; i++) {
            if (((gmask ^ s_guideMask) >> i & 1) == 0) continue;
            float x = 0, z = 0;
            bool v = false;
            const bool ok = ReadIcon(G::Ptr(p + 8ull * i), 22, &x, &z, &v);
            Logging.Log("BOTWCMP mapx guide i=%d vis=%d pos=%lld,%lld vkey=n/a", i, (gmask >> i) & 1, ok ? (long long)RoundF(x * 10) : 0ll, ok ? (long long)RoundF(z * 10) : 0ll);
        }
    }
    s_guideMask = gmask;
    ReadUserPins(o);
    uint64_t uh = 0xcbf29ce484222325ull;
    for (int i = 0; i < g_pinN; i++) { uh = FnvU64((uint64_t)(uint32_t)g_pins[i].kind, uh); uh = FnvU64((uint64_t)RoundF(g_pins[i].x * 10), uh); uh = FnvU64((uint64_t)RoundF(g_pins[i].z * 10), uh); }
    if (g_pinsValid && (!s_userInit || uh != s_userHash)) {
        s_userInit = true;
        s_userHash = uh;
        int used = 0;
        bool pinsUsed[5] = {};
        for (int i = 0; i < g_pinN; i++) {
            if (g_pins[i].kind >= 27 && g_pins[i].kind <= 36) used++;
            if (g_pins[i].kind >= 37 && g_pins[i].kind <= 41) pinsUsed[g_pins[i].kind - 37] = true;
        }
        char first[48] = "none";
        if (g_pinN > 0) snprintf(first, sizeof first, "%d@%lld,%lld", g_pins[0].kind, (long long)RoundF(g_pins[0].x * 10), (long long)RoundF(g_pins[0].z * 10));
        Logging.Log("BOTWCMP mapx stamps used=%d pins=%d%d%d%d%d first=%s", used, pinsUsed[0], pinsUsed[1], pinsUsed[2], pinsUsed[3], pinsUsed[4], first);
    }
}

[[maybe_unused]] void ProbePerSecond(const G::Objects& o, const GameplayInputs& gp, const char* blocker, uint64_t now) {
    const unsigned long long t = (now - g_t0) / g_freq;
    /* Game functions (gates, flag getters, player-state tests) only with a player, no event running and no load
       tracked (the run state is no load signal); otherwise the line shows "-" / "n/a" for them. */
    const bool world = g_callsOk && o.player != 0;
    const char* gateOk = !(world && o.ui) ? "-" : Bit(G::MenuGate(o));
    const char* invOk = !(world && o.ui) ? "-" : Bit(G::InvGate(o));
    const char* mapOk = !(world && o.ui) ? "-" : Bit(G::MapGate(o));
    uint64_t bits = 0;
    if (o.ui) G::Rd<uint64_t>(o.ui + 0x64c30, bits);
    int32_t lock = 0;
    G::Rd<int32_t>(G::Base() + off::UiLockCounter, lock);
    Logging.Log("BOTWCMP t=%llu run=%u evt=%s evtlock=%s mode=%u req=n/a sub=%u bits=0x%016llx b68=n/a paused=%u lock=%d "
                "gate=%s inv_ok=%s map_ok=%s ingame=%s load=%s",
                t, o.runState, Bit(gp.evtMgr && gp.eventRunning), Bit(gp.evtMgr && gp.eventLockBit), gp.pauseMode,
                gp.subState, (unsigned long long)bits, G::WorldPaused(), lock, gateOk, invOk, mapOk,
                Bit(!blocker), Bit(gp.loading));

    PlayerVals pv;
    ReadPlayer(o, pv);
    if (pv.s.valid)
        Logging.Log("BOTWCMP t=%llu pos=%lld,%lld,%lld m02=%lld m22=%lld facing=%d maptype=%s mapname=%s area=%s", t,
                    (long long)RoundF(pv.s.x * 10), (long long)RoundF(pv.s.y * 10), (long long)RoundF(pv.s.z * 10),
                    X1000(pv.m02), X1000(pv.m22), pv.s.facing, pv.mapType[0] ? pv.mapType : "n/a",
                    pv.mapName[0] ? pv.mapName : "n/a", pv.area ? pv.area : "n/a");
    else
        Logging.Log("BOTWCMP t=%llu pos=n/a maptype=%s mapname=%s area=%s", t, pv.mapType[0] ? pv.mapType : "n/a",
                    pv.mapName[0] ? pv.mapName : "n/a", pv.area ? pv.area : "n/a");

    char a[24], b[24], c[24], d[24], e[24], f[24], g[24], h[24], i[24], j[24];
    RdI(o.ui ? o.ui + 0x48 : 0, a, sizeof a);
    RdI(o.ui ? o.ui + 0x4c : 0, b, sizeof b);
    if (world) {
        ProbeNum(o, "CurrentHart", c, sizeof c);
        ProbeNum(o, "MaxHartValue", d, sizeof d);
        ProbeNum(o, "Item_LifeMaxAdd", e, sizeof e);
    } else {
        CopyStr(c, sizeof c, "n/a"); CopyStr(d, sizeof d, "n/a"); CopyStr(e, sizeof e, "n/a");
    }
    Logging.Log("BOTWCMP t=%llu hp hud=%s/%s flag=%s/%s lifeadd=%s", t, a, b, c, d, e);
    ProbeMapx(o, t);
    {   /* per second while a menu mode is active */
        int32_t md = 0;
        if (o.ui && G::Rd<int32_t>(o.ui + 0x64c24, md) && md != 0) LogMenuLine(o, t);
    }

    /* Extra (yellow) hearts log line, integers only, n/a when a read fails. Every read is memory-map checked (G::Rd). */
    {
        char xl[16], xm[16], xe[16], p8[16], p18[16], pia[16], m2[16], m3[16], m4[16], hd[8], out[48];
        RdI(o.ui ? o.ui + 0x48 : 0, xl, sizeof xl);
        RdI(o.ui ? o.ui + 0x4c : 0, xm, sizeof xm);
        RdI(o.player ? o.player + 0x1ffc : 0, xe, sizeof xe);
        RdI(o.player ? o.player + 0x848 : 0, p8, sizeof p8);
        RdI(o.player ? o.player + 0x1868 : 0, p18, sizeof p18);
        float pf = 0;
        if (o.playerInfo && G::Rd<float>(o.playerInfo + 0xa0, pf) && Finite(pf) && pf > -2.0e9f && pf < 2.0e9f) snprintf(pia, sizeof pia, "%d", (int)pf);
        else CopyStr(pia, sizeof pia, "n/a");
        const uintptr_t model = G::Base() + 0x1e171c0;   /* the model OBJECT itself: base + offset, no dereference */
        RdI(model + 0x2c, m2, sizeof m2);
        RdI(model + 0x30, m3, sizeof m3);
        RdI(model + 0x34, m4, sizeof m4);
        uint8_t hb = 0;
        if (o.ui && G::Rd<uint8_t>(o.ui + 0x64c31, hb)) snprintf(hd, sizeof hd, "%d", (hb >> 5) & 1);
        else CopyStr(hd, sizeof hd, "n/a");
        int32_t li = 0, to = 0, ex = 0;
        HeartsSplit sp{};
        if (o.ui && o.player && G::Rd<int32_t>(o.ui + 0x48, li) && G::Rd<int32_t>(o.ui + 0x4c, to) && G::Rd<int32_t>(o.player + 0x1ffc, ex) &&
            SplitHearts(li, to, ex, &sp))
            snprintf(out, sizeof out, "%d/%d/%d", sp.hearts, sp.heartsMax, sp.extraHearts);
        else CopyStr(out, sizeof out, "n/a");
        Logging.Log("BOTWCMP t=%llu xh life=%s max=%s e=%s p848=%s p1868=%s base=%s pia0=%s lifeadd=%s m2c=%s m30=%s m34=%s hide=%s out=%s",
                    t, xl, xm, xe, p8, p18, d, pia, e, m2, m3, m4, hd, out);
    }

    RdF(o.player ? o.player + 0x186c : 0, a, sizeof a);
    RdF(o.playerInfo ? o.playerInfo + 0xa4 : 0, b, sizeof b);
    RdF(o.playerInfo ? o.playerInfo + 0xa8 : 0, c, sizeof c);
    RdF(o.ui ? o.ui + 0x50 : 0, d, sizeof d);
    RdF(o.ui ? o.ui + 0x54 : 0, e, sizeof e);
    if (world) {
        ProbeF(o, "StaminaMax", f, sizeof f);
        ProbeF(o, "StaminaCurrentMax", g, sizeof g);
        ProbeF(o, "Item_EnergyMaxAdd", h, sizeof h);
    } else {
        CopyStr(f, sizeof f, "n/a"); CopyStr(g, sizeof g, "n/a"); CopyStr(h, sizeof h, "n/a");
    }
    Logging.Log("BOTWCMP t=%llu st player=%s pi_a4=%s pi_a8=%s hud=%s,%s flag max=%s cur=%s add=%s", t, a, b, c, d, e, f, g, h);

    auto tri = [](Tri x) { return x == Tri::True ? "1" : (x == Tri::False ? "0" : "?"); };
    PlayerGates gs;
    int32_t rupees = 0;
    const bool rOk = world && G::FlagS32(o, "CurrentRupee", &rupees);
    if (!world) Logging.Log("BOTWCMP t=%llu ps n/a (no world)", t);
    else G::ReadGates(o, gs);
    if (world) Logging.Log("BOTWCMP t=%llu ps none=%s wlock=%s busyDrop=%s busyHold=%s ms=%s s11=%s holdx=%s held=%d/5 rupees=%s%d "
                "eatP=%s useP=%s chgP=%s trashP=%s carryP=%s", t,
                Bit(gs.none), tri(gs.wlock), tri(gs.busyDrop), tri(gs.busyHold), tri(gs.ms), tri(gs.s11), tri(gs.holdx),
                gs.heldUsed, rOk ? "" : "n/a:", rOk ? rupees : 0, tri(gs.eatProhibition), tri(gs.useProhibition),
                tri(gs.changeEquipProhibition), tri(gs.trashProhibition), tri(gs.carryProhibition));

    const uintptr_t S = G::Screen(o, G::kScreenPause);
    if (S) {
        char sel[64] = "0";
        const uintptr_t si = G::Ptr(S + 0x3648);
        if (si) {
            ItemFields f2{};
            bool inInv = false;
            if (!G::ReadItem(si, f2, &inInv)) snprintf(sel, sizeof sel, "?");
            else CopyStr(sel, sizeof sel, f2.name);
        }
        char pn[3][40];
        static const uintptr_t kPanels[3] = {0x3a18, 0x3a20, 0x3a28};
        for (int k = 0; k < 3; k++) {
            const uintptr_t p = G::Ptr(S + kPanels[k]);
            char x[16], y[16];
            RdI(p ? p + 0x130 : 0, x, sizeof x);
            RdI(p ? p + 0x134 : 0, y, sizeof y);
            snprintf(pn[k], sizeof pn[k], "%s/%s", x, y);
        }
        RdI(S + 0x365c, a, sizeof a);
        RdI(S + 0x363c, b, sizeof b);
        RdI(S + 0x3a10, c, sizeof c);
        RdI(S + 0x3650, d, sizeof d);
        RdI(S + 0x3630, e, sizeof e);
        RdI(S + 0x3658, f, sizeof f);
        RdI(S + 0x3a30, g, sizeof g);
        Logging.Log("BOTWCMP t=%llu pm tab=%s tabs=%s cat=%s cur=%s sel=%s popmode=%s holdmode=%s center=%s panels=%s,%s,%s", t,
                    a, b, c, d, sel, e, f, g, pn[0], pn[1], pn[2]);
    }

    int shrines = 0, towers = 0, pinsFlags = 0;
    for (int k = 0; world && k < g_table.count; k++) {
        bool v = false;
        if (G::FlagBool(o, g_table.points[k].unlockFlag, &v) && v) {
            if (g_table.points[k].kind == botw_points::Kind::Shrine) shrines++;
            else towers++;
        }
    }
    for (int k = 0; world && k < kPinSlots; k++) {
        int32_t kind = -1;
        if (G::FlagS32Elem(o, "MapApp_MapIconNo", k, &kind) && kind >= 0) pinsFlags++;
    }
    RdI(o.mapIcon ? o.mapIcon + 0x6b0 : 0, i, sizeof i);
    RdI(o.mapIcon ? o.mapIcon + 0x6d0 : 0, j, sizeof j);
    const bool pair = o.ui && (G::Ptr(o.ui + 0x650a8) != 0 || G::Ptr(o.ui + 0x650b0) != 0);
    Logging.Log("BOTWCMP t=%llu map open_shrines=%d towers=%d pins_flags=%d pins_live=%s pins_cap=%s pair=%s", t, shrines,
                towers, pinsFlags, i, j, Bit(pair));
}

[[maybe_unused]] void ProbeOnChange(const G::Objects& o, const char* blocker) {
    const uint32_t m = G::PauseMode(o), s = G::SubState(o);
    if (m != g_prevMode || s != g_prevSub) {
        Logging.Log("BOTWCMP mode %u->%u sub %u->%u", g_prevMode, m, g_prevSub, s);
        g_prevMode = m;
        g_prevSub = s;
    }
    if (blocker && !StrEq(blocker, "in_menu")) return;
    if (!g_callsOk) return;
    if (EveryN(g_frame, 30)) ScanFound(o);   /* loc / locdump log lines */
    if (EveryN(g_frame, 10)) {
        if (g_lastInvScanFrame != g_frame) { ScanInventory(o); g_lastInvScanFrame = g_frame; }
        if (g_invHash != g_probeInvHash) {
            g_probeInvHash = g_invHash;
            char acts[48], cond[128], sfx[160];
            for (int i = 0; i < g_itemN && i < 450; i++) {
                const ItemFields& f = g_items[i].f;
                ActionList(g_items[i].actions, acts, sizeof acts);
                sfx[0] = 0;
                if (f.type == 7 || f.type == 8) {   /* every condition of the eat rule, one by one */
                    EatConditions(f, g_items[i].tags, g_gates, cond, sizeof cond);
                    snprintf(sfx, sizeof sfx, " eat[%s]", cond);
                }
                Logging.Log("BOTWCMP inv %d type=%d name=%s value=%d eq=%s f80=%d f84=%d f88=0x%x f8c=%lld f90=%lld actions=%s%s", i,
                            f.type, f.name, f.value, Bit(f.equipped), f.f80, f.f84, f.f88, X1000(f.f8c), X1000(f.f90), acts, sfx);
            }
        }
        for (int k = 0; k < 5; k++) {
            if (g_probeHeldInit && g_held[k] == g_probeHeld[k] && g_heldB8[k] == g_probeB8[k] && g_heldB9[k] == g_probeB9[k])
                continue;
            const ScanItem* si = g_held[k] ? FindByPtr(g_held[k]) : nullptr;
            Logging.Log("BOTWCMP held slot%d item=%s b8=%u b9=%u", k, g_held[k] ? (si ? si->f.name : "?") : "0", g_heldB8[k],
                        g_heldB9[k]);
            g_probeHeld[k] = g_held[k];
            g_probeB8[k] = g_heldB8[k];
            g_probeB9[k] = g_heldB9[k];
        }
        g_probeHeldInit = true;
    }
}

/* Item action samples: equipped items, pouch count, held slots, hold mode and the player fields of the
   trigger, once right after the action and once 1 s later. */
struct PostSample { bool armed = false; int stage = 0; uint64_t due1 = 0; uint32_t action = 0; char id[96] = {}; } g_post;
[[maybe_unused]] void ArmPost(uint64_t now) {
    g_post.armed = true;
    g_post.stage = 0;
    g_post.due1 = now + Ms(1000);
    g_post.action = g_run.action;
    CopyStr(g_post.id, sizeof g_post.id, g_run.cmd.id);
}
void LogPost(const G::Objects& o, const char* tag) {
    ScanInventory(o);
    g_lastInvScanFrame = g_frame;
    char eq[200] = "", hd[160] = "";
    size_t el = 0, hl = 0;
    for (int i = 0; i < g_itemN; i++) {
        const ItemFields& f = g_items[i].f;
        if (!f.equipped || f.type > 6 || el + 40 >= sizeof eq) continue;
        el += (size_t)snprintf(eq + el, sizeof eq - el, "%s%s", el ? "," : "", f.name);
    }
    for (int k = 0; k < 5 && hl + 40 < sizeof hd; k++) {
        const ScanItem* si = g_held[k] ? FindByPtr(g_held[k]) : nullptr;
        hl += (size_t)snprintf(hd + hl, sizeof hd - hl, "%s%s", k ? "," : "", g_held[k] ? (si ? si->f.name : "?") : "-");
    }
    uint32_t c34 = 0;
    int32_t c38 = 0;
    const bool pc = o.player && G::Rd<uint32_t>(o.player + 0xc34, c34) && G::Rd<int32_t>(o.player + 0xc38, c38);
    float px = 0, py = 0, pz = 0;
    const bool pp = G::PlayerPos(o, &px, &py, &pz);
    Logging.Log("BOTWCMP post %s id=%s action=%u equipped=[%s] pouch=%d held=[%s] held_used=%d pmdm_held=%d h500=0x%x "
                "player_c34=%s%u player_c38=%s%d pos=%lld,%lld,%lld",
                tag, g_post.id, g_post.action, eq, g_itemN, hd, g_gates.heldUsed, G::HeldCount(o), G::HoldFlags(o),
                pc ? "" : "n/a:", c34, pc ? "" : "n/a:", c38, (long long)RoundF(px * 10), (long long)RoundF(py * 10),
                (long long)RoundF(pz * 10));
    (void)pp;
}
/* Agreement reads: pouch (flagged items per type, `0xd9942c`), the PMDM cache, and the equipment manager X
   per slot. One `eq` line; read-only. */
bool BuildEq(const G::Objects& o, char* out, size_t cap) {
    if (!o.pmdm) return false;
    size_t n = 0;
    auto add = [&](const char* fmt, auto... a) {
        if (n + 1 < cap) { const int w = snprintf(out + n, cap - n, fmt, a...); if (w > 0) n += (size_t)w < cap - n ? (size_t)w : cap - n - 1; }
    };
    auto nm = [&](uintptr_t item, char* b, size_t c) {
        ItemFields f{};
        bool inInv = false;
        if (item && G::ReadItem(item, f, &inInv)) CopyStr(b, c, f.name); else CopyStr(b, c, item ? "?" : "0");
    };
    /* pouch: flagged items per type (count and up to 3 names) */
    int cnt[7] = {};
    char names[7][3][28] = {};
    const uintptr_t header = o.pmdm + 0x68;
    uintptr_t node = G::Ptr(o.pmdm + 0x70);
    for (int steps = 0; node && node != header && steps < 450; steps++) {
        ItemFields f{};
        bool inInv = false;
        if (G::ReadItem(node - 8, f, &inInv) && inInv && f.equipped && f.type >= 0 && f.type <= 6) {
            if (cnt[f.type] < 3) CopyStr(names[f.type][cnt[f.type]], 28, f.name);
            cnt[f.type]++;
        }
        node = G::Ptr(node + 8);
    }
    add("pouch");
    for (int t = 0; t <= 6; t++) {
        add(" t%d=%d[", t, cnt[t]);
        for (int k = 0; k < cnt[t] && k < 3; k++) add("%s%s", k ? "," : "", names[t][k]);
        add("]");
    }
    char b[32], b2[32];
    add(" lookup");
    for (int t = 0; t <= 6; t++) { nm(G::ItemOfType(o, t), b, sizeof b); add(" t%d=%s", t, b); }
    add(" cache");
    for (int t = 0; t <= 3; t++) {
        const uintptr_t p = G::Ptr(o.pmdm + 0x447e0 + 8ull * t);
        nm(p, b, sizeof b);
        add(" t%d=0x%llx:%s", t, (unsigned long long)p, b);
    }
    const uintptr_t x = G::EquipMgr();
    add(" x=0x%llx", (unsigned long long)x);
    if (x) {
        uint8_t mask = 0;
        const bool mOk = G::Rd<uint8_t>(x + 0x88, mask);
        add(" mask=%s0x%x", mOk ? "" : "n/a:", mask);
        for (int s2 = 0; s2 < 6; s2++) {
            uint64_t handle = 0, handle2 = 0;
            uint32_t st = 0;
            const uintptr_t namep = G::Ptr(x + 0x98 + 0x68ull * s2);
            G::Rd<uint64_t>(x + 0x28 + 16ull * s2, handle);
            G::Rd<uint64_t>(x + 0x28 + 16ull * s2 + 8, handle2);
            const bool sOk = G::Rd<uint32_t>(x + 0x98 + 0x68ull * s2 + 0x50, st);
            if (!G::ReadCStr(namep, b2, sizeof b2)) CopyStr(b2, sizeof b2, namep ? "?" : "0");
            add(" s%d[bit=%d h=0x%llx/%llx st=%s%u name=%s]", s2, (mask >> s2) & 1, (unsigned long long)handle,
                (unsigned long long)handle2, sOk ? "" : "n/a:", st, b2);
        }
    }
    return true;
}
/* Trigger reads: X slot state and handle, player + 0xd11 / 0xc34 / 0xc38 / 0xc98, the held entries and the player's
   record names (+0xef8 sword, +0xf50 shield, +0xfa8 bow). */
[[maybe_unused]] void LogTrig(const G::Objects& o, const char* tag) {
    const uintptr_t x = G::EquipMgr();
    char sl[360] = "", hd[160] = "", rn[3][40];
    size_t n = 0, hl = 0;
    for (int k = 0; x && k < 6 && n + 60 < sizeof sl; k++) {
        uint32_t st = 0;
        uint64_t h = 0;
        const bool ok = G::Rd<uint32_t>(x + 0x98 + 0x68ull * k + 0x50, st);
        G::Rd<uint64_t>(x + 0x28 + 16ull * k, h);
        n += (size_t)snprintf(sl + n, sizeof sl - n, "%ss%d[st=%s%u h=0x%llx]", k ? " " : "", k, ok ? "" : "n/a:", st, (unsigned long long)h);
    }
    for (int k = 0; k < 5 && hl + 40 < sizeof hd; k++) {
        ItemFields f{};
        bool inInv = false;
        const bool have = g_held[k] && G::ReadItem(g_held[k], f, &inInv);
        hl += (size_t)snprintf(hd + hl, sizeof hd - hl, "%s%s", k ? "," : "", g_held[k] ? (have ? f.name : "?") : "-");
    }
    static const uintptr_t kRec[3] = {0xf00, 0xf58, 0xfb0};   /* the char* of the string objects at +0xef8 / +0xf50 / +0xfa8 */
    for (int k = 0; k < 3; k++)
        if (!o.player || !G::ReadCStr(G::Ptr(o.player + kRec[k]), rn[k], sizeof rn[k])) CopyStr(rn[k], sizeof rn[k], "n/a");
    uint8_t d11 = 0, c51 = 0;
    uint32_t c34 = 0, c98 = 0, c44 = 0, c50 = 0;
    int32_t c38 = 0;
    const bool pc = o.player && G::Rd<uint8_t>(o.player + 0xd11, d11) && G::Rd<uint8_t>(o.player + 0xc51, c51) &&
                    G::Rd<uint32_t>(o.player + 0xc34, c34) && G::Rd<int32_t>(o.player + 0xc38, c38) &&
                    G::Rd<uint32_t>(o.player + 0xc98, c98) && G::Rd<uint32_t>(o.player + 0xc44, c44) &&
                    G::Rd<uint32_t>(o.player + 0xc50, c50);
    uint64_t hm = 0;
    const uintptr_t hmgr = G::HeldMgr();
    const bool hmOk = hmgr && G::Rd<uint64_t>(hmgr + 0xa78, hm);
    Logging.Log("BOTWCMP trig %s id=%s x=0x%llx %s player_d11=%s%u c51=0x%x c44=0x%x c50=0x%x c34=%u c38=%d c98=0x%x heldmgr_a78=%s0x%llx "
                "held=[%s] rec sword=%s shield=%s bow=%s", tag, g_run.cmd.id, (unsigned long long)x, sl, pc ? "" : "n/a:", d11, c51, c44,
                c50, c34, c38, c98, hmOk ? "" : "n/a:", (unsigned long long)hm, hd, rn[0], rn[1], rn[2]);
}
struct TrigLog { bool armed = false; int stage = 0; uint64_t due = 0; } g_tl[3];
[[maybe_unused]] void ArmTrigLog(int which, uint64_t now) { g_tl[which].armed = true; g_tl[which].stage = 0; g_tl[which].due = now + Ms(1000); }
void ProbeTrig(const G::Objects& o, uint64_t now) {
    if (!g_callsOk) return;
    static const char* const k1f[3] = {"msg-1f", "cons-1f", "hold-1f"};
    static const char* const k1s[3] = {"msg-1s", "cons-1s", "hold-1s"};
    for (int w = 0; w < 3; w++) {
        TrigLog& t = g_tl[w];
        if (!t.armed) continue;
        if (t.stage == 0) { LogTrig(o, k1f[w]); t.stage = 1; }
        else if (now >= t.due) { LogTrig(o, k1s[w]); t.armed = false; }
    }
}
uint64_t g_eqHash = 0, g_eqLast = 0;
void LogEq(const G::Objects& o, const char* tag) {
    char buf[1400];
    if (!BuildEq(o, buf, sizeof buf)) return;
    g_eqHash = FnvStr(buf);
    Logging.Log("BOTWCMP eq %s id=%s %s", tag, g_post.id, buf);
}
/* any change in normal play (also a real pause-menu equip), sampled once per second */
[[maybe_unused]] void ProbeEqChange(const G::Objects& o, uint64_t now) {
    if (!g_callsOk || now - g_eqLast < g_freq) return;
    g_eqLast = now;
    char buf[1400];
    if (!BuildEq(o, buf, sizeof buf)) return;
    const uint64_t h = FnvStr(buf);
    if (h == g_eqHash) return;
    g_eqHash = h;
    Logging.Log("BOTWCMP eq change id=- %s", buf);
}
void ProbePost(const G::Objects& o, uint64_t now) {
    if (!g_post.armed || !g_callsOk) return;
    if (g_post.stage == 0) { LogPost(o, "after"); LogEq(o, "after"); g_post.stage = 1; return; }
    if (g_post.stage == 1) { LogEq(o, "1f"); g_post.stage = 2; return; }
    if (now >= g_post.due1) { LogPost(o, "1s"); LogEq(o, "1s"); g_post.armed = false; }
}

/* P1: request warp (trampoline, original called unchanged) */
HOOK_DEFINE_TRAMPOLINE(WarpProbe) {
    static void Callback(const char* map, const char* pos, uint32_t w2);
};
void WarpProbe::Callback(const char* map, const char* pos, uint32_t w2) {
    char m[64], p[64];
    if (!G::ReadCStr(reinterpret_cast<uintptr_t>(map), m, sizeof m)) CopyStr(m, sizeof m, "?");
    if (!G::ReadCStr(reinterpret_cast<uintptr_t>(pos), p, sizeof p)) CopyStr(p, sizeof p, "?");
    G::Objects o;
    G::ReadObjects(o);
    const Tri curse = g_callsOk ? G::FlagTri(o, "IsBattle_CurseR") : Tri::Unknown;
    Logging.Log("BOTWCMP warp map=%s pos=%s curseR=%s", m, p, curse == Tri::True ? "1" : (curse == Tri::False ? "0" : "?"));
    Orig(map, pos, w2);
}

/* Hooks that READ registers use the plain InlineCtx. In this exlaunch the float variant (InlineFloatCtx) hands the callback
   a pointer to the saved Q registers (they sit at the stack pointer, below the 31 saved X registers), so ctx->X[n] reads
   float bits (x0 = 0x3f800000 and x1 = 0 were seen). Only the frame hook (no register reads) keeps the
   float variant. Layout checked at build time: 31 X registers (0xf8 bytes inside a 0x100 stack frame). */
using RegCtx = exl::hook::InlineCtx;
static_assert(sizeof(RegCtx) == 31 * 8, "InlineCtx must be exactly the 31 saved X registers (x0..x30, LR at +0xf0)");
static_assert(std::is_same<RegCtx, exl::hook::InlineCtx>::value, "register-reading hooks must take InlineCtx");

/* P2: pause-menu command dispatcher entry (inline; peeks the popup command id, never resets it) */
uint32_t g_dispatchLastId = 13;
uintptr_t g_p2LastItem = 0, g_p2LastItem46 = 0;
HOOK_DEFINE_INLINE(DispatchProbe) {
    static void Callback(RegCtx* ctx);
};
void DispatchProbe::Callback(RegCtx* ctx) {
    const uintptr_t x0 = (uintptr_t)ctx->X[0], x1 = (uintptr_t)ctx->X[1], x2 = (uintptr_t)ctx->X[2];
    uint32_t id = 13;
    if (!G::Rd<uint32_t>(G::Base() + off::PopupCommandId, id)) return;
    if (id == 13) { g_dispatchLastId = 13; return; }
    G::Objects o;
    G::ReadObjects(o);
    const uintptr_t s46 = G::Screen(o, G::kScreenPause);   /* the screen the per-second line uses */
    const uintptr_t item0 = x0 ? G::Ptr(x0 + 0x3648) : 0;
    const uintptr_t item46 = s46 ? G::Ptr(s46 + 0x3648) : 0;
    if (id == g_dispatchLastId && item0 == g_p2LastItem && item46 == g_p2LastItem46) return;
    g_dispatchLastId = id;
    g_p2LastItem = item0;
    g_p2LastItem46 = item46;
    /* x0 is the selected item; when x0 shows no selected item, the line falls back to screen 46 (via=s46) */
    const uintptr_t S = item0 ? x0 : s46;
    const uintptr_t item = item0 ? item0 : item46;
    char pm[16], hm[16], acts[48] = "-", cond[128] = "-", r0[16], r1[16], r2[16], r46[16];
    RdI(S ? S + 0x3630 : 0, pm, sizeof pm);
    RdI(S ? S + 0x3658 : 0, hm, sizeof hm);
    RdI(x0 ? x0 + 0x3630 : 0, r0, sizeof r0);
    RdI(x1 ? x1 + 0x3630 : 0, r1, sizeof r1);
    RdI(x2 ? x2 + 0x3630 : 0, r2, sizeof r2);
    RdI(s46 ? s46 + 0x3630 : 0, r46, sizeof r46);
    ItemFields f{};
    bool inInv = false;
    const bool ok = item && G::ReadItem(item, f, &inInv);
    if (ok) {
        if (g_callsOk) {
            PlayerGates gs;
            G::ReadGates(o, gs);
            ItemTags tg;
            G::ReadTags(o, f, tg);
            ActionList(ActionsFor(f, tg, gs), acts, sizeof acts);
            EatConditions(f, tg, gs, cond, sizeof cond);
        } else {
            CopyStr(acts, sizeof acts, "skip");
        }
    }
    Logging.Log("BOTWCMP cmd id=%u popmode=%s item=%s type=%d predicted=%s holdmode=%s x0=0x%llx x1=0x%llx x2=0x%llx screen46=0x%llx "
                "x0=screen46:%s via=%s popmode@x0=%s @x1=%s @x2=%s @screen46=%s eat[%s]",
                id, pm, ok ? f.name : "0", ok ? f.type : -1, acts, hm, (unsigned long long)x0, (unsigned long long)x1,
                (unsigned long long)x2, (unsigned long long)s46, Bit(x0 != 0 && x0 == s46), item0 ? "x0" : (item46 ? "s46" : "-"),
                r0, r1, r2, r46, cond);
}

/* ================================================================== hooks */
/* H2: UI-calc entry (UiMgr_PadCalc). The whole eat op sequence runs here, the phase the game's own handler runs in; one group per frame. */
HOOK_DEFINE_INLINE(UiCalcHook) {
    static void Callback(exl::hook::InlineCtx* ctx);
};
void UiCalcHook::Callback(exl::hook::InlineCtx*) {
    if (g_active && g_run.step == Step::Menu && g_h2Frame != g_frame) {   /* visible path */
        g_h2Frame = g_frame;
        G::NewFrame();
        G::Objects om;
        G::ReadObjects(om);
        g_inH2 = true;
        MenuStep(om);
        g_inH2 = false;
        return;
    }
    if (!g_active || g_run.step != Step::Act || (g_run.action != kActEat && !g_run.menu) || g_h2Frame == g_frame) return;
    g_h2Frame = g_frame;
    G::NewFrame();
    G::Objects o;
    G::ReadObjects(o);
    g_inH2 = true;
    StepAct(o, g_blockerNow, Cnt());
    g_inH2 = false;
}

HOOK_DEFINE_INLINE(FrameEnd) {
    static void Callback(exl::hook::InlineFloatCtx* ctx);
};

void FrameEnd::Callback(exl::hook::InlineFloatCtx*) {
    if (!g_active) return;
    G::NewFrame();
    g_frame++;
    const uint64_t now = Cnt();
    G::Objects o;
    G::ReadObjects(o);
    GameplayInputs gp = G::Gameplay(o);   /* cheap reads only */

    /* Load tracking (the run state is no load signal): event flag, position jump, player actor change. */
    float px = 0, py = 0, pz = 0;
    const bool havePos = G::PlayerPos(o, &px, &py, &pz);
    const bool jumped = havePos && g_prevPosValid && PositionJumped(g_prevPos[0], g_prevPos[1], g_prevPos[2], px, py, pz);
    const bool changed = o.player != 0 && g_prevPlayer != 0 && o.player != g_prevPlayer;
    if (jumped || changed)
        PLOG("BOTWCMP jump from=%lld,%lld,%lld to=%lld,%lld,%lld actor_changed=%s", (long long)RoundF(g_prevPos[0] * 10),
             (long long)RoundF(g_prevPos[1] * 10), (long long)RoundF(g_prevPos[2] * 10), (long long)RoundF(px * 10),
             (long long)RoundF(py * 10), (long long)RoundF(pz * 10), changed ? "1" : "0");
    g_prevPosValid = havePos;
    if (havePos) { g_prevPos[0] = px; g_prevPos[1] = py; g_prevPos[2] = pz; }
    g_prevPlayer = o.player;
    LoadTracker::In li;
    li.playerPresent = gp.playerInfo && gp.playerActor;
    li.playerChanged = changed;
    li.eventRunning = !gp.evtMgr || gp.eventRunning || gp.eventLockBit;
    li.menuOpen = gp.pauseMode != 0 || gp.subState != 0;
    li.jumped = jumped;
    g_load.Update(li, now, g_freq / 1000);   /* every frame: a load ends only when the tracker sees it */
    gp.loading = g_load.Active();
    /* The in-gameplay test (check 5, a read-only game call) is made only when the cheap checks hold, and while a
       load is tracked only after it has been quiet; passing it ends the load. */
    GameplayInputs cheap = gp;
    cheap.loading = false;
    if (GateMayRun(cheap) && (!gp.loading || g_load.ReadyToProbe())) {
        gp.menuGate = G::MenuGate(o);
        if (gp.loading && gp.menuGate) { g_load.Finish(); gp.loading = false; }
    }
    g_callsOk = GameCallsAllowed(gp);
    const char* blocker = GameplayBlocker(gp);

    /* loading event */
    if (g_load.Active() && !g_loading) {
        g_loading = true;
        PLOG("BOTWCMP load active=1 evt=%s", Bit(li.eventRunning));
        WriteLoadingEvent(g_rw, true);
        PushSmall();
    } else if (!g_load.Active() && g_loading) {
        g_loading = false;
        g_afterLoad = true;
        PLOG("BOTWCMP load active=0");
        WriteLoadingEvent(g_rw, false);
        PushSmall();
    }
    if (g_afterLoad && !blocker) { g_afterLoad = false; g_fullPending = true; }

    /* one PopCommand per frame */
    size_t size = 0;
    uint32_t clients = 0;
    const auto rc = g_client->PopCommand(g_cmdBuf, sizeof g_cmdBuf, &size, &clients);
    if (rc != 0) {
        if (!g_popErrLogged) { Logging.Log("BOTWCMP PopCommand failed 0x%x", rc); g_popErrLogged = true; }
        size = 0;
    } else if (size > sizeof g_cmdBuf) {   /* never parse past the buffer, whatever the service reports */
        if (!g_popErrLogged) { Logging.Log("BOTWCMP PopCommand size %u over the buffer, dropped", (unsigned)size); g_popErrLogged = true; }
        size = 0;
        g_clients = clients;
    } else {
        g_clients = clients;
    }

    /* advance a running action first, so a new command in this frame sees an up-to-date state */
    g_blockerNow = blocker;
    if (g_eatFieldsDue != 0 && now >= g_eatFieldsDue) { g_eatFieldsDue = 0; EatPlayerFields("after_1s", g_eatFieldsPlayer); }
    if (g_run.step >= Step::TravelPair) StepTravel(o, blocker, now);
    else if (g_run.step != Step::Idle) StepItem(o, blocker, now);
    MoTick(o);   /*  */
    if (size > 0) HandleMessage(o, blocker, now, size);

    ProbePost(o, now);   /* samples right after / 1 s after an item action (only while one is armed) */
    ProbeTrig(o, now);

    /* Nothing is pushed while not in gameplay, or nobody listens. Exception: the inventory open and settled (blocker in_menu, the
       menu gate holds, game calls allowed) pushes status, player and inventory as usual so the app follows a menu-open action at once. The blocker
       itself is passed on unchanged (status.busy = true, canWarp = false, no travel pre-check calls). Every other blocker keeps the old rule. */
    bool pushOk = blocker == nullptr;
    if (!pushOk && StrEq(blocker, "in_menu") && g_callsOk && o.ui && o.pmdm && MenuBlocker(o) == nullptr) pushOk = true;
    if (g_clients == 0 || !pushOk) return;
    BuildAndPush(o, blocker, now);
}

}  // namespace

extern "C" void exl_main(void* x0, void* x1) {
    (void)x0; (void)x1;
    const auto& m = exl::util::GetMainModuleInfo();
    G::SetBase(m.m_Total.m_Start);
    if (!G::BuildIdMatches() || !G::BlTargets(off::FrameFunctionCallSite, off::FrameFunction)) {
        Logging.Log("BOTWCMP refused: build mismatch");
        return;
    }
    {   /* the entry words of the menu-open calls; a mismatch only disables the menu-open actions */
        uintptr_t bad = 0;
        g_menuEntryOk = G::MenuEntryWordsOk(&bad);
        if (!g_menuEntryOk) Logging.Log("BOTWCMP menu-open actions off: entry words of 0x%llx do not match", (unsigned long long)bad);
        g_pinEntryOk = G::MapPinEntryWordsOk(&bad);
        if (!g_pinEntryOk) Logging.Log("BOTWCMP pin actions off: entry words of 0x%llx do not match", (unsigned long long)bad);
        g_visibleEntryOk = G::MenuVisibleEntryWordsOk(&bad);
        if (!g_visibleEntryOk) Logging.Log("BOTWCMP visible menu path off (silent path only): entry words of 0x%llx do not match", (unsigned long long)bad);
    }
    g_client = new (g_clientStorage) edinx_companion::Client();
    if (!g_client->Open()) {
        Logging.Log("BOTWCMP no edx:cmp service, staying off");
        return;
    }
    uint32_t version = 0;
    const auto rv = g_client->GetVersion(&version);
    if (rv != 0 || version < 1) {
        Logging.Log("BOTWCMP edx:cmp version check failed (rc=0x%x version=%u), staying off", rv, version);
        g_client->Close();
        return;
    }
    const auto rh = g_client->Hello(kProgramId, kHello, sizeof kHello - 1);
    if (rh != 0) {
        Logging.Log("BOTWCMP edx:cmp Hello failed 0x%x, staying off", rh);
        g_client->Close();
        return;
    }
    g_freq = Frq();
    g_t0 = Cnt();
    g_itemTrack.Clear();
    g_pointTrack.Clear();
    exl::hook::Initialize();   /* only now: nothing at all is set up on a wrong build or without the service */
    Logging.Log("BOTWCMP active: build ok, service v%u", version);

    FrameEnd::InstallAtOffset(off::FrameEndHookSite);
    Logging.Log("BOTWCMP hook1 installed");
    UiCalcHook::InstallAtOffset(off::UiCalcEntry);
    g_h2Ok = true;
    Logging.Log("BOTWCMP H2 installed (UiMgr_PadCalc +0x%llx): eat groups run there", (unsigned long long)off::UiCalcEntry);
    WarpProbe::InstallAtOffset(off::RequestWarp);
    Logging.Log("BOTWCMP hook2 installed");
    DispatchProbe::InstallAtOffset(off::PauseMenuCommandDispatcher);
    Logging.Log("BOTWCMP hook3 installed");
    g_active = true;
}

extern "C" NORETURN void exl_exception_entry() {
    EXL_ABORT("Default exception handler called!");
}
