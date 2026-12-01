// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* BotW 1.9.0 companion module: pure logic, no game memory, no exlaunch/libnx headers.
   Everything here is host-testable (tests/test_logic.cpp). */
#pragma once

#include <cstddef>
#include <cstdint>

namespace botwcmp {

/* ------------------------------------------------------------------ JSON writer (no heap) */
class JsonWriter {
public:
    JsonWriter(char* buf, size_t cap) : m_buf(buf), m_cap(cap) { Reset(); }
    void Reset();
    void BeginObject();
    void EndObject();
    void BeginArray();
    void EndArray();
    void Key(const char* k);
    void Str(const char* s);
    void StrN(const char* s, size_t n);
    void Int(int64_t v);
    void UInt(uint64_t v);
    void Bool(bool v);
    void Null();
    /* scaled / 10^decimals, e.g. Fixed(-10335, 1) -> -1033.5 */
    void Fixed(int64_t scaled, int decimals);
    /* A float rounded to `decimals` places; NaN/inf or out of range writes null. */
    void Float(float v, int decimals);
    /* Key + value helpers */
    void KStr(const char* k, const char* s) { Key(k); Str(s); }
    void KInt(const char* k, int64_t v) { Key(k); Int(v); }
    void KBool(const char* k, bool v) { Key(k); Bool(v); }
    void KFloat(const char* k, float v, int d) { Key(k); Float(v, d); }

    const char* Data() const { return m_buf; }
    size_t Size() const { return m_len; }
    bool Ok() const { return !m_overflow && m_depth == 0; }
    bool Overflow() const { return m_overflow; }

private:
    void Put(char c);
    void PutRaw(const char* s, size_t n);
    void Sep();
    char* m_buf;
    size_t m_cap;
    size_t m_len = 0;
    bool m_overflow = false;
    int m_depth = 0;
    uint32_t m_needComma = 0;   /* bit per depth: an element was written at that depth */
    bool m_afterKey = false;
};

/* ------------------------------------------------------------------ small helpers */
uint64_t Fnv1a(const void* data, size_t n, uint64_t h = 0xcbf29ce484222325ull);
uint64_t FnvStr(const char* s, uint64_t h = 0xcbf29ce484222325ull);
/* The fingerprint the module compares game code with: FNV-1a 64 over the n 32-bit words as little-endian bytes (the
   order they have in memory). Only this hash of the code it checks is kept, never the code itself. */
uint64_t CodeHash(const uint32_t* words, int n);
uint64_t FnvU64(uint64_t v, uint64_t h);
int64_t RoundF(float v);                         /* half away from zero; 0 for NaN, clamped to +-2^53 */
bool Finite(float v);
bool StrEq(const char* a, const char* b);
bool StartsWith(const char* s, const char* prefix);
size_t StrLen(const char* s);
/* Bounded copy that always terminates; returns length. */
size_t CopyStr(char* dst, size_t cap, const char* src);

/* atan2 in degrees, result in (-180, 180]. Accuracy better than 0.01 degree. */
float Atan2Deg(float y, float x);
/* facing: degrees = atan2(m02, -m22), normalized 0..360, rounded to an integer (360 -> 0). */
int FacingDeg(float m02, float m22);
/* Smallest absolute difference between two angles in degrees (0..180). */
int AngleDiff(int a, int b);

/* area from map type / name strings (either may be null). Returns null when unknown/absent. */
const char* AreaFor(const char* mapType, const char* mapName);

/* food effect id -> kind (-1 hearts, 2 extra_hearts, 4 heat, 5 cold, 6 shock, 10..16; ids 1 and 3 do not exist -> "unknown") */
const char* EffectKind(int typeId);
/* the `effect` object of an item. `hearts` is ALWAYS the quarter hearts the item restores (id 2: all = 120); `level` is the raw int
   level; derived fields per kind: stamina (14) wheels = min(level, 3000) / 1000, extra stamina (15) extraWheels = min(level * 0.2, 2.0),
   extra hearts (2) extraHearts = ceil(level / 4). `duration` in seconds. */
constexpr int kAllHeartsQuarter = 120;
struct FoodEffect {
    const char* kind = "hearts";
    int typeId = -1, hearts = 0, level = 0, duration = 0;
    bool hasWheels = false, hasExtraWheels = false, hasExtraHearts = false;
    float wheels = 0, extraWheels = 0;
    int extraHearts = 0;
};
FoodEffect MakeFoodEffect(int effectId, int hearts, int level, int duration);
float StaminaWheels(int level);
float ExtraStaminaWheels(int level);
int ExtraHeartsOf(int level);
void WriteEffect(JsonWriter& w, const FoodEffect& e);   /* key "effect": {kind, hearts, value (= hearts, old key), level, duration, typeId, + derived} */

/* category per PouchItem type (0..9); null for other types */
const char* CategoryFor(int type);
/* Category index 0..7 in payload order (weapons, bows, arrows, shields, armor, materials, food, key); -1 otherwise */
int CategoryIndex(int type);
constexpr int kCategoryCount = 8;
extern const char* const kCategoryIds[kCategoryCount];

/* ------------------------------------------------------------------ items */
struct ItemFields {
    int32_t type;      /* +0x18 */
    int32_t value;     /* +0x20 */
    bool equipped;     /* +0x24 */
    int32_t f80, f84;  /* +0x80, +0x84 */
    uint32_t f88;      /* +0x88 */
    float f8c, f90;    /* +0x8c, +0x90 */
    char name[64];
};

int32_t ItemCount(const ItemFields& it);    /* stack count rule */
/* "item:<name>|<identity>" (without the "|n:<k>" part). Returns length, 0 on overflow. */
size_t ItemKeyPrefix(const ItemFields& it, char* out, size_t cap);
/* 1-based ordinal for a new key prefix (length plen) among earlier full keys (list order). */
int KeyOrdinal(const char* const* earlierKeys, int n, const char* prefix, size_t plen);
/* True when `key` (a full key) has exactly this prefix followed by "|n:". */
bool KeyHasPrefix(const char* key, const char* prefix, size_t plen);
/* Appends "|n:<k>" to a prefix. Returns length, 0 on overflow. */
size_t ItemKeyFinish(char* key, size_t len, size_t cap, int ordinal);

/* ------------------------------------------------------------------ action rules */
enum Action : uint32_t {
    kActEat = 1u << 0,
    kActEquip = 1u << 1,
    kActUnequip = 1u << 2,
    kActDrop = 1u << 3,
    kActHold = 1u << 4,
};
/* Tri-state for values read from the game: a value that could not be read is Unknown and never enables an action. */
enum class Tri : uint8_t { False = 0, True = 1, Unknown = 2 };
inline Tri TriOf(bool found, bool v) { return !found ? Tri::Unknown : (v ? Tri::True : Tri::False); }

struct PlayerGates {      /* computed once per state build */
    bool none = true;     /* P_none */
    Tri wlock = Tri::Unknown;
    Tri busyDrop = Tri::True;
    Tri busyHold = Tri::True;
    Tri ms = Tri::Unknown;
    Tri s11 = Tri::Unknown;
    Tri holdx = Tri::Unknown;
    int heldUsed = 0;     /* non-null held slots 0..5 */
    Tri changeEquipProhibition = Tri::Unknown;
    Tri trashProhibition = Tri::Unknown;
    Tri carryProhibition = Tri::Unknown;
    Tri eatProhibition = Tri::Unknown;   /* EatProhibition (UseProhibition is read too, see ActionsFor) */
    Tri useProhibition = Tri::Unknown;
};
struct ItemTags {         /* tag test results; Unknown when the tag test could not run */
    Tri canUse = Tri::Unknown, eatItem = Tri::Unknown, important = Tri::Unknown, heroSoul = Tri::Unknown,
        warpIcon = Tri::Unknown, drinkItem = Tri::Unknown /* label only */, noHold = Tri::Unknown /* tag 0x80e484a4 */,
        fairy = Tri::Unknown /* tag 0xe1dde8d1, type 7 only */,
        cookResult = Tri::Unknown /* tag 0x30a3552e, read for type 8 only */;
};
uint32_t ActionsFor(const ItemFields& it, const ItemTags& tags, const PlayerGates& g);
/* Logging: every condition of the `eat` rule on its own ("canuse=1 eatitem=1 drink=0 held0=1 eatP=0 useP=0
   prohibit=eatP:0 n=3"; 1/0 = true/false, ? = unknown; `prohibit` names the flag the rule uses: eatP when EatItem,
   else useP), so a log shows which condition keeps `eat` off. */
void EatConditions(const ItemFields& it, const ItemTags& tags, const PlayerGates& g, char* out, size_t cap);
/* Menu-free eat by item type alone (the older rule): only raw type 7. Types 8 (raw without the CookResult tag,
   cooked dishes) are refused by it. `eat` is offered in the pushed `actions` only for enabled types. */
inline bool EatEnabledForType(int type) { return type == 7; }
inline uint32_t OfferedActions(uint32_t predicted, int type) { return EatEnabledForType(type) ? predicted : (predicted & ~(uint32_t)kActEat); }
constexpr const char* kEatNotEnabledMessage = "Eating this from the app is not enabled yet.";
/* ---- eat rules: the decision table below is ON, except the chew/gulp sound (off: it does not work on the real player).
   EatEnabledForType above is kept for the raw type 7 tests; the per-item decision is EatEnabledForItem. ---- */
constexpr bool kEatRaw8Confirmed = true;           /* type 8 without CookResult */
constexpr bool kEatCookedPlainConfirmed = true;    /* cooked dish whose effect read gives out[0] == -1 */
constexpr bool kEatDrinkConfirmed = true;          /* DrinkItem dishes */
constexpr bool kEatFairyConfirmed = true;          /* Animal_Insect_F (the fairy) */
constexpr bool kEatEffect15Confirmed = true;       /* extra stamina (raise or refill, EatExtraStaminaChoice) */
constexpr bool kEatSoundConfirmed = false;         /* eat sound on the real player: does not work; the code stays, the switch stays false */
/* one constant per buff id (index = effect id; 3, 7, 8, 9 and ids above 16 do nothing in the game; 15 is kEatEffect15Confirmed) */
constexpr bool kEatBuffIdConfirmed[17] = {false, false, true /* 2 yellow hearts */, false, true /* 4 heat */, true /* 5 cold */,
                                          true /* 6 shock */, false, false, false, true /* 10 attack */, true /* 11 defense */,
                                          true /* 12 stealth */, true /* 13 speed */, true /* 14 energizing */, false /* 15: see above */,
                                          true /* 16 flame guard */};
/* The switches as one value, so the host tests can run the ON paths with their own copy; the device code always passes the default. */
struct EatConfirms {
    bool raw8 = kEatRaw8Confirmed, cookedPlain = kEatCookedPlainConfirmed, drink = kEatDrinkConfirmed, fairy = kEatFairyConfirmed,
         effect15 = kEatEffect15Confirmed, sound = kEatSoundConfirmed;
    bool buff[17] = {};   /* index = effect id */
    constexpr EatConfirms() { for (int i = 0; i < 17; i++) buff[i] = kEatBuffIdConfirmed[i]; }
    constexpr bool Buff(int id) const { return id == 15 ? effect15 : (id >= 2 && id <= 16 && buff[id]); }
    constexpr bool AnyBuff() const { for (int id = 2; id <= 16; id++) if (Buff(id)) return true; return false; }
};
constexpr bool EatBuffConfirmed(int id) { return EatConfirms{}.Buff(id); }
/* What kind of eat an item is. Fairy is a type 7 item and is told apart by name (the only actor with tag 0xe1dde8d1). */
enum class EatKind : uint8_t { Raw7, Raw8, Cooked, Drink, Fairy, Unsupported };
constexpr const char* kFairyName = "Animal_Insect_F";
EatKind EatKindOf(int type, const char* name, const ItemTags& t);
/* The kind's confirm switches (Cooked/Drink: plain or at least one buff id; the effect read then decides the exact case). */
bool EatKindConfirmed(EatKind k, const EatConfirms& c = EatConfirms{});
bool EatEnabledForItem(int type, const char* name, const ItemTags& t, const EatConfirms& c = EatConfirms{});
inline uint32_t OfferedActionsFor(uint32_t predicted, bool eatEnabled) { return eatEnabled ? predicted : (predicted & ~(uint32_t)kActEat); }
/* After the effect read (out[0] = effect id, -1 = none): Plain (hearts only), Buff, or Refuse (case not confirmed; nothing was changed yet). */
enum class EatDecision : uint8_t { Plain, Buff, Refuse };
EatDecision EatDecide(EatKind k, int effectId, const EatConfirms& c = EatConfirms{});
/* the clear block runs when an effect exists and |duration| > 0.01. */
bool EatNeedsClear(int effectId, float duration);
/* buff case classes by effect id. */
enum class BuffCase : uint8_t { None, MaxLife, Simple, Speed, RestoreStamina, ExtraStamina };
BuffCase EatBuffCase(int effectId);
/* id 2: the case is skipped when the table field (u32 at table + 0x54) is greater than out[3] (as unsigned). */
bool EatMaxLifeSkip(uint32_t tableField, int32_t out3);
/* id 15: raise only when the current extra stamina is known and below out[4], else refill only. */
enum class ExtraStamina : uint8_t { Raise, RefillOnly };
ExtraStamina EatExtraStaminaChoice(bool currentKnown, float current, float out4);
/* the flags a buff case sets, to verify within 1 s instead of CurrentHart. name/type/expected value; returns the count (0..6).
   id 2: Item_LifeMaxAdd (s32) = the converted value, time 0; id 15 raise: Item_EnergyMaxAdd (f32) = out[4], time 0; speed: three pairs; others: one pair
   (level s32 = out[1], time f32 = out[5], frames). Ids 14 and the refill branch set no flag. */
/* countdown = a buff TIME flag: the game counts it down every frame, so it matches while 0 < value <= expect + 0.5 */
struct EatFlagCheck { const char* name; bool f32; float expect; bool countdown = false; };
int EatExpectedFlags(int effectId, int level, float durationFrames, int lifeConv, float out4, bool raise15, EatFlagCheck out[6]);
bool EatFlagMatches(const EatFlagCheck& c, bool readable, float value);   /* unreadable never mismatches */
/* the item data carries confirm = true when the game's menu would ask (effect -1, hearts > 0, life full) or (effect 14, stamina full,
   hearts < 1 or life full). Never a refusal. EatConfirmPossible = which reads are worth making. */
/* a setter is accepted when the low bit of its return is 1. A reset (whose return type is not certain) counts as refused only when
   it returned 0 AND the write manager reports a lock (lock byte or bit 18). */
inline bool EatSetAccepted(uint64_t ret) { return (ret & 1) != 0; }
inline bool EatResetRefused(uint64_t ret, bool lockKnown, uint8_t lockByte, bool flags18Known, uint32_t flags18) {
    return (ret & 1) == 0 && ((lockKnown && lockByte != 0) || (flags18Known && flags18 != 0));
}
/* ---- base fields (written by Player_Add*) and DERIVED fields (what gameplay / HUD / the flag write-back use) of the player ---- */
struct BuffFieldSet {
    int baseLevel, baseTime;   /* player offsets; baseTime 0 = none */
    int derLevel, derTime;     /* derived offsets; 0 = none (stealth has none; extra hearts / stamina have a level only) */
    bool levelF32;             /* level stored as f32 (extra stamina) */
    bool atLeast = false;      /* extra hearts / stamina: the derived value never drops, so it passes when level >= expected and time == 0 */
};
/* the sets of an effect id (speed: three), 0 for ids that have none (14, unknown) */
int EatBuffFields(int effectId, BuffFieldSet out[3]);
/* Player_RefreshFoodEffects(p, false) is called once after the Add* calls of these ids; never for 14 */
bool EatNeedsRefresh(int effectId);
/* pass test: derived level == expected (+-0.5) and derived time in (0, expected + 0.5] (counting down) */
bool EatDerivedMatches(float level, float time, float levelExpect, float timeExpect);
/* which sets are verified: the timed buffs (a derived level AND time offset); 2, 15 and stealth are logged only */
bool EatDerivedVerifiable(const BuffFieldSet& s);
/* the pass test of one set: timed buffs as EatDerivedMatches; extra hearts / stamina (atLeast): level >= expected - 0.5 and |time| <= 0.5 */
bool EatDerivedPass(const BuffFieldSet& s, float level, float time, float levelExpect, float timeExpect);
bool EatConfirmPossible(int effectId, int hearts);
bool EatNeedsConfirm(int effectId, int hearts, bool lifeFull, bool staminaFull);
/* the heal total passed to Player_Heal = out[3] + converted hearts when out[2] >= 1; -1 = no heal call. */
int EatOutHealTotal(int out2, int converted);
/* the game's clamp (Food_HeartBonus): min(requested, max life - current life), never negative; evaluated AFTER Player_AddMaxLife */
int EatClampHeal(int requested, int life, int maxLife);
/* message id (0x8000092..98) of the food kind, from the tags in the order of the game's PreviewMgr_PlayEatMessage. */
uint32_t EatMessageKind(const char* name, bool fairy, bool drink, bool bizarre, bool skewer, bool cookResult);
/* Candidate SLink keys for a message id (first that resolves wins); n = 0 for any other id. */
const char* const* EatSoundKeys(uint32_t messageId, int* n);
/* raw type 7: total = Food_HeartBonus(table, hearts) only when hearts > 0 (else 0); Player_Heal runs when total > 0. */
int EatHealTotal(int hearts, int converted);
/* Verify of the heal within 1 s: the hearts save flag reaches before + total (the HUD may lag). After 1 s a partly applied heal
   (clamped at the maximum) or an already full player also passes; otherwise the heal did not happen. */
enum class EatHearts : uint8_t { Pending, Ok, NotHealed };
EatHearts EatHeartsCheck(int before, int after, int total, int maxHearts, uint64_t elapsedMs);
/* Names in payload order; writes into the JSON array. */
void WriteActions(JsonWriter& w, uint32_t mask);
/* ---- the game's own button words (USen SystemWindow_00.msbt: 0032 Eat, 0040 Drink, 0024 Use, 0027 Equip, 0028 Remove, 0029 Drop, 0025 Hold) ---- */
const char* EatWord(const ItemTags& t);   /* DrinkItem -> "Drink"; else EatItem -> "Eat"; else "Use" */
void WriteLabels(JsonWriter& w, uint32_t mask, const char* eatWord);   /* key "labels": {action: word} for the offered actions only (nothing when mask is 0) */
const char* ConfirmText(int effectId);   /* PauseMenuMantan_00 0000 / 0005 for effect -1 / 14, else nullptr */
/* ---- actions with the pause menu open (popupMode S + 0x3630 is NOT a gate term) ---- */
struct MenuGateIn {
    bool uiMgr = false;
    uint32_t pauseMode = 0, phase = 0;      /* UiMgr + 0x64c24 (mode, 1 = inventory), + 0x64c2c (menu phase, 0 = idle / accepting input) */
    bool screen46 = false;
    bool popupPresent = false;      /* type 57 item popup */
    bool confirmPresent = false;    /* type 60 confirmation window */
    bool eventRunning = false;
};
/* nullptr = the menu-driven path may run; else the busy reason ("in_cutscene" for an event, "in_menu" for every other menu state) */
const char* MenuActionBlocker(const MenuGateIn& in);
/* "eat,equip,..." for logs; "-" when empty */
void ActionList(uint32_t mask, char* out, size_t cap);

/* Action name <-> bit; 0 when unknown. */
uint32_t ActionBit(const char* name);

/* refusal reason when the action is not offered. */
const char* RefuseReasonForItem(uint32_t action, const ItemFields& it, const PlayerGates& g);

/* ------------------------------------------------------------------ menu-free item actions */
/* One game-side step. No H notification (0xd42aec) and no hold mode / held-set calls (0xd423dc, 0xd42748: they act
   on the menu preview actor). A hold unit is PmdmTrash alone. */
enum class Op : uint8_t {
    PmdmEquip, PmdmUnequip, PmdmTrash, ModelEquip, ModelUnequip, UiRequest,
    EatReadHearts, EatConvert, EatHeal, PouchUse,   /* eat, raw type 7 */
    EatReadOut, EatStats, EatClear, EatBuff, EatHealOut, EatSound,   /* the other eat rules (see kEat*Confirmed) */
    MenuEquip, MenuUnequip,   /* pouch call + the screen's record call + equip marks (menu open; the models follow at menu close) */
};
/* A group runs in ONE frame (ops in order); consecutive groups run in consecutive frames, one group per frame. */
struct Group {
    Op ops[6];
    int n;
    bool checkAction;    /* re-check that the item still lists the action before this group */
    bool hold;           /* a hold unit (capacity re-check instead of the action bit) */
};
struct Plan {
    Group g[8];
    int n;
};
/* units: hold units wanted (1..5), ignored otherwise. n == 0 when the action does not apply to the type. */
/* menu = the inventory is open: equip / unequip use the Menu* ops, no eat sound group, arrows have no plan (refused by the caller). */
void BuildPlan(uint32_t action, int type, bool equipped, int units, Plan* out, EatKind eatKind = EatKind::Raw7, const EatConfirms& confirms = EatConfirms{}, bool menu = false);
/* helpers on the pause screen's grid: k (0..n-1) of the cell whose slot id equals `slot`, -1 when none; the panel index (0..n-1) whose tab id
   equals `tab` (present[i] false = null panel), -1 when none. */
int FindCellIndex(const int32_t* slots, int n, int32_t slot);
/* With the inventory open, the game's own handlers (visible path, animation and sound, cursor stays on the cell, no tab paging) are used
   only when the item's tab is the tab the menu shows, settled (target == center, |slide offset| < 0.1) and its cell is on screen; else the silent path. */
bool MenuPathVisible(int32_t itemTab, int32_t center, int32_t target, float off, bool cellFound);
int PanelIndexForTab(const uint32_t* tabs, const bool* present, int n, int32_t tab);
/* player model slot for an item type (0 sword, 1 shield, 2 bow, 3 head, 4 upper, 5 lower), -1 for none. */
int ModelSlotForType(int type);
/* only hold needs H (the message sender is H + 0x198); it is refused (busy / unknown / kNoHolderMessage)
   before any trash when H is 0. Equip, unequip and drop do not use H. */
bool ActionNeedsHolder(uint32_t action, bool equipped);
constexpr const char* kNoHolderMessage = "The game can't hold items right now.";
/* units the module may hold: wanted clipped to the free slots (5 - heldUsed) and the stack count. 0 = none. */
int HoldUnits(int wanted, int heldUsed, int count);
/* before every hold unit: free slot, HOLDX false, stack count >= 1. */
bool HoldUnitOk(int heldUsed, int count, Tri holdx);
/* Re-read just before a call: ok, or stale (item gone / moved / changed since the command), or refused (action no longer
   listed). Later groups of one action pass sameState = true (their own earlier groups changed the state). */
enum class Recheck : uint8_t { Ok, Stale, Refused };
Recheck RecheckItem(bool found, bool samePtr, bool sameKey, bool sameState, uint32_t actions, uint32_t bit);
/* ---- the "menu closed" trigger that makes the player take loaded models and held items ---- */
constexpr uint32_t kMenuClosedMsg = 0x7800005;
constexpr const char* kShowsLaterMessage = "Shows next time you open the menu.";
constexpr const char* kHoldNeedsMenuMessage = "Open and close the menu to hold them.";
/* Which actions need the trigger: equip/unequip of types 0, 1, 3, 4, 5, 6 (arrows have no model), a drop of an equipped
   item (its unequip half), and hold. */
bool ActionNeedsTrigger(uint32_t action, int type, bool equipped);
struct TriggerInputs {
    uint32_t pauseMode = 1;
    bool worldPaused = true;
    bool gameplay = false;        /* no event, no load, a player, the gameplay gate (GameplayBlocker == null) */
    Tri wlock = Tri::Unknown, busyDrop = Tri::Unknown, busyHold = Tri::Unknown;
    Tri ms = Tri::Unknown, s11 = Tri::Unknown;   /* the "attacking / drawing the bow" states */
    bool otherAction = false;     /* another module action (travel, item) is running */
};
/* Trigger preconditions, all of them, evaluated right before the call. Unknown never passes. */
bool TriggerReady(const TriggerInputs& in);
/* preconditions for the hold spawn call `0xd9a67c(PMDM)` (once, after the last unit): the gameplay gate (this includes a
   player and no event / load), no menu, the held manager present with HOLDX clear, a player, busyHold false. */
struct HoldSpawnInputs {
    uint32_t pauseMode = 1;
    bool gameplay = false;       /* GameplayBlocker == null: the gameplay gate, no event, no load */
    bool player = false;
    bool heldMgr = false;        /* held manager (u64 at base + 0x1e0c828) non-zero */
    Tri holdxClear = Tri::Unknown;   /* heldMgr + 0xa78 bit 0 clear */
    Tri busyHold = Tri::Unknown;
};
bool HoldSpawnReady(const HoldSpawnInputs& in);
/* The sequencing after a model change (pure, host-tested). One step per run: 1. the menu-closed message one frame after the last
   model call (waits up to 2 s for the preconditions); 2. the player consumer when a slot is still loaded (st == 2) one
   second after step 1 (never for hold); hold instead checks player + 0xd11 == 1 within 1 s and calls nothing else. */
class Trigger {
public:
    enum class Do : uint8_t { None, SendClosed, SendHold, CallConsumer, Finish };
    enum class Outcome : uint8_t { Pending, Verified, ShowsLater, HoldNeedsMenu, HoldNotStarted };
    struct In {
        uint64_t frame, nowMs;
        bool ready;            /* TriggerReady */
        bool anySlotLoaded;    /* some X slot has st == 2 */
        bool verified;         /* equip/unequip: X slots back to 0 and a change in player + 0xc98 */
        /* hold: verified = heldMgr + 0x300 set, a78 & 0x10, our entry bytes == 1, player + 0xd11 == 1, held count unchanged */
    };
    static constexpr uint64_t kReadyWaitMs = 2000, kSettleMs = 1000;
    void Begin(bool isHold, uint64_t lastModelFrame, uint64_t nowMs);
    Do Step(const In& in);
    Outcome Result() const { return m_outcome; }
    bool Active() const { return m_state != State::Idle && m_state != State::Done; }
    bool Sent() const { return m_sent; }
    bool ConsumerCalled() const { return m_consumed; }

private:
    enum class State : uint8_t { Idle, Armed, WaitReady, Sent, Consumed, Done };
    State m_state = State::Idle;
    bool m_hold = false, m_sent = false, m_consumed = false;
    uint64_t m_frame = 0, m_beginMs = 0, m_sentMs = 0, m_consMs = 0;
    Outcome m_outcome = Outcome::Pending;
    Do Done(Outcome o) { m_state = State::Done; m_outcome = o; return Do::Finish; }
};
/* Stamina push: PlayerInfo + 0xa4 (f32) / 1000. False when not finite or negative. */
bool StaminaWheels(float raw, float* out);

/* ------------------------------------------------------------------ in gameplay */
struct GameplayInputs {
    bool playerInfo = false, playerActor = false;   /* check 1 */
    /* check 2: the run state is NOT a load signal (it stays 7 during the whole fast-travel load); a load is
       tracked by LoadTracker instead (event flag, position jump, in-gameplay test) */
    bool loading = false;
    bool evtMgr = false, eventRunning = true, eventLockBit = true;  /* check 3 */
    bool uiMgr = false;
    uint32_t pauseMode = 1, subState = 1;           /* check 4 */
    bool menuGate = false;                          /* check 5 */
};
/* Returns null when in gameplay, else the busy reason: loading, in_cutscene, in_menu, unknown. */
const char* GameplayBlocker(const GameplayInputs& in);
/* True when checks 1, 3 and 4 hold and no load is tracked: the cheap reads say the in-gameplay test (check 5, a
   read-only game call) may be made. */
bool GateMayRun(const GameplayInputs& in);
/* True when game functions (gates, flag getters, player-state tests) may be called: a player, no event, no load.
   Menus are included (an open menu is no load); the check-5 gate itself follows GateMayRun. */
bool GameCallsAllowed(const GameplayInputs& in);

/* Pause sub-state timeline (UiMgr + 0x64c24 mode, + 0x64c2c sub): opening shows (mode 0->M, sub 0->3)
   for one frame, then (M->M, sub 3->0) while the menu stays open; closing shows (M->0, sub 0->5), then (0->0, 5->0).
   So "inventory open" is mode 1 with sub 2 or 3, or sub 0 after that was seen in the same mode. Update once per frame. */
class MenuTracker {
public:
    void Update(uint32_t mode, uint32_t sub);
    bool InventoryOpen() const;
    void Reset() { m_mode = 0xFFFFFFFFu; m_sub = 0xFFFFFFFFu; m_sawOpen = false; }

private:
    uint32_t m_mode = 0xFFFFFFFFu, m_sub = 0xFFFFFFFFu;
    bool m_sawOpen = false;
};

/* World load / stage change tracker. Signals: the event flag (the warp event and the arrival
   event run with evt=1), the player position jumping between two frames, the player actor vanishing or changing.
   A travel started by the module arms it at its event. It ends when the world has been quiet (no event, no menu,
   a player) for 1 s after a jump (or 12 s after arming without one) AND the in-gameplay test passes. */
class LoadTracker {
public:
    static constexpr uint64_t kQuietMs = 1000, kNoJumpMs = 12000;
    static constexpr float kJumpUnits = 20.0f;
    struct In {
        bool playerPresent;     /* PlayerInfo and player actor non-zero */
        bool playerChanged;     /* actor pointer differs from the last frame (both non-zero) */
        bool eventRunning;      /* event running or event lock bit */
        bool menuOpen;          /* pause mode or sub-state non-zero */
        bool jumped;            /* position moved more than kJumpUnits since the last frame */
    };
    void Update(const In& in, uint64_t now, uint64_t ticksPerMs);
    void ArmTravel(uint64_t now);   /* the module's own travel saw its event start */
    bool Active() const { return m_active; }
    /* quiet long enough that the in-gameplay test may be called while still tracked */
    bool ReadyToProbe() const { return m_active && m_ready; }
    void Finish() { m_active = false; m_ready = false; m_jumpSeen = false; m_quietSince = 0; }
    void Reset() { Finish(); m_hadPlayer = false; }

private:
    bool m_active = false, m_ready = false, m_jumpSeen = false, m_hadPlayer = false;
    uint64_t m_armedAt = 0, m_quietSince = 0;
};
/* Squared distance test for the jump signal (units are game units; walking is well below 1 unit per frame). */
bool PositionJumped(float x0, float y0, float z0, float x1, float y1, float z1);

/* ------------------------------------------------------------------ travel pre-checks */
struct TravelInputs {
    const char* gameplayBlocker = "unknown";  /* from GameplayBlocker */
    bool pointKnown = false;
    Tri unlocked = Tri::Unknown;
    bool mapGate = false;                     /* off 0xe6c24c */
    Tri hasSlate = Tri::Unknown;              /* IsGet_PortableUnit */
    Tri warpProhibited = Tri::Unknown;        /* off 0xd394c0 */
    bool uiBit64c31_4 = true, uiBit64c32_5 = true;
    Tri sheikPadDemo = Tri::Unknown, telescopeDemo = Tri::Unknown;
    bool pairEmpty = false;                   /* UiMgr+0x650a8 and +0x650b0 both zero */
    bool worldPaused = true;
};
struct Verdict {
    const char* status;   /* null = go; else "busy", "refused", "error" */
    const char* reason;   /* may be null */
    const char* message;  /* may be null */
};
/* checksPointIndependent: only checks 1, 4, 5, 6, 7 (for status.canWarp). */
Verdict TravelPrecheck(const TravelInputs& in, bool checksPointIndependent);

/* ------------------------------------------------------------------ command parsing */
struct Command {
    char type[16];
    char id[96];        /* the decoded id string */
    bool hasId;
    bool idIsString;
    int64_t basedOn;
    bool hasBasedOn;
    char action[24];
    bool hasAction;
    char item[160];
    bool hasItem;
    char point[32];
    bool hasPoint;
    int64_t count;
    bool hasCount;
    bool countValid;    /* count is an integer */
    double x, z;        /* args x / z (pin_place) */
    bool hasX, hasZ;
    char icon[24];      /* args icon (pin_place) */
    bool hasIcon;
    char pin[64];       /* args pin (pin_remove): a map.pins id */
    bool hasPin;
};
/* Parses one JSON object. Returns false for malformed JSON (out->type empty). Unknown fields are skipped;
   strings longer than a field are marked absent (not truncated). */
bool ParseCommand(const char* json, size_t n, Command* out);

/* ------------------------------------------------------------------ map entries */
constexpr int kStampCap = 100;     /* stamps in total (M-H) */
constexpr int kPinColors = 5;
/* The `icon` name of a user entry: kinds 37..41 -> red, blue, yellow, green, purple; 27..36 -> stamp_0..stamp_9 (the picture per kind is not known, the
   asset side maps the index); anything else "pin". */
void PinIconName(int32_t kind, char* out, size_t cap);
/* map menu slot of a kind: 27..32 -> 0..5, 37..41 -> 6..10, 33..35 -> 11..13; -1 for 36 (no button) and every other kind. */
int PinSlotForKind(int32_t kind);
/* What a pin_place icon asks for: AnyPin = "pin" (the first free color), Kind = a color name or stamp_<0..9> (*kind set), Bad = every other name. */
enum class PinReq : uint8_t { Bad, AnyPin, Kind };
PinReq PinRequestFromIcon(const char* icon, int32_t* kind);
/* First unused color 0..4, -1 when all five are used. */
int FirstFreePinColor(const bool used[5]);
/* "<prefix>:[<idx>:]<round x>:<round z>"; idx < 0 leaves it out. Used for death:x:z, guide:i:x:z, challenge:i:x:z, medallion:0:x:z, pin:kind:x:z (prefix "pin:<kind>" by the caller). */
void MapEntryId(char* out, size_t cap, const char* prefix, int idx, float x, float z);

/* ------------------------------------------------------------------ stale tracking */
/* Per item key: last pushed count/equipped/held and the seq in which one of them last changed. Fixed size, no heap. */
class ItemTracker {
public:
    static constexpr int kMax = 512;
    struct Entry {
        uint64_t keyHash;
        int32_t count;
        int32_t held;
        bool equipped;
        bool seen;       /* present in the current build */
        uint64_t lastChange;
    };
    void Clear();
    /* Call BeginBuild, then Observe for every item of a state that is being pushed with `seq`, then EndBuild. */
    void BeginBuild();
    void Observe(uint64_t keyHash, int32_t count, bool equipped, int32_t held, uint64_t seq);
    void EndBuild();   /* drops keys not observed */
    const Entry* Find(uint64_t keyHash) const;
    int Size() const { return m_n; }

private:
    Entry m_e[kMax];
    int m_n = 0;
};
class PointTracker {
public:
    static constexpr int kMax = 160;
    void Clear();
    void Observe(int index, bool unlocked, uint64_t seq);
    bool Known(int index) const { return index >= 0 && index < kMax && m_known[index]; }
    bool Unlocked(int index) const { return Known(index) && m_unlocked[index]; }
    uint64_t LastChange(int index) const { return Known(index) ? m_last[index] : 0; }

private:
    bool m_known[kMax] = {};
    bool m_unlocked[kMax] = {};
    uint64_t m_last[kMax] = {};
};

/* ------------------------------------------------------------------ map reveal: discovered points */
/* `points[i].discovered`: the s32 `Location_<key>` flag > 0. Unknown when the flag could not be read. */
Tri DiscoveredFromLocation(bool readOk, int32_t value);
/* Folds the discovered state of n points into a state hash (a flip, or Unknown <-> known, changes the hash). */
uint64_t HashDiscovered(const Tri* d, int n, uint64_t h);
/* Name rule: point id -> found flag. TowerNN -> Location_MapTowerNN, TamurulHatago_02 -> Location_TamourHatago2,
   every other id (a points.json "id@warp" form uses the part before the "@") -> Location_<id>. False when the name does not fit. */
bool FoundFlagName(const char* pointId, char* out, size_t cap);
/* Logging: reports a change of a raw Location_ value between two reads (the first read of a flag is no change). */
class LocWatch {
public:
    static constexpr int kMax = 256;
    void Clear();
    /* Returns true when a flag that was read before is now read with another value; *oldValue is the previous one. A flag
       that becomes unreadable keeps its last value (no change reported) so a transient failure is not a change. */
    bool Observe(int index, bool readOk, int32_t value, int32_t* oldValue);

private:
    bool m_known[kMax] = {};
    int32_t m_value[kMax] = {};
};

/* Stale decision for an item command. `existsNow`/`countNow`/...: a fresh read; `tracked` may be null. */
struct ItemNow {
    bool exists;
    int32_t count;
    bool equipped;
    int32_t held;
};
bool ItemStale(int64_t basedOn, uint64_t currentSeq, const ItemTracker::Entry* tracked, const ItemNow& now);
/* Tracker-only part (before any game read). */
bool ItemStaleTracked(int64_t basedOn, uint64_t currentSeq, const ItemTracker::Entry* tracked);
bool PointStale(int64_t basedOn, uint64_t currentSeq, const PointTracker& t, int index, Tri unlockedNow);

/* ------------------------------------------------------------------ rates */
struct PlayerSample {
    float x, y, z;
    int facing;
    bool valid;
};
class PlayerRate {
public:
    /* ticksPer100ms: counter ticks in 100 ms. Returns true if the player section should be pushed now. */
    bool ShouldPush(const PlayerSample& s, uint64_t now, uint64_t ticksPer100ms) const;
    void Pushed(const PlayerSample& s, uint64_t now) { m_last = s; m_lastT = now; m_have = true; }
    void Reset() { m_have = false; }

private:
    PlayerSample m_last{};
    uint64_t m_lastT = 0;
    bool m_have = false;
};
/* Every-N-frames gate: true on frames where frame % n == 0. */
inline bool EveryN(uint64_t frame, uint32_t n) { return n != 0 && frame % n == 0; }

/* ------------------------------------------------------------------ result envelopes */
/* Writes {"v":1,"type":"result","id":<id>,"status":..,"reason":..,"message":..}; reason/message omitted when null. */
void WriteResult(JsonWriter& w, const Command& c, const char* status, const char* reason, const char* message);
void WriteAck(JsonWriter& w, const Command& c);
void WriteLoadingEvent(JsonWriter& w, bool active);

/* status hearts split. life/total = UiMgr + 0x48/0x4c, eRaw = player + 0x1ffc (all s32 quarter hearts). Returns false when total < 0
   (nothing is written: the caller keeps hearts/heartsMax raw and omits extraHearts). eRaw is clamped to 0..total. */
struct HeartsSplit { int32_t hearts, heartsMax, extraHearts; };
bool SplitHearts(int32_t life, int32_t total, int32_t eRaw, HeartsSplit* out);

}  // namespace botwcmp

/* ------------------------------------------------------------------ the points table
   The travel points and the other drawn points with their save flags. Nothing of it is built into the module: JiNX reads it
   from the player's own game files and sends it once after the hello, as the module message
   {"type":"points.table","format":1,"rows":"<rows>",...}. Rows are separated by ';', fields by ',':
     P,<id>,<kind 0 shrine | 1 tower>,<unlock flag>,<clear flag or empty>,<warp map>,<warp pos>,<found flag or empty>
     E,<id>,<found flag>
   Every field holds only A-Z a-z 0-9 _ - / . @. Until a table is loaded the module has no points (count 0). */
namespace botw_points {

enum class Kind : uint8_t { Shrine = 0, Tower = 1 };

struct Point {
    const char* id;          /* the marker's MessageID */
    Kind kind;
    const char* unlockFlag;  /* Open_DungeonNNN / MapTower_NN */
    const char* clearFlag;   /* Clear_DungeonNNN, null for towers */
    const char* warpMap;     /* WarpDestMapName */
    const char* warpPos;     /* WarpDestPosName */
    const char* foundFlag;   /* the marker's SaveFlag (s32 > 0 = discovered), null when none */
};

/* every other point the app draws (stables, towns, landmarks, Divine Beasts; a second record of an id as id@warp) */
struct Extra {
    const char* id;
    const char* foundFlag;
};

constexpr int kMaxPoints = 160;   /* = PointTracker::kMax */
constexpr int kMaxExtra = 96;
constexpr int kMaxFound = kMaxPoints + kMaxExtra;   /* = LocWatch::kMax */
constexpr size_t kPoolSize = 32 * 1024;

struct Table {
    Point points[kMaxPoints];
    Extra extra[kMaxExtra];
    int count = 0;
    int extraCount = 0;
    char pool[kPoolSize];   /* the strings, NUL-terminated */
};

/* Loads a "points.table" message (json, n bytes, not NUL-terminated) into *out. All or nothing: on any problem (not that
   message, another format, a bad row, a character outside the set, over a limit) it returns false and *out is left with
   count = extraCount = 0. *why gets a short reason. */
bool ParseTable(const char* json, size_t n, Table* out, const char** why);
/* True when the message is a "points.table" message (whatever its content). */
bool IsTableMessage(const char* json, size_t n);

}  // namespace botw_points
