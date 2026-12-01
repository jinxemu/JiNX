// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* TotK 1.4.3 companion module: pure logic, no game memory, no exlaunch/libnx headers.
   Everything here is host-testable (tests/test_logic.cpp).
   The game-neutral parts (JSON writer, command parser, trackers, load tracker) are in ../common. */
#pragma once

#include <cstddef>
#include <cstdint>

#include "command.hpp"
#include "json_writer.hpp"
#include "trackers.hpp"
#include "util.hpp"

namespace totkcmp {

using cmpcommon::JsonWriter;
using cmpcommon::Tri;

/* ================================================================== 1 build check, 12 function entry words */
/* The 20-byte build ID at off 0x3568440 (end of read-only data). */
constexpr uintptr_t kBuildIdOffset = 0x3568440;
constexpr size_t kBuildIdSize = 20;
extern const uint8_t kBuildId[kBuildIdSize];
/* The code at the entry of every function the module calls (or hooks), checked by fingerprint: `words` 32-bit words
   at `off` (2, or 4 for functions whose first two words are a shared prologue, e.g. Gmd_GetVec2 vs Gmd_GetU64) must
   have `hash` = cmpcommon::CodeHash. Only the hash is kept, not the code. */
struct EntryWords { const char* name; uint32_t off; uint8_t words; uint64_t hash; };
extern const EntryWords kEntryWords[];
extern const int kEntryWordCount;
/* Single words further into a function (prologues shared by several functions), by fingerprint too. */
struct ExtraWord { const char* name; uint32_t off; uint64_t hash; };
extern const ExtraWord kExtraWords[];
extern const int kExtraWordCount;
/* Reads `n` bytes / one word at base + off. Returns false when unreadable. */
struct MemoryReader {
    void* ctx;
    bool (*readBytes)(void* ctx, uint32_t off, uint8_t* out, size_t n);
    bool (*readWord)(void* ctx, uint32_t off, uint32_t* out);
};
bool BuildIdMatches(const MemoryReader& m);
/* -1 when every row matches, else the index of the first row that does not (or cannot be read); rows of kExtraWords
   count after kEntryWords (index kEntryWordCount + k). */
int FirstEntryMismatch(const MemoryReader& m);
/* The same over any tables (tests). */
int FirstEntryMismatchIn(const MemoryReader& m, const EntryWords* rows, int nRows, const ExtraWord* extra, int nExtra);
const char* EntryRowName(int index);

/* ================================================================== names are Murmur3 hashes */
/* MurmurHash3 x86 32-bit over the plain name bytes (no terminator). Seed 0 is the game's. */
uint32_t Murmur3(const void* data, size_t len, uint32_t seed = 0);
uint32_t Murmur3Str(const char* s);

/* ================================================================== hash constants (the hash value is the fact) */
namespace hash {
/* top-level structs */
/* MapData bools (log lines only; Gmd_GetBoolFlag; MapLayer_FromPosition reads them; names not confirmed) */
constexpr uint32_t MapDataFlagBd12317d = 0xbd12317d, MapDataFlagA35ba227 = 0xa35ba227;   /* the member hashes */
constexpr uint32_t MapDataIsOpenGround = 0x511f940c, MapDataIsOpenUnderGround = 0x8f14dc88;   /* the flat flags, read with Gmd_GetBoolFlag */
constexpr uint32_t GameOverReason = 0x60bc8cfc, PlayerDeath = 0xb7c85d63, DefenseFailure = 0x8c9ff391, OpenDoorFailure = 0x40068eae;
constexpr uint32_t PlayerStatus = 0x060890b0, Pouch = 0x123f62a0, MapData = 0xa642eddc, ArrivalPointState = 0x2372e7b4,
                   DungeonState = 0xee7517dc, KeyCrystalDungeonState = 0x7b2631f0, IsVisitLocation = 0x59eb9ab3,
                   TowerAreaStruct = 0x0f8193a7 /* name unknown */, RecipeCard = 0xe0accf30, IsGet = 0xade0ef78,
                   LightBallBud = 0x319c53a0;
/* members */
constexpr uint32_t Content = 0x4290322e, Name = 0x25efa387, StockNum = 0x22344481, Life = 0x0355c603, ExtraLife = 0x054dedbe,
                   RecordExtraLife = 0xee199c3a, EquipIndex = 0x90b81999, SerialNumber = 0x559d3210, IsValid = 0xe1754905,
                   IsNew = 0x237f2f02, IsFavorite = 0x1eddd8fa, ValidNum = 0xb58ae121, Combined = 0x42a18401, Effect = 0xecff4f2a,
                   Type = 0x746585e5, Value = 0x446d8c20, Level = 0x195a67f5, Time = 0xaa1f82b8, LifeRecover = 0x515632a9,
                   Price = 0x439cc54e, ColorVariation = 0x9a5f7490, Head = 0x05777012, Upper = 0xedb97ebf, Bottom = 0xeecbbe92,
                   ArmorEquipStruct = 0x07d8b094 /* name unknown */, MaxLife = 0xaf7068e9, BreakLife = 0x4717128e,
                   Stamina = 0x1372cb24, MaxStamina = 0xdc24f72b, ExtraStamina = 0x4ddf9f0d, MaxEnergy = 0x694f1d2d,
                   CurrentRupee = 0xc995bbb8, CurrentPos = 0xbf031fb5, CurrentDir = 0xadf50650, IconData = 0x4895b920,
                   StampData = 0xb5a89823, MapPinData = 0x306068b1, WarpMarkerData = 0x79c4de59, DeadIcon = 0x086d8410,
                   Pos = 0x90dcd485, Rot = 0xbb8399fe, Index = 0x01a2d418;
/* pouch tab members under `Pouch` */
constexpr uint32_t TabWeapon = 0x1719538f, TabBow = 0x53711589, TabArrow = 0x59663556, TabShield = 0xd1db100c,
                   TabArmor = 0x12ff5492, TabMaterial = 0x3913209d, TabFood = 0xe50f33bc, TabSpecialParts = 0x4b9eeb51,
                   TabKeyItem = 0x70085901, TabSpecialPower = 0x86442051;
/* state values (hashed strings) */
constexpr uint32_t Open = 0x1818ec02, Close = 0x8a88c430, Clear = 0x62965740, Enter = 0x7e731eee, Hidden = 0x04a35d72,
                   Appear = 0x7698141c, PointAndActiveWarp = 0x5d07718e, Invalid = 0x7e3d1e46, None = 0xb6eede09;
/* weapon modifier names the game maps to kinds */
constexpr uint32_t AttackUp = 0xa9384c6c, AttackUpPlus = 0xdad10617, DurabilityUp = 0xd5cad39b, DurabilityUpPlus = 0xb2c943ee,
                   FinishBlow = 0xd0efac53, LongThrow = 0x9659c804, RapidFire = 0x7d505bc4, FiveWay = 0x934069cd,
                   GuardUp = 0x37eae30f, GuardUpPlus = 0x0b3c94e5, ZoomRapid = 0xc28977b9;
/* stamp types */
/* MapPinData Type colour enum (flat 0x1b62aa42), StampData Layer enum (member 0x192819fa, flat 0xd2025694) */
constexpr uint32_t PinRed = 0x6e1a9181, PinBlue = 0xe2911aba, PinYellow = 0xc03f6678, PinGreen = 0x7c9b6ddb, PinPurple = 0x7f0ae256,
                   PinLightBlue = 0x01666931;
constexpr uint32_t Layer = 0x192819fa, LayerSky = 0xb1085c38, LayerGround = 0x24950135, LayerUnderground = 0xf0235d8d;
constexpr uint32_t StampSword = 0xb3005873, StampPot = 0x9f0d8121, StampHuman = 0x0a8749f6, StampRhombus = 0x57bd0c79,
                   StampHeart = 0xc6aa2e79, StampStar = 0x55511229, StampTreasureBox = 0x0aedde59, StampSkull = 0x3028107d,
                   StampLeaf = 0x51b0bed0, StampOre = 0x8093120e;
}  // namespace hash

/* Every constant above whose name is known, with that name: the tests hash each name and compare, and the module
   re-checks a few at start (a broken Murmur3 copy would otherwise read the wrong members silently). */
struct NamedHash { const char* name; uint32_t value; };
extern const NamedHash kNamedHashes[];
extern const int kNamedHashCount;
/* True when Murmur3 reproduces the canary constants. */
bool HashSelfTest();

/* menu screens: name and hash. The last has an unknown name. */
constexpr int kScreenCount = 22;
struct ScreenName { const char* name; uint32_t hash; };
extern const ScreenName kScreens[kScreenCount];

/* ================================================================== layers, facing */
enum class Layer : uint8_t { Sky = 0, Surface = 1, Depths = 2, Unknown = 255 };
/* MapLayer_FromPosition(pos, true): 2 = depths, 1 = surface, 0 = sky (the game's ids). */
Layer LayerFromGameId(uint32_t id);
const char* LayerName(Layer l);   /* "sky" / "surface" / "depths"; null for Unknown */

/* facing: degrees = atan2(d.x, d.z), normalized 0..360 (360 -> 0), 0 = north, clockwise, rounded to an integer.
   The axis convention is measured: the log prints the raw direction. */
int FacingDeg(float dirX, float dirZ);

/* ================================================================== status */
/* Stamina and extra stamina: the HUD divides by 3000 per wheel (measured). False when not finite or negative. */
constexpr float kStaminaPerWheel = 3000.0f;
bool StaminaWheels(float raw, float* out);
/* Hearts are quarter hearts (4 per heart, measured). Usable cap = MaxLife - BreakLife. */
constexpr int kQuartersPerHeart = 4;
int UsableQuarterHearts(int maxLife, int breakLife);
/* Whole hearts and the remaining quarters, for log lines ("10.25" = 41 quarters). */
void QuartersToHearts(int quarters, int* whole, int* quarter);
/* Rule E: the player has nothing to gain from health. Life == MaxLife or Life == MaxLife - BreakLife. */
Tri HealthFull(bool lifeOk, int life, bool maxOk, int maxLife, bool breakOk, int breakLife);
/* Stamina >= MaxStamina (a HUD deficit of 0). */
Tri StaminaFull(bool stOk, float stamina, bool maxOk, float maxStamina);

/* ================================================================== inventory */
constexpr int kTabCount = 9;   /* 0 Weapon, 1 Bow, 2 Arrow, 3 Shield, 4 Armor, 5 Material, 6 Food, 7 SpecialParts, 8 KeyItem */
constexpr int kMaxEntriesPerTab = 450;
extern const uint32_t kTabHash[kTabCount];
extern const char* const kCategoryIds[kTabCount];   /* weapons, bows, arrows, shields, armor, materials, food, devices, key */
inline const char* CategoryFor(int tab) { return tab >= 0 && tab < kTabCount ? kCategoryIds[tab] : nullptr; }
/* Tabs whose count is StockNum; for the others `count` is 1. */
bool TabHasStock(int tab);
/* Tabs with durability (Life / ExtraLife / Combined / Effect modifier): 0, 1, 3. */
inline bool TabIsGear(int tab) { return tab == 0 || tab == 1 || tab == 3; }
/* Tabs with an EquipIndex (armor uses the sub-struct): 0, 1, 2, 3 and 4. */
inline bool TabHasEquip(int tab) { return tab >= 0 && tab <= 4; }
/* Tabs whose entries slotsMax (ValidNum) is sent: 0, 1, 3. */
inline bool TabHasSlotsMax(int tab) { return TabIsGear(tab); }

/* weapon modifier kinds and food effect kinds. */
const char* ModifierKind(uint32_t typeHash);   /* snake_case kind; "unknown" for a hash the game does not map */
const char* EffectKindFromName(const char* effectName);   /* app effect kinds ("hearts", "attack_up", ...); "unknown" otherwise */
const char* EffectKindFromHash(uint32_t typeHash);        /* the same through Murmur3 of those names */
/* The 72-entry food effect list at off 0x364eb78 holds names; its index is the enum. */
constexpr int kFoodEffectTableSize = 72;

/* What one pouch entry reads as. A member that could not be read is absent (has* false): never zero. */
struct ItemFields {
    int tab = -1;
    int index = -1;
    char name[64] = {};
    bool hasStock = false;  int32_t stock = 0;          /* StockNum */
    bool hasLife = false;   int32_t life = 0;           /* Life */
    bool hasExtraLife = false; int32_t extraLife = 0;   /* ExtraLife */
    bool hasFuse = false;   char fuseName[64] = {};     /* Combined.Name (empty = no fuse) */
    bool hasFuseLife = false; int32_t fuseLife = 0;     /* Combined.Life */
    bool hasEffectType = false; uint32_t effectType = 0;
    bool hasEffectValue = false; int32_t effectValue = 0;
    bool hasEffectLevel = false; int32_t effectLevel = 0;   /* Effect.Level (food) */
    bool hasEffectTime = false; int32_t effectTime = 0;
    bool hasLevel = false;  int32_t level = 0;          /* Level (armor upgrade, L) */
    bool hasRecover = false; int32_t recover = 0;       /* LifeRecover, quarter hearts (food) */
    bool hasDye = false;    uint32_t dye = 0;           /* ColorVariation hash (armor) */
    bool hasNew = false;    bool isNew = false;
    bool hasFavorite = false; bool isFavorite = false;
    bool hasSerial = false; int32_t serial = 0;
    bool equipped = false;
};
/* The pushed `count`: StockNum for the stack tabs, else 1. 0 when the stack count could not be read (the entry is left out). */
int32_t ItemCount(const ItemFields& it);
bool ItemCountKnown(const ItemFields& it);

/* stable item key: "item:<name>|<identity>" (without the "|n:<k>" part). Absent numbers print as "-".
   Returns the length, 0 on overflow. */
size_t ItemKeyPrefix(const ItemFields& it, char* out, size_t cap);

/* ================================================================== held items */
struct HeldEntry { int32_t index; int count; };
/* One entry per distinct index (newest first order of first appearance), count = number of ring elements with that index. */
int AggregateHeld(const int32_t* ringIndices, int n, HeldEntry* out, int cap);
int RingOccurrences(const int32_t* ringIndices, int n, int32_t index);

/* ================================================================== ActorInfo facts and action rules */
enum Action : uint32_t {
    kActEat = 1u << 0,
    kActEquip = 1u << 1,
    kActUnequip = 1u << 2,
    kActDrop = 1u << 3,
    kActHold = 1u << 4,
};
/* Strings from the ActorInfo record: +0x90 item kind, +0x98 use/eat kind. Compared by content. */
struct ActorFacts {
    bool found = false;
    bool kindKnown = false;  char kind[40] = {};
    bool useKnown = false;   char useKind[40] = {};
    bool hasHearts = false;  int32_t hearts = 0;   /* +0x130 hearts of a raw material (quarter hearts) */
    bool hasEdible = false;  uint8_t edible = 0;   /* u8 +0x15c (the material eat button's second term) */
    bool hasStack = false;   uint8_t stack = 0;    /* u8 +0x15d stackable */
};
bool KindIsNotPushToPouch(const ActorFacts& f);
bool KindIsMasterSword(const ActorFacts& f);   /* MasterSword or BrokenMasterSword */
/* The eight use kinds that the eat rule accepts. */
bool IsEatUseKind(const char* useKind);

/* Player-state values, computed once per state build. */
struct ActionContext {
    bool inGameplay = false;
    bool menuOpen = false;               /* The pouch menu's gate holds (actions with the menu open) */
    int menuPage = -1;                   /* the page shown (0..8) when menuOpen */
    Tri flag4fe = Tri::Unknown;          /* SystemFlag4fe69c14 */
    bool carryKnown = false;             /* P+0x1ad8 and P+0x1af0 readable */
    int carryCount = 0, carryCapacity = 0;
    /* enable terms of the game's popup */
    Tri w33 = Tri::Unknown;              /* bit 33 of u64 at W + 0x658 */
    Tri canDrop = Tri::Unknown;          /* Pouch_CanDropNow() */
    Tri canHold = Tri::Unknown;          /* Pouch_CanHoldNow() */
    Tri dropEventBlock = Tri::Unknown;   /* event active AND GameData flag 0x35c62e1c */
    /* the eat question */
    bool lifeOk = false, maxOk = false, breakOk = false;
    int32_t life = 0, maxLife = 0, breakLife = 0;
};
/* Tab 6 only: Effect.Type == None. Tab 5 always counts as None. Unknown when Effect.Type could not be read. */
Tri EffectIsNone(const ItemFields& it);
/* carried = units of this entry already in the two carry lists (as the game's HasFreeUnits counts). The module's own rules AND
   the game's popup rules (a grayed or unreadable button is never offered). */
uint32_t ActionsFor(const ItemFields& it, const ActorFacts& facts, const ActionContext& ctx, int carried);

/* ================================================================== the game's popup: buttons, words, label ids, grayed */
constexpr int kLabelEquip = 1001, kLabelRemove = 1002, kLabelDrop = 1003, kLabelHold = 1004, kLabelDrink = 1005,
              kLabelEat = 1006, kLabelUse = 1009, kLabelUseEnergy = 1028;
/* Dispatcher action ids (PouchScreen_DispatchAction w1) */
constexpr int kActIdEquip = 1, kActIdRemove = 2, kActIdDrop = 3, kActIdHold = 4, kActIdDrink = 5, kActIdEat = 6, kActIdUse = 9,
              kActIdUseEnergy = 28;
struct EatWord { const char* word = nullptr; int labelId = 0; int actionId = 0; bool energy = false; };
/* The eat button of an item: tab 5 / 6 and the ActorInfo use kind (compared as a C string). False: no eat button. */
bool EatWordFor(int tab, const char* useKind, EatWord* out);
struct Buttons {
    uint32_t shown = 0;     /* kAct* bits the popup shows (Equip shows as equip, Remove as unequip) */
    uint32_t enabled = 0;   /* of those, enabled by the game's rule */
    uint32_t greyed = 0;    /* of those, greyed by the game's rule (unreadable terms are in neither) */
    EatWord eat;
};
Buttons GameButtons(const ItemFields& it, const ActorFacts& f, const ActionContext& c, int carried);
/* units free for the menu (the game's HasFreeUnits): stackable: StockNum - carried >= 1; non-stackable: a name */
bool HasFreeUnits(const ItemFields& it, const ActorFacts& f, int carried);

/* ================================================================== eat at full hearts: the game asks, never refuses */
struct EatConfirm { bool need = false; int labelId = 0; const char* text = nullptr; const char* variant = "none"; };
/* `eatActionId` = EatWord.actionId (6 Eat, 5 Drink, 9 Use; 28 never asks here). */
EatConfirm EatConfirmFor(const ItemFields& it, int eatActionId, const ActionContext& c);

/* ================================================================== hidden tabs, the menu */
constexpr int kPouchTabsWithPower = 12;   /* tab-level IsValid for tabs 0..11 (11 = SpecialPower) */
constexpr int kPageSystem = 8;
int PageOfTab(int tab);                   /* 0..7 for tabs 0..8 and 11, -1 otherwise */
bool TabOnPage(int tab, int page);
const char* PageCategory(int page);       /* the app's category id of a page's first tab; "system" for page 8; null otherwise */
/* Category visible: OR of the tab-level IsValid of the page's tabs; Unknown when none is True and one is unreadable. */
Tri CategoryVisible(int tab, const Tri valid[kPouchTabsWithPower]);
/* grid cell of an entry on its page: arrows follow the bows (bowCap + index); other tabs: the index. */
int CellIndexFor(int tab, int index, int bowCap);
struct MenuGateIn {
    bool screenFound = false, vtableOk = false;
    uint8_t state16e = 0;               /* u8 S+0x16e: 2 = open and active (1 opening, 3 closing) */
    int8_t request16d = 0;              /* s8 S+0x16d: < 0 = close requested */
    Tri s6c0 = Tri::Unknown, s308 = Tri::Unknown;   /* u8 S+0x6c0 (popup decide path) / u8 S+0x308 (cursor re-placed) != 0 */
    Tri lock1fcc3 = Tri::Unknown;       /* u8 P + 0x1fcc3 != 0 */
    Tri popupOpen = Tri::Unknown;       /* popup part state != 0 */
    Tri carryMode = Tri::Unknown, takeMode = Tri::Unknown, backMode = Tri::Unknown;   /* P+0x1ac4 / +0x1ef5 / +0x1fcbd != 0 */
    bool recipeOpen = false, otherScreenOpen = false;
    bool playerOk = false;
    Tri event = Tri::Unknown, loading = Tri::Unknown;
    int page = -1;                      /* PouchModel_GetCurrentPage */
};
/* Null when actions may run with the menu open; else the busy reason (in_cutscene, loading, in_menu, unknown). */
const char* MenuGateBlocker(const MenuGateIn& in);
enum class MenuPath : uint8_t { Handler, Silent, Refuse };
struct MenuChoice { MenuPath path = MenuPath::Refuse; int actionId = 0; const char* reason = nullptr; const char* message = nullptr; };
/* the visible tab goes through the game's handler (cursor kept), other tabs silently; hold only on the visible
   Materials page (as in BotW), arrows only on the Bows page; an eat the game would ask about goes silently. */
MenuChoice MenuPathFor(uint32_t action, int tab, int page, int eatActionId, bool confirmNeeded);
constexpr const char* kMsgCloseToHold = "Close the menu to hold.";
constexpr const char* kMsgArrowPage = "Open the Bows page to change arrows.";

/* ================================================================== hold start without the menu */
/* Main action verb: s32 at o+0x28, or s32 at o+0x4c when that is 0x11c. */
int32_t PlayerVerb(int32_t at28, bool ok4c, int32_t at4c, bool* ok);
/* crouching (verb 0xc Crouch / 0x3f CrouchMove) unless PD+0xe50 bit 4. */
Tri IsCrouching(bool verbOk, int32_t verb, bool e50Ok, uint8_t e50);
/* The hold gate: null = go; "Stand up first." when crouching; else "Link cannot hold items right now." (any term unreadable too). */
const char* HoldGateRefusal(Tri lifting, Tri crouching, Tri g1Set, Tri g4Set);
constexpr const char* kMsgStandUp = "Stand up first.";
constexpr const char* kMsgCannotHold = "Link cannot hold items right now.";
inline bool LifterLifting(uint32_t v) { return v == 2 || v == 3; }
/* ================================================================== carry box outside the menu */
/* The mailbox between H1 (frame hook) and H2 (ActorSysJob_Calc hook, actor job thread). State values; each side writes only its own: */
constexpr uint32_t kMbIdle = 0;          /* nothing posted */
constexpr uint32_t kMbPosted = 1;        /* H1 posted a request */
constexpr uint32_t kMbRunning = 2;       /* H2 took it */
constexpr uint32_t kMbDone = 3;          /* H2 finished the pouch work */
constexpr uint32_t kMbCancelPosted = 4;  /* H1 asks H2 for Pouch_CancelCarry */
constexpr uint32_t kMbCancelDone = 5;    /* H2 ran it */
enum class H2Act : uint8_t { None, Add, Push, Cancel, Check, Undo };
struct H2Plan { H2Act act; uint32_t next; };
/* What one H2 call does. phase = u8 AS+0x424 (any other value than 0: no game call at all); added / units = the units added so far / requested;
   lastRet = the last Pouch_CarryAdd result (-1 none yet, 0 refused, 1 added). One CarryAdd per call; the push is its own call after the last add
   and only when at least one unit went in; `next` is the state to publish once the act ran.
   7.4d (kind 1, an add to the carry Link already holds): held = H2's own carryHeld re-check (-1 not made yet, 0 failed, 1 passed); the first call makes it
   (Check) and a failed one ends the job with nothing added. The cancel is then Pouch_CarryRemoveIndex once per unit added (Undo; `undone` = calls so far),
   never Pouch_CancelCarry. kind 0 (the first hold) ignores kind / held / undone. */
H2Plan H2Decide(uint32_t state, uint8_t phase, int added, int units, int lastRet, int kind = 0, int held = -1, int undone = 0);
enum class HoldJob : uint8_t { Wait, NoH2, Lifted, CancelNoAdd, CancelNoPush, CancelNoLift, CancelStuck, Finish };
constexpr int kHoldH2Frames = 30, kHoldLiftFrames = 90, kHoldStuckFrames = 300;
/* What H1 does in one frame of a hold job. fr = H1 frames since the post; frDone = H1 frames since the state was first seen as Done;
   h2Ran = the H2 call counter moved since the post; pushOk = -1 not run, else Pouch_PushCarryToBox's result. */
HoldJob HoldJobStep(uint32_t state, int fr, int frDone, bool h2Ran, int added, int pushOk, bool lifting);

/* ================================================================== add to the carry Link already holds */
/* Lifting the carry box or something else. lift = u32 L+0x98, lser / lslot = the lift target's serial / slot (L+0xe0 / L+0xd8),
   bser / bslot = the carry box entry's serial / slot (E+0x10 / E+8; serial 0xffffffff = none), mode = u8 P+0x1ac4, n = s32 P+0x1ad8. */
enum class CarryClass : uint8_t {
    NotLifting,   /* lift not 2 or 3: a first hold */
    Other,        /* lifting, but not the carry box */
    Ending,       /* lifting the box, but the carry lists say it is ending (mode != 1 or n < 1) */
    Held,         /* carryHeld */
};
CarryClass ClassifyCarry(uint32_t lift, uint32_t lser, uint64_t lslot, uint32_t bser, uint64_t bslot, int mode, int n);
constexpr uint32_t kNoSerial = 0xffffffffu;
constexpr int kAddJudgeFrames = 30;   /* H1 waits this long after Done for the count to show */
struct AddVerdict { bool go; const char* reason; const char* message; };   /* reason / message null when go */
/* The H1 pre-check of an add and its refusals. room = capacity - held units. */
AddVerdict AddGate(CarryClass c, int room, Tri crouching);
/* Why an add that put in no unit is refused: held = H2's re-check (1 passed: CarryAdd refused the first unit = hands_full; 0 failed: by the class now). */
AddVerdict AddNoneAdded(int held, CarryClass nowClass);
/* Units to add: wanted clipped to room and free units. */
int AddUnits(int wanted, int room, int freeUnits);
enum class AddJob : uint8_t { Wait, NoH2, NoneAdded, Ended, Success, UndoStuck, UndoNoPush, UndoNoCount, Finish };
/* What H1 does in one frame of an add job. cls = carryHeld class now (H1's reads + H2's box entry); countRose = s32 P+0x1ad8 ==
   before + added. NoneAdded / Ended end the job at once (nothing to undo); the Undo* values post the undo to H2. */
AddJob AddJobStep(uint32_t state, int fr, int frDone, bool h2Ran, int added, int pushOk, CarryClass cls, bool countRose);
constexpr const char* kMsgHoldingElse = "Link is holding something else.";
constexpr const char* kMsgAddFailed = "The game did not add the item.";
constexpr const char* kMsgItemsAway = "Link put the items away.";

/* ================================================================== cooked food */
/* A dish whose only effect is a buff (no hearts): eating it changes neither hearts nor stamina at once.
   effectIndex = the 72-name table index of Effect.Type, -1 when unknown. */
bool IsBuffOnlyDish(const ItemFields& it, int effectIndex);
constexpr const char* kMsgNotSupported = "Not supported yet.";

/* ================================================================== 16 map parity */
/* the stem of a stage path: after the last '/' or '\\', before the first '.'. */
bool StemFromPath(const char* path, char* out, size_t cap);
/* temples */
constexpr int kTempleCount = 6;
struct TempleInfo {
    const char* id;            /* Location place name = point id */
    const char* label;         /* LargeDungeonParam label */
    int mgrIndex;              /* LargeDungeonMapMgr record index */
    uint32_t stepFlag;         /* quest step enum flag (0: none, Hyrule Castle) */
    uint32_t getMapFlat;       /* MapData.LargeDungeon.<Label>.IsGetMap (0: none) */
    uint32_t openWarpFlat;     /* OpenWarpPoint_LargeDungeon<X> (fallback travel flag; 0: none) */
    const char* const* active; int activeN;   /* the steps where the temple is the current goal */
};
extern const TempleInfo kTemples[kTempleCount];
int TempleIndex(const char* id);           /* -1 when not a temple */
constexpr uint32_t kStepComplete = 0x4c0a63f4;
/* "locked" (NotReady), "quest" (before the temple), "active" (the temple steps and after, until Complete), "complete"; null unread / no enum */
const char* TempleState(int temple, bool stepOk, uint32_t stepHash);
/* caves */
constexpr uint32_t kIsGetCaveMasterMedal = 0xf456034b;
/* stage hashes */
constexpr uint32_t kIsMiniMapEnable = 0x37de6442, kChallengeIcon = 0x945a57ba, kIsDisplay = 0xc296f565, kPinHeightValid = 0xa625469c;
constexpr int kQuestSlots = 5;
/* pins and stamps from the app */
int PinColourFromIcon(const char* icon);   /* 0..5 red, blue, yellow, green, purple, lightblue; -1 "pin" (first free); -2 other */
uint32_t PinColourHash(int c);              /* 0 for another index */
int PinColourIndex(uint32_t hash);          /* -1 for another hash */
uint32_t StampTypeFromIcon(const char* icon);   /* "stamp_sword" .. "stamp_ore" -> the type hash; 0 otherwise */
Layer LayerFromName(const char* name);      /* "sky" / "surface" / "depths"; Unknown otherwise */
uint32_t StampLayerHash(Layer l);           /* Sky / Ground / Underground; 0 for Unknown */
float PinDefaultY(Layer l);                 /* surface 0, depths -800, sky 2500 (measured) */
uint32_t LayerGameId(Layer l);              /* 0 sky, 1 surface, 2 depths, 0xffffffff unknown */
inline bool InMapBounds(double x, double z) { return x > -6000.0 && x < 6000.0 && z > -5000.0 && z < 5000.0; }
/* "<prefix>[:<idx>]" (idx < 0 leaves it out): "death", "challenge:2" */
void MarkerId(const char* prefix, int idx, char* out, size_t cap);
constexpr const char* kMsgPinFull = "All six pins are placed.";
constexpr const char* kMsgStampFull = "All stamp slots are used.";
constexpr const char* kMsgPinThere = "Can't place a pin there.";
constexpr const char* kMsgFixedMarker = "The game keeps that marker itself.";
constexpr const char* kMsgBadIcon = "That map icon can't be placed from the app.";
void WriteActions(JsonWriter& w, uint32_t mask);
void ActionList(uint32_t mask, char* out, size_t cap);   /* "equip,drop"; "-" when empty */
uint32_t ActionBit(const char* name);                    /* 0 when unknown */
const char* ActionName(uint32_t bit);

/* Refusal when an action is not offered. */
struct Refusal { const char* reason; const char* message; };
Refusal RefuseForItem(uint32_t action, const ItemFields& it, const ActionContext& ctx);
constexpr const char* kMsgHandsFull = "You can't hold any more.";
constexpr const char* kMsgPinsReadOnly = "Pins can't be changed from the app yet.";
constexpr const char* kMsgProbeBuild = "probe build";
constexpr const char* kMsgActionOff = "This action is not enabled yet.";
constexpr const char* kMsgNotChanged = "The game did not change the equipment.";
constexpr const char* kMsgItemNotChanged = "The game did not change the item.";
constexpr const char* kMsgHoldNotStarted = "The game did not start the hold.";
constexpr const char* kMsgHoldUnavailable = "Hold is not available.";   /* H2 could not be installed */
constexpr const char* kMsgTravelNotStarted = "The game did not start the travel.";
constexpr const char* kMsgNoTravel = "You can't travel from here.";
constexpr const char* kMsgNotActivated = "Not activated yet.";

/* Hold units: wanted clipped to the free capacity slots and the free stack units. 0 = none. */
int HoldUnits(int wanted, int capacity, int carried, int freeUnits);

/* Re-read just before a call: ok, or stale (item gone / moved / changed since the command), or refused (action no longer listed). */
enum class Recheck : uint8_t { Ok, Stale, Refused };
Recheck RecheckItem(bool found, bool sameCell, bool sameKey, uint32_t actions, uint32_t bit);

/* ================================================================== gates */
/* The gate terms; a term the module could not evaluate is Unknown. */
struct GateTerms {
    bool playerOk = false;
    Tri event = Tri::Unknown;      /* EventMgr_IsEventActive(EM, false) OR EM+0xa8 bit 14 */
    Tri loading = Tri::Unknown;    /* LoadingPauseMgr bit 1 OR event-request bit 14 OR the jump tracker */
    Tri menu = Tri::Unknown;       /* any menu screen open/busy OR P+0x1fd43 OR SystemFlag4fe69c14 */
    Tri restrict = Tri::Unknown;   /* (u16 at GameSafetyMgr + 0x58) & 0x8004 */
};
bool InGameplay(const GateTerms& t);
/* Null when in gameplay, else the busy reason: loading, in_cutscene, in_menu, unknown. First failing term in the order
   loading, event, menu, restrict, playerOk; a term that is Unknown also gives unknown. */
const char* BusyReason(const GateTerms& t);
/* Game calls other than the gate's own reads are made only with a player, no event and no tracked load; menus are allowed. */
bool CallsAllowed(const GateTerms& t);
/* Why CallsAllowed is false, for the `pos` log line: "ok" when allowed, else "noplayer", "event",
   "loading" (first failing term in that order) or "unknown" (a term that could not be read). */
const char* CallsBlockedReason(const GateTerms& t);

/* GameOverReason is an Enum flag; the value hash names. Null for another hash (print it as hex). */
constexpr uint32_t kGameOverReasonFlag = 0x60bc8cfc;
const char* GameOverReasonName(uint32_t valueHash);
/* Every string the log prints from game memory is cut to printable ASCII: each byte outside 0x20..0x7e becomes '?'.
   Returns true when nothing had to be replaced. */
bool PrintableOnly(char* s);

/* The per-frame position window after DmF_SY_WarpOut. Open for `duration` ticks and at most `maxFrames` lines. */
struct FallWindow {
    bool open = false;
    uint64_t start = 0;
    int frames = 0;
    void Start(uint64_t now) { open = true; start = now; frames = 0; }
    /* True when a line is to be printed for this frame (counts it); closes the window when over. */
    bool Tick(uint64_t now, uint64_t duration, int maxFrames) {
        if (!open) return false;
        if (now - start > duration || frames >= maxFrames) { open = false; return false; }
        frames++;
        return true;
    }
};

/* The read-trace dump. Records are deduplicated by (fn, hash, x30) with a count and the age range (ticks before the dump). */
struct DedupItem { uint32_t fn = 0, hash = 0; uint64_t lr = 0; uint32_t count = 0; uint64_t oldestAge = 0, newestAge = ~0ull; };
struct DedupTable {
    static constexpr int kCap = 96;
    DedupItem items[kCap];
    int n = 0;
    uint32_t dropped = 0;   /* distinct entries that did not fit */
    void Add(uint32_t fn, uint32_t hash, uint64_t lr, uint64_t age) {
        for (int i = 0; i < n; i++) {
            DedupItem& it = items[i];
            if (it.fn == fn && it.hash == hash && it.lr == lr) {
                it.count++;
                if (age > it.oldestAge) it.oldestAge = age;
                if (age < it.newestAge) it.newestAge = age;
                return;
            }
        }
        if (n >= kCap) { dropped++; return; }
        DedupItem& it = items[n++];
        it.fn = fn; it.hash = hash; it.lr = lr; it.count = 1; it.oldestAge = it.newestAge = age;
    }
};
/* Ticks to whole milliseconds (freq ticks per second). */
inline uint64_t TicksToMs(uint64_t ticks, uint64_t freq) { return freq ? ticks / (freq / 1000 ? freq / 1000 : 1) : 0; }

/* A log line is printed every `period` counter ticks and once on every change of its content hash.
   Pure bookkeeping, no game access. */
struct DbgLineGate {
    bool primed = false;
    uint64_t lastHash = 0, lastTime = 0;
    /* True when the line is due now (first call, content changed, or the period elapsed); records it. */
    bool Due(uint64_t contentHash, uint64_t now, uint64_t period) {
        if (!primed || contentHash != lastHash || now - lastTime >= period) {
            primed = true; lastHash = contentHash; lastTime = now;
            return true;
        }
        return false;
    }
};
/* Event term pieces: EM+0x58 non-zero (or the game's own call result), bit 14 of EM+0xa8. */
constexpr uint32_t kEventRequestBit = 1u << 14;
constexpr uint32_t kEventBusyBit = 1u << 11;
constexpr uint32_t kLoadingPauseBit = 1u << 1;      /* u32 at LoadingPauseMgr + 0x78 */
constexpr uint32_t kRestrictMask = 0x8004;          /* u16 at GameSafetyMgr + 0x58 */
constexpr float kJumpUnits = 100.0f;                /* position change between two frames that marks a load */
constexpr uint32_t kLoadStableFrames = 30;

/* ================================================================== map */
constexpr uint32_t kPlaceDungeon = 6, kPlaceLargeDungeon = 7, kPlaceArrivalPoint = 8, kPlaceCave = 13;
/* The place name: the text between the last '/' and the first '.' of "Work/Location/<Name>.game__location__Location.gyml".
   False when the path does not fit or has no name. */
bool PlaceNameFromPath(const char* path, char* out, size_t cap);
/* the StartPos name: type 8 and 7 (temples) -> "StartPos_<Name>", type 6 -> "StartPos_C<Name>". False for other types or over 63 characters. */
bool StartPosName(uint32_t placeType, const char* placeName, char* out, size_t cap);
/* point state from the hashed state value (Gmd_GetStringHash of ArrivalPointState / DungeonState) and, for a Hidden or
   Appear dungeon, the KeyCrystalDungeonState value. */
struct PointState { Tri unlocked = Tri::Unknown; Tri cleared = Tri::Unknown; };
PointState PointStateFor(uint32_t placeType, bool stateOk, uint32_t stateHash, bool keyCrystalOk, uint32_t keyCrystalHash);
/* The name of a state value for the log (Open, Close, ...); "?" for another hash. */
const char* StateName(uint32_t stateHash);

/* Tower areas (Surface and Sky reveal): member "Tower%02d" of the bool struct, NN 0..40. */
constexpr int kTowerCount = 41;
void TowerMemberName(int nn, char* out, size_t cap);   /* "Tower07" */
void TowerRegionId(int nn, char* out, size_t cap);     /* "rg:07" */

/* The 15 Skyview towers as map points "Tower01".."Tower15" (= the game's Location row = StartPos_TowerNN = member Tower%02d).
   Flat flag hashes (Gmd_GetBoolFlag) of IsActivateCannon.TowerNN / IsOpenCannon.TowerNN, index nn - 1. */
constexpr int kSkyviewTowers = 15;
extern const uint32_t kTowerActivateFlat[kSkyviewTowers];
extern const uint32_t kTowerOpenFlat[kSkyviewTowers];
/* "Tower06" for nn 1..15 (false otherwise). */
bool TowerPointId(int nn, char* out, size_t cap);
/* unlocked = IsActivateCannon; discovered = IsOpenCannon OR IsActivateCannon: True if either is true, False if both are
   false, else Unknown. */
struct TowerPointState { Tri unlocked = Tri::Unknown; Tri discovered = Tri::Unknown; };
TowerPointState TowerStateFor(Tri activated, Tri open);

/* Stamps and pins. */
const char* StampName(uint32_t typeHash);   /* "Sword", "Pot", ...; null for a hash that is not a stamp type */
const char* StampIcon(uint32_t typeHash);   /* the app's pin icon for a stamp type ("pin" when the app has none) */
/* Brightbloom buds: three 21-bit fields in a u64, coord = (field - 0x100000) * 5000 / 1048575. */
void DecodeBud(uint64_t packed, float out[3]);
constexpr float kDepthsBudMaxY = -50.0f;    /* buds with y < -50 are Depths buds */
inline bool IsDepthsBud(const float p[3]) { return p[1] < kDepthsBudMaxY; }

/* ================================================================== 8 travel */
struct TravelInputs {
    const char* gameplayBlocker = "unknown";   /* from BusyReason; null = in gameplay */
    bool pointKnown = false;
    Tri unlocked = Tri::Unknown;
    Tri safetyOk = Tri::Unknown;     /* (u16 at GameSafetyMgr + 0x58) & 0x8004 == 0 */
    Tri warpPending = Tri::Unknown;  /* EM + 0x58 != 0 or EM + 0xa8 bit 14 */
};
struct Verdict {
    const char* status;   /* null = go; else "busy", "refused", "error" */
    const char* reason;   /* may be null */
    const char* message;  /* may be null */
};
/* pointIndependent: only the checks that do not depend on the point (for status.canWarp). */
Verdict TravelPrecheck(const TravelInputs& in, bool pointIndependent);
/* After the call: started within 120 frames (EM+0x58 != 0 or bit 14); not started within 15 s = timeout. */
constexpr uint32_t kWarpStartFrames = 120;

/* ================================================================== JSON sections (payload of `totk/1`) */
struct PlayerOut {
    bool valid = false;
    float x = 0, y = 0, z = 0;
    int facing = 0;
    const char* layer = nullptr;   /* "sky" / "surface" / "depths", or null (left out) */
    bool interior = false;         /* Inside a shrine (x, y, z = the shrine's map position) */
    char place[64] = {};           /* the shrine's point id, "" when not a shrine */
};
void WritePlayer(JsonWriter& w, const PlayerOut& p);

struct StatusOut {
    bool hasHearts = false;  int32_t hearts = 0;          /* quarter hearts */
    bool hasHeartsMax = false; int32_t heartsMax = 0;
    bool hasBroken = false;  int32_t broken = 0;
    bool hasExtraHearts = false; int32_t extraHearts = 0;
    bool hasStamina = false; float stamina = 0;           /* wheels */
    bool hasStaminaMax = false; float staminaMax = 0;
    bool hasExtraStamina = false; float extraStamina = 0;
    bool hasRupees = false;  int32_t rupees = 0;
    bool canWarp = false;
    bool busy = true;
};
void WriteStatus(JsonWriter& w, const StatusOut& s);

/* What the item's popup shows and the eat question. */
struct ItemUi { Buttons buttons; EatConfirm confirm; };
/* One item of the payload. `actions` is the mask the module offers (already limited to enabled actions); ui may be null. */
void WriteItem(JsonWriter& w, const ItemFields& it, const char* key, uint32_t actions, const char* effectName, const ItemUi* ui = nullptr);
/* labels {action: word}, labelIds {action: id} for every button the game shows; greyed [actions]. */
void WriteLabels(JsonWriter& w, const Buttons& b);
struct CategoryHeader { bool hasSlotsMax; int32_t slotsMax; };
struct HeldOut { const char* itemKey; int count; };

struct PointOut {
    char id[64] = {};
    Tri unlocked = Tri::Unknown;
    Tri discovered = Tri::Unknown;
    Tri cleared = Tri::Unknown;
    bool travel = false;
    bool omitTravel = false;          /* caves: no travel field (the static value stays) */
    const char* type = nullptr;       /* "temple" */
    const char* state = nullptr;      /* temple state */
    Tri map = Tri::Unknown;           /* temple map collected */
};
void WritePoint(JsonWriter& w, const PointOut& p);

struct PinOut {
    char id[96] = {};
    const char* icon = "pin";
    uint32_t kind = 0;           /* the raw type hash */
    float x = 0, y = 0, z = 0;
    const char* layer = nullptr;
    bool fixed = false;          /* the game's own markers (death, quest): no Remove */
    bool hasKind = true, hasY = true;
};
void WritePin(JsonWriter& w, const PinOut& p);

struct MarkerOut { int32_t index; float x, y, z; };
void WriteMarker(JsonWriter& w, const MarkerOut& m);
struct BudOut { float x, y, z; };
void WriteBud(JsonWriter& w, const BudOut& b);
void WriteRegion(JsonWriter& w, int nn, bool revealed);

/* "pin:<kindhex>:<round x>:<round z>" and "stamp:<name>:<round x>:<round z>" */
/* The main-quest step enum (flat flag 0x3ee80d28), 15 values in this order; the value is Murmur3 of the name.
   Null for another hash. Index 6 is GoToBackOfTempleOfTimeAfterWD (1389697148). */
constexpr uint32_t kMainQuestStepFlag = 0x3ee80d28;
constexpr int kMainQuestStepCount = 15;
const char* MainQuestStepName(uint32_t valueHash);
int MainQuestStepIndex(uint32_t valueHash);   /* 0..14, -1 for another hash */

/* The pin color as the app's icon name ("red", "blue", "yellow", "green", "purple", "lightblue"); "pin" for another hash. */
const char* PinIconName(uint32_t colorHash);
/* The stamp Layer enum value name ("Sky", "Ground", "Underground"); null for another hash (log lines only). */
const char* StampLayerName(uint32_t layerHash);
/* The stamp Layer enum value as the app's layer: Sky -> Sky, Ground -> Surface, Underground -> Depths; Unknown for another hash. */
Layer LayerFromStampEnum(uint32_t layerHash);
/* Id "medallion:<index>:<round x>:<round z>". */
void MedallionId(int32_t index, float x, float z, char* out, size_t cap);


void PinId(uint32_t kind, float x, float z, char* out, size_t cap);
void StampId(const char* name, float x, float z, char* out, size_t cap);

}  // namespace totkcmp
