// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* TotK 1.4.3 companion module: game memory reads and game function calls. Device only.
   All offsets are from main's load base. Every pointer is checked against the memory map before use.
   Names: "S" = the GameData store, "P" = the pouch model (pouch logic and pause-menu list model in one object),
   "SYS" = scene system, "EM" = event manager, "UI" = UI system, "H0" = data holder (Location / ActorInfo tables),
   "W" = world holder, "E" = the player's equipment user, "A" = the player actor. */
#pragma once

#include <cstddef>
#include <cstdint>

#include "logic.hpp"

namespace totkcmp::game {

/* ---- offsets. Image offsets from main's load base. ---- */
namespace off {
/* hook site and build check */
constexpr uintptr_t FrameBody = 0x2daa20;             /* H1: the Framework's per-frame body (virtual method) */

/* global pointer variables (u64 in .bss; zero until the object exists) */
constexpr uintptr_t GameDataStore = 0x3ad66b0;        /* S: first argument of every Gmd_* call */
constexpr uintptr_t PouchModel = 0x3a81678;           /* P (size 0x1fda8) */
constexpr uintptr_t SceneSystem = 0x3add238;          /* SYS */
constexpr uintptr_t EventManager = 0x3ada558;         /* EM: +0x58 event list holder (0 = none), +0xa8 u32 bit 11 busy, bit 14 request issued */
constexpr uintptr_t UiSystem = 0x3acf960;             /* UI: +8 u32 screen count, +0x10 screen pointer array */
constexpr uintptr_t DataHolder = 0x3a6f678;           /* H0: +0x20 Location table, +0x60 ActorInfo table */
constexpr uintptr_t WorldHolder = 0x3a82e70;          /* W: +0x658 flag bits, +0x660 floats (a position, L), +0x5d0 -> map grid owner */
constexpr uintptr_t FoodEffectNameTable = 0x364eb78;  /* 72 pointers to effect name strings (index = enum) */

/* Gmd_* accessors. All: bool in the low bit of w0 */
constexpr uintptr_t GmdGetStruct = 0x3cffe8;          /* bool f(S, Handle* out, uint structHash) */
constexpr uintptr_t GmdGetStructAt = 0xb3bdd0;        /* bool f(S, Handle* out, uint structHash, int index) */
constexpr uintptr_t GmdGetMember = 0x16fac0;          /* bool f(S, Handle* out, const Handle* parent, uint memberHash) */
constexpr uintptr_t GmdGetElement = 0x282ed8;         /* bool f(S, Handle* out, const Handle* parent, uint arrayMemberHash, int index) */
constexpr uintptr_t GmdGetArrayLength = 0x9ef600;     /* bool f(S, int* out, const Handle* parent, uint arrayMemberHash): the capacity */
constexpr uintptr_t GmdGetS32 = 0x19f9d4;             /* bool f(S, int* out, const Handle* h, uint memberHash) */
constexpr uintptr_t GmdGetBool = 0x1b02f8;            /* bool f(S, u8* out, const Handle* h, uint memberHash) */
constexpr uintptr_t GmdGetF32 = 0x6e044c;             /* bool f(S, float* out, const Handle* h, uint memberHash) */
constexpr uintptr_t GmdGetVec3 = 0x5462c0;            /* bool f(S, float out[3], const Handle* h, uint memberHash) */
constexpr uintptr_t GmdGetVec2 = 0x2aa72e4;            /* bool f(S, float out[2], const Handle* h, uint memberHash): {x, z} */
constexpr uintptr_t GmdGetString = 0x6e8e88;          /* bool f(S, const char** out, const Handle* h, uint memberHash) */
constexpr uintptr_t GmdGetStringHash = 0x735698;      /* bool f(S, uint* out, const Handle* h, uint memberHash) */
constexpr uintptr_t GmdGetBoolFlag = 0x4561c;         /* bool f(S, u8* out, uint flagHash) */
constexpr uintptr_t GmdGetU64 = 0x982c78;             /* bool f(S, u64* out, const Handle*, uint hash) */
constexpr uintptr_t Murmur3Hash32 = 0x7d4310;         /* uint f(const char*, uint seed = 0): the game's own hash (hash self-check only) */

/* scene managers and gates */
constexpr uintptr_t SceneComponentTableGet = 0x89f9b0;   /* void* f(void* sys, int id): 0 on failure */
constexpr uintptr_t TypeKeyLoadingPauseMgr = 0xc1ed98;   /* void* f(): id 0x1d */
constexpr uintptr_t TypeKeyGameSafetyMgr = 0xc1e62c;     /* void* f(): id 0x2f */
constexpr uintptr_t TypeKeyWarpMgr = 0xc1e574;           /* void* f(): id 0x20 */
constexpr int IdLoadingPauseMgr = 0x1d, IdGameSafetyMgr = 0x2f, IdWarpMgr = 0x20;
constexpr uintptr_t EventMgrIsEventActive = 0xd779e4;    /* bool f(void* em, bool onlyPlaying) */
constexpr uintptr_t UiSystemFindScreen = 0x1fe8640;      /* void* f(void* ui, uint nameHash): the screen or 0 */
constexpr uintptr_t UiScreenIsOpenOrBusy = 0x28ff698;    /* bool f(void* screen): reads s8 at screen + 0x16d */
constexpr uintptr_t UiScreenIsOpening = 0x28ff680;       /* bool f(void* screen): reads u8 at screen + 0x16e */
constexpr uintptr_t SystemFlag4fe69c14 = 0xcfee20;       /* bool f(): best guess "pouch/pause menu is open" (measured) */
constexpr uintptr_t GameSafetyIsRestricted = 0x1fa8c88;  /* checked only (build check); the gate reads the u16 itself */

/* map */
constexpr uintptr_t MapLayerFromPosition = 0x401ad0;     /* uint f(const float pos[3], bool force): 2 depths, 1 surface, 0 sky */

/* actor info */
constexpr uintptr_t ActorInfoFind = 0x63307c;            /* void* f(void* table, const char* const* nameRef) */

/* pouch */
constexpr uintptr_t PouchModelGetTabHandle = 0xd61a80;   /* Handle* f(void* P, uint tab) */
constexpr uintptr_t PouchModelEquipFromPouch = 0x20a1128;   /* bool f(void* P, uint tab, int index, uint layout): layout -1 = current */
constexpr uintptr_t PouchModelUnequipTab = 0x20a9a28;    /* ulong f(void* P, uint tab, uint index, uint layout, u8 flag5, u8 clear) */
constexpr uintptr_t PouchModelApplyEquipmentToPlayer = 0xd97dac;   /* uint f(void* P): the game's "sync equipment index" node */
constexpr uintptr_t PouchModelRemoveByKind = 0x20a5028;  /* ulong f(void* P, uint kind, uint index, uint compact, int mode, int arg) */
constexpr uintptr_t PouchUseItem = 0x20af148;            /* bool f(void* P, int tab, int index) */
constexpr uintptr_t PouchCarryAdd = 0x20b0040;           /* bool f(void* P, uint tab, uint index, uint flag) */
constexpr uintptr_t PouchCancelCarry = 0x209c8f0;        /* bool f(void* P, ulong flag) */
constexpr uintptr_t PouchCarryRemoveIndex = 0x20b02b4;   /* uint f(void* P, uint tab, uint index, ulong updateBox): the undo of one CarryAdd */
constexpr uintptr_t PlayerGetCarryBoxEntry = 0x4cf044;   /* void* f(void): the box's actor-entry (slot u64 +8, serial u32 +0x10), H2 only */

/* travel */
constexpr uintptr_t WarpMgrWarpToLocation = 0x1fd1700;   /* void f(void* mgr, const char* const* namePtr) */

constexpr uintptr_t GmdGetEnumFlag = 0xba1924;           /* bool f(S, u32* out, uint flagHash): no handle */

constexpr uintptr_t ActionGetPlayerData = 0xbd3698;            /* void* f(void* action): the playerData, may be 0 */




constexpr uintptr_t PlayerIsCarryBoxActive = 0x459460;       /* bool f(void) */
constexpr uintptr_t PouchPushCarryToBox = 0x20b01b4;          /* uint f(P, uint flag) */
constexpr uintptr_t PouchIsCarryBoxCreationFinished = 0x20b0b58;   /* called with P */
constexpr uintptr_t BoolExpEval = 0x478c0;                   /* bool f(S, u8* out, uint hash) ("Gmd_GetBoolFlagC") */
constexpr uintptr_t SceneSysSlot = 0x395dc70;                 /* SceneSys object = u64 at (u64 at base + this) */
constexpr uintptr_t ActorSysJobCalc = 0x3bc580;               /* H2: void f(void* job, void* frameArgs), actor job thread */
constexpr uintptr_t ActorSysVar = 0x3ad6d80;                  /* actor system AS = u64 at base + this (pointer slot base + 0x395da68); phase u8 AS+0x424, owner u32 AS+0x428 */
constexpr uintptr_t LifterStartLift = 0x1ba75d0;              /* read-only hold hooks (also the next six) */
constexpr uintptr_t CarryBoxRefresh = 0x1b5c7c0;
constexpr uintptr_t CarryBoxWakeForContents = 0x1b5c89c;
constexpr uintptr_t ActorRequestSleep = 0x55251c;
constexpr uintptr_t ActorClearSleepRequest = 0x9d5414;
constexpr uintptr_t PouchSleepCarryBoxIfEmpty = 0x20b0a58;
constexpr uintptr_t ExecutePlayerCarryEnter = 0x23ddb24;
constexpr uintptr_t PouchCommitCarry = 0x20b06ec;
constexpr uintptr_t PouchScreenDispatchAction = 0x2173d18;    /* bool f(S, uint actionId) */
constexpr uintptr_t PouchScreenFindCell = 0x2179f1c;          /* void* f(S, int cell) */
constexpr uintptr_t PouchCellClear = 0x217a028;               /* void f(cell) */
constexpr uintptr_t PouchCellSetCount = 0x20f3d38;            /* void f(cell, int n) */
constexpr uintptr_t PouchModelGetCurrentPage = 0x20c0414;     /* uint f(P) */
constexpr uintptr_t PouchCanDropNow = 0x20aff18;              /* bool f(void) */
constexpr uintptr_t PouchCanHoldNow = 0x20affa8;              /* bool f(void) */
constexpr uintptr_t PouchScreenVtable = 0x372f150;
constexpr uintptr_t MapPlayerGetMapPos = 0x91a954;            /* void f(float out[3]) */
constexpr uintptr_t BancLoadMgrGetStageName = 0x657390;       /* f(mgr, {char* buf; int cap}*, 0) */
constexpr uintptr_t TypeKeyBancLoadMgr = 0xb00edc;            /* id 6 */
constexpr uintptr_t TypeKeyLargeDungeonMapMgr = 0xc1e404;     /* id 0x14 */
constexpr int IdBancLoadMgr = 6, IdLargeDungeonMapMgr = 0x14;
constexpr uintptr_t GmdSetStringHash = 0x170210;              /* f(S, uint value, const Handle*, uint member) */
constexpr uintptr_t GmdSetVec2 = 0x2aa7c88;                   /* f(S, const float in[2], const Handle*, uint member) */
constexpr uintptr_t GmdSetVec3 = 0x881150;                    /* f(S, const float in[3], const Handle*, uint member) */
constexpr uintptr_t GmdSetBool = 0x923d20;                    /* f(S, u8 value, const Handle*, uint member) */

}  // namespace off

/* P field offsets */
namespace pf {
constexpr uintptr_t EquipmentUser = 0x480;         /* E = u64 at P + 0x480 */
constexpr uintptr_t EatOwnerId = 0x478;            /* s32: eat effect target id (the eat swap writes it) */
constexpr uintptr_t Layout = 0x188;                /* u32 (log lines) */
constexpr uintptr_t Page = 0x18c;                  /* u32 (log lines) */
constexpr uintptr_t CarryMode = 0x1ac4;            /* u8 */
constexpr uintptr_t CarryWidget = 0x1ab8;          /* u64, non-zero (log lines) */
constexpr uintptr_t CarryCount = 0x1ad8;           /* s32 */
constexpr uintptr_t CarryCapacity = 0x1af0;        /* s32 (5) */
constexpr uintptr_t CarryRingHeader = 0x1cd8;      /* list header; first node at +8 */
constexpr uintptr_t CarryRingFirst = 0x1ce0;       /* u64 */
constexpr uintptr_t CarryRingCount = 0x1ce8;       /* s32 */
constexpr uintptr_t MenuByte = 0x1fd43;            /* u8, part of the menu term */
constexpr uintptr_t EatMotionKind = 0x1fca8;       /* s32, the eat call sets it for the preview only; written back to -1 */
constexpr uintptr_t CarryRing2Header = 0x1e10;     /* the second carry list (counted by the game's HasFreeUnits); first node at +8 */
constexpr uintptr_t CarryRing2First = 0x1e18;
constexpr uintptr_t TabHandlesLayout0 = 0x8;       /* tab-level handles: P + 8 + tab * 0x10 */
constexpr uintptr_t PageCursor = 0x190;            /* s32 per page: P + 0x190 + 4 * page */
constexpr uintptr_t MenuLock = 0x1fcc3, MenuPopupFlag = 0x1fcbe, MenuBackMode = 0x1fcbd, TakeMode = 0x1ef5, CarryEf4 = 0x1ef4;
}  // namespace pf
namespace ef {   /* E (equipment user) */
constexpr uintptr_t Actor = 0x18;                  /* A = u64 at E + 0x18 */
constexpr uintptr_t SlotHandle = 0x1430;           /* u64 at E + 0x1430 + 8 * k (log lines) */
constexpr uintptr_t SlotState = 0x43a8;            /* u32 at E + 0x43a8 + 8 * k (log lines) */
}  // namespace ef
constexpr int kEqSlots[] = {0, 7, 8, 9, 10, 11};   /* the logged eqslot k values */
constexpr int kEqSlotCount = 6;

/* The 16-byte record the Gmd calls fill in. */
struct Handle {
    uint64_t entry = 0;
    uint32_t index = 0;
    uint8_t isElement = 0;
    uint8_t pad[3] = {};
};
static_assert(sizeof(Handle) == 16, "Handle is a 16-byte record");

/* The global objects, read once per frame. Zero = absent (every user checks). */
struct Objects {
    uintptr_t S = 0, P = 0, SYS = 0, EM = 0, UI = 0, H0 = 0, W = 0, E = 0, A = 0;
};
void ReadObjects(Objects& o);

/* ---- build check ---- */
bool BuildIdMatches();
/* Index of the first function-entry row that does not match (-1 = all match). */
int FirstEntryMismatch();

/* ---- the GameData store (read only; the module never calls a Gmd_Set* function) ---- */
bool GetStruct(const Objects& o, Handle* out, uint32_t structHash);
bool GetStructAt(const Objects& o, Handle* out, uint32_t structHash, int index);
bool GetMember(const Objects& o, Handle* out, const Handle* parent, uint32_t memberHash);
bool GetElement(const Objects& o, Handle* out, const Handle* parent, uint32_t arrayHash, int index);
bool GetArrayLength(const Objects& o, int* out, const Handle* parent, uint32_t arrayHash);
bool GetS32(const Objects& o, int32_t* out, const Handle* h, uint32_t memberHash);
bool GetBool(const Objects& o, bool* out, const Handle* h, uint32_t memberHash);
bool GetF32(const Objects& o, float* out, const Handle* h, uint32_t memberHash);
bool GetVec3(const Objects& o, float out[3], const Handle* h, uint32_t memberHash);
bool GetVec2(const Objects& o, float out[2], const Handle* h, uint32_t memberHash);   /* a Vector2 member: out = {x, z} */
bool GetStringHash(const Objects& o, uint32_t* out, const Handle* h, uint32_t memberHash);
bool GetU64(const Objects& o, uint64_t* out, const Handle* h, uint32_t memberHash);
/* A string member copied out (the pointer points into the store); an empty string is a successful read. */
bool GetString(const Objects& o, char* out, size_t cap, const Handle* h, uint32_t memberHash);
bool GetBoolFlag(const Objects& o, bool* out, uint32_t flagHash);

/* ---- gates ---- */
uintptr_t SceneManager(const Objects& o, int id, uintptr_t typeKeyFn);   /* 0 on any failure */
bool EventActive(const Objects& o, bool* out);                           /* EventMgr_IsEventActive(EM, false) */
uint64_t EventListHolder(const Objects& o);                              /* u64 at EM + 0x58 */
uint32_t EventFlags(const Objects& o);                                   /* u32 at EM + 0xa8 (0 when unreadable) */
bool Flag4fe(bool* out);                                                 /* SystemFlag4fe69c14 */
uintptr_t FindScreen(const Objects& o, uint32_t nameHash);
bool ScreenOpen(uintptr_t screen);                                       /* open or busy or opening */
struct ScreenBytes { bool ok; int8_t b16d; uint8_t b16e; };
ScreenBytes ReadScreenBytes(uintptr_t screen);                           /* log lines */
uint32_t ScreenCount(const Objects& o);                                  /* u32 at UI + 8 (log lines) */

/* ---- the player ---- */
bool PlayerStatus(const Objects& o, Handle* ps);
bool PlayerPos(const Objects& o, const Handle* ps, float out[3]);
bool PlayerDir(const Objects& o, const Handle* ps, float out[3]);
/* MapLayer_FromPosition(pos, force): the game's layer id, or 0xffffffff when the call is not possible. */
uint32_t MapLayerId(const float pos[3], bool force);
bool ActorPos(const Objects& o, float out[3]);                           /* actor + 0x2b4 (log lines) */

/* ---- the pouch ---- */
const Handle* TabHandle(const Objects& o, int tab);
struct TabInfo {
    bool ok = false;
    int capacity = 0;      /* entries scanned: the array length, at most 450 */
    int rawCapacity = 0;   /* the array length as the game reports it */
    bool hasValid = false; int32_t valid = 0;
    bool hasEquip = false; int32_t equip = -1;
    bool hasArmor = false; int32_t head = -1, upper = -1, bottom = -1;
};
bool ReadTabInfo(const Objects& o, int tab, TabInfo* info);
/* Reads one cell. `empty` = a free cell (empty Name). False when the cell could not be read at all.
   `markers` also reads IsNew / IsFavorite / SerialNumber (log lines only). */
bool ReadEntry(const Objects& o, int tab, int index, const TabInfo& info, bool markers, ItemFields* out, bool* empty);
bool PouchLayout(const Objects& o, uint32_t* layout);                    /* u32 at P + 0x188 (log lines) */
/* Cross-check of the tab handle: Gmd_GetStructAt(Pouch, layout) + member == the handle's entry. */
Tri TabHandleCrossCheck(const Objects& o, int tab);

struct CarryState {
    bool ok = false;
    uint8_t mode = 0;
    int32_t count = 0, capacity = 0, ringCount = 0;
    bool widget = false;
    int32_t owner = 0, eatKind = 0;
};
CarryState ReadCarry(const Objects& o);
/* The carried Material indices, newest first. Returns the number read (0 for an empty ring or an unreadable one). */
int ReadCarryRing(const Objects& o, int32_t* out, int cap);

/* ---- ActorInfo ---- */
struct ActorRaw {
    bool found = false;
    char category[32] = {}, kind[40] = {}, use[40] = {};
    bool hasHearts = false; int32_t hearts = 0;
    bool hasStack = false; uint8_t stack = 0;
    bool hasEdible = false; uint8_t edible = 0;   /* u8 +0x15c */
};
bool ReadActorInfo(const Objects& o, const char* name, ActorRaw* out);
ActorFacts FactsOf(const ActorRaw& r);

/* The game's food effect name for a Murmur3 hash (table of 72 names, read once); null when not in the table. */
const char* FoodEffectName(const Objects& o, uint32_t typeHash);
int FoodEffectIndex(const Objects& o, uint32_t typeHash);   /* -1 when not in the table */
/* Log lines: the table entry at an index (null when unread). */
const char* FoodEffectNameAt(int index);

/* ---- status ---- */
struct StatusRaw {
    bool life = false, maxLife = false, broke = false, extra = false, stamina = false, maxStamina = false,
         extraStamina = false, rupees = false, maxEnergy = false;
    int32_t lifeV = 0, maxLifeV = 0, breakV = 0, extraV = 0, rupeesV = 0;
    float staminaV = 0, maxStaminaV = 0, extraStaminaV = 0, maxEnergyV = 0;
};
void ReadStatus(const Objects& o, const Handle* ps, StatusRaw* out);

/* ---- the map ---- */
struct PlaceRec {
    char name[64] = {};
    uint32_t type = 0;
    uint32_t key14 = 0;      /* entry + 0x14 */
    uint32_t nameHash = 0;   /* Murmur3 of the name */
    bool ok = false;
};
int PlaceCount(const Objects& o);
bool ReadPlace(const Objects& o, int index, PlaceRec* out);
/* Which key reaches the state struct: 0 none, 1 entry +0x14, 2 Murmur3(name), 3 both answered with different values (ambiguous). */
struct PointRead {
    totkcmp::PointState state;
    uint32_t stateHash = 0; bool stateOk = false;
    uint32_t kcHash = 0; bool kcOk = false;
    int keyUsed = 0;
    Tri visited = Tri::Unknown;
};
void ReadPoint(const Objects& o, const PlaceRec& pl, PointRead* out);
/* Tower areas: found[nn] = the member exists, value[nn] its bool. */
void ReadTowers(const Objects& o, bool found[totkcmp::kTowerCount], bool value[totkcmp::kTowerCount]);

struct MapItem { uint32_t type; float pos[3]; bool hasPos; uint32_t layer; bool hasLayer; };   /* layer: stamps only */
struct MapLists {
    int pinLen = 0, pinUsed = 0, stampLen = 0, stampUsed = 0, markerLen = 0;
    bool pinsOk = false, stampsOk = false, markersOk = false;
};
constexpr int kMaxMapItems = 200;
int ReadPins(const Objects& o, MapItem* out, int cap, MapLists* lens);
int ReadStamps(const Objects& o, MapItem* out, int cap, MapLists* lens);
struct Marker { int32_t index; float pos[3]; };
int ReadMarkers(const Objects& o, Marker* out, int cap, MapLists* lens);
/* Brightbloom buds: valid entries of the LightBallBud array, positions decoded (all of them; callers filter Depths buds). */
constexpr int kBudCapacity = 100;
int ReadBuds(const Objects& o, float (*out)[3], int cap, int* validTotal);

/* Per tower nn 1..15 (index nn - 1) IsActivateCannon / IsOpenCannon via Gmd_GetBoolFlag; Unknown when a read fails. */
void ReadTowerPoints(const Objects& o, Tri activated[totkcmp::kSkyviewTowers], Tri open[totkcmp::kSkyviewTowers]);

/* Log lines: the map grid of tower area hashes. */
struct GridCell { uint32_t count; uint32_t hashes[4]; };
bool GridBase(const Objects& o, uintptr_t* g);
bool ReadGridCell(uintptr_t g, int col, int row, GridCell* out);

/* ---- popup terms and hidden tabs ---- */
int ReadCarryRing2(const Objects& o, int32_t* out, int cap);           /* the second carry list */
Tri CanDropNow();                                                      /* Pouch_CanDropNow() */
Tri CanHoldNow();                                                      /* Pouch_CanHoldNow() */
Tri TabValid(const Objects& o, int tab);                               /* tab-level IsValid through the layout-0 handle */

/* ---- the pouch screen ---- */
struct MenuRaw {
    uintptr_t S = 0;
    bool vtOk = false, bytesOk = false;
    uint8_t st16e = 0; int8_t st16d = 0;
    int page = -1;                       /* PouchModel_GetCurrentPage */
    uint32_t p18c = 0; bool p18cOk = false;
    int32_t cur = 0; bool curOk = false;
    Tri lock = Tri::Unknown, popupFlag = Tri::Unknown, popupOpen = Tri::Unknown;
    uint8_t popupState = 0xff;
    bool textInOk = false; float textIn = 0;
    Tri carry = Tri::Unknown, take = Tri::Unknown, back = Tri::Unknown;
    Tri s6c0 = Tri::Unknown, s308 = Tri::Unknown;   /* u8 S+0x6c0, u8 S+0x308 */
    uintptr_t gridHolder = 0;
};
void ReadMenu(const Objects& o, uintptr_t screen, MenuRaw* out);      /* calls GetCurrentPage only when the vtable matches */

/* ---- hold start ---- */
struct HoldGateRaw {
    uintptr_t pd = 0, lifter = 0;
    bool liftOk = false; uint32_t lift = 0;
    bool verbOk = false; int32_t verb = 0;
    bool b00Ok = false; uint8_t b00 = 0;
    bool e50Ok = false; uint8_t e50 = 0;
    bool af4Ok = false; uint32_t af4 = 0;
    Tri g1 = Tri::Unknown;               /* BoolExp 0xee03132d true */
    bool lserOk = false; uint32_t lser = kNoSerial;   /* the lift target: serial L+0xe0, slot L+0xd8 */
    uint64_t lslot = 0;
};
void ReadHoldGate(const Objects& o, HoldGateRaw* out);
Tri CarryBoxActive();                                                  /* Player_IsCarryBoxActive() */
Tri CarryCreationFinished(const Objects& o);                           /* log lines */
bool SceneSys468(uint8_t* v);
bool ReadActorPhase(uint8_t* phase, uint32_t* owner);                 /* U8 AS+0x424, u32 AS+0x428 (H1 reads; checked) */
bool EvalBoolExp(const Objects& o, uint32_t hash, bool* out);         /* BoolExp_Eval: false = missing */

/* ---- map parity ---- */
Tri MiniMapEnabled(const Objects& o);                                  /* IsMiniMapEnable (false = interior) */
bool MapPlayerPos(float out[3]);                                       /* MapPlayer_GetMapPos */
bool StageName(const Objects& o, char* out, size_t cap);               /* BancLoadMgr_GetStageName */
struct DeadMarker { Tri valid = Tri::Unknown; bool hasPos = false; float pos[3] = {}; };
void ReadDeadMarker(const Objects& o, DeadMarker* out);
struct QuestMarker { Tri shown = Tri::Unknown; bool hasPos = false; float pos[3] = {}; };
int ReadQuestMarkers(const Objects& o, QuestMarker* out, int cap);     /* returns the slots read (<= 5) */
Tri VisitFlag(const Objects& o, uint32_t nameHash);                    /* IsVisitLocation.<name> */
Tri CaveGemFlag(const Objects& o, uint32_t nameHash);                  /* IsGetCaveMasterMedal.<name> */
uintptr_t LargeDungeonMgr(const Objects& o);
bool TempleRecord(uintptr_t mgr, int index, uint32_t* h, int32_t* k);
Tri FlatFlag(const Objects& o, uint32_t flatHash);                     /* Gmd_GetBoolFlag as a Tri */
/* The icon arrays under MapData.IconData (pins, stamps): one element by slot. */
bool IconSlot(const Objects& o, uint32_t arrayHash, int index, Handle* out);
int IconLength(const Objects& o, uint32_t arrayHash);                  /* -1 unreadable */

/* ---- the game calls that act (only from the action state machines) ---- */
bool EquipFromPouch(const Objects& o, int tab, int index);
uint64_t UnequipTab(const Objects& o, int tab, int index);
uint32_t ApplyEquipmentToPlayer(const Objects& o);
uint64_t RemoveByKind(const Objects& o, int tab, int index);
bool UseItem(const Objects& o, int tab, int index);
bool CarryAdd(const Objects& o, int index);                              /* tab 5, flag 1 */
bool CancelCarry(const Objects& o);
bool CarryRemoveIndex(uintptr_t P, int index);                           /* tab 5, updateBox 1 (the undo of an add; H2 only) */
void WarpToLocation(uintptr_t warpMgr, const char* startPosName);
/* The game-memory writes of the eat and hold paths. */
bool WriteCarryMode(const Objects& o, uint8_t v);
bool WriteEatKind(const Objects& o, int32_t v);
bool ReadEatOwner(const Objects& o, int32_t* v);
bool WriteEatOwner(const Objects& o, int32_t v);
bool ReadPlayerRequestId(const Objects& o, int32_t* v);                  /* s32 at A + 0x380 */
uint32_t PushCarryToBox(const Objects& o);
/* what H2 (the actor job thread) uses. Plain loads, no memory-map cache (that cache belongs to H1), so every read is null-checked only. */
uintptr_t H2Pouch();                                                   /* PouchModel P, 0 if not there */
bool H2Phase(uint8_t* phase);                                          /* u8 AS+0x424 */
void H2SetCarryMode(uintptr_t P);                                      /* P+0x1ac4 = 1 if it is 0 */
/* H2's reads of the lifter and the carry box entry (the entry is asked only while lift is 2 or 3). */
struct H2Carry { bool ok = false; uint32_t lift = 0, lser = kNoSerial, bser = kNoSerial; uint64_t lslot = 0, bslot = 0; int mode = 0, n = 0; bool boxAsked = false; };
void H2ReadCarry(uintptr_t P, H2Carry* out);
bool H2SceneSys468(uint8_t* v);
bool DispatchAction(uintptr_t screen, int actionId);
uintptr_t FindCell(uintptr_t screen, int cell);
void CellSetCount(uintptr_t cell, int n);
void CellClear(uintptr_t cell);
bool ReadCursor(const Objects& o, int page, int32_t* v);
bool WriteCursor(const Objects& o, int page, int32_t v);
/* the store setters (pins and stamps) */
void SetStringHash(const Objects& o, const Handle* h, uint32_t member, uint32_t value);
void SetVec2(const Objects& o, const Handle* h, uint32_t member, const float in[2]);
void SetVec3(const Objects& o, const Handle* h, uint32_t member, const float in[3]);
void SetBool(const Objects& o, const Handle* h, uint32_t member, bool v);

/* ---- reads for the log lines ---- */
/* Gmd_GetEnumFlag(S, &value hash, flag hash). */
bool GetEnumFlag(const Objects& o, uint32_t* out, uint32_t flagHash);
/* A game SafeString (char* at `at`, s32 capacity at `at + 8`) copied out: bounded by the capacity and `outCap`, memory-map checked,
   printable ASCII only. Returns false when the pointer is null or unreadable (out = ""); an empty string is true with out = "". */
bool ReadSafeString(uintptr_t at, char* out, size_t outCap);
/* A pointer to a string at *(u64*)at, capacity s32 at capAt (the WarpMgr +0x40 buffer): same bounds and rules. */
bool ReadStringAt(uintptr_t strAddr, int cap, char* out, size_t outCap);
/* The pending requests at EM + 0x2f0 (at most 64 nodes). Names are copied up to `cap` pointers; returns the nodes
   walked; *count / *max = s32 at EM + 0x300 / 0x318 (-1 unreadable). */
int ReadPendingEvents(const Objects& o, char (*names)[48], int cap, int* count, int* max);
/* The event name x1 + 0x1a90 of an EventMgr_RequestEvent parameter block, and up to `cap` parameter keys. */
/* PlayerData = Action_GetPlayerData(action) and the fields read from it (all checked); false when the pointer chain gives 0. */
struct AbyssData { uint64_t pd = 0; bool f28 = false, a = false, b = false, c = false, e = false; uint64_t v28 = 0; uint32_t ad8 = 0, af0 = 0, v1244 = 0; uint8_t e50 = 0; };
bool ReadAbyssData(uintptr_t action, AbyssData* out);
bool ReadRequestName(uintptr_t block, char* out, size_t outCap);
int ReadRequestKeys(uintptr_t block, char (*keys)[24], int cap);
uint32_t GameMurmur3(const char* s);                                     /* the game's hash function, for the cross-check */
bool ReadEqSlot(const Objects& o, int k, uint32_t* state, uint64_t* handle);
bool WorldFlags(const Objects& o, uint64_t* bits);                       /* u64 at W + 0x658 */
bool WorldPos660(const Objects& o, float out[3]);                        /* floats at W + 0x660 */
bool MenuByte(const Objects& o, uint8_t* v);                             /* u8 at P + 0x1fd43 */
uint32_t PouchPage(const Objects& o);                                    /* u32 at P + 0x18c */

}  // namespace totkcmp::game
