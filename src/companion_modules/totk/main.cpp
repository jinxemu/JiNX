// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* TotK 1.4.3 companion module.
   Pushes live game state to the JiNX companion service "edx:cmp" (schema totk/1) and carries out a few player actions
   through the game's own functions: travel, equip, unequip, drop, hold, eat (also with the pause menu open), pins and
   stamps. Inert on any other build, on a real Switch and without the service.
   It logs the TOTKCMP action, result and step lines and installs 8 read-only entry hooks around the hold start. It also
   installs H2, a hook on the actor job's calc: the hold's box calls run there. */
#include "lib.hpp"
#include "lib/hook/inline.hpp"

#include "companion-client/companion_client.hpp"
#include "companion_glue.hpp"
#include "game.hpp"
#include "game_memory.hpp"
#include "hook_helpers.hpp"
#include "logic.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <utility>

using namespace totkcmp;
namespace G = totkcmp::game;
namespace mem = cmpcommon::mem;
namespace off = totkcmp::game::off;
using cmpcommon::Command;
using cmpcommon::CopyStr;
using cmpcommon::EveryN;
using cmpcommon::FnvStr;
using cmpcommon::FnvU64;
using cmpcommon::ItemTracker;
using cmpcommon::PlayerRate;
using cmpcommon::PlayerSample;
using cmpcommon::PointTracker;
using cmpcommon::RoundF;
using cmpcommon::StrEq;
using cmpcommon::hook::Cnt;
using cmpcommon::hook::Frq;
using cmpcommon::hook::RegCtx;

#define PLOG(...) Logging.Log(__VA_ARGS__)

namespace {

/* ================================================================== constants */
constexpr const char* kTag = "TOTKCMP";
constexpr int kMaxItems = 700;                 /* items kept per scan (all tabs; 450 per tab is the guard) */
constexpr int kMaxPlaces = 1100;               /* places kept per scan (travel points, temples, caves, places for the log only) */
constexpr size_t kStateBufSize = 256 * 1024;
constexpr size_t kSmallBufSize = 4096;
constexpr uint64_t kProgramId = 0x0100F2C0115B6000ull;
constexpr char kHello[] =
    R"({"schema":"totk/1","module":{"name":"totk-companion","version":"0.1.0","gameVersion":"1.4.3"}})";
constexpr uint64_t kItemTimeoutMs = 5000, kTravelStartTimeoutMs = 15000, kTravelDoneTimeoutMs = 60000;

/* The actions built in: all of them. */
constexpr bool kActionsBuilt = true;
constexpr uint32_t kEnabledActions =
    !kActionsBuilt ? 0u
                   : (kActEat | kActEquip | kActUnequip | kActDrop | kActHold);
[[maybe_unused]] constexpr bool kTravelEnabled = kActionsBuilt;
[[maybe_unused]] constexpr bool kMenuEnabled = kActionsBuilt;
[[maybe_unused]] constexpr bool kPinsEnabled = kActionsBuilt;
/* State is pushed by the gameplay rule (not whenever the game allows reads). */
constexpr bool kPushOnCallsOk = !kActionsBuilt;

/* ================================================================== time */
uint64_t g_freq = 19200000, g_t0 = 0;
uint64_t Ms(uint64_t ms) { return g_freq / 1000 * ms; }
[[maybe_unused]] uint64_t ElapsedMs(uint64_t from, uint64_t to) { return (to - from) / (g_freq / 1000); }

/* ================================================================== state */
char g_stateBuf[kStateBufSize];
char g_cmdBuf[edinx_companion::CommandBufferSize];
char g_smallBuf[kSmallBufSize];
cmpcommon::JsonWriter g_sw(g_stateBuf, sizeof g_stateBuf);
cmpcommon::JsonWriter g_rw(g_smallBuf, sizeof g_smallBuf);

bool g_active = false;      /* service open, hooks installed */
bool g_inHook = false;      /* the frame body must not re-enter the module */
uint64_t g_frame = 0;
uint32_t g_clients = 0;
uint64_t g_seq = 0;
bool g_fullPending = true;
bool g_afterLoad = false;
bool g_loadingSent = false;
bool g_overflowLogged = false;

/* ---- the load tracker: updated every frame, before anything else, also while an action runs ---- */
cmpcommon::FrameLoadTracker g_load(kLoadStableFrames);
float g_prevPos[3] = {};
bool g_prevPosValid = false;
uintptr_t g_prevActor = 0;

/* ---- one frame ---- */
struct Frame {
    G::Objects o;
    G::Handle ps;
    bool havePs = false, havePos = false, haveDir = false;
    float pos[3] = {}, dir[3] = {};
    bool jumped = false, actorChanged = false;
    GateTerms terms;
    bool evalOk = false;                 /* the manager / screen reads were made this frame */
    uint32_t evFlags = 0;
    uint64_t evList = 0;
    bool evActive = false, evActiveOk = false;
    uintptr_t lpm = 0;
    uint32_t lpw78 = 0;
    bool hasLpw78 = false;
    uintptr_t safetyMgr = 0;
    uint16_t safety = 0;
    bool hasSafety = false;
    Tri flag4fe = Tri::Unknown;
    uint8_t menuByte = 0;
    bool hasMenuByte = false;
    uintptr_t screens[kScreenCount] = {};
    bool screenOpen[kScreenCount] = {};
    const char* menuBy = "-";
    const char* blocker = "unknown";     /* null in gameplay */
    bool inGameplay = false;
    bool callsOk = false;                /* game reads other than the gate's own are allowed */
    /* The pouch menu */
    bool pouchOpen = false;              /* Pouch_00 open or busy */
    G::MenuRaw menu;
    const char* menuBlocker = "in_menu"; /* null: actions may run with the menu open */
    const char* menuOther = "-";         /* the first other screen that blocks it */
};
Frame g_f;

/* ---- scanned inventory ---- */
struct ScanItem {
    ItemFields f;
    char key[224];
    uint64_t keyHash;
    uint32_t rules;        /* ActionsFor with the item rules only (as if in gameplay): the log compares it with the popup */
    uint32_t predicted;    /* rules while in gameplay, else 0 */
    int32_t held;          /* carried units of this entry (the first carry list: the payload's `held`) */
    int32_t carried;       /* units in both carry lists (as the game's HasFreeUnits counts) */
    ItemUi ui;             /* the game's popup and eat question */
    bool energy;           /* use = UseEnergyRecoverMaterial (eat off) */
};
ScanItem g_items[kMaxItems + 1];   /* one scratch slot past the end: ReadEntry writes before the capacity check */
int g_itemN = 0;
int g_skippedNoCount = 0;
bool g_itemOverflow = false;
G::TabInfo g_tab[kTabCount];
ActionContext g_ctx;                 /* the context of the last scan (inGameplay = true for the item rules) */
G::CarryState g_carry;
int32_t g_ring[16];
int g_ringN = 0;
int32_t g_ring2[16];
int g_ring2N = 0;
Tri g_tabValid[kPouchTabsWithPower];   /* tab-level IsValid */
uint64_t g_invHash = 0;
uint64_t g_lastInvScanFrame = ~0ull, g_lastMapScanFrame = ~0ull;

/* ActorInfo records are static game data: cached by name once found. */
constexpr int kAiSlots = 1024;
struct AiSlot { uint64_t key; ActorFacts facts; };
AiSlot g_ai[kAiSlots];

/* ---- scanned map ---- */
struct PlaceState {
    char id[64];
    uint32_t type;
    uint32_t key14, nameHash;
    G::PointRead pr;
    bool cave;                 /* type 13 or a Well_ row */
    Tri visit, gem;            /* caves: IsVisitLocation / IsGetCaveMasterMedal; temples: IsVisitLocation */
    int temple;                /* index into kTemples, -1 */
    bool stepOk; uint32_t step;
    const char* templeState;
    Tri templeMap, travelOk;
    uint32_t recH; int32_t recK; bool recOk;
};
bool IsTravelPlace(const PlaceState& p) {
    return p.type == kPlaceDungeon || p.type == kPlaceArrivalPoint || (p.type == kPlaceLargeDungeon && p.temple >= 0);
}
Tri PlaceUnlocked(const PlaceState& p) { return p.type == kPlaceLargeDungeon ? p.travelOk : p.pr.state.unlocked; }
PlaceState g_places[kMaxPlaces];
int g_placeN = 0;
bool g_towerFound[kTowerCount], g_towerValue[kTowerCount];
Tri g_skyAct[kSkyviewTowers], g_skyOpen[kSkyviewTowers];   /* IsActivateCannon / IsOpenCannon per tower */
G::MapItem g_pins[G::kMaxMapItems], g_stamps[G::kMaxMapItems];
const char* g_pinLayer[G::kMaxMapItems];
const char* g_stampLayer[G::kMaxMapItems];
int g_pinN = 0, g_stampN = 0;
G::Marker g_markers[8];                  /* WarpMarkerData (travel medallions) */
const char* g_markerLayer[8];
int g_markerN = 0;
G::MapLists g_lists;
G::DeadMarker g_dead;
const char* g_deadLayer = nullptr;
G::QuestMarker g_quests[kQuestSlots];
const char* g_questLayer[kQuestSlots];
int g_questN = 0;
float g_buds[G::kBudCapacity][3];
int g_budN = 0, g_budValid = 0;
uint64_t g_mapHash = 0;

/* ---- pushed-state trackers ---- */
ItemTracker g_itemTrack;
PointTracker g_pointTrack;
PlayerRate g_playerRate;
uint64_t g_lastStatusHash = 0, g_lastInvHash = 0, g_lastMapHash = 0;
bool g_haveStatus = false, g_haveInv = false, g_haveMap = false, g_haveMenu = false;
uint64_t g_lastMenuHash = 0;

/* ================================================================== helpers */
[[maybe_unused]] const char* Bit(bool b) { return b ? "1" : "0"; }
[[maybe_unused]] const char* TriCh(Tri t) { return t == Tri::True ? "1" : (t == Tri::False ? "0" : "-"); }
[[maybe_unused]] long long X10(float f) { return (long long)RoundF(f * 10.0f); }
[[maybe_unused]] long long X1000(float f) { return (long long)RoundF(f * 1000.0f); }

/* ================================================================== gates */
/* Evaluates the gate terms. The cheap reads are made every frame; the manager and screen reads (game calls) only with a
   player, no event and no tracked load. A term that cannot be read stays Unknown. */
void EvaluateGates(Frame& f) {
    const G::Objects& o = f.o;
    GateTerms& t = f.terms;
    t = GateTerms{};
    t.playerOk = f.havePs;   /* E and A non-zero and the PlayerStatus struct found */

    f.evList = G::EventListHolder(o);
    f.evFlags = G::EventFlags(o);
    f.evActiveOk = G::EventActive(o, &f.evActive);
    if (o.EM && f.evActiveOk) t.event = cmpcommon::TriOf(true, f.evActive || (f.evFlags & kEventRequestBit) != 0);

    const bool jumpLoading = g_load.Active();
    if (jumpLoading || (o.EM && (f.evFlags & kEventRequestBit))) t.loading = Tri::True;

    f.evalOk = t.playerOk && t.event == Tri::False && !jumpLoading;
    if (!f.evalOk) {
        f.callsOk = CallsAllowed(t);
        f.blocker = BusyReason(t);
        f.inGameplay = InGameplay(t);
        return;
    }
    /* loading: LoadingPauseMgr bit 1 */
    f.lpm = G::SceneManager(o, G::off::IdLoadingPauseMgr, G::off::TypeKeyLoadingPauseMgr);
    f.hasLpw78 = f.lpm && mem::Rd<uint32_t>(f.lpm + 0x78, f.lpw78);
    if (t.loading != Tri::True) t.loading = f.hasLpw78 ? cmpcommon::TriOf(true, (f.lpw78 & kLoadingPauseBit) != 0) : Tri::Unknown;
    /* restrict: GameSafetyMgr u16 at +0x58 */
    f.safetyMgr = G::SceneManager(o, G::off::IdGameSafetyMgr, G::off::TypeKeyGameSafetyMgr);
    f.hasSafety = f.safetyMgr && mem::Rd<uint16_t>(f.safetyMgr + 0x58, f.safety);
    t.restrict = f.hasSafety ? cmpcommon::TriOf(true, (f.safety & kRestrictMask) != 0) : Tri::Unknown;
    /* menu: any menu screen open or busy, P + 0x1fd43, SystemFlag4fe69c14 */
    bool anyOpen = false;
    f.menuBy = "-";
    if (o.UI) {
        for (int i = 0; i < kScreenCount; i++) {
            f.screens[i] = G::FindScreen(o, kScreens[i].hash);
            f.screenOpen[i] = G::ScreenOpen(f.screens[i]);
            if (f.screenOpen[i] && !anyOpen) { anyOpen = true; f.menuBy = kScreens[i].name; }
        }
    }
    /* the gate for actions with the pouch menu open */
    f.pouchOpen = f.screenOpen[0];
    if (f.pouchOpen) {
        G::ReadMenu(o, f.screens[0], &f.menu);
        MenuGateIn mg;
        mg.screenFound = f.screens[0] != 0;
        mg.vtableOk = f.menu.vtOk;
        mg.state16e = f.menu.bytesOk ? f.menu.st16e : 0;
        mg.request16d = f.menu.bytesOk ? f.menu.st16d : 0;
        mg.s6c0 = f.menu.s6c0;
        mg.s308 = f.menu.s308;
        mg.lock1fcc3 = f.menu.lock;
        mg.popupOpen = f.menu.popupOpen;
        mg.carryMode = f.menu.carry;
        mg.takeMode = f.menu.take;
        mg.backMode = f.menu.back;
        for (int i = 2; i < kScreenCount; i++) {   /* Pouch_00 and PauseMenuOverlay_00 are the menu itself */
            if (!f.screenOpen[i] || f.screens[i] == f.screens[0] || f.screens[i] == f.screens[1]) continue;
            if (kScreens[i].hash == 0xad55b708) mg.recipeOpen = true;
            else mg.otherScreenOpen = true;
            if (f.menuOther[0] == '-') f.menuOther = kScreens[i].name;
        }
        mg.playerOk = t.playerOk;
        mg.event = t.event;
        mg.loading = t.loading;
        mg.page = f.menu.page;
        f.menuBlocker = MenuGateBlocker(mg);
    }
    f.hasMenuByte = G::MenuByte(o, &f.menuByte);
    if (f.hasMenuByte && f.menuByte != 0 && !anyOpen) { anyOpen = true; f.menuBy = "P+0x1fd43"; }
    bool flag = false;
    G::Flag4fe(&flag);
    f.flag4fe = flag ? Tri::True : Tri::False;
    if (flag && !anyOpen) { anyOpen = true; f.menuBy = "flag4fe"; }
    t.menu = anyOpen ? Tri::True : ((o.UI && f.hasMenuByte) ? Tri::False : Tri::Unknown);

    f.callsOk = CallsAllowed(t);
    f.blocker = BusyReason(t);
    f.inGameplay = InGameplay(t);
}

[[maybe_unused]] unsigned long long T() { return (unsigned long long)((Cnt() - g_t0) / g_freq); }

/* A number or "-" when it could not be read. */
[[maybe_unused]] const char* Num(bool ok, int64_t v, char* b, size_t cap) {
    if (ok) snprintf(b, cap, "%lld", (long long)v); else snprintf(b, cap, "-");
    return b;
}


/* ================================================================== ActorInfo cache */
ActorFacts LookupActor(const G::Objects& o, const char* name, int tab) {
    ActorFacts none;
    const uint64_t key = FnvStr(name);
    int slot = (int)(key % kAiSlots);
    for (int probe = 0; probe < kAiSlots; probe++) {
        AiSlot& s = g_ai[(slot + probe) % kAiSlots];
        if (s.key == key) return s.facts;
        if (s.key == 0) {
            G::ActorRaw raw;
            if (!G::ReadActorInfo(o, name, &raw)) return none;   /* not found (table not loaded yet): not cached */
            s.key = key ? key : 1;
            s.facts = G::FactsOf(raw);
            (void)tab;
            return s.facts;
        }
    }
    return none;
}

/* ================================================================== inventory scan */
uint64_t HashItem(uint64_t h, const ScanItem& s) {
    const ItemFields& f = s.f;
    h = FnvStr(s.key, h);
    h = FnvU64((uint64_t)(uint32_t)ItemCount(f) | ((uint64_t)f.equipped << 40) | ((uint64_t)(uint32_t)s.held << 44), h);
    h = FnvU64(((uint64_t)s.rules << 32) | (uint64_t)s.predicted, h);
    h = FnvU64((uint64_t)(uint32_t)f.effectValue | ((uint64_t)(uint32_t)f.life << 32), h);
    h = FnvStr(f.fuseName, h);
    return h;
}

void ScanInventory(const Frame& fr) {
    const G::Objects& o = fr.o;
    g_itemN = 0;
    g_skippedNoCount = 0;
    g_itemOverflow = false;
    G::StatusRaw sr;
    G::ReadStatus(o, fr.havePs ? &fr.ps : nullptr, &sr);
    g_carry = G::ReadCarry(o);
    g_ringN = G::ReadCarryRing(o, g_ring, 16);
    g_ring2N = G::ReadCarryRing2(o, g_ring2, 16);

    ActionContext c;
    c.inGameplay = true;   /* the item rules; `predicted` below applies the real gate */
    c.flag4fe = fr.flag4fe;
    c.carryKnown = g_carry.ok;
    c.carryCount = g_carry.count;
    c.carryCapacity = g_carry.capacity;
    c.lifeOk = sr.life; c.life = sr.lifeV;
    c.maxOk = sr.maxLife; c.maxLife = sr.maxLifeV;
    c.breakOk = sr.broke; c.breakLife = sr.breakV;
    uint64_t wbits = 0;
    if (G::WorldFlags(o, &wbits)) c.w33 = (wbits >> 33) & 1 ? Tri::True : Tri::False;
    if (fr.callsOk) {   /* the two argument-less game tests (they read a GameData flag and W only) */
        c.canDrop = G::CanDropNow();
        c.canHold = G::CanHoldNow();
        const Tri flagX = G::FlatFlag(o, 0x35c62e1c);
        c.dropEventBlock = fr.terms.event == Tri::False ? Tri::False
                                                        : (fr.terms.event == Tri::True ? flagX : Tri::Unknown);
    }
    for (int t = 0; t < kPouchTabsWithPower; t++) g_tabValid[t] = G::TabValid(o, t);
    g_ctx = c;
    ActionContext mc = c;   /* the menu-open context */
    mc.inGameplay = false;
    mc.menuOpen = kMenuEnabled && fr.pouchOpen && fr.menuBlocker == nullptr;
    mc.menuPage = fr.menu.page;

    uint64_t h = FnvU64(0x494e56, cmpcommon::kFnvOffset);
    for (int tab = 0; tab < kTabCount && !g_itemOverflow; tab++) {
        G::TabInfo& ti = g_tab[tab];
        if (!G::ReadTabInfo(o, tab, &ti)) { h = FnvU64(0xdead00 + (uint64_t)tab, h); continue; }
        h = FnvU64(((uint64_t)ti.hasValid << 33) | (uint64_t)(uint32_t)ti.valid | ((uint64_t)tab << 40), h);
        for (int i = 0; i < ti.capacity; i++) {
            ScanItem& s = g_items[g_itemN];
            bool empty = false;
            if (!G::ReadEntry(o, tab, i, ti, false, &s.f, &empty) || empty) continue;   /* a free cell is skipped, not the rest of the tab */
            if (!ItemCountKnown(s.f)) { g_skippedNoCount++; continue; }
            if (g_itemN >= kMaxItems) { g_itemOverflow = true; break; }
            const size_t n = ItemKeyPrefix(s.f, s.key, sizeof s.key);
            if (!n) continue;
            int ord = 1;
            for (int j = g_itemN - 1; j >= 0 && g_items[j].f.tab == tab; j--)
                if (cmpcommon::KeyHasPrefix(g_items[j].key, s.key, n)) ord++;
            if (!cmpcommon::ItemKeyFinish(s.key, n, sizeof s.key, ord)) continue;
            s.keyHash = FnvStr(s.key);
            s.held = tab == 5 ? RingOccurrences(g_ring, g_ringN, i) : 0;
            s.carried = tab == 5 ? s.held + RingOccurrences(g_ring2, g_ring2N, i) : 0;
            const ActorFacts facts = tab <= 6 ? LookupActor(o, s.f.name, tab) : ActorFacts{};
            s.rules = ActionsFor(s.f, facts, c, s.carried);
            s.predicted = fr.inGameplay ? s.rules : (mc.menuOpen ? ActionsFor(s.f, facts, mc, s.carried) : 0);
            s.ui.buttons = GameButtons(s.f, facts, c, s.carried);
            s.ui.confirm = EatConfirmFor(s.f, s.ui.buttons.eat.actionId, c);
            s.energy = s.ui.buttons.eat.energy;
            h = FnvU64(((uint64_t)s.ui.buttons.shown << 8) | ((uint64_t)s.ui.buttons.greyed << 16) | ((uint64_t)s.ui.confirm.labelId << 24), h);
            h = HashItem(h, s);
            g_itemN++;
        }
    }
    for (int k = 0; k < g_ringN; k++) h = FnvU64((uint64_t)(uint32_t)g_ring[k], h);
    for (int k = 0; k < g_ring2N; k++) h = FnvU64((uint64_t)(uint32_t)g_ring2[k] | (1ull << 40), h);
    for (int t = 0; t < kPouchTabsWithPower; t++) h = FnvU64((uint64_t)g_tabValid[t] | ((uint64_t)t << 8) | (2ull << 40), h);
    h = FnvU64((uint64_t)g_carry.mode | ((uint64_t)(uint32_t)g_carry.count << 8), h);
    g_invHash = h;
}

[[maybe_unused]] const ScanItem* FindByKey(const char* key) {
    for (int i = 0; i < g_itemN; i++)
        if (StrEq(g_items[i].key, key)) return &g_items[i];
    return nullptr;
}
const ScanItem* FindByCell(int tab, int index) {
    for (int i = 0; i < g_itemN; i++)
        if (g_items[i].f.tab == tab && g_items[i].f.index == index) return &g_items[i];
    return nullptr;
}

/* ================================================================== map scan */
void ScanMap(const Frame& fr) {
    const G::Objects& o = fr.o;
    uint64_t h = FnvU64(0x4d4150, cmpcommon::kFnvOffset);
    uintptr_t ldMgr = 0;
    bool ldMgrTried = false;
    /* places and their state */
    g_placeN = 0;
    const int count = G::PlaceCount(o);
    for (int i = 0; i < count && g_placeN < kMaxPlaces; i++) {
        G::PlaceRec pl;
        if (!G::ReadPlace(o, i, &pl)) continue;
        const bool well = cmpcommon::StartsWith(pl.name, "Well_");
        if (pl.type != kPlaceDungeon && pl.type != kPlaceLargeDungeon && pl.type != kPlaceArrivalPoint && pl.type != kPlaceCave && !well) continue;
        PlaceState& ps = g_places[g_placeN++];
        ps = PlaceState{};
        CopyStr(ps.id, sizeof ps.id, pl.name);
        ps.type = pl.type;
        ps.key14 = pl.key14;
        ps.nameHash = pl.nameHash;
        ps.temple = -1;
        ps.visit = ps.gem = ps.templeMap = ps.travelOk = Tri::Unknown;
        G::ReadPoint(o, pl, &ps.pr);
        ps.cave = pl.type == kPlaceCave || well;
        if (ps.cave) {   /* member = Murmur3(place name) */
            ps.visit = G::VisitFlag(o, pl.nameHash);
            ps.gem = G::CaveGemFlag(o, pl.nameHash);
        } else if (pl.type == kPlaceLargeDungeon && (ps.temple = TempleIndex(pl.name)) >= 0) {
            const TempleInfo& ti = kTemples[ps.temple];
            ps.visit = G::VisitFlag(o, pl.nameHash);
            if (ti.stepFlag) ps.stepOk = G::GetEnumFlag(o, &ps.step, ti.stepFlag);
            ps.templeState = TempleState(ps.temple, ps.stepOk, ps.step);
            if (ti.getMapFlat) ps.templeMap = G::FlatFlag(o, ti.getMapFlat);
            /* travel allowed: the record's enable flag (k 1 = BoolExp, 0 = flat flag); the OpenWarpPoint flag without the manager */
            if (!ldMgrTried) { ldMgrTried = true; ldMgr = G::LargeDungeonMgr(o); }
            ps.recOk = ldMgr && G::TempleRecord(ldMgr, ti.mgrIndex, &ps.recH, &ps.recK);
            if (ps.recOk) {
                bool b = false;
                if (ps.recH == 0) ps.travelOk = Tri::False;
                else if (ps.recK == 1) ps.travelOk = G::EvalBoolExp(o, ps.recH, &b) ? (b ? Tri::True : Tri::False) : Tri::False;
                else if (ps.recK == 0) ps.travelOk = G::FlatFlag(o, ps.recH);
            } else if (!ldMgr && ti.openWarpFlat) {
                ps.travelOk = G::FlatFlag(o, ti.openWarpFlat);
            }
            h = FnvU64((uint64_t)ps.step | ((uint64_t)ps.templeMap << 32) | ((uint64_t)ps.travelOk << 36) | ((uint64_t)ps.stepOk << 40), h);
        }
        h = FnvU64((uint64_t)ps.visit | ((uint64_t)ps.gem << 4) | ((uint64_t)i << 20) | (3ull << 50), h);
        h = FnvU64((uint64_t)ps.pr.state.unlocked | ((uint64_t)ps.pr.state.cleared << 4) | ((uint64_t)ps.pr.visited << 8) |
                       ((uint64_t)ps.pr.keyUsed << 12) | ((uint64_t)i << 20),
                   h);
    }
    /* tower areas (Surface and Sky reveal) */
    G::ReadTowers(o, g_towerFound, g_towerValue);
    for (int t = 0; t < kTowerCount; t++) h = FnvU64((uint64_t)g_towerFound[t] | ((uint64_t)g_towerValue[t] << 1) | ((uint64_t)t << 8), h);
    G::ReadTowerPoints(o, g_skyAct, g_skyOpen);
    for (int t = 0; t < kSkyviewTowers; t++) h = FnvU64((uint64_t)g_skyAct[t] | ((uint64_t)g_skyOpen[t] << 2) | ((uint64_t)t << 8) | (1ull << 20), h);
    /* pins and stamps */
    g_lists = G::MapLists{};
    g_pinN = G::ReadPins(o, g_pins, G::kMaxMapItems, &g_lists);
    g_stampN = G::ReadStamps(o, g_stamps, G::kMaxMapItems, &g_lists);
    for (int i = 0; i < g_pinN; i++) {
        g_pinLayer[i] = g_pins[i].hasPos ? LayerName(LayerFromGameId(G::MapLayerId(g_pins[i].pos, true))) : nullptr;
        h = FnvU64(g_pins[i].type, h);
        h = cmpcommon::Fnv1a(g_pins[i].pos, sizeof g_pins[i].pos, h);
    }
    for (int i = 0; i < g_stampN; i++) {
        g_stampLayer[i] = g_stamps[i].hasLayer ? LayerName(LayerFromStampEnum(g_stamps[i].layer)) : nullptr;   /* the Layer enum */
        h = FnvU64(g_stamps[i].type | ((uint64_t)g_stamps[i].layer << 32), h);
        h = cmpcommon::Fnv1a(g_stamps[i].pos, sizeof g_stamps[i].pos, h);
    }
    g_markerN = G::ReadMarkers(o, g_markers, 8, &g_lists);
    for (int i = 0; i < g_markerN; i++) {
        g_markerLayer[i] = g_markers[i].index >= 0 ? LayerName(LayerFromGameId(G::MapLayerId(g_markers[i].pos, true))) : nullptr;
        h = FnvU64((uint64_t)(uint32_t)g_markers[i].index, h);
        h = cmpcommon::Fnv1a(g_markers[i].pos, sizeof g_markers[i].pos, h);
    }
    h = FnvU64((uint64_t)g_lists.pinsOk | ((uint64_t)g_lists.pinLen << 8), h);
    /* Brightbloom buds (Depths light sources) */
    /* the death marker, the quest markers (layer: the game's own test, MapLayer_FromPosition(pos, false)) */
    G::ReadDeadMarker(o, &g_dead);
    g_deadLayer = g_dead.hasPos ? LayerName(LayerFromGameId(G::MapLayerId(g_dead.pos, false))) : nullptr;
    h = FnvU64((uint64_t)g_dead.valid | (4ull << 50), cmpcommon::Fnv1a(g_dead.pos, sizeof g_dead.pos, h));
    g_questN = G::ReadQuestMarkers(o, g_quests, kQuestSlots);
    for (int i = 0; i < g_questN; i++) {
        g_questLayer[i] = g_quests[i].hasPos && g_quests[i].shown == Tri::True ? LayerName(LayerFromGameId(G::MapLayerId(g_quests[i].pos, false))) : nullptr;
        h = FnvU64((uint64_t)g_quests[i].shown | ((uint64_t)i << 4) | (5ull << 50), cmpcommon::Fnv1a(g_quests[i].pos, sizeof g_quests[i].pos, h));
    }
    g_budN = G::ReadBuds(o, g_buds, G::kBudCapacity, &g_budValid);
    for (int i = 0; i < g_budN; i++) h = cmpcommon::Fnv1a(g_buds[i], sizeof g_buds[i], h);
    g_mapHash = h;
}

/* ================================================================== section writers */
struct PlayerVals {
    PlayerOut out;
    PlayerSample s;
};
/* Inside a shrine (IsMiniMapEnable false) the map shows Link at MapPlayer_GetMapPos; the stem of the stage path
   names the shrine. The stage name is re-read when the interior state starts and then once a second. */
struct InteriorState { Tri mini = Tri::Unknown; bool interior = false; bool hasMapPos = false; float mapPos[3] = {}; char stage[160] = {}; char stem[64] = {}; uint64_t stageFrame = 0; };
InteriorState g_in;
bool g_lastInterior = false;
void UpdateInterior(const Frame& f) {
    if (!f.callsOk) return;
    const bool was = g_in.interior;
    g_in.mini = G::MiniMapEnabled(f.o);
    g_in.interior = g_in.mini == Tri::False;
    g_in.hasMapPos = false;
    if (!g_in.interior) { g_in.stem[0] = 0; g_in.stage[0] = 0; return; }
    g_in.hasMapPos = G::MapPlayerPos(g_in.mapPos);
    if (!was || g_frame - g_in.stageFrame >= 60) {
        g_in.stageFrame = g_frame;
        if (!G::StageName(f.o, g_in.stage, sizeof g_in.stage) || !StemFromPath(g_in.stage, g_in.stem, sizeof g_in.stem)) g_in.stem[0] = 0;
    }
}
void ReadPlayer(const Frame& f, PlayerVals& p) {
    p = PlayerVals{};
    p.s.valid = false;
    if (!f.havePos || !f.haveDir) return;
    p.out.valid = true;
    p.out.x = f.pos[0]; p.out.y = f.pos[1]; p.out.z = f.pos[2];
    p.out.facing = FacingDeg(f.dir[0], f.dir[2]);
    p.out.layer = LayerName(LayerFromGameId(G::MapLayerId(f.pos, true)));
    p.s = PlayerSample{f.pos[0], f.pos[1], f.pos[2], p.out.facing, true};
    if (g_in.interior) {   /* the shrine's map position, its layer (force false) and its point id */
        p.out.interior = true;
        if (g_in.hasMapPos) {
            p.out.x = g_in.mapPos[0]; p.out.y = g_in.mapPos[1]; p.out.z = g_in.mapPos[2];
            p.out.layer = LayerName(LayerFromGameId(G::MapLayerId(g_in.mapPos, false)));
        }
        if (cmpcommon::StartsWith(g_in.stem, "Dungeon")) CopyStr(p.out.place, sizeof p.out.place, g_in.stem);   /* shrines only */
    }
}

TravelInputs TravelCommon(const Frame& f) {
    TravelInputs t;
    t.gameplayBlocker = f.blocker;
    t.safetyOk = f.hasSafety ? cmpcommon::TriOf(true, (f.safety & kRestrictMask) == 0) : Tri::Unknown;
    t.warpPending = f.o.EM ? cmpcommon::TriOf(true, f.evList != 0 || (f.evFlags & kEventRequestBit) != 0) : Tri::Unknown;
    return t;
}

struct StatusVals {
    StatusOut out;
};
void ReadStatusOut(const Frame& f, StatusVals& s) {
    s = StatusVals{};
    G::StatusRaw r;
    G::ReadStatus(f.o, f.havePs ? &f.ps : nullptr, &r);
    StatusOut& o = s.out;
    if (r.life) { o.hasHearts = true; o.hearts = r.lifeV; }              /* quarter hearts (measured) */
    if (r.maxLife) { o.hasHeartsMax = true; o.heartsMax = r.maxLifeV; }
    if (r.broke) { o.hasBroken = true; o.broken = r.breakV; }
    if (r.extra) { o.hasExtraHearts = true; o.extraHearts = r.extraV; }  /* L: exists in PlayerStatus? */
    float w = 0;
    if (r.stamina && StaminaWheels(r.staminaV, &w)) { o.hasStamina = true; o.stamina = w; }
    if (r.maxStamina && StaminaWheels(r.maxStaminaV, &w)) { o.hasStaminaMax = true; o.staminaMax = w; }
    if (r.extraStamina && StaminaWheels(r.extraStaminaV, &w)) { o.hasExtraStamina = true; o.extraStamina = w; }
    if (r.rupees) { o.hasRupees = true; o.rupees = r.rupeesV; }
    o.canWarp = TravelPrecheck(TravelCommon(f), true).status == nullptr;
    o.busy = f.blocker != nullptr;
}
uint64_t HashStatus(const StatusOut& s) {
    uint64_t h = cmpcommon::kFnvOffset;
    h = FnvU64(s.hasHearts ? (uint32_t)s.hearts : ~0ull, h);
    h = FnvU64(s.hasHeartsMax ? (uint32_t)s.heartsMax : ~0ull, h);
    h = FnvU64(s.hasBroken ? (uint32_t)s.broken : ~0ull, h);
    h = FnvU64(s.hasExtraHearts ? (uint32_t)s.extraHearts : ~0ull, h);
    h = FnvU64(s.hasStamina ? (uint64_t)RoundF(s.stamina * 1000.0f) : ~0ull, h);
    h = FnvU64(s.hasStaminaMax ? (uint64_t)RoundF(s.staminaMax * 1000.0f) : ~0ull, h);
    h = FnvU64(s.hasExtraStamina ? (uint64_t)RoundF(s.extraStamina * 1000.0f) : ~0ull, h);
    h = FnvU64(s.hasRupees ? (uint32_t)s.rupees : ~0ull, h);
    h = FnvU64((s.canWarp ? 1 : 0) | (s.busy ? 2 : 0), h);
    return h;
}

void WriteInventory(cmpcommon::JsonWriter& w, const G::Objects& o) {
    w.Key("inventory");
    w.BeginObject();
    w.Key("categories");
    w.BeginArray();
    for (int c = 0; c < kTabCount; c++) {
        w.BeginObject();
        w.KStr("id", kCategoryIds[c]);
        const Tri vis = CategoryVisible(c, g_tabValid);   /* absent when unreadable (the app shows it) */
        if (vis != Tri::Unknown) w.KBool("visible", vis == Tri::True);
        if (TabHasSlotsMax(c) && g_tab[c].ok && g_tab[c].hasValid) w.KInt("slotsMax", g_tab[c].valid);
        w.Key("items");
        w.BeginArray();
        for (int i = 0; i < g_itemN; i++) {
            const ScanItem& s = g_items[i];
            if (s.f.tab != c) continue;
            const char* effectName = nullptr;
            if (c == 6 && s.f.hasEffectType && s.f.effectType != hash::None) effectName = G::FoodEffectName(o, s.f.effectType);
            WriteItem(w, s.f, s.key, s.predicted & kEnabledActions, effectName, &s.ui);
        }
        w.EndArray();
        w.EndObject();
    }
    w.EndArray();
    /* held: one entry per distinct carried Material index */
    w.Key("held");
    w.BeginArray();
    HeldEntry held[16];
    const int hn = AggregateHeld(g_ring, g_ringN, held, 16);
    for (int k = 0; k < hn; k++) {
        const ScanItem* s = FindByCell(5, held[k].index);
        if (!s) continue;   /* a carried index with no pouch entry is left out */
        w.BeginObject();
        w.KStr("item", s->key);
        w.KInt("count", held[k].count);
        w.EndObject();
    }
    w.EndArray();
    w.EndObject();
}

void WriteMap(cmpcommon::JsonWriter& w) {
    w.Key("map");
    w.BeginObject();
    w.Key("points");
    w.BeginArray();
    for (int i = 0; i < g_placeN; i++) {
        const PlaceState& p = g_places[i];
        PointOut po;
        CopyStr(po.id, sizeof po.id, p.id);
        if (p.cave) {   /* discovered + cleared (Bubbul Gem taken), no travel; only what was found */
            if (p.visit == Tri::Unknown && p.gem == Tri::Unknown) continue;
            po.discovered = p.visit;
            po.cleared = p.gem;
            po.omitTravel = true;
            WritePoint(w, po);
            continue;
        }
        if (p.type == kPlaceLargeDungeon) {   /* temples (and Hyrule Castle), as BotW's Divine Beasts */
            if (p.temple < 0) continue;
            po.type = "temple";
            po.unlocked = p.travelOk;
            po.discovered = p.visit;
            po.cleared = p.stepOk ? (p.step == kStepComplete ? Tri::True : Tri::False) : Tri::Unknown;
            po.state = p.templeState;
            po.map = p.templeMap;
            po.travel = true;
            WritePoint(w, po);
            continue;
        }
        if (p.type != kPlaceDungeon && p.type != kPlaceArrivalPoint) continue;
        po.unlocked = p.pr.state.unlocked;
        po.cleared = p.type == kPlaceDungeon ? p.pr.state.cleared : Tri::Unknown;
        po.discovered = p.pr.visited;
        po.travel = true;
        WritePoint(w, po);
    }
    for (int t = 0; t < kSkyviewTowers; t++) {   /* the Skyview towers: Location rows of tower type, not in the place scan */
        PointOut po;
        if (!TowerPointId(t + 1, po.id, sizeof po.id)) continue;
        const TowerPointState ts = TowerStateFor(g_skyAct[t], g_skyOpen[t]);
        po.unlocked = ts.unlocked;
        po.discovered = ts.discovered;
        po.travel = true;
        WritePoint(w, po);
    }
    w.EndArray();
    bool anyQuest = false;
    for (int i = 0; i < g_questN; i++) anyQuest = anyQuest || (g_quests[i].shown == Tri::True && g_quests[i].hasPos);
    const bool dead = g_dead.valid == Tri::True && g_dead.hasPos;
    if (g_lists.pinsOk || g_lists.stampsOk || g_lists.markersOk || dead || anyQuest) {
        w.Key("pins");
        w.BeginArray();
        for (int i = 0; i < g_pinN; i++) {
            if (!g_pins[i].hasPos) continue;
            PinOut po;
            PinId(g_pins[i].type, g_pins[i].pos[0], g_pins[i].pos[2], po.id, sizeof po.id);
            po.icon = PinIconName(g_pins[i].type);   /* The colour enum; `kind` stays the raw hash */
            po.kind = g_pins[i].type;
            po.x = g_pins[i].pos[0]; po.y = g_pins[i].pos[1]; po.z = g_pins[i].pos[2];
            po.layer = g_pinLayer[i];
            WritePin(w, po);
        }
        for (int i = 0; i < g_stampN; i++) {
            if (!g_stamps[i].hasPos) continue;
            PinOut po;
            const char* name = StampName(g_stamps[i].type);
            if (name) {
                StampId(name, g_stamps[i].pos[0], g_stamps[i].pos[2], po.id, sizeof po.id);
            } else {   /* a stamp type without a known name: its hash stands in for the name */
                char hx[12];
                snprintf(hx, sizeof hx, "%08x", g_stamps[i].type);
                StampId(hx, g_stamps[i].pos[0], g_stamps[i].pos[2], po.id, sizeof po.id);
            }
            po.icon = StampIcon(g_stamps[i].type);
            po.kind = g_stamps[i].type;
            po.x = g_stamps[i].pos[0]; po.y = g_stamps[i].pos[1]; po.z = g_stamps[i].pos[2];
            po.layer = g_stampLayer[i];
            WritePin(w, po);
        }
        for (int i = 0; i < g_markerN; i++) {   /* Travel Medallions: used = Index >= 0 */
            if (g_markers[i].index < 0) continue;
            PinOut po;
            MedallionId(g_markers[i].index, g_markers[i].pos[0], g_markers[i].pos[2], po.id, sizeof po.id);
            po.icon = "medallion";
            po.kind = 0;
            po.x = g_markers[i].pos[0]; po.y = g_markers[i].pos[1]; po.z = g_markers[i].pos[2];
            po.layer = g_markerLayer[i];
            WritePin(w, po);
        }
        if (dead) {   /* the game's own death marker (fixed: the app offers no Remove) */
            PinOut po;
            MarkerId("death", -1, po.id, sizeof po.id);
            po.icon = "death";
            po.hasKind = false;
            po.x = g_dead.pos[0]; po.y = g_dead.pos[1]; po.z = g_dead.pos[2];
            po.layer = g_deadLayer;
            po.fixed = true;
            WritePin(w, po);
        }
        for (int i = 0; i < g_questN; i++) {   /* the tracked quest's markers (map icon kind 9, Challenge) */
            if (g_quests[i].shown != Tri::True || !g_quests[i].hasPos) continue;
            PinOut po;
            MarkerId("challenge", i, po.id, sizeof po.id);
            po.icon = "challenge";
            po.kind = 9;
            po.x = g_quests[i].pos[0]; po.y = g_quests[i].pos[1]; po.z = g_quests[i].pos[2];
            po.layer = g_questLayer[i];
            po.fixed = true;
            WritePin(w, po);
        }
        w.EndArray();
    }
    if (g_lists.pinsOk) w.KInt("pinsMax", g_lists.pinLen);
    w.Key("regions");
    w.BeginArray();
    for (int t = 0; t < kTowerCount; t++)
        if (g_towerFound[t]) WriteRegion(w, t, g_towerValue[t]);
    w.EndArray();
    w.Key("lightBuds");   /* valid Brightbloom buds in the Depths: light sources that persist */
    w.BeginArray();
    for (int i = 0; i < g_budN; i++) {
        if (!IsDepthsBud(g_buds[i])) continue;
        WriteBud(w, BudOut{g_buds[i][0], g_buds[i][1], g_buds[i][2]});
    }
    w.EndArray();
    w.EndObject();
}

/* ================================================================== state push */
void BuildAndPush(const Frame& f, uint64_t now) {
    const G::Objects& o = f.o;
    const bool full = g_fullPending;
    if (full || EveryN(g_frame, 6)) UpdateInterior(f);
    PlayerVals pv;
    bool doPlayer = false;
    const bool interiorChanged = g_in.interior != g_lastInterior;
    if (full || interiorChanged || g_playerRate.ShouldPush(PlayerSample{f.pos[0], f.pos[1], f.pos[2], f.haveDir ? FacingDeg(f.dir[0], f.dir[2]) : 0,
                                                      f.havePos && f.haveDir},
                                        now, Ms(100))) {
        ReadPlayer(f, pv);
        doPlayer = pv.out.valid;
    }
    StatusVals sv;
    bool doStatus = false;
    uint64_t sh = 0;
    if (full || EveryN(g_frame, 6)) {
        ReadStatusOut(f, sv);
        sh = HashStatus(sv.out);
        doStatus = full || !g_haveStatus || sh != g_lastStatusHash;
    }
    bool doInv = false;
    if (full || EveryN(g_frame, 10)) {
        if (g_lastInvScanFrame != g_frame) { ScanInventory(f); g_lastInvScanFrame = g_frame; }
        doInv = full || !g_haveInv || g_invHash != g_lastInvHash;
    }
    bool doMap = false;
    if (full || EveryN(g_frame, 30)) {
        if (g_lastMapScanFrame != g_frame) { ScanMap(f); g_lastMapScanFrame = g_frame; }
        doMap = full || !g_haveMap || g_mapHash != g_lastMapHash;
    }
    /* The menu section ({page, visibleTabs}; null when no pouch menu is open) */
    const bool menuOpen = f.pouchOpen && f.menu.vtOk && f.menu.page >= 0;
    uint64_t mh = FnvU64(menuOpen ? (uint64_t)f.menu.page + 1 : 0, cmpcommon::kFnvOffset);
    if (menuOpen) for (int t = 0; t < kPouchTabsWithPower; t++) mh = FnvU64((uint64_t)g_tabValid[t] | ((uint64_t)t << 8), mh);
    const bool doMenu = full || !g_haveMenu || mh != g_lastMenuHash;
    if (!doPlayer && !doStatus && !doInv && !doMap && !doMenu) return;

    const uint64_t seq = g_seq + 1;
    cmpcommon::JsonWriter& w = g_sw;
    w.Reset();
    w.BeginObject();
    w.KInt("v", 1);
    w.KStr("type", "state");
    w.KStr("schema", "totk/1");
    w.KInt("seq", (int64_t)seq);
    w.KBool("full", full);
    w.Key("payload");
    w.BeginObject();
    if (doPlayer) WritePlayer(w, pv.out);
    if (doStatus) WriteStatus(w, sv.out);
    if (doMap) WriteMap(w);
    if (doInv) WriteInventory(w, o);
    if (doMenu) {
        w.Key("menu");
        if (!menuOpen) w.Null();
        else {
            w.BeginObject();
            const char* pc = PageCategory(f.menu.page);
            if (pc) w.KStr("page", pc);
            w.KInt("pageIndex", f.menu.page);
            w.Key("visibleTabs");   /* the categories the game's menu lists (its page rule) */
            w.BeginArray();
            for (int c = 0; c < kTabCount; c++) if (CategoryVisible(c, g_tabValid) != Tri::False) w.Str(kCategoryIds[c]);
            w.EndArray();
            w.Key("handlerTabs");   /* the categories on the page shown: their actions go through the game's own handler */
            w.BeginArray();
            for (int c = 0; c < kTabCount; c++) if (TabOnPage(c, f.menu.page)) w.Str(kCategoryIds[c]);
            w.EndArray();
            w.KBool("actions", f.menuBlocker == nullptr && kMenuEnabled);
            w.EndObject();
        }
    }
    w.EndObject();
    w.EndObject();
    if (w.Overflow()) {
        if (!g_overflowLogged) { Logging.Log("%s state too large (over %u bytes), not sent", kTag, (unsigned)kStateBufSize); g_overflowLogged = true; }
        return;
    }
    if (!cmpcommon::glue::PushState(w)) return;
    g_seq = seq;
    if (full) g_fullPending = false;
    if (doPlayer) { g_playerRate.Pushed(pv.s, now); g_lastInterior = g_in.interior; }
    if (doMenu) { g_lastMenuHash = mh; g_haveMenu = true; }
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
        for (int i = 0; i < g_placeN; i++) {
            if (!IsTravelPlace(g_places[i])) continue;
            const Tri u = PlaceUnlocked(g_places[i]);
            if (u != Tri::Unknown) g_pointTrack.Observe(FnvStr(g_places[i].id), u == Tri::True, seq);
        }
        for (int t = 0; t < kSkyviewTowers; t++) {
            char tid[16];
            if (g_skyAct[t] != Tri::Unknown && TowerPointId(t + 1, tid, sizeof tid)) g_pointTrack.Observe(FnvStr(tid), g_skyAct[t] == Tri::True, seq);
        }
    }
}

/* ================================================================== commands and actions */
enum class Step : uint8_t {
    Idle,
    ItemStart,       /* the first call of an item action (next frame after the accept) */
    EquipWait,       /* equip: the player-side sync decision, then the check */
    ApplyNext,       /* unequip / drop of an equipped item: the sync call one frame after the unequip call */
    DropRemove,      /* drop: the remove call one frame after the sync */
    Verify,          /* the check frame (verifyAt) */
    HoldJob,         /* hold: the request is posted to H2; H1 watches the mailbox and the lifter, cancels through H2 */
    EatVerify,       /* eat: the check after 60 frames */
    MenuDropRemove,  /* a silent drop of an equipped item, the remove call one frame after the unequip */
    MenuVerify,      /* the check 2 frames after a menu-open action */
    PinVerify,       /* the read-back one frame after the setters */
    TravelWatch,     /* travel: the warp must start within 120 frames */
    TravelLoad,      /* travel: done once the player is back in gameplay */
};
struct Run {
    Step step = Step::Idle;
    Command cmd;
    uint32_t action = 0;      /* kAct* bit, or 0 for travel */
    uint64_t tStart = 0;
    uint64_t lastFrame = 0, frame0 = 0, verifyAt = 0;
    /* item */
    int tab = -1, index = -1;
    char name[64] = {};
    char key[224] = {};
    bool equippedBefore = false;
    int32_t stockBefore = 0;
    uint64_t slotHash = 0;
    bool applied = false;
    int holdWanted = 0;
    int holdKind = 0;                /* 0 first hold, 1 add to the carry Link holds */
    int32_t carryBefore = 0, carryAfter = 0;
    uint8_t modeAfter = 0;
    int32_t stockAfterAdd = 0;
    /* eat */
    int32_t lifeBefore = -1, extraBefore = -1;
    float staminaBefore = -1, extraStaminaBefore = -1;
    bool buffOnly = false;
    bool eatSwap = false;
    /* hold job */
    uint32_t h2At = 0, h2Prev = 0;   /* H2 call counter at the post / at the last H1 frame */
    uint64_t frameDone = 0;          /* H1 frame on which the mailbox was first seen Done (0 = not yet) */
    uint8_t cancelWhy = 0;           /* HoldJob::Cancel* value that posted the cancel (0 = none) */
    bool thrLogged = false;
    /* menu open */
    bool menu = false;
    MenuPath path = MenuPath::Refuse;
    int actionId = 0, page = -1, cell = -1;
    int32_t curBefore = 0, curRestored = 0;
    bool ret = false;
    uintptr_t cellPtr = 0;
    /* pins */
    bool pinRemove = false, pinStamp = false;
    int pinSlot = -1;
    uint32_t pinType = 0, pinLayerHash = 0;
    float pinPos[3] = {};
    /* travel */
    uintptr_t warpMgr = 0;
    char startPos[72] = {};
};
Run g_run;
/* after a silent equip / unequip / drop with the menu open, the player-side sync runs once the menu has closed. */
struct CloseSync { bool pending = false, armed = false, needApply = false; uint64_t frame = 0, slotHash = 0; const char* act = "-"; };
CloseSync g_closeSync;
/* the carry box component, x0 of the last CarryBox_Refresh (read-only hold hook); cleared by the jump tracker */
volatile uintptr_t g_holdComp = 0;
/* ---- the mailbox between H1 and H2 (static, no heap). `state` is the only field both sides write, and only through the
   transitions in logic.hpp (H1: 0 -> 1, 1 -> 0, 2|3 -> 4, 3|5 -> 0; H2: 1 -> 2, 2 -> 3, 4 -> 5, compare-and-swap so a late H2 call cannot undo H1's).
   index / units are written by H1 before the release store of state = 1; everything else is written by H2 only. ---- */
struct Mailbox {
    uint32_t state;
    uint32_t index, units;
    uint32_t added;
    int32_t lastRet, pushOk;          /* -1 = not run */
    uint32_t phase;                   /* the actor phase H2 saw on its last call (0xff = unreadable) */
    uint32_t h2count;                 /* H2 calls while the mailbox was not idle */
    int32_t act, fin;                 /* H2's reads (-1 = not read) */
    uint32_t sc468;                   /* SceneSys+0x468 as H2 read it (log; 0x100 = not read) */
    uint64_t h2tag;                   /* thread object of H2 (log) */
    /* kind / before are written by H1 with the post; held / undone by H2; bser / bslot / bgen by H2 on every call while Link lifts (also idle) */
    uint32_t kind, before;            /* kind 0 first hold, 1 add; before = s32 P+0x1ad8 at the post */
    int32_t held;                     /* kind 1: H2's carryHeld re-check (-1 not made yet) */
    uint32_t undone;                  /* Pouch_CarryRemoveIndex calls made */
    uint32_t bser, bgen;              /* carry box entry serial (E+0x10) and a counter that moves with every read */
    uint64_t bslot;                   /* carry box entry slot (E+8) */
};
Mailbox g_mb;
template <typename T> inline T MbLd(const T& x) { return __atomic_load_n(&x, __ATOMIC_ACQUIRE); }
template <typename T> inline void MbSt(T& x, T v) { __atomic_store_n(&x, v, __ATOMIC_RELEASE); }
inline bool MbCas(uint32_t from, uint32_t to) { return __atomic_compare_exchange_n(&g_mb.state, &from, to, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE); }
bool g_h2Installed = false;
/* H1: post a hold request. False when an earlier job is still in flight (a stale "cancel done" is cleared here). */
bool MbPost(int index, int units, int kind = 0, int before = 0) {
    if (MbLd(g_mb.state) == kMbCancelDone) MbCas(kMbCancelDone, kMbIdle);
    if (MbLd(g_mb.state) != kMbIdle) return false;
    MbSt(g_mb.index, (uint32_t)index);
    MbSt(g_mb.units, (uint32_t)units);
    MbSt(g_mb.kind, (uint32_t)kind);
    MbSt(g_mb.before, (uint32_t)before);
    MbSt(g_mb.held, -1);
    MbSt(g_mb.undone, 0u);
    MbSt(g_mb.added, 0u);
    MbSt(g_mb.lastRet, -1);
    MbSt(g_mb.pushOk, -1);
    MbSt(g_mb.phase, 0xffu);
    MbSt(g_mb.act, -1);
    MbSt(g_mb.fin, -1);
    MbSt(g_mb.sc468, 0x100u);
    MbSt(g_mb.h2tag, (uint64_t)0);
    MbSt(g_mb.state, kMbPosted);
    return true;
}
/* H1: end a job that cannot finish normally (time limit): take back a request H2 has not started, else ask H2 to cancel. */
void MbAbort() {
    const uint32_t st = MbLd(g_mb.state);
    if (st == kMbPosted) MbCas(kMbPosted, kMbIdle);
    else if (st == kMbRunning || st == kMbDone) MbCas(st, kMbCancelPosted);
}
/* H1 trusts the box entry H2 publishes only while it is at most 2 frames old (the generation moves with every read H2 makes while Link lifts). */
struct BoxTrack { uint32_t gen = 0; uint64_t frame = 0; };
BoxTrack g_boxTrack;
void MbTrackBox() {
    const uint32_t gen = MbLd(g_mb.bgen);
    if (gen != g_boxTrack.gen) { g_boxTrack.gen = gen; g_boxTrack.frame = g_frame; }
}
bool MbBoxFresh() { return g_boxTrack.gen != 0 && g_frame - g_boxTrack.frame <= 2; }
int g_eatMode = 1;   /* 1 = the menu-style call; 2 = the owner-id swap (set after "consumed, nothing changed") */

void Finish(const char* status, const char* reason, const char* message) {
    cmpcommon::WriteResult(g_rw, g_run.cmd, status, reason, message);
    cmpcommon::glue::PushSmall(g_rw);
    PLOG("%s result id=%s status=%s reason=%s message=%s", kTag, g_run.cmd.id, status, reason ? reason : "-", message ? message : "-");
    g_fullPending = true;
    g_run.step = Step::Idle;
}
void Reply(const Command& c, const char* status, const char* reason, const char* message) {
    cmpcommon::WriteResult(g_rw, c, status, reason, message);
    cmpcommon::glue::PushSmall(g_rw);
    PLOG("%s result id=%s status=%s reason=%s message=%s", kTag, c.id, status, reason ? reason : "-", message ? message : "-");
    g_fullPending = true;
}

/* the hold gate terms and the carry box fields (read-only; the calls only with callsOk). */
void LogHoldGate(const Frame& f, int frames) {
    if (!f.callsOk) return;
    G::HoldGateRaw g;
    G::ReadHoldGate(f.o, &g);
    const Tri act = G::CarryBoxActive();
    const Tri fin = G::CarryCreationFinished(f.o);
    const G::CarryState cs = G::ReadCarry(f.o);
    uint8_t ef4 = 0, sc = 0;
    const bool ef4Ok = f.o.P && mem::Rd<uint8_t>(f.o.P + G::pf::CarryEf4, ef4);
    const bool scOk = G::SceneSys468(&sc);
    char lift[16] = "-", verb[16] = "-", af4[16] = "-", e[8] = "-", sct[8] = "-", mode[8] = "-", cnt[16] = "-";
    if (cs.ok) { snprintf(mode, sizeof mode, "%u", cs.mode); snprintf(cnt, sizeof cnt, "%d", cs.count); }
    if (g.liftOk) snprintf(lift, sizeof lift, "%u", g.lift);
    if (g.verbOk) snprintf(verb, sizeof verb, "0x%x", (unsigned)g.verb);
    if (g.af4Ok) snprintf(af4, sizeof af4, "0x%x", g.af4);
    if (ef4Ok) snprintf(e, sizeof e, "0x%x", ef4);
    if (scOk) snprintf(sct, sizeof sct, "0x%x", sc);
    Logging.Log("%s holdgate f=%d act=%s lift=%s verb=%s pdb00=%s pde50=%s gd=%s mode=%s n=%s fin=%s ef4=%s af4=%s sc468=%s", kTag, frames, TriCh(act), lift,
                verb, g.b00Ok ? Bit((g.b00 & 0x10) != 0) : "-", g.e50Ok ? Bit((g.e50 & 0x10) != 0) : "-", TriCh(g.g1), mode, cnt, TriCh(fin), e, af4, sct);
}
void LogHoldBox() {
    const uintptr_t comp = g_holdComp;
    if (!comp) { Logging.Log("%s holdbox comp=- B=- bst=- bfl=- b5ac=- c5c=- cnt=- recs=-", kTag); return; }
    const uintptr_t B = mem::Ptr(comp + 0x18);
    uint32_t bst = 0, bfl = 0, b5 = 0;
    uint8_t c5c = 0;
    int32_t cnt = 0, recs = 0;
    const bool b1 = B && mem::Rd<uint32_t>(B + 0x24, bst), b2 = B && mem::Rd<uint32_t>(B + 0x28, bfl), b3 = B && mem::Rd<uint32_t>(B + 0x5ac, b5);
    const bool c1 = mem::Rd<uint8_t>(comp + 0xc5c, c5c), c2 = mem::Rd<int32_t>(comp + 0x28, cnt), c3 = mem::Rd<int32_t>(comp + 0x40, recs);
    char s1[16] = "-", s2[16] = "-", s3[16] = "-", s4[8] = "-", s5[16] = "-", s6[16] = "-";
    if (b1) snprintf(s1, sizeof s1, "%u", bst);
    if (b2) snprintf(s2, sizeof s2, "0x%x", bfl);
    if (b3) snprintf(s3, sizeof s3, "0x%x", b5);
    if (c1) snprintf(s4, sizeof s4, "0x%x", c5c);
    if (c2) snprintf(s5, sizeof s5, "%d", cnt);
    if (c3) snprintf(s6, sizeof s6, "%d", recs);
    Logging.Log("%s holdbox comp=0x%llx B=0x%llx bst=%s bfl=%s b5ac=%s c5c=%s cnt=%s recs=%s", kTag, (unsigned long long)comp, (unsigned long long)B, s1, s2, s3,
                s4, s5, s6);
}

/* carryHeld as H1 sees it now: its own lifter / carry reads and H2's carry box entry. */
CarryClass AddClassNow(const G::HoldGateRaw& hg, const G::CarryState& cs) {
    if (!hg.liftOk || !hg.lserOk || !cs.ok) return CarryClass::Ending;   /* unreadable: never counts as held */
    return ClassifyCarry(hg.lift, hg.lser, hg.lslot, MbLd(g_mb.bser), MbLd(g_mb.bslot), cs.mode, cs.count);
}

inline uint64_t ThreadObj() { uint64_t v; asm volatile("mrs %0, tpidrro_el0" : "=r"(v)); return v; }   /* the thread's TLS block: one per thread */
/* Carry box log: the mailbox and H1's own reads (read-only). */
void LogHoldJob(const Frame& f, int frames) {
    uint8_t ph1 = 0;
    uint32_t own = 0;
    const bool phOk = f.callsOk && G::ReadActorPhase(&ph1, &own);
    G::HoldGateRaw g;
    G::ReadHoldGate(f.o, &g);
    const uint32_t h2 = MbLd(g_mb.h2count), phase2 = MbLd(g_mb.phase);
    char p1[8] = "-", ow[16] = "-", lift[16] = "-", p2[8] = "-", r[8] = "-", push[8] = "-", fin[4] = "-", act2[4] = "-", sc[8] = "-";
    if (phOk) { snprintf(p1, sizeof p1, "%u", ph1); snprintf(ow, sizeof ow, "0x%x", own); }
    if (g.liftOk) snprintf(lift, sizeof lift, "%u", g.lift);
    if (phase2 != 0xff) snprintf(p2, sizeof p2, "%u", phase2);
    if (MbLd(g_mb.lastRet) >= 0) snprintf(r, sizeof r, "%d", MbLd(g_mb.lastRet));
    if (MbLd(g_mb.pushOk) >= 0) snprintf(push, sizeof push, "%d", MbLd(g_mb.pushOk));
    if (MbLd(g_mb.fin) >= 0) snprintf(fin, sizeof fin, "%d", MbLd(g_mb.fin));
    if (MbLd(g_mb.act) >= 0) snprintf(act2, sizeof act2, "%d", MbLd(g_mb.act));
    if (MbLd(g_mb.sc468) != 0x100) snprintf(sc, sizeof sc, "0x%x", MbLd(g_mb.sc468));
    Logging.Log("%s holdjob f=%d st=%u h2=%u dh2=%u ph2=%s ph1=%s own=%s added=%u r=%s push=%s fin2=%s act2=%s act1=%s lift=%s sc2=%s", kTag, frames,
                MbLd(g_mb.state), h2, h2 - g_run.h2Prev, p2, p1, ow, MbLd(g_mb.added), r, push, fin, act2, f.callsOk ? TriCh(G::CarryBoxActive()) : "-", lift, sc);
}

/* Add log: one line per H1 frame of an add (kind 1), read-only. frames = -1 outside a job (the gate refusal). */
void LogHoldAdd(const Frame& f, int frames) {
    G::HoldGateRaw hg;
    G::ReadHoldGate(f.o, &hg);
    const G::CarryState cs = G::ReadCarry(f.o);
    uint8_t e58 = 0, e59 = 0;
    const bool o58 = f.o.P && mem::Rd<uint8_t>(f.o.P + 0x1e58, e58), o59 = f.o.P && mem::Rd<uint8_t>(f.o.P + 0x1e59, e59);
    char lift[8] = "-", mode[8] = "-", n[8] = "-", cap[8] = "-", r[8] = "-", push[8] = "-", act2[4] = "-", b58[8] = "-", b59[8] = "-";
    if (hg.liftOk) snprintf(lift, sizeof lift, "%u", hg.lift);
    if (cs.ok) { snprintf(mode, sizeof mode, "%u", cs.mode); snprintf(n, sizeof n, "%d", cs.count); snprintf(cap, sizeof cap, "%d", cs.capacity); }
    if (MbLd(g_mb.lastRet) >= 0) snprintf(r, sizeof r, "%d", MbLd(g_mb.lastRet));
    if (MbLd(g_mb.pushOk) >= 0) snprintf(push, sizeof push, "%d", MbLd(g_mb.pushOk));
    if (MbLd(g_mb.act) >= 0) snprintf(act2, sizeof act2, "%d", MbLd(g_mb.act));
    if (o58) snprintf(b58, sizeof b58, "%u", e58);
    if (o59) snprintf(b59, sizeof b59, "%u", e59);
    Logging.Log("%s holdadd f=%d st=%u kind=%u lift=%s lser=0x%x lslot=0x%llx bser=0x%x bslot=0x%llx held=%d mode=%s n=%s cap=%s before=%u added=%u r=%s push=%s undone=%u act2=%s e58=%s e59=%s",
                kTag, frames, MbLd(g_mb.state), MbLd(g_mb.kind), lift, hg.lserOk ? hg.lser : kNoSerial, (unsigned long long)hg.lslot, MbLd(g_mb.bser),
                (unsigned long long)MbLd(g_mb.bslot), AddClassNow(hg, cs) == CarryClass::Held ? 1 : 0, mode, n, cap, g_run.carryBefore, MbLd(g_mb.added), r, push,
                MbLd(g_mb.undone), act2, b58, b59);
}
/* the line goes on for 30 frames after the job ended (state 3 or 5 reached) */
struct AddTail { bool on = false; uint64_t frame0 = 0, until = 0; };
AddTail g_addTail;
void ProbeHoldAddTail(const Frame& f) {
    if (!g_addTail.on) return;
    if (g_frame > g_addTail.until || g_run.step == Step::HoldJob) { g_addTail.on = false; return; }
    LogHoldAdd(f, (int)(g_frame - g_addTail.frame0));
}

/* Act on the real player, never the menu's preview actor. The equipment user's actor A (read from P + 0x480)
   must stand where PlayerStatus.CurrentPos says Link is; otherwise (or when its position cannot be read at actor + 0x2b4)
   the item action is refused before any call. */
constexpr const char* kMsgPlayerUnconfirmed = "Can't confirm the player.";
bool RealPlayerOk(const Frame& f) {
    float ap[3];
    if (!f.havePos || !G::ActorPos(f.o, ap)) return false;
    const float dx = ap[0] - f.pos[0], dy = ap[1] - f.pos[1], dz = ap[2] - f.pos[2];
    return dx * dx + dy * dy + dz * dz <= 25.0f;   /* within 5 units */
}

/* A hash of the player's equipment slots (state and handle of the six logged slots): "did the game react?" */
uint64_t SlotHash(const G::Objects& o) {
    uint64_t h = cmpcommon::kFnvOffset;
    for (int i = 0; i < G::kEqSlotCount; i++) {
        uint32_t st = 0;
        uint64_t hd = 0;
        const bool ok = G::ReadEqSlot(o, G::kEqSlots[i], &st, &hd);
        h = FnvU64(ok ? (((uint64_t)st << 32) ^ hd) : ~0ull, h);
    }
    return h;
}

/* The armor / equip check after an equip or unequip. */
bool EquipIndexIs(const G::Objects& o, int tab, int index, bool want) {
    G::TabInfo ti;
    if (!G::ReadTabInfo(o, tab, &ti)) return false;
    bool is;
    if (tab <= 3) { if (!ti.hasEquip) return false; is = ti.equip == index; }
    else { if (!ti.hasArmor) return false; is = ti.head == index || ti.upper == index || ti.bottom == index; }
    return is == want;
}

void StartItem(const Frame& f, uint32_t bit, uint64_t now) {
    const Command& c = g_run.cmd;
    if (!(kEnabledActions & bit)) { Finish("refused", "unknown", kMsgActionOff); return; }
    if (!c.hasItem) { Finish("error", nullptr, "Missing item."); return; }
    if (!c.hasBasedOn) { Finish("error", nullptr, "Missing basedOn."); return; }
    const uint64_t kh = FnvStr(c.item);
    if (cmpcommon::ItemStaleTracked(c.basedOn, g_seq, g_itemTrack.Find(kh))) { Finish("stale", nullptr, nullptr); return; }
    /* with the pouch menu open (and its gate holding) the action runs through the menu path */
    const bool menuPath = !f.inGameplay && kMenuEnabled && f.pouchOpen && f.menuBlocker == nullptr && f.callsOk;
    if (!f.inGameplay && !menuPath) {
        Finish("busy", (kMenuEnabled && f.pouchOpen && f.menuBlocker) ? f.menuBlocker : (f.blocker ? f.blocker : "unknown"), nullptr);
        return;
    }
    if (!f.callsOk || !f.o.P) { Finish("busy", "unknown", nullptr); return; }
    if (!RealPlayerOk(f)) { Finish("refused", "unknown", kMsgPlayerUnconfirmed); return; }
    ScanInventory(f);
    g_lastInvScanFrame = g_frame;
    const ScanItem* s = FindByKey(c.item);
    const cmpcommon::ItemNow nowv{s != nullptr, s ? ItemCount(s->f) : 0, s ? s->f.equipped : false, s ? s->held : 0};
    if (cmpcommon::ItemStale(c.basedOn, g_seq, g_itemTrack.Find(kh), nowv)) { Finish("stale", nullptr, nullptr); return; }
    if (bit == kActEat && s->energy) { Finish("refused", "not_edible", kMsgNotSupported); return; }   /* off in v1 */
    if (menuPath) {
        const MenuChoice mc = MenuPathFor(bit, s->f.tab, f.menu.page, s->ui.buttons.eat.actionId, s->ui.confirm.need);
        if (mc.path == MenuPath::Refuse) {
            Finish(StrEq(mc.reason, "in_menu") ? "busy" : "refused", mc.reason, mc.message);   /* busy / in_menu */
            return;
        }
    }
    if (!(s->predicted & bit)) {
        const Refusal r = RefuseForItem(bit, s->f, g_ctx);
        Finish("refused", r.reason, r.message);
        return;
    }
    if (bit == kActHold && !menuPath && !g_h2Installed) { Finish("refused", "unknown", kMsgHoldUnavailable); return; }   /* the box calls need H2 */
    /* the game would ask; the app asks the player and sends args.confirmed */
    if (bit == kActEat && s->ui.confirm.need && !c.confirmed) { Finish("refused", "needs_confirm", s->ui.confirm.text); return; }
    g_run.menu = menuPath;
    int n = 1;
    if (bit == kActHold) {
        if (c.hasCount) {
            if (!c.countValid || c.count < 1 || c.count > 5) { Finish("error", nullptr, "Bad count."); return; }
            n = (int)c.count;
        }
        const int freeUnits = ItemCount(s->f) - s->held;
        n = HoldUnits(n, g_carry.capacity, g_carry.count, freeUnits);
        if (n < 1) { Finish("refused", "hands_full", kMsgHandsFull); return; }
        if (menuPath) n = 1;   /* the game's Hold button adds one unit and switches the menu into its hold mode */
    }
    g_run.action = bit;
    g_run.tab = s->f.tab;
    g_run.index = s->f.index;
    CopyStr(g_run.name, sizeof g_run.name, s->f.name);
    CopyStr(g_run.key, sizeof g_run.key, s->key);
    g_run.equippedBefore = s->f.equipped;
    g_run.stockBefore = ItemCount(s->f);
    g_run.holdWanted = n;
    g_run.applied = false;
    g_run.tStart = now;
    g_run.lastFrame = g_frame;   /* the first call runs next frame, after a fresh re-read */
    g_run.step = Step::ItemStart;
    PLOG("%s act start action=%s tab=%d i=%d name=%s before=count:%d,equipped:%s,held:%d units=%d menu=%s", kTag, ActionName(bit), g_run.tab,
         g_run.index, g_run.name, g_run.stockBefore, Bit(s->f.equipped), s->held, n, Bit(menuPath));
}

/* Re-resolves the target by key (entries move when a tab is compacted). Null when it is gone or changed. */
const ScanItem* Resolve(const Frame& f) {
    ScanInventory(f);
    g_lastInvScanFrame = g_frame;
    const ScanItem* s = FindByKey(g_run.key);
    if (s && StrEq(s->f.name, g_run.name)) { g_run.tab = s->f.tab; g_run.index = s->f.index; return s; }
    return nullptr;
}

void FinishWith(const char* status, const char* reason, const char* message, const char* afterState) {
    PLOG("%s act %s tab=%d i=%d name=%s after_60f=%s result=%s", kTag, g_run.action ? ActionName(g_run.action) : "travel", g_run.tab, g_run.index, g_run.name,
         afterState ? afterState : "-", status);
    Finish(status, reason, message);
}

/* Eat log: the eat question terms before each eat */
void LogEatRule(const ScanItem* s) {
    char ty[16] = "-";
    if (s->f.tab == 6 && s->f.hasEffectType) snprintf(ty, sizeof ty, "0x%x", s->f.effectType);
    char cf[8] = "-";
    if (s->ui.confirm.need) snprintf(cf, sizeof cf, "%d", s->ui.confirm.labelId);
    Logging.Log("%s eatrule tab=%d i=%d name=%s life=%d max=%d break=%d type=%s variant=%s confirm=%s confirmed=%s", kTag, s->f.tab, s->f.index, s->f.name,
                g_ctx.lifeOk ? g_ctx.life : -1, g_ctx.maxOk ? g_ctx.maxLife : -1, g_ctx.breakOk ? g_ctx.breakLife : -1, ty, s->ui.confirm.variant, cf,
                Bit(g_run.cmd.confirmed));
}

/* ---- an item action with the pouch menu open (one H1 call sequence, no frame in between) ---- */
void MenuStart(const Frame& f, const ScanItem* s) {
    const G::Objects& o = f.o;
    const int page = f.menu.page;
    const uintptr_t S = f.menu.S;
    const MenuChoice mc = MenuPathFor(g_run.action, s->f.tab, page, s->ui.buttons.eat.actionId, s->ui.confirm.need);
    if (mc.path == MenuPath::Refuse) { FinishWith(StrEq(mc.reason, "in_menu") ? "busy" : "refused", mc.reason, mc.message, "-"); return; }
    g_run.path = mc.path;
    g_run.actionId = mc.actionId;
    g_run.page = page;
    g_run.cell = CellIndexFor(s->f.tab, s->f.index, g_tab[1].ok ? g_tab[1].rawCapacity : 0);
    g_run.carryBefore = g_carry.count;
    g_run.cellPtr = 0;
    g_run.ret = false;
    if (g_run.action == kActEat) LogEatRule(s);
    if (mc.path == MenuPath::Handler) {
        /* the cursor of the page in P is pointed at the target cell for the call and put back right after */
        if (!G::ReadCursor(o, page, &g_run.curBefore)) { FinishWith("busy", "unknown", nullptr, "cursor"); return; }
        G::WriteCursor(o, page, g_run.cell);
        g_run.ret = G::DispatchAction(S, mc.actionId);
        G::WriteCursor(o, page, g_run.curBefore);
        G::ReadCursor(o, page, &g_run.curRestored);
    } else {
        /* the same calls as the menu-free path, nothing on screen; the player-side sync after the menu closes */
        switch (g_run.action) {
        case kActEquip: g_run.ret = G::EquipFromPouch(o, g_run.tab, g_run.index); g_closeSync.act = "equip"; break;
        case kActUnequip: g_run.ret = G::UnequipTab(o, g_run.tab, g_run.index) != 0; g_closeSync.needApply = true; g_closeSync.act = "unequip"; break;
        case kActDrop:
            g_closeSync.act = "drop";
            if (g_run.equippedBefore) {
                G::UnequipTab(o, g_run.tab, g_run.index);
                g_closeSync.needApply = true;
                g_closeSync.pending = true;
                g_run.step = Step::MenuDropRemove;   /* the remove call next frame */
                PLOG("%s mo act=drop tab=%d i=%d page=%d visible=0 path=silent step=unequip", kTag, g_run.tab, g_run.index, page);
                return;
            }
            g_run.ret = G::RemoveByKind(o, g_run.tab, g_run.index) != 0;
            break;
        case kActEat: {
            g_run.ret = G::UseItem(o, g_run.tab, g_run.index);
            G::WriteEatKind(o, -1);
            if (TabOnPage(g_run.tab, page)) {   /* the eat question was answered in the app: patch the visible cell as the handler's tail does */
                G::TabInfo ti;
                ItemFields it;
                bool empty = false;
                int n = 0;
                if (G::ReadTabInfo(o, g_run.tab, &ti) && G::ReadEntry(o, g_run.tab, g_run.index, ti, false, &it, &empty) && !empty && it.hasStock) {
                    if (g_run.tab == 5) {
                        int32_t r1[16], r2[16];
                        const int n1 = G::ReadCarryRing(o, r1, 16), n2 = G::ReadCarryRing2(o, r2, 16);
                        n = it.stock - RingOccurrences(r1, n1, g_run.index) - RingOccurrences(r2, n2, g_run.index);
                    } else {
                        const ActorFacts af = LookupActor(o, it.name, 6);
                        n = (af.hasStack && af.stack) ? it.stock : 0;
                    }
                }
                g_run.cellPtr = G::FindCell(S, g_run.cell);
                if (g_run.cellPtr) { if (n >= 1) G::CellSetCount(g_run.cellPtr, n); else G::CellClear(g_run.cellPtr); }
            }
            break;
        }
        default: FinishWith("refused", "unknown", nullptr, "-"); return;
        }
        if (g_run.action != kActEat) g_closeSync.pending = true;
    }
    PLOG("%s mo act=%s tab=%d i=%d page=%d visible=%s path=%s id=%d cell=0x%llx cur=%d/%d ret=%s stock=%d", kTag, ActionName(g_run.action), g_run.tab, g_run.index,
         page, Bit(TabOnPage(g_run.tab, page)), mc.path == MenuPath::Handler ? "handler" : "silent", mc.actionId, (unsigned long long)g_run.cellPtr, g_run.curBefore,
         g_run.curRestored, Bit(g_run.ret), g_run.stockBefore);
    g_run.verifyAt = g_frame + 2;
    g_run.step = Step::MenuVerify;
}

/* The checks of a menu-open action, 2 frames later (the result does not wait for the menu to close). */
void MenuVerify(const Frame& f) {
    const G::Objects& o = f.o;
    G::TabInfo ti;
    ItemFields it;
    bool empty = false;
    const bool readable = G::ReadTabInfo(o, g_run.tab, &ti) && G::ReadEntry(o, g_run.tab, g_run.index, ti, false, &it, &empty);
    const bool same = readable && !empty && StrEq(it.name, g_run.name);
    bool ok = false;
    const char* state = "-";
    switch (g_run.action) {
    case kActEquip: ok = EquipIndexIs(o, g_run.tab, g_run.index, true); state = ok ? "equipped" : "not equipped"; break;
    case kActUnequip: ok = EquipIndexIs(o, g_run.tab, g_run.index, false); state = ok ? "unequipped" : "still equipped"; break;
    case kActDrop: ok = readable && !same; state = ok ? "gone" : "still there"; break;
    case kActEat: {
        const int32_t stock = readable ? (same ? (it.hasStock ? it.stock : g_run.stockBefore) : 0) : g_run.stockBefore;
        ok = stock < g_run.stockBefore;
        state = ok ? "consumed" : "not consumed";
        break;
    }
    case kActHold: {
        const G::CarryState cs = G::ReadCarry(o);
        ok = cs.ok && cs.count > g_run.carryBefore;
        state = ok ? "held" : "not held";
        break;
    }
    default: break;
    }
    int32_t cur = -1;
    if (g_run.page >= 0) G::ReadCursor(o, g_run.page, &cur);
    PLOG("%s mo after +2 cell=0x%llx cur=%d stock=%d equip=%d", kTag, (unsigned long long)g_run.cellPtr, cur, readable && same && it.hasStock ? it.stock : -1,
         ti.hasEquip ? ti.equip : -1);
    if (ok) FinishWith("done", nullptr, nullptr, state);
    else FinishWith("refused", "unknown", g_run.action == kActEquip || g_run.action == kActUnequip ? kMsgNotChanged : kMsgItemNotChanged, state);
}

/* the player-side sync of the silent menu actions, on the first frames in gameplay after the menu closed. */
void StepCloseSync(const Frame& f) {
    if (!g_closeSync.pending || !f.inGameplay || !f.o.P) return;
    if (!g_closeSync.armed) {
        g_closeSync.armed = true;
        g_closeSync.frame = g_frame;
        g_closeSync.slotHash = SlotHash(f.o);
        return;
    }
    const uint64_t at = g_closeSync.needApply ? g_closeSync.frame + 1 : g_closeSync.frame + 30;   /* unequip: next frame; equip: after 30 */
    if (g_frame < at) return;
    const bool same = SlotHash(f.o) == g_closeSync.slotHash;
    bool sync = false;
    if (g_closeSync.needApply || same) {
        const uint32_t r = G::ApplyEquipmentToPlayer(f.o);
        PLOG("%s step fn=PouchModel_ApplyEquipmentToPlayer P=0x%llx ret=%u", kTag, (unsigned long long)f.o.P, r);
        sync = true;
    }
    PLOG("%s mo close act=%s sync=%s verify=%s", kTag, g_closeSync.act, Bit(sync), same ? "slots unchanged" : "slots changed");
    g_closeSync = CloseSync{};
}

/* ---- pins and stamps through the game's own store setters (gameplay only, one write per frame, then read back) ---- */
bool PinSlotType(const G::Objects& o, uint32_t arr, int i, G::Handle* e, uint32_t* type) {
    return G::IconSlot(o, arr, i, e) && G::GetStringHash(o, type, e, hash::Type);
}
void StartPin(const Frame& f, bool place, uint64_t now) {
    const Command& c = g_run.cmd;
    const G::Objects& o = f.o;
    if (!kPinsEnabled) { Finish("refused", "unknown", kMsgPinsReadOnly); return; }
    if (f.blocker) { Finish("busy", f.blocker, nullptr); return; }   /* never with the map, pouch or another menu open */
    if (!f.callsOk || !o.S) { Finish("busy", "unknown", nullptr); return; }
    g_run.tStart = now;
    g_run.pinRemove = !place;
    G::Handle e;
    uint32_t t = 0;
    if (place) {
        if (!c.hasX || !c.hasZ || !InMapBounds(c.x, c.z)) { Finish("error", nullptr, "Bad position."); return; }
        const char* icon = c.hasIcon ? c.icon : "pin";
        Layer want = c.hasLayer ? LayerFromName(c.layer) : Layer::Unknown;
        if (want == Layer::Unknown) want = f.havePos ? LayerFromGameId(G::MapLayerId(f.pos, true)) : Layer::Surface;
        if (want == Layer::Unknown) want = Layer::Surface;
        g_run.pinPos[0] = (float)c.x; g_run.pinPos[2] = (float)c.z; g_run.pinPos[1] = 0;
        const uint32_t stampType = StampTypeFromIcon(icon);
        int colour = PinColourFromIcon(icon);
        if (stampType) {
            const int n = G::IconLength(o, hash::StampData);
            if (n < 0) { Finish("busy", "unknown", "The map is not ready."); return; }
            int slot = -1;
            for (int i = 0; i < n && i < 512 && slot < 0; i++)
                if (PinSlotType(o, hash::StampData, i, &e, &t) && t == hash::Invalid) slot = i;   /* the menu's own scan */
            if (slot < 0) { Finish("refused", "pin_limit", kMsgStampFull); return; }
            G::IconSlot(o, hash::StampData, slot, &e);
            const float xz[2] = {g_run.pinPos[0], g_run.pinPos[2]};
            g_run.pinStamp = true; g_run.pinSlot = slot; g_run.pinType = stampType; g_run.pinLayerHash = StampLayerHash(want);
            G::SetStringHash(o, &e, hash::Type, stampType);
            G::SetVec2(o, &e, hash::Pos, xz);
            G::SetStringHash(o, &e, hash::Layer, g_run.pinLayerHash);
            PLOG("%s act stamp_place slot=%d type=0x%x x=%lld z=%lld layer=0x%x", kTag, slot, stampType, X10(xz[0]), X10(xz[1]), g_run.pinLayerHash);
        } else if (colour >= -1) {
            uint32_t types[6] = {};
            bool ok[6] = {};
            for (int i = 0; i < 6; i++) ok[i] = PinSlotType(o, hash::MapPinData, i, &e, &types[i]);
            if (colour == -1) {   /* "pin": the first colour no slot holds */
                for (int cidx = 0; cidx < 6 && colour < 0; cidx++) {
                    bool used = false;
                    for (int i = 0; i < 6; i++) if (ok[i] && types[i] == PinColourHash(cidx)) used = true;
                    if (!used) colour = cidx;
                }
                if (colour < 0) { Finish("refused", "pin_limit", kMsgPinFull); return; }
            }
            if (!ok[colour]) { Finish("busy", "unknown", "The map is not ready."); return; }
            int movedFrom = -1;   /* old saves: the colour in another slot (the game's MapPin_FindSlotByColor, read here) */
            for (int i = 0; i < 6; i++) if (i != colour && ok[i] && types[i] == PinColourHash(colour)) movedFrom = i;
            /* the height decides the layer (pins have no layer field); check it with the game's own test before writing */
            float p[3] = {g_run.pinPos[0], PinDefaultY(want), g_run.pinPos[2]};
            float pl[3] = {p[0], 0, p[2]}, pm[3] = {p[0], -800, p[2]}, ps[3] = {p[0], 2500, p[2]}, pp[3] = {p[0], 0, p[2]};
            float w[3];
            const bool wOk = G::WorldPos660(o, w);
            if (wOk) pp[1] = w[1];
            char yp[16] = "-";
            if (wOk) snprintf(yp, sizeof yp, "%u", G::MapLayerId(pp, false));
            Logging.Log("%s pinlayer x=%lld z=%lld y0=%u ym800=%u y2500=%u yplayer=%s", kTag, X10(p[0]), X10(p[2]), G::MapLayerId(pl, false), G::MapLayerId(pm, false),
                        G::MapLayerId(ps, false), yp);
            uint32_t chk = G::MapLayerId(p, false);
            if (chk != LayerGameId(want) && wOk && f.havePos && LayerFromGameId(G::MapLayerId(f.pos, true)) == want) {
                p[1] = w[1];
                chk = G::MapLayerId(p, false);
            }
            if (chk != LayerGameId(want)) { Finish("refused", "unknown", kMsgPinThere); return; }
            if (movedFrom >= 0 && G::IconSlot(o, hash::MapPinData, movedFrom, &e)) G::SetStringHash(o, &e, hash::Type, hash::Invalid);
            if (!G::IconSlot(o, hash::MapPinData, colour, &e)) { Finish("busy", "unknown", "The map is not ready."); return; }
            g_run.pinStamp = false; g_run.pinSlot = colour; g_run.pinType = PinColourHash(colour);
            g_run.pinPos[1] = p[1];
            G::SetStringHash(o, &e, hash::Type, g_run.pinType);
            G::SetVec3(o, &e, hash::Pos, p);
            G::SetBool(o, &e, kPinHeightValid, false);
            PLOG("%s act pin_place colour=%d slot=%d moved_from=%d y=%lld layerchk=%u", kTag, colour, colour, movedFrom, X10(p[1]), chk);
        } else {
            Finish("refused", "unknown", kMsgBadIcon);
            return;
        }
    } else {
        if (!c.hasPin) { Finish("error", nullptr, "Missing pin."); return; }
        if (cmpcommon::StartsWith(c.pin, "death") || cmpcommon::StartsWith(c.pin, "challenge:") || cmpcommon::StartsWith(c.pin, "medallion:")) {
            Finish("refused", "unknown", kMsgFixedMarker);
            return;
        }
        const bool stamp = cmpcommon::StartsWith(c.pin, "stamp:");
        const uint32_t arr = stamp ? hash::StampData : hash::MapPinData;
        const int n = stamp ? G::IconLength(o, arr) : 6;
        int found = -1;
        char id[96];
        for (int i = 0; i < n && i < 512 && found < 0; i++) {
            if (!PinSlotType(o, arr, i, &e, &t) || t == hash::Invalid) continue;
            if (stamp) {
                float xz[2];
                if (!G::GetVec2(o, xz, &e, hash::Pos)) continue;
                const char* nm = StampName(t);
                char hx[12];
                if (!nm) { snprintf(hx, sizeof hx, "%08x", t); nm = hx; }
                StampId(nm, xz[0], xz[1], id, sizeof id);
            } else {
                float p[3];
                if (!G::GetVec3(o, p, &e, hash::Pos)) continue;
                PinId(t, p[0], p[2], id, sizeof id);
            }
            if (StrEq(id, c.pin)) found = i;
        }
        if (found < 0) { Finish("stale", nullptr, nullptr); return; }
        G::IconSlot(o, arr, found, &e);
        G::SetStringHash(o, &e, hash::Type, hash::Invalid);   /* the popup's Delete */
        g_run.pinStamp = stamp; g_run.pinSlot = found;
        PLOG("%s act %s slot=%d", kTag, stamp ? "stamp_remove" : "pin_remove", found);
    }
    g_run.action = 0;
    g_run.lastFrame = g_frame;
    g_run.step = Step::PinVerify;
}
void PinVerify(const Frame& f) {
    const G::Objects& o = f.o;
    G::Handle e;
    uint32_t t = 0;
    const uint32_t arr = g_run.pinStamp ? hash::StampData : hash::MapPinData;
    const bool rd = PinSlotType(o, arr, g_run.pinSlot, &e, &t);
    bool ok;
    if (g_run.pinRemove) ok = rd && t == hash::Invalid;
    else if (g_run.pinStamp) {
        float xz[2] = {};
        uint32_t ly = 0;
        ok = rd && t == g_run.pinType && G::GetVec2(o, xz, &e, hash::Pos) && G::GetStringHash(o, &ly, &e, hash::Layer) && ly == g_run.pinLayerHash &&
             xz[0] - g_run.pinPos[0] < 0.5f && g_run.pinPos[0] - xz[0] < 0.5f && xz[1] - g_run.pinPos[2] < 0.5f && g_run.pinPos[2] - xz[1] < 0.5f;
    } else {
        float p[3] = {};
        ok = rd && t == g_run.pinType && G::GetVec3(o, p, &e, hash::Pos) && p[0] - g_run.pinPos[0] < 0.5f && g_run.pinPos[0] - p[0] < 0.5f;
    }
    PLOG("%s act %s slot=%d after=0x%x result=%s", kTag, g_run.pinRemove ? (g_run.pinStamp ? "stamp_remove" : "pin_remove") : (g_run.pinStamp ? "stamp_place" : "pin_place"),
         g_run.pinSlot, t, ok ? "done" : "refused");
    g_lastMapScanFrame = ~0ull;
    if (ok) Finish("done", nullptr, nullptr);
    else Finish("refused", "unknown", "The game did not change the map.");
}

/* ---- one H1 frame of an add to the carry Link already holds. H2 does the pouch work (and the undo); H1 reads the mailbox, the lifter and
   the carry fields (plain reads) and never makes a box call. ---- */
void StepHoldAdd(const Frame& f, uint32_t st, int fr, int frDone) {
    const G::Objects& o = f.o;
    G::HoldGateRaw hg;
    G::ReadHoldGate(o, &hg);
    const G::CarryState cs = G::ReadCarry(o);
    const uint32_t added = MbLd(g_mb.added);
    if (fr <= 400) LogHoldAdd(f, fr);
    if (!g_run.thrLogged && MbLd(g_mb.h2tag)) {
        g_run.thrLogged = true;
        Logging.Log("%s holdthr h1=0x%llx h2=0x%llx", kTag, (unsigned long long)ThreadObj(), (unsigned long long)MbLd(g_mb.h2tag));
    }
    g_run.h2Prev = MbLd(g_mb.h2count);
    const CarryClass cls = AddClassNow(hg, cs);
    const bool rose = cs.ok && (uint32_t)cs.count == (uint32_t)g_run.carryBefore + added;
    const AddJob step = AddJobStep(st, fr, frDone, MbLd(g_mb.h2count) != g_run.h2At, (int)added, MbLd(g_mb.pushOk), cls, rose);
    auto ended = [&]() {   /* the log line goes on for 30 frames */
        g_addTail.on = true;
        g_addTail.frame0 = g_run.frame0;
        g_addTail.until = g_frame + 30;
        MbSt(g_mb.state, kMbIdle);
    };
    switch (step) {
    case AddJob::Wait: return;
    case AddJob::NoH2:   /* H2 did not run (loading); take the request back before it starts */
        if (MbCas(kMbPosted, kMbIdle)) FinishWith("busy", "loading", nullptr, "H2 not running");
        return;
    case AddJob::NoneAdded: {
        PLOG("%s step fn=Pouch_CarryAdd P=0x%llx tab=5 index=%d flag=1 added=0 of %d last_ret=%d held=%d (in H2)", kTag, (unsigned long long)o.P, g_run.index,
             g_run.holdWanted, MbLd(g_mb.lastRet), MbLd(g_mb.held));
        const AddVerdict v = AddNoneAdded(MbLd(g_mb.held), cls);
        ended();
        FinishWith("refused", v.reason, v.message, "none added");
        return;
    }
    case AddJob::Ended:   /* the game's carry end returns the lists itself; nothing to undo */
        ended();
        FinishWith("refused", "unknown", kMsgItemsAway, "carry ended");
        return;
    case AddJob::Success: {
        PLOG("%s step fn=Pouch_CarryAdd P=0x%llx tab=5 index=%d flag=1 added=%u of %d last_ret=%d (in H2)", kTag, (unsigned long long)o.P, g_run.index, added,
             g_run.holdWanted, MbLd(g_mb.lastRet));
        PLOG("%s step fn=Pouch_PushCarryToBox P=0x%llx flag=1 ret=%d (in H2)", kTag, (unsigned long long)o.P, MbLd(g_mb.pushOk));
        PLOG("%s act hold check count=%d (before %d, added %u) mode=%u kind=add done_at=%d", kTag, cs.count, g_run.carryBefore, added, cs.mode, frDone);
        LogHoldBox();
        ended();
        char msg[24];
        const char* m = nullptr;
        if ((int)added < g_run.holdWanted) { snprintf(msg, sizeof msg, "Held %u.", added); m = msg; }
        FinishWith("done", nullptr, m, "lifting");
        return;
    }
    case AddJob::UndoStuck:
    case AddJob::UndoNoPush:
    case AddJob::UndoNoCount:
        if (!MbCas(st, kMbCancelPosted)) return;   /* H2 moved on in between: look again next frame */
        g_run.cancelWhy = (uint8_t)step;
        PLOG("%s step post undo why=%d added=%u (Pouch_CarryRemoveIndex P=0x%llx tab=5 index=%d flag=1 once per unit, run by H2)", kTag, (int)step, added,
             (unsigned long long)o.P, g_run.index);
        return;
    case AddJob::Finish: {
        const AddJob why = (AddJob)g_run.cancelWhy;
        const char* detail = why == AddJob::UndoNoPush ? "box push failed" : why == AddJob::UndoStuck ? "H2 stuck" : "count did not rise";
        ended();
        FinishWith("refused", "unknown", kMsgAddFailed, detail);
        return;
    }
    }
}

void StepItem(const Frame& f, uint64_t now) {
    if (g_frame == g_run.lastFrame) return;   /* one step per frame */
    const G::Objects& o = f.o;
    const uint64_t limit = g_run.step == Step::HoldJob ? 30000 : kItemTimeoutMs;   /* the hold watch counts frames */
    if (ElapsedMs(g_run.tStart, now) > limit) {
        if (g_run.step == Step::HoldJob) MbAbort();   /* H2 runs a cancel if the job got that far; the box calls never run here */
        FinishWith("timeout", nullptr, nullptr, "timeout");
        return;
    }
    if (!f.callsOk || !o.P) return;   /* wait; the time limit above ends the wait */
    switch (g_run.step) {
    case Step::ItemStart: {
        if (g_run.menu) {
            if (!(f.pouchOpen && f.menuBlocker == nullptr)) { FinishWith("busy", f.pouchOpen && f.menuBlocker ? f.menuBlocker : (f.blocker ? f.blocker : "unknown"), nullptr, "-"); return; }
        } else if (f.blocker) { FinishWith("busy", f.blocker, nullptr, "-"); return; }
        if (!RealPlayerOk(f)) { FinishWith("refused", "unknown", kMsgPlayerUnconfirmed, "-"); return; }
        const ScanItem* s = Resolve(f);
        if (!s || !(s->predicted & g_run.action)) {
            if (!s) { FinishWith("stale", nullptr, nullptr, "-"); return; }
            const Refusal r = RefuseForItem(g_run.action, s->f, g_ctx);
            FinishWith("refused", r.reason, r.message, "-");
            return;
        }
        g_run.lastFrame = g_frame;
        if (g_run.menu) { MenuStart(f, s); return; }
        switch (g_run.action) {
        case kActEquip: {
            g_run.slotHash = SlotHash(o);
            const bool ok = G::EquipFromPouch(o, g_run.tab, g_run.index);
            PLOG("%s step fn=PouchModel_EquipFromPouch P=0x%llx tab=%d index=%d layout=-1 ret=%d", kTag, (unsigned long long)o.P, g_run.tab,
                 g_run.index, ok ? 1 : 0);
            if (!ok) { FinishWith("refused", "cannot_equip", nullptr, "-"); return; }
            g_run.frame0 = g_frame;
            g_run.verifyAt = g_frame + 60;
            g_run.step = Step::EquipWait;
            break;
        }
        case kActUnequip:
        case kActDrop: {
            if (g_run.action == kActDrop && !g_run.equippedBefore) {   /* nothing to unequip: remove directly, next frame */
                g_run.step = Step::DropRemove;
                return;
            }
            const uint64_t r = G::UnequipTab(o, g_run.tab, g_run.index);
            PLOG("%s step fn=PouchModel_UnequipTab P=0x%llx tab=%d index=%d layout=-1 flag5=0 clear=1 ret=0x%llx", kTag,
                 (unsigned long long)o.P, g_run.tab, g_run.index, (unsigned long long)r);
            g_run.step = Step::ApplyNext;
            break;
        }
        case kActHold: {
            G::HoldGateRaw hg;
            G::ReadHoldGate(o, &hg);
            const Tri lifting = hg.liftOk ? (LifterLifting(hg.lift) ? Tri::True : Tri::False) : Tri::Unknown;
            const Tri crouch = IsCrouching(hg.verbOk, hg.verb, hg.e50Ok, hg.e50);
            int kind = 0, units = g_run.holdWanted, before = 0;
            if (lifting == Tri::True) {
                /* Link lifts. The carry box: add to it; anything else: refuse */
                const G::CarryState cs = G::ReadCarry(o);
                if (!cs.ok || !hg.lserOk || !MbBoxFresh()) { FinishWith("refused", "unknown", kMsgCannotHold, "gate"); return; }
                const CarryClass cls = ClassifyCarry(hg.lift, hg.lser, hg.lslot, MbLd(g_mb.bser), MbLd(g_mb.bslot), cs.mode, cs.count);
                const int room = cs.capacity - cs.count;
                const AddVerdict v = AddGate(cls, room, crouch);
                if (!v.go) {
                    LogHoldAdd(f, -1);
                    FinishWith("refused", v.reason, v.message, "gate");
                    return;
                }
                units = AddUnits(g_run.holdWanted, room, ItemCount(s->f) - s->held);
                if (units < 1) { FinishWith("refused", "hands_full", kMsgHandsFull, "gate"); return; }
                kind = 1;
                before = cs.count;
            } else {
                /* refuse instead of trying when Link cannot grab now */
                const Tri g4 = hg.b00Ok ? ((hg.b00 & 0x10) ? Tri::True : Tri::False) : Tri::Unknown;
                const char* why = HoldGateRefusal(lifting, crouch, hg.g1, g4);
                if (why) {
                    LogHoldGate(f, -1);
                    FinishWith("refused", "unknown", why, "gate");
                    return;
                }
            }
            /* post the request; H2 adds the units and pushes at an actor-phase-free moment */
            g_run.carryBefore = g_carry.count;
            if (kind == 1) g_run.carryBefore = before;
            if (!MbPost(g_run.index, units, kind, before)) { FinishWith("busy", "unknown", nullptr, "mailbox"); return; }
            g_run.holdKind = kind;
            g_run.holdWanted = units;
            g_run.h2At = g_run.h2Prev = MbLd(g_mb.h2count);
            g_run.frame0 = g_frame;
            g_run.frameDone = 0;
            g_run.cancelWhy = 0;
            g_run.thrLogged = false;
            PLOG("%s step post %s tab=5 index=%d units=%d (to H2)", kTag, kind ? "hold_add" : "hold", g_run.index, units);
            g_run.step = Step::HoldJob;
            return;
        }
        case kActEat: {
            G::StatusRaw sr;
            G::ReadStatus(o, f.havePs ? &f.ps : nullptr, &sr);
            g_run.lifeBefore = sr.life ? sr.lifeV : -1;
            g_run.staminaBefore = sr.stamina ? sr.staminaV : -1.0f;
            g_run.extraBefore = sr.extra ? sr.extraV : -1;
            g_run.extraStaminaBefore = sr.extraStamina ? sr.extraStaminaV : -1.0f;
            g_run.buffOnly = IsBuffOnlyDish(s->f, s->f.hasEffectType ? G::FoodEffectIndex(o, s->f.effectType) : -1);
            LogEatRule(s);
            g_run.eatSwap = g_eatMode == 2;
            int32_t oldOwner = 0, reqId = 0;
            if (g_run.eatSwap) {   /* the owner-id swap */
                if (!G::ReadEatOwner(o, &oldOwner) || !G::ReadPlayerRequestId(o, &reqId)) { FinishWith("refused", "unknown", kMsgItemNotChanged, "-"); return; }
                G::WriteEatOwner(o, reqId);
            }
            const bool ok = G::UseItem(o, g_run.tab, g_run.index);
            PLOG("%s step fn=Pouch_UseItem P=0x%llx tab=%d index=%d swap=%d ret=%d", kTag, (unsigned long long)o.P, g_run.tab, g_run.index,
                 g_run.eatSwap ? 1 : 0, ok ? 1 : 0);
            if (g_run.eatSwap) G::WriteEatOwner(o, oldOwner);   /* the posts copy the id immediately: restoring is safe */
            G::WriteEatKind(o, -1);   /* so the next menu open does not replay an eat animation */
            g_run.verifyAt = g_frame + 60;
            g_run.step = Step::EatVerify;
            break;
        }
        default: FinishWith("error", nullptr, "Unknown action.", "-"); return;
        }
        return;
    }
    case Step::EquipWait: {
        if (g_frame == g_run.frame0 + 2) PLOG("%s step eqslot_after_2f hash=0x%llx before=0x%llx", kTag, (unsigned long long)SlotHash(o), (unsigned long long)g_run.slotHash);
        if (g_frame >= g_run.frame0 + 30 && !g_run.applied && g_run.tab != 2) {
            g_run.applied = true;
            if (SlotHash(o) == g_run.slotHash) {   /* the new item's actor is not being created: the game's own sync */
                const uint32_t r = G::ApplyEquipmentToPlayer(o);
                PLOG("%s step fn=PouchModel_ApplyEquipmentToPlayer P=0x%llx ret=%u", kTag, (unsigned long long)o.P, r);
                g_run.verifyAt = g_frame + 30 > g_run.verifyAt ? g_frame + 30 : g_run.verifyAt;
            } else {
                PLOG("%s step apply skipped (the slot state changed by itself)", kTag);
            }
        }
        if (g_frame >= g_run.verifyAt) {
            const bool ok = EquipIndexIs(o, g_run.tab, g_run.index, true);
            if (ok) FinishWith("done", nullptr, nullptr, "equipped");
            else FinishWith("refused", "unknown", kMsgNotChanged, "not equipped");
        }
        return;
    }
    case Step::ApplyNext: {
        const uint32_t r = G::ApplyEquipmentToPlayer(o);
        PLOG("%s step fn=PouchModel_ApplyEquipmentToPlayer P=0x%llx ret=%u", kTag, (unsigned long long)o.P, r);
        g_run.lastFrame = g_frame;
        if (g_run.action == kActDrop) { g_run.step = Step::DropRemove; return; }
        g_run.verifyAt = g_frame + 60;
        g_run.step = Step::Verify;
        return;
    }
    case Step::DropRemove: {
        const ScanItem* s = Resolve(f);
        if (!s) { FinishWith("stale", nullptr, nullptr, "-"); return; }
        if (!(s->predicted & kActDrop)) { const Refusal r = RefuseForItem(kActDrop, s->f, g_ctx); FinishWith("refused", r.reason, r.message, "-"); return; }
        const uint64_t r = G::RemoveByKind(o, g_run.tab, g_run.index);
        PLOG("%s step fn=PouchModel_RemoveByKind P=0x%llx kind=%d index=%d compact=0 mode=3 arg=0 ret=0x%llx player=%lld,%lld,%lld", kTag,
             (unsigned long long)o.P, g_run.tab, g_run.index, (unsigned long long)r, X10(f.pos[0]), X10(f.pos[1]), X10(f.pos[2]));
        g_run.lastFrame = g_frame;
        g_run.verifyAt = g_frame + 10;
        g_run.step = Step::Verify;
        return;
    }
    case Step::Verify: {
        if (g_frame < g_run.verifyAt) return;
        if (g_run.action == kActUnequip) {
            if (EquipIndexIs(o, g_run.tab, g_run.index, false)) FinishWith("done", nullptr, nullptr, "unequipped");
            else FinishWith("refused", "unknown", kMsgNotChanged, "still equipped");
            return;
        }
        /* drop: the cell is empty or holds another item */
        G::TabInfo ti;
        ItemFields it;
        bool empty = false;
        const bool readable = G::ReadTabInfo(o, g_run.tab, &ti) && G::ReadEntry(o, g_run.tab, g_run.index, ti, false, &it, &empty);
        const bool gone = readable && (empty || !StrEq(it.name, g_run.name));
        if (gone) FinishWith("done", nullptr, nullptr, "gone");
        else FinishWith("refused", "unknown", kMsgItemNotChanged, readable ? "still there" : "unreadable");
        return;
    }
    case Step::HoldJob: {
        /* H2 does the pouch work; H1 reads the mailbox and the lifter (plain field reads), never a box call */
        g_run.lastFrame = g_frame;
        const uint32_t st = MbLd(g_mb.state);
        const int fr = (int)(g_frame - g_run.frame0);
        if (st == kMbDone && g_run.frameDone == 0) {
            g_run.frameDone = g_frame;
            PLOG("%s step fn=Pouch_CarryAdd P=0x%llx tab=5 index=%d flag=1 added=%u of %d last_ret=%d (in H2)", kTag, (unsigned long long)o.P, g_run.index,
                 MbLd(g_mb.added), g_run.holdWanted, MbLd(g_mb.lastRet));
            PLOG("%s step fn=Pouch_PushCarryToBox P=0x%llx flag=1 ret=%d (in H2)", kTag, (unsigned long long)o.P, MbLd(g_mb.pushOk));
        }
        const int frDone = (st == kMbDone && g_run.frameDone) ? (int)(g_frame - g_run.frameDone) : 0;
        if (g_run.holdKind == 1) { StepHoldAdd(f, st, fr, frDone); return; }
        G::HoldGateRaw hg;
        G::ReadHoldGate(o, &hg);
        const bool lifting = hg.liftOk && LifterLifting(hg.lift);
        const uint32_t added = MbLd(g_mb.added);
        if (fr <= 400) LogHoldJob(f, fr);
        if (!g_run.thrLogged && MbLd(g_mb.h2tag)) {
            g_run.thrLogged = true;
            Logging.Log("%s holdthr h1=0x%llx h2=0x%llx", kTag, (unsigned long long)ThreadObj(), (unsigned long long)MbLd(g_mb.h2tag));
        }
        if (st == kMbDone && frDone <= 90) LogHoldGate(f, frDone);
        g_run.h2Prev = MbLd(g_mb.h2count);
        const HoldJob jobStep = HoldJobStep(st, fr, frDone, MbLd(g_mb.h2count) != g_run.h2At, (int)added, MbLd(g_mb.pushOk), lifting);
        switch (jobStep) {
        case HoldJob::Wait: return;
        case HoldJob::NoH2:   /* H2 did not run (loading); take the request back before it starts */
            if (MbCas(kMbPosted, kMbIdle)) FinishWith("busy", "loading", nullptr, "H2 not running");
            return;
        case HoldJob::Lifted: {
            const G::CarryState cs = G::ReadCarry(o);
            PLOG("%s act hold check count=%d (before %d, added %u) mode=%u lifted_at=%d", kTag, cs.count, g_run.carryBefore, added, cs.mode, frDone);
            LogHoldBox();
            MbSt(g_mb.state, kMbIdle);
            char msg[24];
            const char* m = nullptr;
            if ((int)added < g_run.holdWanted) { snprintf(msg, sizeof msg, "Held %u.", added); m = msg; }
            FinishWith("done", nullptr, m, "lifting");
            return;
        }
        case HoldJob::CancelNoAdd:
        case HoldJob::CancelNoPush:
        case HoldJob::CancelNoLift:
        case HoldJob::CancelStuck: {
            LogHoldGate(f, frDone);
            LogHoldBox();
            if (!MbCas(st, kMbCancelPosted)) return;   /* H2 moved on in between: look again next frame */
            g_run.cancelWhy = (uint8_t)jobStep;
            PLOG("%s step post cancel why=%d (Pouch_CancelCarry P=0x%llx flag=0, run by H2)", kTag, (int)jobStep, (unsigned long long)o.P);
            return;
        }
        case HoldJob::Finish: {
            MbSt(g_mb.state, kMbIdle);
            const HoldJob why = (HoldJob)g_run.cancelWhy;
            if (why == HoldJob::CancelNoAdd) { FinishWith("refused", "hands_full", kMsgHandsFull, "no unit added"); return; }
            const char* detail = why == HoldJob::CancelNoPush ? "box push failed" : why == HoldJob::CancelStuck ? "H2 stuck" : "no lift 90 frames after the push";
            FinishWith("refused", "unknown", kMsgHoldNotStarted, detail);
            return;
        }
        }
        return;
    }
    case Step::MenuDropRemove: {
        const uint64_t r = G::RemoveByKind(o, g_run.tab, g_run.index);
        g_run.ret = r != 0;
        PLOG("%s mo act=drop tab=%d i=%d page=%d visible=0 path=silent id=3 cell=0x0 cur=0/0 ret=%s stock=%d", kTag, g_run.tab, g_run.index, g_run.page, Bit(g_run.ret),
             g_run.stockBefore);
        g_run.lastFrame = g_frame;
        g_run.verifyAt = g_frame + 2;
        g_run.step = Step::MenuVerify;
        return;
    }
    case Step::MenuVerify:
        if (g_frame < g_run.verifyAt) return;
        MenuVerify(f);
        return;
    case Step::PinVerify:
        PinVerify(f);
        return;
    case Step::EatVerify: {
        if (g_frame < g_run.verifyAt) return;
        G::StatusRaw sr;
        G::ReadStatus(o, f.havePs ? &f.ps : nullptr, &sr);
        ItemFields it;
        G::TabInfo ti;
        bool empty = false;
        int32_t stock = 0;
        const bool readable = G::ReadTabInfo(o, g_run.tab, &ti) && G::ReadEntry(o, g_run.tab, g_run.index, ti, false, &it, &empty);
        if (readable) stock = (empty || !StrEq(it.name, g_run.name)) ? 0 : (it.hasStock ? it.stock : g_run.stockBefore);
        const bool consumed = readable && stock < g_run.stockBefore;
        const bool risen = (sr.life && g_run.lifeBefore >= 0 && sr.lifeV > g_run.lifeBefore) ||
                           (sr.stamina && g_run.staminaBefore >= 0 && sr.staminaV > g_run.staminaBefore) ||
                           (sr.extra && g_run.extraBefore >= 0 && sr.extraV > g_run.extraBefore) ||
                           (sr.extraStamina && g_run.extraStaminaBefore >= 0 && sr.extraStaminaV > g_run.extraStaminaBefore);
        PLOG("%s act eat check stock=%d->%d life=%d->%d risen=%d eatMode=%d", kTag, g_run.stockBefore, stock, g_run.lifeBefore,
             sr.life ? sr.lifeV : -1, risen ? 1 : 0, g_eatMode);
        if (!consumed) { FinishWith("refused", "unknown", kMsgItemNotChanged, "not consumed"); return; }
        if (risen) { FinishWith("done", nullptr, nullptr, "effect seen"); return; }
        if (g_run.buffOnly) { FinishWith("done", nullptr, nullptr, "buff dish, unit taken"); return; }   /* no mode switch */
        g_eatMode = 2;   /* consumed, nothing changed: the next eat in this session uses the owner-id swap */
        FinishWith("done", nullptr, "Eaten, no effect seen.", "no effect");
        return;
    }
    default: return;
    }
}

void StartTravel(const Frame& f, uint64_t now) {
    const Command& c = g_run.cmd;
    if (!kTravelEnabled) { Finish("refused", "unknown", kMsgActionOff); return; }
    if (!c.hasPoint) { Finish("error", nullptr, "Missing point."); return; }
    if (!c.hasBasedOn) { Finish("error", nullptr, "Missing basedOn."); return; }
    if (c.basedOn < 0 || (uint64_t)c.basedOn > g_seq) { Finish("stale", nullptr, nullptr); return; }
    /* fresh read of the place list: the id must be a known travel point (type 6 or 8) */
    int idx = -1;
    if (f.callsOk) {
        ScanMap(f);
        g_lastMapScanFrame = g_frame;
        for (int i = 0; i < g_placeN; i++)
            if (IsTravelPlace(g_places[i]) && StrEq(g_places[i].id, c.point)) { idx = i; break; }
    }
    const uint64_t kh = FnvStr(c.point);
    const Tri unl = idx >= 0 ? PlaceUnlocked(g_places[idx]) : Tri::Unknown;
    if (idx >= 0 && cmpcommon::PointStale(c.basedOn, g_seq, g_pointTrack, kh, unl)) { Finish("stale", nullptr, nullptr); return; }
    TravelInputs t = TravelCommon(f);
    t.pointKnown = idx >= 0;
    t.unlocked = unl;
    if (!f.callsOk && !f.blocker) t.gameplayBlocker = "unknown";
    const Verdict v = TravelPrecheck(t, false);
    if (v.status) { Finish(v.status, v.reason, v.message); return; }
    if (!StartPosName(g_places[idx].type, g_places[idx].id, g_run.startPos, sizeof g_run.startPos)) { Finish("error", nullptr, "Unknown point."); return; }
    g_run.warpMgr = G::SceneManager(f.o, G::off::IdWarpMgr, G::off::TypeKeyWarpMgr);
    if (!g_run.warpMgr) { Finish("busy", "unknown", nullptr); return; }
    G::WarpToLocation(g_run.warpMgr, g_run.startPos);
    PLOG("%s warp request name=%s mgr=0x%llx", kTag, g_run.startPos, (unsigned long long)g_run.warpMgr);
    g_run.action = 0;
    g_run.tStart = now;
    g_run.frame0 = g_frame;
    g_run.step = Step::TravelWatch;
}

void StepTravel(const Frame& f, uint64_t now) {
    const uint64_t since = g_frame - g_run.frame0;
    const bool started = f.o.EM && (f.evList != 0 || (f.evFlags & kEventRequestBit) != 0);
    if (since <= 180)   /* every frame for 180 frames */
        PLOG("%s warp after f=%llu event=%s loading=%s pos=%lld,%lld,%lld", kTag, (unsigned long long)since, Bit(started), TriCh(f.terms.loading),
             X10(f.pos[0]), X10(f.pos[1]), X10(f.pos[2]));
    if (g_run.step == Step::TravelWatch) {
        if (started || g_load.Active() || f.terms.loading == Tri::True) { g_run.step = Step::TravelLoad; g_run.tStart = now; return; }
        if (since >= kWarpStartFrames && ElapsedMs(g_run.tStart, now) > kTravelStartTimeoutMs) {
            FinishWith("timeout", nullptr, kMsgTravelNotStarted, "not started");
        }
        return;
    }
    /* TravelLoad: done once the player is back in gameplay after the warp ran */
    if (since >= 30 && f.inGameplay && !g_load.Active()) { FinishWith("done", nullptr, nullptr, "arrived"); return; }
    if (ElapsedMs(g_run.tStart, now) > kTravelDoneTimeoutMs) FinishWith("timeout", nullptr, nullptr, "load too long");
}

void HandleMessage(const Frame& f, uint64_t now, size_t size) {
    Command c;
    if (!cmpcommon::ParseCommand(g_cmdBuf, size, &c)) {
        PLOG("%s dropped a message that is not a JSON object (%u bytes)", kTag, (unsigned)size);
        return;
    }
    if (StrEq(c.type, "hello")) { g_fullPending = true; return; }
    if (!StrEq(c.type, "command")) return;

    if (g_run.step != Step::Idle || g_closeSync.armed) { Reply(c, "busy", nullptr, "Another action is running."); return; }
    cmpcommon::WriteAck(g_rw, c);
    cmpcommon::glue::PushSmall(g_rw);
    g_run = Run{};
    g_run.cmd = c;
    if (!c.hasAction) { Finish("error", nullptr, "Malformed command."); return; }
    if (StrEq(c.action, "pin_place") || StrEq(c.action, "pin_remove")) { StartPin(f, StrEq(c.action, "pin_place"), now); return; }
    if (StrEq(c.action, "travel")) { StartTravel(f, now); return; }
    const uint32_t bit = ActionBit(c.action);
    if (!bit) { Finish("error", nullptr, "Unknown action."); return; }
    StartItem(f, bit, now);
}

/* ================================================================== log lines */
uint64_t g_lastGateHash = ~0ull;

void ProbeGateChange(const Frame& f) {
    const uint64_t h = FnvU64((uint64_t)f.terms.event | ((uint64_t)f.terms.loading << 2) | ((uint64_t)f.terms.menu << 4) |
                                  ((uint64_t)f.terms.restrict << 6) | ((uint64_t)f.inGameplay << 8) | ((uint64_t)f.terms.playerOk << 9),
                              cmpcommon::kFnvOffset);
    if (h == g_lastGateHash) return;
    g_lastGateHash = h;
    Logging.Log("%s gate change event=%s loading=%s menu=%s restrict=%s ingame=%s menuby=%s", kTag, TriCh(f.terms.event), TriCh(f.terms.loading),
                TriCh(f.terms.menu), TriCh(f.terms.restrict), Bit(f.inGameplay), f.menuBy);
}

/* Menu, map and hold log lines (read-only; module values and a few reads). */
DbgLineGate g_dbgMo, g_dbgTabs, g_dbgMap16, g_dbgHold;
uint64_t g_deadLog = 0, g_questLog = 0, g_templeLog = 0;
uint64_t g_caveLog[kMaxPlaces];
bool g_caveLogInit = false;
void ProbeParity(const Frame& f, uint64_t now) {
    if (!f.callsOk) return;
    /* the menu gate, once a second while the pouch is open and on change */
    if (f.pouchOpen) {
        const G::MenuRaw& m = f.menu;
        uint64_t h = FnvU64((uint64_t)m.page | ((uint64_t)m.lock << 8) | ((uint64_t)m.popupOpen << 12) | ((uint64_t)m.carry << 16) | ((uint64_t)m.take << 20) |
                                ((uint64_t)m.back << 24) | ((uint64_t)(f.menuBlocker == nullptr) << 28) | ((uint64_t)m.st16e << 32) | ((uint64_t)m.s308 << 40) | ((uint64_t)m.s6c0 << 44),
                            FnvStr(f.menuOther, cmpcommon::kFnvOffset));
        if (g_dbgMo.Due(h, now, g_freq)) {
            char ti[16] = "-";
            if (m.textInOk) snprintf(ti, sizeof ti, "%lld", X1000(m.textIn));
            Logging.Log("%s mo gate S=0x%llx vt=%s st=%u/%d page=%d p18c=%u cur=%d lock=%s/%s win=%u textin=%s carry=%s take=%s back=%s grid=0x%llx other=%s s308=%s s6c0=%s ok=%s", kTag,
                        (unsigned long long)m.S, Bit(m.vtOk), m.st16e, (int)m.st16d, m.page, m.p18c, m.curOk ? m.cur : -1, TriCh(m.lock), TriCh(m.popupFlag),
                        m.popupState, ti, TriCh(m.carry), TriCh(m.take), TriCh(m.back), (unsigned long long)m.gridHolder, f.menuOther, TriCh(m.s308), TriCh(m.s6c0), Bit(f.menuBlocker == nullptr));
        }
    }
    /* once a second while the game's carry mode is on (also during a real menu hold) */
    if (g_run.step != Step::HoldJob) {
        const G::CarryState cs = G::ReadCarry(f.o);
        if (cs.ok && cs.mode == 1 && g_dbgHold.Due(0, now, g_freq)) { LogHoldGate(f, -1); LogHoldBox(); }
    }
    /* hidden tabs (change only, at most once a second) */
    uint32_t valid = 0, pages = 0;
    for (int t = 0; t < kPouchTabsWithPower; t++) if (g_tabValid[t] == Tri::True) valid |= 1u << t;
    for (int c = 0; c < kTabCount; c++) if (CategoryVisible(c, g_tabValid) == Tri::True) pages |= 1u << PageOfTab(c);
    if (g_dbgTabs.Due(((uint64_t)valid << 16) | pages, now, ~0ull >> 1))
        Logging.Log("%s tabs valid=0x%x pages=0x%x", kTag, valid, pages | (1u << kPageSystem));
    /* interior */
    const uint64_t ih = FnvStr(g_in.stem, FnvU64((uint64_t)g_in.mini, cmpcommon::kFnvOffset));
    if (g_in.interior ? g_dbgMap16.Due(ih, now, g_freq) : g_dbgMap16.Due(ih, now, ~0ull >> 1)) {
        float w[3];
        char mp[48] = "-", raw[48] = "-", cur[48] = "-", ly[8] = "-";
        if (g_in.hasMapPos) {
            snprintf(mp, sizeof mp, "%lld,%lld,%lld", X10(g_in.mapPos[0]), X10(g_in.mapPos[1]), X10(g_in.mapPos[2]));
            snprintf(ly, sizeof ly, "%u", G::MapLayerId(g_in.mapPos, false));
        }
        if (G::WorldPos660(f.o, w)) snprintf(raw, sizeof raw, "%lld,%lld,%lld", X10(w[0]), X10(w[1]), X10(w[2]));
        if (f.havePos) snprintf(cur, sizeof cur, "%lld,%lld,%lld", X10(f.pos[0]), X10(f.pos[1]), X10(f.pos[2]));
        Logging.Log("%s t=%llu map16 interior=%s mm=%s stage=%s stem=%s mappos=%s layer=%s raw=%s cur=%s", kTag, (unsigned long long)((Cnt() - g_t0) / g_freq),
                    Bit(g_in.interior), TriCh(g_in.mini), g_in.stage[0] ? g_in.stage : "-", g_in.stem[0] ? g_in.stem : "-", mp, ly, raw, cur);
    }
    /* markers, caves and temples, on change of the last map scan */
    const uint64_t dh = FnvU64((uint64_t)g_dead.valid, cmpcommon::Fnv1a(g_dead.pos, sizeof g_dead.pos, cmpcommon::kFnvOffset));
    if (dh != g_deadLog) {
        g_deadLog = dh;
        Logging.Log("%s dead valid=%s pos=%lld,%lld,%lld layer=%s", kTag, TriCh(g_dead.valid), X10(g_dead.pos[0]), X10(g_dead.pos[1]), X10(g_dead.pos[2]),
                    g_deadLayer ? g_deadLayer : "-");
    }
    uint64_t qh = cmpcommon::kFnvOffset;
    for (int i = 0; i < g_questN; i++) qh = FnvU64((uint64_t)g_quests[i].shown, cmpcommon::Fnv1a(g_quests[i].pos, sizeof g_quests[i].pos, qh));
    if (qh != g_questLog) {
        g_questLog = qh;
        for (int i = 0; i < g_questN; i++)
            Logging.Log("%s quest tracked=- kind=- id=- i=%d disp=%s pos=%lld,%lld,%lld layer=%s", kTag, i, TriCh(g_quests[i].shown), X10(g_quests[i].pos[0]),
                        X10(g_quests[i].pos[1]), X10(g_quests[i].pos[2]), g_questLayer[i] ? g_questLayer[i] : "-");
    }
    if (!g_caveLogInit) { g_caveLogInit = true; for (int i = 0; i < kMaxPlaces; i++) g_caveLog[i] = 0; }
    uint64_t th = cmpcommon::kFnvOffset;
    for (int i = 0; i < g_placeN; i++) {
        const PlaceState& p = g_places[i];
        if (p.cave) {
            const uint64_t ch = FnvU64((uint64_t)p.visit | ((uint64_t)p.gem << 4), FnvStr(p.id, cmpcommon::kFnvOffset)) | 1;
            if (g_caveLog[i] != ch) {
                g_caveLog[i] = ch;
                Logging.Log("%s cave i=%d name=%s type=%u visited=%s gem=%s", kTag, i, p.id, p.type, TriCh(p.visit), TriCh(p.gem));
            }
        }
        if (p.temple >= 0) th = FnvU64((uint64_t)p.step | ((uint64_t)p.visit << 32) | ((uint64_t)p.templeMap << 36) | ((uint64_t)p.travelOk << 40) | ((uint64_t)p.recH << 44), th);
    }
    if (th != g_templeLog) {
        g_templeLog = th;
        for (int i = 0; i < g_placeN; i++) {
            const PlaceState& p = g_places[i];
            if (p.temple < 0) continue;
            char st[16] = "-", rec[48] = "-";
            if (p.stepOk) snprintf(st, sizeof st, "0x%08x", p.step);
            if (p.recOk) snprintf(rec, sizeof rec, "0x%x/%d/%s", p.recH, p.recK, TriCh(p.travelOk));
            const TempleInfo& ti = kTemples[p.temple];
            Logging.Log("%s temple %s visited=%s step=%s state=%s complete=%s getmap=%s rec=%d warp=%s openwarp=%s inside=-", kTag, ti.label, TriCh(p.visit), st,
                        p.templeState ? p.templeState : "-", p.stepOk ? Bit(p.step == kStepComplete) : "-", TriCh(p.templeMap), ti.mgrIndex, rec,
                        ti.openWarpFlat ? TriCh(G::FlatFlag(f.o, ti.openWarpFlat)) : "-");
        }
    }
}



/* ---- read-only entry hooks around the hold start. CarryBox_Refresh keeps its x0 (the box component
   for the holdbox line); the two hot actor-sleep functions log only calls on the carry box actor B. At most 1500 lines. ---- */
struct HoldHookEntry { const char* name; uintptr_t off; bool boxOnly; };
const HoldHookEntry kHoldHooks[] = {
    {"CarryBox_Refresh", off::CarryBoxRefresh, false},
    {"CarryBox_WakeForContents", off::CarryBoxWakeForContents, false},
    {"Actor_RequestSleep", off::ActorRequestSleep, true},
    {"Actor_ClearSleepRequest", off::ActorClearSleepRequest, true},
    {"Pouch_SleepCarryBoxIfEmpty", off::PouchSleepCarryBoxIfEmpty, false},
    {"ExecutePlayerCarry_Enter", off::ExecutePlayerCarryEnter, false},
    {"Lifter_StartLift", off::LifterStartLift, false},
    {"Pouch_CommitCarry", off::PouchCommitCarry, false},
    {"Pouch_CarryRemoveIndex", off::PouchCarryRemoveIndex, false},   /* The undo of an add */
};
constexpr int kHoldHookCount = (int)(sizeof kHoldHooks / sizeof kHoldHooks[0]);
int g_holdHookLines = 0;
void HoldHookCall(int i, RegCtx* ctx) {
    const uintptr_t x0 = (uintptr_t)ctx->X[0];
    if (i == 0) g_holdComp = x0;
    if (kHoldHooks[i].boxOnly) {
        const uintptr_t comp = g_holdComp;
        const uintptr_t B = comp ? mem::Ptr(comp + 0x18) : 0;
        if (!B || x0 != B) return;
    }
    if (g_holdHookLines >= 1500) return;
    g_holdHookLines++;
    Logging.Log("%s call fn=%s x0=0x%llx x1=0x%llx x2=0x%llx caller=0x%llx", kTag, kHoldHooks[i].name, (unsigned long long)x0, (unsigned long long)ctx->X[1],
                (unsigned long long)ctx->X[2], (unsigned long long)cmpcommon::hook::CallerOffset((uintptr_t)ctx->X[30]));
}
template <int I>
struct HoldHook : public ::exl::hook::impl::InlineHook<HoldHook<I>> {
    static void Callback(RegCtx* ctx) { HoldHookCall(I, ctx); }
};
template <int I>
void TryHoldHook() {
    const HoldHookEntry& e = kHoldHooks[I];
    if (cmpcommon::hook::g_hooksInstalled >= cmpcommon::hook::kHookPoolLimit - 1) { Logging.Log("%s hook skipped (%s: hook pool full)", kTag, e.name); return; }
    if (!cmpcommon::hook::FirstInsnRelocatable(e.off)) { Logging.Log("%s hook skipped (%s: first instruction is PC-relative or unreadable)", kTag, e.name); return; }
    HoldHook<I>::InstallAtOffset(e.off);
    cmpcommon::hook::g_hooksInstalled++;
    Logging.Log("%s hook installed (%s)", kTag, e.name);
}
template <size_t... I>
void InstallHoldHooks(std::index_sequence<I...>) { (TryHoldHook<(int)I>(), ...); }

/* ---- H2, an entry hook on ActorSysJob_Calc (off 0x3bc580), run once per actor-system frame on the actor job thread, where the actor
   phase byte is 0. The hold's box calls run here, from the mailbox. It touches nothing but the mailbox and the game's own calls: no log, no Client,
   no memory-map cache (that belongs to H1), no allocation. With no request it only reads the lifter. ---- */
/* read the lifter and, while Link lifts, the carry box entry; publish the entry. Only at actor phase 0. */
void H2Peek(uintptr_t P, G::H2Carry* c) {
    G::H2ReadCarry(P, c);
    if (!c->boxAsked) return;
    MbSt(g_mb.bser, c->bser);
    MbSt(g_mb.bslot, c->bslot);
    MbSt(g_mb.bgen, MbLd(g_mb.bgen) + 1);
}
void H2Work(uint32_t st) {
    MbSt(g_mb.h2count, MbLd(g_mb.h2count) + 1);
    if (!MbLd(g_mb.h2tag)) MbSt(g_mb.h2tag, ThreadObj());
    uint8_t ph = 0;
    const bool phOk = G::H2Phase(&ph);
    MbSt(g_mb.phase, phOk ? (uint32_t)ph : 0xffu);
    const uintptr_t P = G::H2Pouch();
    if (!phOk || !P) return;
    G::Objects o;
    o.P = P;
    G::H2Carry bc;
    if (ph == 0) H2Peek(P, &bc);
    const H2Plan plan = H2Decide(st, ph, (int)MbLd(g_mb.added), (int)MbLd(g_mb.units), MbLd(g_mb.lastRet), (int)MbLd(g_mb.kind), MbLd(g_mb.held),
                                 (int)MbLd(g_mb.undone));
    bool read = plan.act == H2Act::None && st == kMbDone;   /* the reads of H1's decisions stay fresh while the job is Done */
    switch (plan.act) {
    case H2Act::Add: {
        const bool ok = G::CarryAdd(o, (int)MbLd(g_mb.index));
        MbSt(g_mb.lastRet, ok ? 1 : 0);
        if (ok) MbSt(g_mb.added, MbLd(g_mb.added) + 1);
        read = true;
        break;
    }
    case H2Act::Push: {
        MbSt(g_mb.pushOk, (int32_t)(G::PushCarryToBox(o) & 1));
        if (MbLd(g_mb.kind) == 0) G::H2SetCarryMode(P);   /* the carry mode; an add leaves the mode alone (already 1) */
        read = true;
        break;
    }
    case H2Act::Cancel:
        G::CancelCarry(o);
        break;
    case H2Act::Check:   /* carryHeld with H2's own reads */
        MbSt(g_mb.held, ClassifyCarry(bc.lift, bc.lser, bc.lslot, bc.bser, bc.bslot, bc.mode, bc.n) == CarryClass::Held ? 1 : 0);
        break;
    case H2Act::Undo:    /* remove one unit this action added */
        G::CarryRemoveIndex(P, (int)MbLd(g_mb.index));
        MbSt(g_mb.undone, MbLd(g_mb.undone) + 1);
        break;
    case H2Act::None:
        break;
    }
    if (read) {
        MbSt(g_mb.fin, G::CarryCreationFinished(o) == Tri::True ? 1 : 0);
        MbSt(g_mb.act, G::CarryBoxActive() == Tri::True ? 1 : 0);
        uint8_t sc = 0;
        if (G::H2SceneSys468(&sc)) MbSt(g_mb.sc468, (uint32_t)sc);
    }
    if (plan.next != st) MbCas(st, plan.next);
}
struct ActorJobHook : public ::exl::hook::impl::InlineHook<ActorJobHook> {
    static void Callback(RegCtx*) {
        const uint32_t st = MbLd(g_mb.state);
        if (__builtin_expect(st == kMbIdle, 1)) {   /* keep the box entry fresh for H1 while Link lifts (reads only) */
            uint8_t ph = 0;
            const uintptr_t P = G::H2Pouch();
            G::H2Carry bc;
            if (P && G::H2Phase(&ph) && ph == 0) H2Peek(P, &bc);
            return;
        }
        H2Work(st);
    }
};
void InstallActorJobHook() {
    if (cmpcommon::hook::g_hooksInstalled >= cmpcommon::hook::kHookPoolLimit - 1) { Logging.Log("%s hook skipped (ActorSysJob_Calc: hook pool full)", kTag); return; }
    if (!cmpcommon::hook::FirstInsnRelocatable(off::ActorSysJobCalc)) { Logging.Log("%s hook skipped (ActorSysJob_Calc: first instruction is PC-relative or unreadable)", kTag); return; }
    ActorJobHook::InstallAtOffset(off::ActorSysJobCalc);
    cmpcommon::hook::g_hooksInstalled++;
    g_h2Installed = true;
    Logging.Log("%s hook2 installed (ActorSysJob_Calc)", kTag);
}

/* ================================================================== hooks */
HOOK_DEFINE_INLINE(FrameStart) {
    static void Callback(exl::hook::InlineFloatCtx* ctx);
};

void FrameStart::Callback(exl::hook::InlineFloatCtx*) {
    if (!g_active || g_inHook) return;
    g_inHook = true;
    mem::NewFrame();
    g_frame++;
    const uint64_t now = Cnt();
    Frame& f = g_f;
    f = Frame{};
    G::ReadObjects(f.o);

    /* 1. The player and the load tracker, before anything else (every frame, also while an action runs). */
    f.havePs = f.o.E && f.o.A && G::PlayerStatus(f.o, &f.ps);
    f.havePos = f.havePs && G::PlayerPos(f.o, &f.ps, f.pos);
    f.haveDir = f.havePs && G::PlayerDir(f.o, &f.ps, f.dir);
    f.jumped = f.havePos && g_prevPosValid &&
               cmpcommon::PositionJumped(g_prevPos[0], g_prevPos[1], g_prevPos[2], f.pos[0], f.pos[1], f.pos[2], kJumpUnits);
    f.actorChanged = f.o.A != 0 && f.o.A != g_prevActor;   /* includes the first appearance */
    if (f.jumped || f.actorChanged)
        PLOG("%s jump from=%lld,%lld,%lld to=%lld,%lld,%lld actor_changed=%s", kTag, X10(g_prevPos[0]), X10(g_prevPos[1]), X10(g_prevPos[2]),
             X10(f.pos[0]), X10(f.pos[1]), X10(f.pos[2]), Bit(f.actorChanged));
    g_prevPosValid = f.havePos;
    if (f.havePos) { g_prevPos[0] = f.pos[0]; g_prevPos[1] = f.pos[1]; g_prevPos[2] = f.pos[2]; }
    g_prevActor = f.o.A;
    if (f.jumped || f.actorChanged) g_holdComp = 0;   /* the box component is re-captured after a load */
    g_load.Update({f.havePs && f.havePos, f.actorChanged, f.jumped});

    /* 2. The gate terms. */
    EvaluateGates(f);

    /* 3. The loading event follows the loading term. */
    const bool loadingNow = f.terms.loading == Tri::True;
    if (loadingNow && !g_loadingSent) {
        g_loadingSent = true;
        PLOG("%s load active=1", kTag);
        cmpcommon::WriteLoadingEvent(g_rw, true);
        cmpcommon::glue::PushSmall(g_rw);
    } else if (!loadingNow && g_loadingSent && f.terms.loading == Tri::False) {
        g_loadingSent = false;
        g_afterLoad = true;
        PLOG("%s load active=0", kTag);
        cmpcommon::WriteLoadingEvent(g_rw, false);
        cmpcommon::glue::PushSmall(g_rw);
    }
    if (g_afterLoad && f.inGameplay) { g_afterLoad = false; g_fullPending = true; }

    /* 4. One PopCommand per frame. */
    uint32_t clients = g_clients;
    const size_t size = cmpcommon::glue::PopCommand(kTag, g_cmdBuf, sizeof g_cmdBuf, &clients);
    g_clients = clients;

    MbTrackBox();
    /* advance a running action first, so a new command in this frame sees an up-to-date state */
    if (g_run.step == Step::TravelWatch || g_run.step == Step::TravelLoad) StepTravel(f, now);
    else if (g_run.step != Step::Idle) StepItem(f, now);
    else StepCloseSync(f);
    if (size > 0) HandleMessage(f, now, size);

    ProbeGateChange(f);
    ProbeParity(f, now);
    ProbeHoldAddTail(f);

    /* also pushes while the pouch menu is open */
    const bool mayPush = f.inGameplay || (kPushOnCallsOk && f.callsOk) || (f.pouchOpen && f.callsOk);
    if (g_clients != 0 && mayPush) BuildAndPush(f, now);
    g_inHook = false;
}

}  // namespace

extern "C" void exl_main(void* x0, void* x1) {
    (void)x0; (void)x1;
    const auto& m = exl::util::GetMainModuleInfo();
    mem::SetBase(m.m_Total.m_Start);
    /* The build check comes before anything else: the build ID, then the entry words of every function the module
       calls. Any mismatch: no hooks, no service session, no game call. */
    if (!G::BuildIdMatches()) {
        Logging.Log("%s refused: build mismatch", kTag);
        Logging.Log("%s mismatch detail: build_id=0", kTag);
        return;
    }
    const int bad = G::FirstEntryMismatch();
    if (bad >= 0) {
        Logging.Log("%s refused: build mismatch", kTag);
        Logging.Log("%s mismatch detail: build_id=1 entry=%s", kTag, EntryRowName(bad));
        return;
    }
    if (!HashSelfTest()) {   /* a broken Murmur3 copy would read the wrong members silently */
        Logging.Log("%s refused: hash self-test", kTag);
        return;
    }
    uint32_t version = 0;
    if (!cmpcommon::glue::Start(kTag, kProgramId, kHello, sizeof kHello - 1, &version)) return;
    g_freq = Frq();
    g_t0 = Cnt();
    g_itemTrack.Clear();
    g_pointTrack.Clear();
    exl::hook::Initialize();   /* only now: nothing at all is set up on a wrong build or without the service */
    Logging.Log("%s active: build ok, service v%u, travel=%d enabled=0x%x menu=%d pins=%d", kTag, version,
                kTravelEnabled ? 1 : 0, kEnabledActions, kMenuEnabled ? 1 : 0, kPinsEnabled ? 1 : 0);

    FrameStart::InstallAtOffset(off::FrameBody);
    cmpcommon::hook::g_hooksInstalled++;
    Logging.Log("%s hook1 installed", kTag);
    InstallActorJobHook();   /* functional, so before the read-only hooks: they are the ones skipped when the pool is full */
    InstallHoldHooks(std::make_index_sequence<kHoldHookCount>());
    g_active = true;
}

extern "C" NORETURN void exl_exception_entry() {
    EXL_ABORT("Default exception handler called!");
}
