// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* BotW 1.9.0 companion module: game memory reads and game function calls. Device only.
   All offsets are from main's load base. Every pointer is checked against the memory map before use. */
#pragma once

#include <cstddef>
#include <cstdint>

#include "logic.hpp"

namespace botwcmp::game {

/* ---- offsets. All are image offsets from main's load base. "f(args) -> ret" is the function signature;
   "PMDM" = PouchMenuDataManager, "H" = the pause-menu preview manager, "X" = the player
   equipment manager, "heldMgr" = the held-item manager. ---- */
namespace off {
/* build check and hook sites */
constexpr uintptr_t BuildIdBytes = 0x1b79320;          /* 16-byte build id of the supported main */
constexpr uintptr_t FrameFunctionCallSite = 0xc5e5f0;  /* bl to FrameFunction (checked at start) */
constexpr uintptr_t FrameFunction = 0xc42ffc;          /* void f(): the per-frame function */
constexpr uintptr_t FrameEndHookSite = 0xc5e5f4;       /* instruction after the call: the frame hook (H1) */
constexpr uintptr_t RequestWarp = 0xe81a30;            /* void f(const char* map, const char* pos, uint32 0): starts fast travel (hook P1, logs the request) */
constexpr uintptr_t PauseMenuCommandDispatcher = 0xe409c0;   /* void f(screen, ...): popup command dispatcher (hook P2, logs the command) */
constexpr uintptr_t PopupCommandId = 0x1dac9a8;        /* u32 global: the popup command being dispatched (13 = none) */

/* global object pointers (u64 variables) */
constexpr uintptr_t GameDataManager = 0x1e3b188;       /* the save-flag store */
constexpr uintptr_t PlayerInfoHolder = 0x1e13ed0;      /* PlayerInfo; the player actor is at +0x60 */
constexpr uintptr_t Pmdm = 0x1e18570;                  /* PouchMenuDataManager (item lists, held entries at +0x444a0) */
constexpr uintptr_t UiManager = 0x1e328d8;             /* UiMgr (pause mode at +0x64c24) */
constexpr uintptr_t ScreenManager = 0x1e374b8;         /* screen array (type 46 = pause menu) */
constexpr uintptr_t EventManager = 0x1e3a638;          /* event running flags */
constexpr uintptr_t MapIconManager = 0x1e17ef8;        /* map pins */
constexpr uintptr_t ActorInfoSlot = 0x1d66570;         /* pointer to a variable that holds the ActorInfo object (two reads) */
constexpr uintptr_t PausePreviewManagerH = 0x1e15fb8;  /* H: pause-menu preview actor manager; 0 before first use */
constexpr uintptr_t MapTypeString = 0x1dae3a0;         /* string object of the current map type */
constexpr uintptr_t MapNameString = 0x1dae3d8;         /* string object of the current map name */
constexpr uintptr_t RunStateWord = 0x1e44ef8;          /* u32 run state (logged only: no load signal) */
constexpr uintptr_t WorldPausedWord = 0x1e1611c;       /* u32, 0 = world not paused by a menu */
constexpr uintptr_t UiLockCounter = 0x1e3f740;         /* s32 UI lock counter (logged) */
constexpr uintptr_t PlayerEquipmentManagerX = 0x1e0c998;   /* X: six model slots (sword, shield, bow, head, upper, lower) */
constexpr uintptr_t SafeStringVtableSlot = 0x1d66260;  /* vtable source for the flag-name string objects */
constexpr uintptr_t PinPositionArrayHandle = 0x1da6d64;/* u32 handle of the pin position vec3 array */
constexpr uintptr_t HeldItemManagerSlot = 0x1e0c828;   /* heldMgr = u64 here; state word (HOLDX bit 0) at heldMgr + 0xa78 */

/* gameplay gates and player state tests */
constexpr uintptr_t UiMenuGate = 0xe6cc00;             /* uint32 f(UiMgr, 0): the in-gameplay test (check 5) */
constexpr uintptr_t InventoryMayOpenGate = 0xe6c198;   /* uint32 f(UiMgr, 0): "the inventory may open here" */
constexpr uintptr_t MapMayOpenGate = 0xe6c24c;         /* uint32 f(UiMgr, 0): "the map may open here" */
constexpr uintptr_t PlayerBusyDrop = 0xcc0334;         /* bool f(player): P_busyDrop */
constexpr uintptr_t PlayerBusyHold = 0xcc03e8;         /* bool f(player): P_busyHold */
constexpr uintptr_t PlayerWeaponChangeBlocked = 0xe82550;   /* bool f(): P_ms, weapons cannot be changed */
constexpr uintptr_t PlayerStateS11 = 0xe7e750;         /* bool f(): S11 (blocks drop and hold) */
constexpr uintptr_t HoldxFlagTest = 0xb21750;          /* bool f(uintptr heldMgrArg): HOLDX (also gates the held actor) */
constexpr uintptr_t WarpProhibited = 0xd394c0;         /* bool f(): any of the three Warp prohibition flags */

/* save flags */
constexpr uintptr_t FlagGetBool = 0x11375ec;           /* uint32 f(store, uint8* out, const NameObject*, uint32 perm) */
constexpr uintptr_t FlagGetS32 = 0x1137684;            /* uint32 f(store, int32* out, const NameObject*, uint32 perm) */
constexpr uintptr_t FlagGetF32 = 0x11376d0;            /* uint32 f(store, float* out, const NameObject*, uint32 perm) */
constexpr uintptr_t FlagGetS32Array = 0x1137c48;       /* uint32 f(store, int32* out, const NameObject*, int32 index, uint32 perm) */
constexpr uintptr_t FlagGetVec3ArrayElement = 0x1137b74;   /* uint32 f(store, float out[3], uint32 arrayIndex, int32 index, uint32 perm) */

/* items and tags */
constexpr uintptr_t ActorInfoTagTest = 0x108e8bc;      /* uint32 f(uintptr actorInfo, const char* name, uint32 tagHash); low bit = result */
constexpr uintptr_t PouchTabItemCount = 0xd970a8;      /* int32 f(PMDM, int32 tab) */
constexpr uintptr_t PouchTabItemAt = 0xd992ac;         /* uintptr f(PMDM, int32 tab, int32 slot): PouchItem pointer */

/* menu-free item actions */
constexpr uintptr_t PouchEquip = 0xd96fd8;             /* void f(PMDM, uint32 tab, int32 slot): sets equipped, clears the other of the type */
constexpr uintptr_t PouchUnequip = 0xd9774c;           /* void f(PMDM, uint32 tab, int32 slot) */
constexpr uintptr_t PouchTrash = 0xd9784c;             /* void f(PMDM, uint32 tab, int32 slot): drop; for a stack also a hold unit */
constexpr uintptr_t PouchDefaultNameForType = 0xd940c4;/* NameObject* f(PMDM, uint32 type): default name of a type */
constexpr uintptr_t EquipmentModelForItem = 0xe88fb0;  /* uint64 f(PouchItem*): X creates the model; 1 = acted */
constexpr uintptr_t HeadHoodVariantTest = 0xb24078;    /* bool f(const NameObject* head, const NameObject* upper) */
constexpr uintptr_t HeadHoodModelCreate = 0xb254c0;    /* void f(X, const NameObject* head, uint32 headValue): hood-up head model */
constexpr uintptr_t DefaultArmorModel = 0xb25444;      /* void f(X, uint32 slot 3|4|5): default head/upper/lower */
constexpr uintptr_t UiEquipmentChangedRequest = 0xe7ef10;  /* void f(uint32 bit): ONE argument, 0 normal, 1 armor; finds UiMgr itself */
constexpr uintptr_t PlayerUnequipWeaponRecord = 0xcbe4d0;  /* void f(player, const NameObject* default, uint32 0x1e, uint32 -1, const uint64* zero8) */
constexpr uintptr_t EquipmentModelRelease = 0xb24944;  /* void f(X, uint32 slot 0..5) */
constexpr uintptr_t PouchEquippedItemOfType = 0xd9942c;/* PouchItem* f(PMDM, uint32 type): first flagged item, read-only */
constexpr uintptr_t SendMenuClosedMessage = 0xe6913c;  /* void f(UiMgr, const uint32* msgId): broadcast; id 0x7800005 */
constexpr uintptr_t PlayerTakeLoadedEquipment = 0xcdba80;  /* void f(player): attaches X slots in state 2 */
constexpr uintptr_t PouchHeldEntryCount = 0xd9a5e0;    /* uint32 f(PMDM): index of the first free held entry */

/* eat: the game functions the eat actions call */
constexpr uintptr_t PouchMgrUseItem = 0xd97b84;            /* void f(PMDM, uint32 tab, int32 slot, int32 count): consumes the item */
constexpr uintptr_t FoodReadHearts = 0xe869f0;             /* uint32 f(const NameObject* name): quarter hearts of a raw item */
constexpr uintptr_t FoodReadRawEffect = 0xe86320;          /* void f(const NameObject* name, int32 out[7]) */
constexpr uintptr_t FoodReadCookedEffect = 0xe86260;       /* void f(PouchItem* item, int32 out[7]) (tag CookResult) */
constexpr uintptr_t FoodTableObject = 0x1e171c0;           /* u64 variable: the table object passed to Food_HeartBonus */
constexpr uintptr_t FoodHeartBonus = 0xd77178;             /* int32 f(foodTableObject, int32 hearts): heart bonus (object = u64 at base + 0x1e171c0) */
constexpr uintptr_t PlayerHeal = 0xcbf204;                 /* void f(Player*, int32 quarterHearts) */
constexpr uintptr_t PlayerClearFoodEffects = 0xcbfa9c;     /* void f(Player*, bool all) */
/* player buff methods called from the eat handler's per-effect cases; the float register s0 / s1
   carry time / level at the entry */
constexpr uintptr_t PlayerAddMaxLife = 0xcbfc00;           /* Player_AddMaxLife */
constexpr uintptr_t PlayerAddHeatResist = 0xcbfd38;        /* Player_AddHeatResist */
constexpr uintptr_t PlayerAddColdResist = 0xcbfd88;        /* Player_AddColdResist */
constexpr uintptr_t PlayerAddShockResist = 0xcbfe78;       /* Player_AddShockResist */
constexpr uintptr_t PlayerAddAttackBuff = 0xcbfc98;        /* Player_AddAttackBuff */
constexpr uintptr_t PlayerAddDefenseBuff = 0xcbfce8;       /* Player_AddDefenseBuff */
constexpr uintptr_t PlayerAddStealthBuff = 0xcbff18;       /* Player_AddStealthBuff */
constexpr uintptr_t PlayerAddSpeedBuff = 0xcbfb04;         /* Player_AddSpeedBuff (+ 0xcbfb58, 0xcbfbac) */
constexpr uintptr_t PlayerRestoreStamina = 0xcbf3e8;       /* Player_RestoreStamina */
constexpr uintptr_t PlayerAddFlameGuard = 0xcbfdd8;        /* Player_AddFlameGuard */

/* eat helpers (used by the eat rules in logic.hpp, most of them switched off) */
constexpr uintptr_t StatsCounterObject = 0x1e14998;        /* u64 variable; Stats_IncrementCounter takes (that object + 0x28) */
constexpr uintptr_t StatsIncrementCounter = 0xcf3e20;      /* void f(obj, int32 counter = 13, int32 add = 1) */
constexpr uintptr_t FoodConvertMaxLifeAdd = 0xd77130;      /* int32 f(foodTable, int32 out3) (id 2) */
constexpr uintptr_t PlayerAddMaxStamina = 0xcbfc50;        /* void f(Player*, float s0 = out4, float s1 = 0) (id 15) */
constexpr uintptr_t PlayerRefillStaminaFull = 0xcbf45c;    /* void f(Player*) (id 15 fallback) */
constexpr uintptr_t PlayerAddSpeedBuff2 = 0xcbfb58, PlayerAddSpeedBuff3 = 0xcbfbac;   /* id 13 methods 2 and 3 (method 1 = PlayerAddSpeedBuff) */
constexpr uintptr_t FoodIsLifeFull = 0xd76ba8;               /* bool f(foodTable): current life == maximum life, yellow hearts included */
constexpr uintptr_t GdtMgrSlot = 0x1d66478;               /* u64 variable -> u64 -> GdtMgr */
constexpr uintptr_t UiCalcEntry = 0x1280e40;               /* H2: UiMgr_PadCalc, where the menu's eat runs */
constexpr uintptr_t PlayerRefreshFoodEffects = 0xcf05f0;      /* void f(Player*, bool apply): base -> derived buff fields; called with apply = 0 */
/* Item actions with the pause menu open (the game's own cell / mark / record calls; all verified against their entry words at start) */
constexpr uintptr_t MenuMoveCursor = 0xf6fdd4;           /* void f(S, int32 cursorId): Screen_MoveCursorToPaneId (visible path) */
constexpr uintptr_t MenuEatHandlerFn = 0xe3ed1c;         /* void f(S): the menu's eat handler (S + 0x3648 selected item, S + 0x3650 cursor) */
constexpr uintptr_t PreviewPlayEatMessage = 0xd4279c;    /* void f(H, const char* name): the preview Link's eat message */
constexpr uintptr_t MenuEquipUnequip = 0xe3f378;         /* void f(S, int32 equip) */
constexpr uintptr_t MenuDrop = 0xe3e990;                 /* void f(S); then the screen virtual +0x210 (S, "mc_discard") */
constexpr uintptr_t MenuHoldStart = 0xe3cca8;            /* void f(S) */
constexpr uintptr_t MenuHoldUnit = 0xe3e820;             /* void f(S): one held unit */
/* Map entries and pin / stamp placement */
constexpr uintptr_t DeathMarkerInfoSlot = 0x1e152f8;     /* u64 variable -> DeathMarkerInfo: s32 +0x38 count, f32 +0x28 / +0x2c / +0x30 x, y, z */
constexpr uintptr_t MapIconPlaceBySlot = 0xd8a960;       /* void f(MapIconMgr*, int slot, float* worldPos {x, y, z}, int flag = 0) */
constexpr uintptr_t StampIconCommit = 0xd81d04;          /* icon virtual +0xc8 (icon, visible) of a stamp */
constexpr uintptr_t PinIconCommit = 0xd8226c;            /* the same virtual of a pin */
constexpr uintptr_t PouchSlotHasItem = 0xd99050;         /* bool f(PMDM, uint tab, int slot) */
constexpr uintptr_t PouchSlotCount = 0xd991c8;           /* int f(PMDM, uint tab, int slot) */
constexpr uintptr_t PauseGridSetCellCount = 0xda9290;    /* void f(void* cell, int count) */
constexpr uintptr_t PauseGridRemoveCell = 0xdc6efc;      /* void f(void* panel, uint k) */
constexpr uintptr_t PauseMenuRecordEquip = 0xe3c2d0;     /* uint f(S, PouchItem*) */
constexpr uintptr_t PauseMenuRecordUnequip = 0xe3c380;   /* void f(S, PouchItem*) */
constexpr uintptr_t PanelRefreshEquipMarks = 0xdc715c;   /* void f(void* panel) */
constexpr uintptr_t PauseMenuRefreshArmorMarks = 0xe3d1b0;   /* void f(S, int tab, int panelIdx); a leaf without a pushed frame: no entry words */
constexpr uintptr_t XLinkUserEmit = 0xf51054;              /* void f(user, keyObj, handleOut[2]) */
constexpr uintptr_t XLinkUserResolveKey = 0xf51274;        /* bool f(user, keyObj, const char* key) */
constexpr uintptr_t XLinkKeyVtableSlot = 0x1d66258;        /* u64 variable; key object vtable = u64 there + 0x10 */
/* the twenty flag resets of the clear block, in the game's order; each is called with w0 = 0 */
constexpr uintptr_t GdtFoodResetSetters[20] = {0xd37610, 0xd37630, 0xd375d0, 0xd375f0, 0xd373f0, 0xd37410, 0xd37360, 0xd37380, 0xd37480, 0xd374a0,
                                               0xd37530, 0xd37550, 0xd37460, 0xd37430, 0xd373b0, 0xd373d0, 0xd374c0, 0xd374e0, 0xd37590, 0xd375b0};

/* hold start */
constexpr uintptr_t HeldActorsSpawn = 0xd9a67c;        /* void f(PMDM): for each held entry whose byte at +8 is 0, spawn/queue its held actor, set the byte to 1; the game calls it at menu close */

/* held manager functions */
constexpr uintptr_t HeldMgrPutItemInHands = 0xb2175c;  /* f(heldMgr, const char* name, heap): creates the bag, queues the item */
}  // namespace off

/* screen types */
constexpr uint32_t kScreenPause = 46;   /* the pause screen */

/* tag CRCs */
constexpr uint32_t kTagCanUse = 0x14185415, kTagEatItem = 0xdac84a6c, kTagImportant = 0x4850af43,
                   kTagHeroSoul = 0x9723a5b4, kTagWarpIcon = 0x4cda771b, kTagDrinkItem = 0xd75da434 /* label only */,
                   kTagCanStack = 0x9b44906f /* not used */, kTagCookResult = 0x30a3552e, kTagFairy = 0xe1dde8d1 /* label only: the fairy is told by name */,
                   kTagBizarre = 0xb1a90330, kTagSkewer = 0xa98fabb, kTagCookedLike = 0xbc852122, kTagNoHold = 0x80e484a4 /* unnamed; blocks Hold */;

void SetBase(uintptr_t base);
uintptr_t Base();

/* Memory-map check with a small per-frame cache. NewFrame() drops the cache. */
void NewFrame();
bool Readable(uintptr_t addr, size_t len);
bool Writable(uintptr_t addr, size_t len);
template <typename T> bool Rd(uintptr_t addr, T& out) {
    if ((addr & (alignof(T) - 1)) != 0 || !Readable(addr, sizeof(T))) return false;
    out = *reinterpret_cast<const volatile T*>(addr);
    return true;
}
template <typename T> T RdOr(uintptr_t addr, T dflt) {
    T v{};
    return Rd<T>(addr, v) ? v : dflt;
}
uintptr_t Ptr(uintptr_t addr);              /* 64-bit pointer at addr, 0 when unreadable */
uintptr_t Global(uintptr_t offset);         /* pointer variable at base + offset */
/* ActorInfo object: TWO reads. base+ActorInfoSlot holds a pointer to a variable;
   the variable holds the object. 0 = not created yet (tags Unknown). */
uintptr_t ActorInfoObject();
/* Copies a NUL-terminated string (max cap-1 chars). False when unreadable. */
bool ReadCStr(uintptr_t addr, char* out, size_t cap);

/* Build check. */
bool BuildIdMatches();
bool BlTargets(uintptr_t callOff, uintptr_t targetOff);

/* ---- game objects ---- */
struct Objects {
    uintptr_t gdt, playerInfo, player, pmdm, ui, screenMgr, evt, mapIcon, actorInfo, holdMgr;
    uint32_t runState;   /* logged only: it stays 7 during a whole fast-travel load, so it is no load signal */
};
void ReadObjects(Objects& o);
uintptr_t Screen(const Objects& o, uint32_t type);
bool MenuGate(const Objects& o);   /* off 0xe6cc00 (UiMgr, 0) */
bool InvGate(const Objects& o);    /* off 0xe6c198 */
bool MapGate(const Objects& o);    /* off 0xe6c24c */
/* Cheap reads only (no game call): checks 1, 3, 4; menuGate stays false and loading false. The caller sets
   `loading` from the LoadTracker and calls MenuGate itself (logic.hpp GateMayRun). */
GameplayInputs Gameplay(const Objects& o);
/* Player position (PlayerInfo actor +0x3a4/+0x3b4/+0x3c4); false when unreadable or not finite. */
bool PlayerPos(const Objects& o, float* x, float* y, float* z);
uint32_t PauseMode(const Objects& o);
uint32_t SubState(const Objects& o);
uint32_t WorldPaused();

/* ---- save flags (read only) ---- */
bool FlagBool(const Objects& o, const char* name, bool* out);
bool FlagS32(const Objects& o, const char* name, int32_t* out);
bool FlagF32(const Objects& o, const char* name, float* out);
bool FlagS32Elem(const Objects& o, const char* name, int32_t index, int32_t* out);
bool FlagVec3Elem(const Objects& o, uint32_t arrayIndex, int32_t index, float out[3]);
Tri FlagTri(const Objects& o, const char* name);

/* ---- player gates and tags ---- */
void ReadGates(const Objects& o, PlayerGates& g);
bool TagTest(const Objects& o, const char* name, uint32_t crc, bool* out);
void ReadTags(const Objects& o, const ItemFields& it, ItemTags& t);

/* ---- PouchItem ---- */
bool ReadItem(uintptr_t item, ItemFields& f, bool* inInventory);
/* held slots: item pointers (0 = empty) */
void ReadHeld(const Objects& o, uintptr_t out[5], uint8_t b8[5], uint8_t b9[5]);

/* ---- function calls ---- */
bool CallBoolNoArgs(uintptr_t fnOff, bool* out);
bool CallBool1(uintptr_t fnOff, uintptr_t a0, bool* out);
int32_t TabCount(const Objects& o, int32_t tab);
uintptr_t TabItem(const Objects& o, int32_t tab, int32_t slot);

/* ---- menu-free item actions. Every wrapper returns the raw x0 after the call (void functions: meaningless,
   logged only). The item's name object is item + 0x28 (inline). */
uintptr_t EquipMgr();                          /* X, 0 = skip the model step */
uintptr_t NameObject(uintptr_t item);
uint64_t PmdmEquip(const Objects& o, int32_t tab, int32_t slot);
uint64_t PmdmUnequip(const Objects& o, int32_t tab, int32_t slot);
uint64_t PmdmTrash(const Objects& o, int32_t tab, int32_t slot);
uintptr_t DefaultName(const Objects& o, int32_t type);
uint64_t ModelForItem(uintptr_t item);                                          /* 1 = acted */
uint64_t HeadHoodTest(uintptr_t headName, uintptr_t upperName);
uint64_t HeadHoodCreate(uintptr_t x, uintptr_t headName, int32_t headValue);
uint64_t DefaultArmor(uintptr_t x, int32_t slot);
void UiRequest(uint32_t bit);                                                  /* ONE argument, no UiMgr */
/* the held manager (u64 at base + 0x1e0c828) is non-zero: required before a hold */
bool HolderUsable(const Objects& o);
/* the game's own "spawn the held actors" call, void f(PMDM); once after the last hold unit */
void SpawnHeldActors(const Objects& o);
/* raw type 7 eat. Food_ReadHearts: int f(const NameObject*), quarter hearts. Food_HeartBonus: int f(table, hearts),
   the converted hearts. Player_Heal: void f(Player*, int total). PouchMgr_UseItem: void f(PMDM, uint tab, int slot, int count). */
int32_t FoodReadHeartsCall(uintptr_t nameObj);
/* effect reads for the eat rules (switched off). out = int32[7]. */
void FoodReadRawEffectCall(uintptr_t nameObj, int32_t* out);
void FoodReadCookedEffectCall(uintptr_t item, int32_t* out);
/* item actions with the menu open (from H2); S = pause screen (type 46). Panels: S + 0x3a18 / 0x3a20 / 0x3a28 (tab id u32 at +0x130, 20 cells: slot id s32 at +0xc78 + 4k). */
struct CellInfo { int panel = -1, k = -1; uintptr_t panelPtr = 0; int32_t before = -1; bool has = false; int32_t count = 0; };
bool PouchSlotHas(const Objects& o, int32_t tab, int32_t slot);               /* read only */
int32_t PouchSlotCountOf(const Objects& o, int32_t tab, int32_t slot);         /* read only */
bool MenuCellFind(uintptr_t S, int32_t tab, int32_t slot, CellInfo* ci);     /* read only */
void MenuRefreshCell(const Objects& o, uintptr_t S, int32_t tab, int32_t slot, CellInfo* ci);   /* SlotHasItem, then SetCellCount or RemoveCell */
/* visible path: the game's own handlers for the cell the menu already shows; S = pause screen */
void MenuMoveCursorCall(uintptr_t S, int32_t cursorId);
void MenuEatCall(uintptr_t S, const char* itemName);   /* 0xe3ed1c(S) then PreviewMgr_PlayEatMessage when the preview manager exists */
void MenuEquipCall(uintptr_t S, bool equip);
void MenuDropCall(uintptr_t S);                        /* 0xe3e990(S) then the screen virtual +0x210 "mc_discard" */
void MenuHoldStartCall(uintptr_t S);
void MenuHoldUnitCall(uintptr_t S);
bool MenuVisibleEntryWordsOk(uintptr_t* badOff);
/* map pin place / remove (H1, gameplay only). The entry words of the three functions are compared at start (nso_words.py). */
bool MapPinEntryWordsOk(uintptr_t* badOff);
void MapPlaceBySlotCall(uintptr_t mgr, int32_t slot, float x, float z);
/* icon->vtable[0xc8 / 8](icon, 0) when that slot is the stamp (stamp = true) or pin commit; false (nothing called) otherwise */
bool MapIconHideCall(uintptr_t icon, bool stamp);
uint64_t MenuRecordEquip(uintptr_t S, uintptr_t item);
uint64_t MenuRecordUnequip(uintptr_t S, uintptr_t item);
int MenuRefreshAllEquipMarks(uintptr_t S);                                     /* Panel_RefreshEquipMarks on every non-null panel; returns the count */
int MenuRefreshArmorMarks(uintptr_t S, int32_t tab);                           /* panel index used, -1 when no panel shows the tab (nothing called) */
/* entry-word check of the menu functions above; false and the offset of the first mismatch */
bool MenuEntryWordsOk(uintptr_t* badOff);
bool FoodLifeFull(bool* full);                         /* Food_IsLifeFull(table); false when there is no table */
uintptr_t FoodTable();                                  /* u64 at base + 0x1e171c0, 0 = none */
void StatsIncrement();                                  /* counter 13 += 1 when the stats object exists */
void PlayerClearFoodEffectsCall(uintptr_t player, bool all);
uint64_t GdtResetOne(uintptr_t resetOff);               /* one reset, w0 = 0 (and s0 = 0.0f); returns x0 (low bit = accepted) */
uint64_t GdtSetInt(uintptr_t setterOff, int32_t v);     /* (w0 = v, w1 = 0); returns x0, low bit 1 = written, 0 = refused */
uint64_t GdtSetFloat(uintptr_t setterOff, float v);     /* (s0 = v, w0 = 0); same */
/* write-manager state: GdtMgr = u64 at (u64 at base + 0x1d66478); lock byte at +0xbea, u32 at +0xc18 (bit 18). 0 / false when unreadable. */
uintptr_t GdtMgrPtr();
bool GdtLockByte(uint8_t* v);
bool GdtFlags18(uint32_t* v);
void PlayerBuffCall(uintptr_t methodOff, uintptr_t player, int32_t level, float duration);   /* (x0 = player, w1 = level, s0 = duration) */
int32_t FoodConvertMaxLifeAddCall(int32_t out3);       /* needs FoodTable() != 0 */
void PlayerAddMaxLifeCall(uintptr_t player, int32_t amount);   /* (player, w1 = amount, s0 = 0.0f) */
void PlayerRestoreStaminaCall(uintptr_t player, float amount);
void PlayerAddMaxStaminaCall(uintptr_t player, float amount);  /* (player, s0 = amount, s1 = 0.0f) */
void PlayerRefillStaminaFullCall(uintptr_t player);
void PlayerRefreshFoodEffectsCall(uintptr_t player);    /* (player, w1 = 0) */
/* emit the first resolving key of the list on the real player's SLink user. Returns the key used, nullptr when none resolved. */
const char* PlayEatSoundKeys(uintptr_t player, const char* const* keys, int n);
int32_t FoodHeartBonusCall(int32_t hearts);
void PlayerHealCall(uintptr_t player, int32_t total);
void PouchUseItemCall(const Objects& o, int32_t tab, int32_t slot, int32_t count);
/* heldMgr = u64 at base + 0x1e0c828; its state word at + 0xa78; bit 0 set = HOLDX (a trashed unit would be lost) */
uintptr_t HeldMgr();
bool HoldxWordSet(bool* set);
uint64_t PlayerUnequipModel(uintptr_t player, uintptr_t defaultName);           /* (player, name, 0x1e, -1, &zero8) */
uint64_t ModelRelease(uintptr_t x, int32_t slot);
int32_t HeldCount(const Objects& o);                                            /* number of PMDM held entries */
/* H + 500 (u32, logged), 0 when H is 0 or unreadable */
uint32_t HoldFlags(const Objects& o);
/* The game's "menu closed" message (void f(UiMgr, const uint32* id)) and the player's equipment consumer
   (void f(player)); both only after Trigger preconditions */
void MenuClosed(uintptr_t ui, uint32_t id);
void ConsumeEquipment(uintptr_t player);
/* read-only: first flagged item of a type in list order, 0 = none */
uintptr_t ItemOfType(const Objects& o, int32_t type);

}  // namespace botwcmp::game
