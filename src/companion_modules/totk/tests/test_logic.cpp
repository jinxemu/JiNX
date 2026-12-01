// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Host tests for the TotK companion module's pure logic (logic.cpp) and the shared code in ../common.
   Build and run with the host test script (clang, ASan/UBSan). */
#include "logic.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <string>

using namespace totkcmp;
using namespace cmpcommon;

static int g_pass = 0, g_fail = 0;
#define CHECK(cond)                                                                  \
    do {                                                                             \
        if (cond) g_pass++;                                                          \
        else { g_fail++; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)
#define CHECK_STR(a, b)                                                                                       \
    do {                                                                                                      \
        const std::string _a = (a), _b = (b);                                                                 \
        if (_a == _b) g_pass++;                                                                               \
        else { g_fail++; std::printf("FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, _a.c_str(), _b.c_str()); } \
    } while (0)

/* ------------------------------------------------------------------ a small strict JSON validator for the output tests */
struct JsonCheck {
    const char* p;
    const char* e;
    int depth = 0;
    void Ws() { while (p < e && (*p == ' ' || *p == '\n' || *p == '\t' || *p == '\r')) p++; }
    bool Str() {
        if (p >= e || *p != '"') return false;
        p++;
        while (p < e && *p != '"') {
            if ((unsigned char)*p < 0x20) return false;
            if (*p == '\\') { p++; if (p >= e) return false; }
            p++;
        }
        if (p >= e) return false;
        p++;
        return true;
    }
    bool Value() {
        Ws();
        if (p >= e) return false;
        if (*p == '"') return Str();
        if (*p == '{') {
            if (++depth > 20) return false;
            p++; Ws();
            if (p < e && *p == '}') { p++; depth--; return true; }
            for (;;) {
                Ws();
                if (!Str()) return false;
                Ws();
                if (p >= e || *p++ != ':') return false;
                if (!Value()) return false;
                Ws();
                if (p < e && *p == ',') { p++; continue; }
                if (p < e && *p == '}') { p++; depth--; return true; }
                return false;
            }
        }
        if (*p == '[') {
            if (++depth > 20) return false;
            p++; Ws();
            if (p < e && *p == ']') { p++; depth--; return true; }
            for (;;) {
                if (!Value()) return false;
                Ws();
                if (p < e && *p == ',') { p++; continue; }
                if (p < e && *p == ']') { p++; depth--; return true; }
                return false;
            }
        }
        if (!std::strncmp(p, "true", 4)) { p += 4; return true; }
        if (!std::strncmp(p, "false", 5)) { p += 5; return true; }
        if (!std::strncmp(p, "null", 4)) { p += 4; return true; }
        const char* s = p;
        if (p < e && *p == '-') p++;
        if (p >= e || *p < '0' || *p > '9') return false;
        if (*p == '0') p++; else while (p < e && *p >= '0' && *p <= '9') p++;
        if (p < e && *p == '.') { p++; if (p >= e || *p < '0' || *p > '9') return false; while (p < e && *p >= '0' && *p <= '9') p++; }
        return p > s;
    }
};
static bool ValidJson(const std::string& s) {
    JsonCheck c{s.data(), s.data() + s.size()};
    if (!c.Value()) return false;
    c.Ws();
    return c.p == c.e;
}

/* ------------------------------------------------------------------ helpers */
static ItemFields Gear(int tab, const char* name, int life) {
    ItemFields it;
    it.tab = tab;
    CopyStr(it.name, sizeof it.name, name);
    it.hasLife = true; it.life = life;
    return it;
}
static ActorFacts Facts(const char* kind, const char* use = nullptr) {
    ActorFacts f;
    f.found = true;
    if (kind) { f.kindKnown = true; CopyStr(f.kind, sizeof f.kind, kind); }
    if (use) { f.useKnown = true; CopyStr(f.useKind, sizeof f.useKind, use); }
    f.hasHearts = true; f.hearts = 4;
    f.hasEdible = true; f.edible = 1;
    f.hasStack = true; f.stack = 1;
    return f;
}
static ActionContext Ctx() {
    ActionContext c;
    c.inGameplay = true;
    c.flag4fe = Tri::False;
    c.carryKnown = true; c.carryCount = 0; c.carryCapacity = 5;
    c.w33 = Tri::True; c.canDrop = Tri::True; c.canHold = Tri::True; c.dropEventBlock = Tri::False;
    c.lifeOk = c.maxOk = c.breakOk = true;
    c.life = 20; c.maxLife = 40; c.breakLife = 0;
    return c;
}

/* ================================================================== tests */
static void TestMurmur3() {
    /* Published MurmurHash3_x86_32 vectors */
    auto h = [](const char* s, uint32_t seed) { return Murmur3(s, std::strlen(s), seed); };
    CHECK(h("", 0) == 0x00000000u);
    CHECK(h("", 1) == 0x514E28B7u);
    CHECK(h("", 0xffffffffu) == 0x81F16F39u);
    CHECK(h("test", 0) == 0xba6bd213u);
    CHECK(h("Hello, world!", 0) == 0xc0363e43u);
    CHECK(h("The quick brown fox jumps over the lazy dog", 0) == 0x2e4ff723u);
    CHECK(h("aaaa", 0x9747b28cu) == 0x5A97808Au);
    CHECK(h("aaa", 0x9747b28cu) == 0x283E0130u);
    CHECK(h("aa", 0x9747b28cu) == 0x5D211726u);
    CHECK(h("a", 0x9747b28cu) == 0x7FA09EA6u);
    CHECK(h("abcd", 0x9747b28cu) == 0xF0478627u);
    CHECK(h("abc", 0x9747b28cu) == 0xC84A62DDu);
    CHECK(h("Hello, world!", 0x9747b28cu) == 0x24884CBAu);
    CHECK(h("The quick brown fox jumps over the lazy dog", 0x9747b28cu) == 0x2FA826CDu);
    /* the game's seed 0 over the plain name bytes: every hash constant whose name is known */
    for (int i = 0; i < kNamedHashCount; i++) {
        if (Murmur3Str(kNamedHashes[i].name) != kNamedHashes[i].value)
            std::printf("  hash mismatch: %s expected 0x%08x got 0x%08x\n", kNamedHashes[i].name, kNamedHashes[i].value,
                        Murmur3Str(kNamedHashes[i].name));
        CHECK(Murmur3Str(kNamedHashes[i].name) == kNamedHashes[i].value);
    }
    CHECK(kNamedHashCount > 70);
    for (int i = 0; i < kScreenCount; i++) {
        if (!StartsWith(kScreens[i].name, "Unknown_"))
            CHECK(Murmur3Str(kScreens[i].name) == kScreens[i].hash);
    }
    CHECK(kScreenCount == 22);
    CHECK(HashSelfTest());
    /* the same function reads a name through a non-terminated buffer */
    const char buf[] = {'P', 'o', 'u', 'c', 'h', 'X'};
    CHECK(Murmur3(buf, 5) == hash::Pouch);
    /* tower members */
    char n[16];
    TowerMemberName(7, n, sizeof n);
    CHECK_STR(n, "Tower07");
    TowerMemberName(40, n, sizeof n);
    CHECK_STR(n, "Tower40");
    TowerMemberName(0, n, sizeof n);
    CHECK_STR(n, "Tower00");
    CHECK(Murmur3Str(n) == Murmur3("Tower00", 7));
    TowerRegionId(3, n, sizeof n);
    CHECK_STR(n, "rg:03");
    TowerRegionId(12, n, sizeof n);
    CHECK_STR(n, "rg:12");
}

static void TestLayerAndFacing() {
    CHECK(LayerFromGameId(0) == Layer::Sky);
    CHECK(LayerFromGameId(1) == Layer::Surface);
    CHECK(LayerFromGameId(2) == Layer::Depths);
    CHECK(LayerFromGameId(3) == Layer::Unknown);
    CHECK(LayerFromGameId(0xffffffffu) == Layer::Unknown);
    CHECK_STR(LayerName(Layer::Sky), "sky");
    CHECK_STR(LayerName(Layer::Surface), "surface");
    CHECK_STR(LayerName(Layer::Depths), "depths");
    CHECK(LayerName(Layer::Unknown) == nullptr);

    /* atan2(d.x, d.z) (the axis convention was measured in the game, not here) */
    CHECK(FacingDeg(0, -1) == 0);
    CHECK(FacingDeg(0.120f, -0.993f) == 7);       /* measured: facing north in the game */
    CHECK(FacingDeg(1, 0) == 90);
    CHECK(FacingDeg(0, 1) == 180);
    CHECK(FacingDeg(-1, 0) == 270);
    CHECK(FacingDeg(1, -1) == 45);
    CHECK(FacingDeg(-1, 1) == 225);
    CHECK(FacingDeg(0, 0) == 0);
    CHECK(FacingDeg(-0.0001f, -1) == 0);            /* 359.99 rounds to 360, which wraps to 0 */
    CHECK(FacingDeg(NAN, -1) == 0);
    CHECK(AngleDiff(359, 1) == 2);
    CHECK(AngleDiff(10, 190) == 180);
}

static void TestStatusMath() {
    float w = 0;
    CHECK(StaminaWheels(3000.0f, &w) && w == 1.0f);
    CHECK(StaminaWheels(4500.0f, &w) && w == 1.5f);
    CHECK(StaminaWheels(0.0f, &w) && w == 0.0f);
    CHECK(!StaminaWheels(-1.0f, &w));
    CHECK(!StaminaWheels(NAN, &w));
    CHECK(UsableQuarterHearts(40, 8) == 32);
    CHECK(UsableQuarterHearts(4, 8) == 0);
    int whole = 0, q = 0;
    QuartersToHearts(41, &whole, &q);
    CHECK(whole == 10 && q == 1);
    QuartersToHearts(-3, &whole, &q);
    CHECK(whole == 0 && q == 0);
    QuartersToHearts(3, &whole, &q);
    CHECK(whole == 0 && q == 3);
    /* health-full terms */
    CHECK(HealthFull(true, 40, true, 40, true, 0) == Tri::True);
    CHECK(HealthFull(true, 32, true, 40, true, 8) == Tri::True);    /* full of the usable cap */
    CHECK(HealthFull(true, 30, true, 40, true, 8) == Tri::False);
    CHECK(HealthFull(true, 30, true, 40, false, 0) == Tri::Unknown);
    CHECK(HealthFull(true, 40, true, 40, false, 0) == Tri::True);
    CHECK(HealthFull(false, 0, true, 40, true, 0) == Tri::Unknown);
    CHECK(StaminaFull(true, 3000, true, 3000) == Tri::True);
    CHECK(StaminaFull(true, 2999.5f, true, 3000) == Tri::False);
    CHECK(StaminaFull(false, 0, true, 3000) == Tri::Unknown);
    CHECK(StaminaFull(true, NAN, true, 3000) == Tri::Unknown);
}

static void TestItemKeys() {
    char key[256];
    ItemFields sword = Gear(0, "Weapon_Sword_001", 70);
    sword.hasExtraLife = true; sword.extraLife = 0;
    sword.hasFuse = true; sword.fuseName[0] = 0; sword.hasFuseLife = true; sword.fuseLife = 0;
    sword.hasEffectType = true; sword.effectType = hash::None; sword.hasEffectValue = true; sword.effectValue = 0;
    CHECK(ItemKeyPrefix(sword, key, sizeof key) > 0);
    CHECK_STR(key, "item:Weapon_Sword_001|l:70|x:0|f:-.0|m:b6eede09.0");
    sword.hasFuse = true;
    CopyStr(sword.fuseName, sizeof sword.fuseName, "Item_Enemy_Keese_Wing");
    sword.fuseLife = 12;
    ItemKeyPrefix(sword, key, sizeof key);
    CHECK_STR(key, "item:Weapon_Sword_001|l:70|x:0|f:Item_Enemy_Keese_Wing.12|m:b6eede09.0");
    /* absent members print as a dash */
    ItemFields bare;
    bare.tab = 3;
    CopyStr(bare.name, sizeof bare.name, "Weapon_Shield_001");
    ItemKeyPrefix(bare, key, sizeof key);
    CHECK_STR(key, "item:Weapon_Shield_001|l:-|x:-|f:-.-|m:-.-");
    /* a key changes with durability (intended: commands on the old key get stale) */
    ItemFields a = Gear(1, "Weapon_Bow_001", 50), b = Gear(1, "Weapon_Bow_001", 49);
    char ka[256], kb[256];
    ItemKeyPrefix(a, ka, sizeof ka);
    ItemKeyPrefix(b, kb, sizeof kb);
    CHECK(std::strcmp(ka, kb) != 0);

    ItemFields armor;
    armor.tab = 4;
    CopyStr(armor.name, sizeof armor.name, "Armor_001_Upper");
    armor.hasLevel = true; armor.level = 2; armor.hasDye = true; armor.dye = 0xabc;
    ItemKeyPrefix(armor, key, sizeof key);
    CHECK_STR(key, "item:Armor_001_Upper|lv:2|c:abc");

    ItemFields food;
    food.tab = 6;
    CopyStr(food.name, sizeof food.name, "Item_Cook_C_17");
    food.hasEffectType = true; food.effectType = 0x1234abcd; food.hasEffectLevel = true; food.effectLevel = 2;
    food.hasEffectTime = true; food.effectTime = 300; food.hasRecover = true; food.recover = 12;
    ItemKeyPrefix(food, key, sizeof key);
    CHECK_STR(key, "item:Item_Cook_C_17|f:1234abcd.2.300.12");

    ItemFields arrow;
    arrow.tab = 2;
    CopyStr(arrow.name, sizeof arrow.name, "NormalArrow");
    ItemKeyPrefix(arrow, key, sizeof key);
    CHECK_STR(key, "item:NormalArrow|f:-");
    arrow.hasFuse = true; CopyStr(arrow.fuseName, sizeof arrow.fuseName, "Item_Fruit_A");
    ItemKeyPrefix(arrow, key, sizeof key);
    CHECK_STR(key, "item:NormalArrow|f:Item_Fruit_A");

    ItemFields mat;
    mat.tab = 5;
    CopyStr(mat.name, sizeof mat.name, "Item_Fruit_A");
    ItemKeyPrefix(mat, key, sizeof key);
    CHECK_STR(key, "item:Item_Fruit_A|-");
    mat.tab = 7;
    ItemKeyPrefix(mat, key, sizeof key);
    CHECK_STR(key, "item:Item_Fruit_A|-");
    mat.tab = 8;
    ItemKeyPrefix(mat, key, sizeof key);
    CHECK_STR(key, "item:Item_Fruit_A|-");

    /* overflow returns 0 */
    char tiny[8];
    CHECK(ItemKeyPrefix(mat, tiny, sizeof tiny) == 0);

    /* ordinals: the n-th entry with the same prefix; the count is not part of the key */
    char k1[256], k2[256], k3[256];
    size_t n = ItemKeyPrefix(mat, k1, sizeof k1);
    CHECK(ItemKeyFinish(k1, n, sizeof k1, 1));
    CHECK_STR(k1, "item:Item_Fruit_A|-|n:1");
    const char* earlier[1] = {k1};
    n = ItemKeyPrefix(mat, k2, sizeof k2);
    CHECK(KeyOrdinal(earlier, 1, k2, n) == 2);
    ItemKeyFinish(k2, n, sizeof k2, 2);
    CHECK_STR(k2, "item:Item_Fruit_A|-|n:2");
    ItemFields other = mat;
    CopyStr(other.name, sizeof other.name, "Item_Fruit_B");
    n = ItemKeyPrefix(other, k3, sizeof k3);
    CHECK(KeyOrdinal(earlier, 1, k3, n) == 1);
    CHECK(KeyHasPrefix(k1, "item:Item_Fruit_A|-", std::strlen("item:Item_Fruit_A|-")));
    CHECK(!KeyHasPrefix(k1, "item:Item_Fruit_", std::strlen("item:Item_Fruit_")));

    /* counts */
    ItemFields stack;
    stack.tab = 5;
    CHECK(!ItemCountKnown(stack));
    CHECK(ItemCount(stack) == 0);
    stack.hasStock = true; stack.stock = 17;
    CHECK(ItemCountKnown(stack) && ItemCount(stack) == 17);
    CHECK(ItemCount(sword) == 1 && ItemCountKnown(sword));
    CHECK(TabHasStock(2) && TabHasStock(5) && TabHasStock(6) && TabHasStock(7) && TabHasStock(8));
    CHECK(!TabHasStock(0) && !TabHasStock(1) && !TabHasStock(3) && !TabHasStock(4));
    CHECK_STR(CategoryFor(0), "weapons");
    CHECK_STR(CategoryFor(7), "devices");
    CHECK_STR(CategoryFor(8), "key");
    CHECK(CategoryFor(9) == nullptr);
    CHECK(kTabHash[0] == hash::TabWeapon && kTabHash[8] == hash::TabKeyItem);
}

static void TestEffects() {
    CHECK_STR(ModifierKind(hash::AttackUp), "attack_up");
    CHECK_STR(ModifierKind(hash::ZoomRapid), "zoom_rapid");
    CHECK_STR(ModifierKind(0x12345678), "unknown");
    CHECK_STR(EffectKindFromName("ResistHot"), "heat_resist");
    CHECK_STR(EffectKindFromName("ResistBurn"), "fire_resist");
    CHECK_STR(EffectKindFromName("ResistCold"), "cold_resist");
    CHECK_STR(EffectKindFromName("ResistElectric"), "shock_resist");
    CHECK_STR(EffectKindFromName("LifeMaxUp"), "extra_hearts");
    CHECK_STR(EffectKindFromName("ExStaminaMaxUp"), "extra_stamina");
    CHECK_STR(EffectKindFromName("LifeRepair"), "life_repair");
    CHECK_STR(EffectKindFromName("NoSuchEffect"), "unknown");
    CHECK_STR(EffectKindFromName(nullptr), "unknown");
    CHECK_STR(EffectKindFromHash(Murmur3Str("AttackUp")), "attack_up");
    CHECK_STR(EffectKindFromHash(Murmur3Str("AllSpeed")), "speed");
    CHECK_STR(EffectKindFromHash(0), "unknown");
    CHECK_STR(EffectKindFromHash(0xc1db0965), "extra_hearts");
    /* the effect table: Murmur3 values as read from the dishes in the game */
    CHECK_STR(EffectKindFromHash(0x03459853), "life_repair");
    CHECK_STR(EffectKindFromHash(0x4d1e8af4), "gloom_guard");
    CHECK_STR(EffectKindFromHash(0x4939dca1), "glow");
    CHECK_STR(EffectKindFromHash(0x2b0cb1e9), "grip");
    CHECK_STR(EffectKindFromHash(0x74141898), "stealth");
    CHECK_STR(EffectKindFromHash(0x67866c6d), "swim_speed");
    CHECK_STR(EffectKindFromHash(0x4a3e58f6), "attack_up_cold");
    CHECK_STR(EffectKindFromHash(0x4c6a85d2), "attack_up_hot");
    CHECK_STR(EffectKindFromHash(0xff347a38), "attack_up_thunderstorm");
    CHECK(kFoodEffectTableSize == 72);
}

static void TestHeld() {
    const int32_t ring[] = {3, 7, 3, 3, 9};
    HeldEntry out[5];
    const int n = AggregateHeld(ring, 5, out, 5);
    CHECK(n == 3);
    CHECK(out[0].index == 3 && out[0].count == 3);
    CHECK(out[1].index == 7 && out[1].count == 1);
    CHECK(out[2].index == 9 && out[2].count == 1);
    CHECK(AggregateHeld(ring, 0, out, 5) == 0);
    CHECK(AggregateHeld(ring, 5, out, 2) == 2);   /* capped */
    CHECK(RingOccurrences(ring, 5, 3) == 3);
    CHECK(RingOccurrences(ring, 5, 4) == 0);
    CHECK(HoldUnits(3, 5, 0, 10) == 3);
    CHECK(HoldUnits(3, 5, 4, 10) == 1);
    CHECK(HoldUnits(3, 5, 5, 10) == 0);
    CHECK(HoldUnits(3, 5, 6, 10) == 0);      /* over capacity never goes negative */
    CHECK(HoldUnits(5, 5, 0, 2) == 2);       /* limited by free stack units */
    CHECK(HoldUnits(5, 5, 0, -1) == 0);
}

static void TestActions() {
    ActionContext c = Ctx();
    ActorFacts sw = Facts("None");

    /* equip / unequip / drop */
    ItemFields w = Gear(0, "Weapon_Sword_001", 70);
    CHECK(ActionsFor(w, sw, c, 0) == (kActEquip | kActDrop));
    w.equipped = true;
    CHECK(ActionsFor(w, sw, c, 0) == (kActUnequip | kActDrop));
    w.equipped = false;
    ItemFields broken = Gear(0, "Weapon_Sword_001", 0);
    CHECK((ActionsFor(broken, sw, c, 0) & kActEquip) == 0);          /* Life <= 0 is not offered for equip */
    CHECK((ActionsFor(broken, sw, c, 0) & kActDrop) != 0);
    ItemFields lifeUnknown = w;
    lifeUnknown.hasLife = false;
    CHECK((ActionsFor(lifeUnknown, sw, c, 0) & kActEquip) == 0);     /* an unreadable value never enables */
    /* ActorInfo kind rules */
    CHECK(ActionsFor(w, Facts("NotPushToPouch"), c, 0) == 0);
    CHECK(ActionsFor(w, Facts("MasterSword"), c, 0) == kActEquip);   /* drop refused, equip has no Master Sword rule */
    CHECK(ActionsFor(w, Facts("BrokenMasterSword"), c, 0) == kActEquip);
    CHECK(ActionsFor(w, Facts(nullptr), c, 0) == 0);                  /* kind unreadable */
    ActorFacts nofacts;
    CHECK(ActionsFor(w, nofacts, c, 0) == 0);                          /* no record */
    /* gameplay gate */
    ActionContext off = c;
    off.inGameplay = false;
    CHECK(ActionsFor(w, sw, off, 0) == 0);
    /* armor: no drop, no durability rule */
    ItemFields arm;
    arm.tab = 4;
    CopyStr(arm.name, sizeof arm.name, "Armor_001_Head");
    CHECK(ActionsFor(arm, sw, c, 0) == kActEquip);
    arm.equipped = true;
    CHECK(ActionsFor(arm, sw, c, 0) == kActUnequip);
    /* arrows: equip only (measured) */
    ItemFields ar;
    ar.tab = 2;
    CopyStr(ar.name, sizeof ar.name, "NormalArrow");
    ar.hasStock = true; ar.stock = 20;
    CHECK(ActionsFor(ar, sw, c, 0) == kActEquip);
    ar.equipped = true;
    CHECK(ActionsFor(ar, sw, c, 0) == 0);                              /* no unequip for arrows */
    /* key items and Zonai devices: no actions */
    ItemFields key;
    key.tab = 8;
    CopyStr(key.name, sizeof key.name, "Obj_DungeonClearSeal");
    key.hasStock = true; key.stock = 1;
    CHECK(ActionsFor(key, sw, c, 0) == 0);
    key.tab = 7;
    CHECK(ActionsFor(key, sw, c, 0) == 0);
    /* empty name */
    ItemFields empty = w;
    empty.name[0] = 0;
    CHECK(ActionsFor(empty, sw, c, 0) == 0);

    /* hold (tab 5) */
    ItemFields m;
    m.tab = 5;
    CopyStr(m.name, sizeof m.name, "Item_Fruit_A");
    m.hasStock = true; m.stock = 3;
    ActorFacts rec = Facts("None", nullptr);
    CHECK(ActionsFor(m, rec, c, 0) == kActHold);
    CHECK(ActionsFor(m, rec, c, 2) == kActHold);        /* one free unit left */
    CHECK((ActionsFor(m, rec, c, 3) & kActHold) == 0);  /* all units already carried */
    ActionContext full = c;
    full.carryCount = 5;
    CHECK((ActionsFor(m, rec, full, 0) & kActHold) == 0);
    ActionContext flagSet = c;
    flagSet.flag4fe = Tri::True;
    CHECK((ActionsFor(m, rec, flagSet, 0) & kActHold) == 0);
    flagSet.flag4fe = Tri::Unknown;
    CHECK((ActionsFor(m, rec, flagSet, 0) & kActHold) == 0);
    ActionContext carryUnknown = c;
    carryUnknown.carryKnown = false;
    CHECK((ActionsFor(m, rec, carryUnknown, 0) & kActHold) == 0);
    ActorFacts norec;
    CHECK((ActionsFor(m, norec, c, 0) & kActHold) == 0);

    /* eat (tabs 5, 6): never refused for health */
    ActorFacts eatf = Facts("None", "EatFood");
    CHECK((ActionsFor(m, eatf, c, 0) & kActEat) != 0);
    ActionContext fullHp = c;
    fullHp.life = 40;
    CHECK((ActionsFor(m, eatf, fullHp, 0) & kActEat) != 0);            /* full hearts: still offered, the item asks */
    ActorFacts stone = eatf;
    stone.hearts = 0;                                                  /* +0x130 = 0: the game shows Eat greyed */
    CHECK((ActionsFor(m, stone, c, 0) & kActEat) == 0);
    CHECK((GameButtons(m, stone, c, 0).greyed & kActEat) != 0);
    ActorFacts energy = Facts("None", "UseEnergyRecoverMaterial");
    CHECK((ActionsFor(m, energy, c, 0) & kActEat) == 0);               /* off, shown greyed */
    CHECK((GameButtons(m, energy, c, 0).greyed & kActEat) != 0);
    CHECK(GameButtons(m, energy, c, 0).eat.labelId == kLabelUseEnergy);
    ItemFields dish;
    dish.tab = 6;
    CopyStr(dish.name, sizeof dish.name, "Item_Cook_C_17");
    dish.hasStock = true; dish.stock = 2;
    dish.hasEffectType = true; dish.effectType = hash::None;
    ActorFacts dishf = Facts("None", "EatCookingDish");
    CHECK((ActionsFor(dish, dishf, fullHp, 0) & kActEat) != 0);
    CHECK((ActionsFor(dish, Facts("None", "Drink"), c, 0) & kActEat) != 0);
    dish.stock = 0;
    CHECK((ActionsFor(dish, dishf, c, 0) & kActEat) == 0);
    dish.stock = 1;
    CHECK((ActionsFor(dish, Facts("None", "Unknown"), c, 0) & kActEat) == 0);
    CHECK((ActionsFor(dish, Facts("None", nullptr), c, 0) & kActEat) == 0);
    for (const char* k : {"EatFood", "EatCookingDish", "EatCookingSkewer", "EatBizarre", "EatTooHard", "Drink", "UseFairy",
                          "UseEnergyRecoverMaterial"})
        CHECK(IsEatUseKind(k));
    CHECK(!IsEatUseKind("Eat"));
    CHECK(!IsEatUseKind(""));
    CHECK(!IsEatUseKind(nullptr));
    CHECK(EffectIsNone(m) == Tri::True);
    CHECK(EffectIsNone(dish) == Tri::True);
    dish.hasEffectType = false;
    CHECK(EffectIsNone(dish) == Tri::Unknown);

    /* names and lists */
    CHECK(ActionBit("eat") == kActEat && ActionBit("equip") == kActEquip && ActionBit("unequip") == kActUnequip &&
          ActionBit("drop") == kActDrop && ActionBit("hold") == kActHold);
    CHECK(ActionBit("travel") == 0 && ActionBit("") == 0 && ActionBit("pin_place") == 0);
    char list[48];
    ActionList(0, list, sizeof list);
    CHECK_STR(list, "-");
    ActionList(kActEquip | kActDrop, list, sizeof list);
    CHECK_STR(list, "equip,drop");
    ActionList(kActEat | kActEquip | kActUnequip | kActDrop | kActHold, list, sizeof list);
    CHECK_STR(list, "eat,equip,unequip,drop,hold");
    CHECK_STR(ActionName(kActHold), "hold");
}

static void TestRefusals() {
    ActionContext c = Ctx();
    ItemFields w = Gear(0, "Weapon_Sword_001", 70);
    CHECK_STR(RefuseForItem(kActEquip, w, c).reason, "cannot_equip");
    w.equipped = true;
    CHECK_STR(RefuseForItem(kActEquip, w, c).reason, "already_equipped");
    CHECK_STR(RefuseForItem(kActUnequip, w, c).reason, "cannot_equip");
    w.equipped = false;
    CHECK_STR(RefuseForItem(kActUnequip, w, c).reason, "not_equipped");
    CHECK_STR(RefuseForItem(kActDrop, w, c).reason, "cannot_drop");
    CHECK_STR(RefuseForItem(kActHold, w, c).reason, "unknown");
    c.carryCount = 5;
    const Refusal hf = RefuseForItem(kActHold, w, c);
    CHECK_STR(hf.reason, "hands_full");
    CHECK_STR(hf.message, kMsgHandsFull);
    const Refusal ne = RefuseForItem(kActEat, w, c);
    CHECK_STR(ne.reason, "not_edible");
    CHECK(ne.message == nullptr);
    CHECK_STR(RefuseForItem(0, w, c).reason, "unknown");

    /* recheck */
    CHECK(RecheckItem(true, true, true, kActEquip, kActEquip) == Recheck::Ok);
    CHECK(RecheckItem(false, true, true, kActEquip, kActEquip) == Recheck::Stale);
    CHECK(RecheckItem(true, false, true, kActEquip, kActEquip) == Recheck::Stale);
    CHECK(RecheckItem(true, true, false, kActEquip, kActEquip) == Recheck::Stale);
    CHECK(RecheckItem(true, true, true, kActDrop, kActEquip) == Recheck::Refused);
}

static void TestGates() {
    GateTerms t;
    t.playerOk = true; t.event = Tri::False; t.loading = Tri::False; t.menu = Tri::False; t.restrict = Tri::False;
    CHECK(InGameplay(t));
    CHECK(BusyReason(t) == nullptr);
    CHECK(CallsAllowed(t));
    {   /* each term alone */
        GateTerms x = t; x.loading = Tri::True;
        CHECK(!InGameplay(x)); CHECK_STR(BusyReason(x), "loading"); CHECK(!CallsAllowed(x));
        x = t; x.event = Tri::True;
        CHECK_STR(BusyReason(x), "in_cutscene"); CHECK(!CallsAllowed(x));
        x = t; x.menu = Tri::True;
        CHECK_STR(BusyReason(x), "in_menu"); CHECK(CallsAllowed(x));   /* an open menu is no reason to skip reads */
        x = t; x.restrict = Tri::True;
        CHECK_STR(BusyReason(x), "unknown");
        x = t; x.playerOk = false;
        CHECK_STR(BusyReason(x), "unknown"); CHECK(!CallsAllowed(x));
    }
    {   /* order: loading, event, menu, restrict, playerOk */
        GateTerms x = t;
        x.loading = Tri::True; x.event = Tri::True; x.menu = Tri::True; x.restrict = Tri::True; x.playerOk = false;
        CHECK_STR(BusyReason(x), "loading");
        x.loading = Tri::False;
        CHECK_STR(BusyReason(x), "in_cutscene");
        x.event = Tri::False;
        CHECK_STR(BusyReason(x), "in_menu");
        x.menu = Tri::False;
        CHECK_STR(BusyReason(x), "unknown");
    }
    {   /* a term that cannot be read is unknown, never "false" */
        GateTerms x = t; x.menu = Tri::Unknown;
        CHECK(!InGameplay(x)); CHECK_STR(BusyReason(x), "unknown");
        x = t; x.loading = Tri::Unknown;
        CHECK(!InGameplay(x)); CHECK_STR(BusyReason(x), "unknown"); CHECK(CallsAllowed(x));
        x = t; x.event = Tri::Unknown;
        CHECK(!InGameplay(x)); CHECK(!CallsAllowed(x));
        x = t; x.restrict = Tri::Unknown;
        CHECK(!InGameplay(x));
    }
    {   /* CallsBlockedReason: the pos line prints it instead of a bare -1 */
        GateTerms x = t;
        CHECK_STR(CallsBlockedReason(x), "ok");
        x.menu = Tri::True; CHECK_STR(CallsBlockedReason(x), "ok");
        x = t; x.playerOk = false; CHECK_STR(CallsBlockedReason(x), "noplayer");
        x.event = Tri::True; x.loading = Tri::True; CHECK_STR(CallsBlockedReason(x), "noplayer");
        x = t; x.event = Tri::True; x.loading = Tri::True; CHECK_STR(CallsBlockedReason(x), "event");
        x = t; x.loading = Tri::True; CHECK_STR(CallsBlockedReason(x), "loading");
        x = t; x.event = Tri::Unknown; CHECK_STR(CallsBlockedReason(x), "unknown");
        for (int e = 0; e < 3; e++) for (int l = 0; l < 3; l++) for (int p = 0; p < 2; p++) {   /* agrees with CallsAllowed */
            GateTerms y = t; y.event = (Tri)e; y.loading = (Tri)l; y.playerOk = p != 0;
            CHECK((CallsBlockedReason(y)[0] == 'o') == CallsAllowed(y));
        }
    }
    {   /* DbgLineGate: 2 Hz plus every change */
        DbgLineGate g;
        CHECK(g.Due(7, 100, 50));            /* first call */
        CHECK(!g.Due(7, 120, 50));           /* same content, period not over */
        CHECK(g.Due(8, 121, 50));            /* changed */
        CHECK(!g.Due(8, 170, 50));
        CHECK(g.Due(8, 171, 50));            /* period over (171 - 121 = 50) */
        CHECK(!g.Due(8, 200, 50));
        CHECK(g.Due(7, 201, 50));            /* changed back */
    }
    {   /* GameOverReason names, printable-only strings, the new entry rows */
        CHECK_STR(GameOverReasonName(0xb7c85d63u), "PlayerDeath");
        CHECK_STR(GameOverReasonName(0x8c9ff391u), "DefenseFailure");
        CHECK_STR(GameOverReasonName(0x40068eaeu), "OpenDoorFailure");
        CHECK(GameOverReasonName(0) == nullptr && GameOverReasonName(0x60bc8cfcu) == nullptr);
        CHECK(Murmur3Str("GameOverReason") == kGameOverReasonFlag);
        char s[32] = "Dm_OP_0026";
        CHECK(PrintableOnly(s)); CHECK_STR(s, "Dm_OP_0026");
        char u[8] = {'a', 1, (char)0xff, 0x7f, 'z', 0};
        CHECK(!PrintableOnly(u)); CHECK_STR(u, "a???z");
        char e[2] = "";
        CHECK(PrintableOnly(e));
        int found = 0;
        for (int i = 0; i < kEntryWordCount; i++) {
            if (!std::strcmp(kEntryWords[i].name, "EventMgr_RequestEvent")) { found++; CHECK(kEntryWords[i].off == 0xcac4cc && kEntryWords[i].words == 2); }
            if (!std::strcmp(kEntryWords[i].name, "Terrain_GetHeightRate")) { found++; CHECK(kEntryWords[i].off == 0x402180); }
            if (!std::strcmp(kEntryWords[i].name, "Gmd_GetEnumFlag")) { found++; CHECK(kEntryWords[i].off == 0xba1924); }
            if (!std::strcmp(kEntryWords[i].name, "WarpMgr_RequestWarp") || !std::strcmp(kEntryWords[i].name, "GameSafety_Select") ||
                !std::strcmp(kEntryWords[i].name, "GameSafety_Reload") || !std::strcmp(kEntryWords[i].name, "WarpMgr_WarpToPos")) found++;
        }
        CHECK(found == 7);
        int f149 = 0;
        for (int i = 0; i < kEntryWordCount; i++) {
            if (!std::strcmp(kEntryWords[i].name, "PlayerAbyssState_RequestFallEvent")) { f149++; CHECK(kEntryWords[i].off == 0x24009c4 && kEntryWords[i].words == 2); }
            if (!std::strcmp(kEntryWords[i].name, "PlayerAbyssState_Enter")) { f149++; CHECK(kEntryWords[i].off == 0x240097c && kEntryWords[i].words == 2); }
            if (!std::strcmp(kEntryWords[i].name, "Action_GetPlayerData")) { f149++; CHECK(kEntryWords[i].off == 0xbd3698 && kEntryWords[i].words == 2); }
        }
        CHECK(f149 == 3);
    }
    {   /* FallWindow: 10 s, at most 600 lines, restartable */
        FallWindow w;
        CHECK(!w.Tick(5, 100, 600));
        w.Start(10);
        CHECK(w.Tick(11, 100, 600)); CHECK(w.Tick(110, 100, 600)); CHECK(!w.Tick(111, 100, 600)); CHECK(!w.open);
        w.Start(200);
        int n = 0;
        for (int i = 0; i < 1000; i++) if (w.Tick(201, 100, 600)) n++;
        CHECK(n == 600 && !w.open);
        w.Start(300); CHECK(w.Tick(301, 100, 600) && w.frames == 1);
    }
    {   /* Tower points */
        char id[16], nm[40];
        CHECK(TowerPointId(1, id, sizeof id)); CHECK_STR(id, "Tower01");
        CHECK(TowerPointId(6, id, sizeof id)); CHECK_STR(id, "Tower06");
        CHECK(TowerPointId(15, id, sizeof id)); CHECK_STR(id, "Tower15");
        CHECK(!TowerPointId(0, id, sizeof id) && !TowerPointId(16, id, sizeof id));
        for (int n = 1; n <= kSkyviewTowers; n++) {   /* the flat flag = Murmur3("<Struct>.<Tower%02d>"), the member = Murmur3("Tower%02d") */
            std::snprintf(nm, sizeof nm, "IsActivateCannon.Tower%02d", n);
            CHECK(Murmur3Str(nm) == kTowerActivateFlat[n - 1]);
            std::snprintf(nm, sizeof nm, "IsOpenCannon.Tower%02d", n);
            CHECK(Murmur3Str(nm) == kTowerOpenFlat[n - 1]);
        }
        CHECK(Murmur3Str("Tower06") == 0x99ab1f45u && Murmur3Str("Tower15") == 0x7ea12150u && Murmur3Str("Tower01") == 0xf792f322u);
        CHECK(kTowerActivateFlat[5] == 0x8462f080u && kTowerOpenFlat[5] == 0x1dc77e40u);
        const Tri T_ = Tri::True, F_ = Tri::False, U_ = Tri::Unknown;
        auto st = [](Tri a, Tri o) { return TowerStateFor(a, o); };
        CHECK(st(T_, F_).unlocked == T_ && st(T_, F_).discovered == T_);
        CHECK(st(F_, T_).unlocked == F_ && st(F_, T_).discovered == T_);
        CHECK(st(F_, F_).unlocked == F_ && st(F_, F_).discovered == F_);
        CHECK(st(U_, T_).discovered == T_ && st(U_, F_).discovered == U_ && st(F_, U_).discovered == U_ && st(U_, U_).unlocked == U_);
    }
    {   /* DedupTable: same (fn, hash, x30) merges; any difference splits; overflow is counted */
        DedupTable t;
        t.Add(0, 0xaaaa, 0x100, 50); t.Add(0, 0xaaaa, 0x100, 10); t.Add(0, 0xaaaa, 0x100, 30);
        t.Add(1, 0xaaaa, 0x100, 5); t.Add(0, 0xbbbb, 0x100, 5); t.Add(0, 0xaaaa, 0x104, 5);
        CHECK(t.n == 4 && t.items[0].count == 3 && t.items[0].oldestAge == 50 && t.items[0].newestAge == 10);
        CHECK(t.items[1].fn == 1 && t.items[2].hash == 0xbbbb && t.items[3].lr == 0x104);
        DedupTable o;
        for (uint32_t i = 0; i < 100; i++) o.Add(0, i, 0, 1);
        CHECK(o.n == DedupTable::kCap && o.dropped == 100 - DedupTable::kCap);
        o.Add(0, 3, 0, 9);
        CHECK(o.items[3].count == 2 && o.dropped == 100 - DedupTable::kCap);
        CHECK(TicksToMs(19200000, 19200000) == 1000 && TicksToMs(3840000, 19200000) == 200 && TicksToMs(5, 0) == 0);
    }
    CHECK(hash::MapDataFlagBd12317d == 0xbd12317du && hash::MapDataFlagA35ba227 == 0xa35ba227u);
    CHECK(kEventRequestBit == 0x4000u && kEventBusyBit == 0x800u && kLoadingPauseBit == 2u && kRestrictMask == 0x8004u);
    CHECK(kJumpUnits == 100.0f && kLoadStableFrames == 30u);
}

static void TestTravel() {
    TravelInputs in;
    in.gameplayBlocker = nullptr; in.pointKnown = true; in.unlocked = Tri::True; in.safetyOk = Tri::True; in.warpPending = Tri::False;
    CHECK(TravelPrecheck(in, false).status == nullptr);
    CHECK(TravelPrecheck(in, true).status == nullptr);
    {   /* first failure decides */
        TravelInputs x = in; x.gameplayBlocker = "in_cutscene";
        Verdict v = TravelPrecheck(x, false);
        CHECK_STR(v.status, "busy"); CHECK_STR(v.reason, "in_cutscene");
        x = in; x.pointKnown = false;
        v = TravelPrecheck(x, false);
        CHECK_STR(v.status, "error"); CHECK_STR(v.message, "Unknown point.");
        x = in; x.unlocked = Tri::False;
        v = TravelPrecheck(x, false);
        CHECK_STR(v.status, "refused"); CHECK_STR(v.reason, "not_unlocked"); CHECK_STR(v.message, kMsgNotActivated);
        x = in; x.unlocked = Tri::Unknown;
        v = TravelPrecheck(x, false);
        CHECK_STR(v.status, "refused"); CHECK_STR(v.reason, "unknown");
        x = in; x.safetyOk = Tri::False;
        v = TravelPrecheck(x, false);
        CHECK_STR(v.reason, "cannot_warp_here"); CHECK_STR(v.message, kMsgNoTravel);
        x = in; x.safetyOk = Tri::Unknown;
        CHECK_STR(TravelPrecheck(x, false).reason, "unknown");
        x = in; x.warpPending = Tri::True;
        v = TravelPrecheck(x, false);
        CHECK_STR(v.status, "busy"); CHECK(v.reason == nullptr);
        x = in; x.warpPending = Tri::Unknown;
        CHECK_STR(TravelPrecheck(x, false).status, "refused");
        /* the point checks are skipped for the point-independent hint */
        x = in; x.pointKnown = false; x.unlocked = Tri::False;
        CHECK(TravelPrecheck(x, true).status == nullptr);
        x.safetyOk = Tri::False;
        CHECK_STR(TravelPrecheck(x, true).status, "refused");
        /* the order of two failures */
        x = in; x.unlocked = Tri::False; x.safetyOk = Tri::False; x.warpPending = Tri::True;
        CHECK_STR(TravelPrecheck(x, false).reason, "not_unlocked");
    }
    CHECK(kWarpStartFrames == 120u);
    /* default inputs refuse */
    TravelInputs def;
    CHECK_STR(TravelPrecheck(def, false).status, "busy");
}

static void TestPlaces() {
    char n[64];
    CHECK(PlaceNameFromPath("Work/Location/Dungeon001.game__location__Location.gyml", n, sizeof n));
    CHECK_STR(n, "Dungeon001");
    CHECK(PlaceNameFromPath("Work/Location/Lightroot_0123.game__location__Location.gyml", n, sizeof n));
    CHECK_STR(n, "Lightroot_0123");
    CHECK(PlaceNameFromPath("Name.gyml", n, sizeof n));
    CHECK_STR(n, "Name");
    CHECK(!PlaceNameFromPath("Work/Location/.gyml", n, sizeof n));
    CHECK(!PlaceNameFromPath("Work/Location/", n, sizeof n));
    CHECK(!PlaceNameFromPath(nullptr, n, sizeof n));
    char small[4];
    CHECK(!PlaceNameFromPath("Work/Location/Dungeon001.x", small, sizeof small));
    CHECK(PlaceNameFromPath("a/Abc.x", small, sizeof small));
    CHECK_STR(small, "Abc");

    CHECK(StartPosName(kPlaceArrivalPoint, "Tower03", n, sizeof n));
    CHECK_STR(n, "StartPos_Tower03");
    CHECK(StartPosName(kPlaceDungeon, "Dungeon001", n, sizeof n));
    CHECK_STR(n, "StartPos_CDungeon001");
    CHECK(StartPosName(kPlaceLargeDungeon, "LargeDungeonWind", n, sizeof n));   /* temples */
    CHECK_STR(n, "StartPos_LargeDungeonWind");
    CHECK(!StartPosName(kPlaceCave, "X", n, sizeof n));
    CHECK(!StartPosName(kPlaceDungeon, nullptr, n, sizeof n));
    char longName[80];
    for (int i = 0; i < 70; i++) longName[i] = 'a';
    longName[70] = 0;
    CHECK(!StartPosName(kPlaceArrivalPoint, longName, n, sizeof n));
    longName[54] = 0;   /* "StartPos_" (9) + 54 = 63: still fits */
    char big[80];
    CHECK(StartPosName(kPlaceArrivalPoint, longName, big, sizeof big));
    CHECK(StrLen(big) == 63);
    longName[55] = 0; longName[54] = 'a';   /* 9 + 55 = 64: does not */
    CHECK(!StartPosName(kPlaceArrivalPoint, longName, big, sizeof big));
    CHECK(!StartPosName(kPlaceArrivalPoint, "Tower03", small, sizeof small));
}

static void TestPointStates() {
    using PS = PointState;
    PS s = PointStateFor(kPlaceArrivalPoint, true, hash::Open, false, 0);
    CHECK(s.unlocked == Tri::True && s.cleared == Tri::Unknown);
    s = PointStateFor(kPlaceArrivalPoint, true, hash::Close, false, 0);
    CHECK(s.unlocked == Tri::False);
    s = PointStateFor(kPlaceArrivalPoint, true, hash::Clear, false, 0);
    CHECK(s.unlocked == Tri::False);                       /* only Open counts for an arrival point */
    s = PointStateFor(kPlaceArrivalPoint, false, 0, false, 0);
    CHECK(s.unlocked == Tri::Unknown);                     /* unreadable state */
    for (uint32_t v : {hash::Open, hash::Clear, hash::Enter}) {
        s = PointStateFor(kPlaceDungeon, true, v, false, 0);
        CHECK(s.unlocked == Tri::True);
        CHECK((s.cleared == Tri::True) == (v == hash::Clear));
    }
    s = PointStateFor(kPlaceDungeon, true, hash::Close, false, 0);
    CHECK(s.unlocked == Tri::False && s.cleared == Tri::False);
    s = PointStateFor(kPlaceDungeon, true, hash::Hidden, true, hash::PointAndActiveWarp);
    CHECK(s.unlocked == Tri::True);                        /* key crystal dungeon with an active warp */
    s = PointStateFor(kPlaceDungeon, true, hash::Appear, true, hash::PointAndActiveWarp);
    CHECK(s.unlocked == Tri::True);
    s = PointStateFor(kPlaceDungeon, true, hash::Hidden, true, hash::Close);
    CHECK(s.unlocked == Tri::False);
    s = PointStateFor(kPlaceDungeon, true, hash::Hidden, false, 0);
    CHECK(s.unlocked == Tri::False);                       /* Hidden without a key crystal entry */
    s = PointStateFor(kPlaceDungeon, false, 0, false, 0);
    CHECK(s.unlocked == Tri::Unknown);
    s = PointStateFor(kPlaceCave, true, hash::Open, false, 0);
    CHECK(s.unlocked == Tri::Unknown);                     /* caves are not modeled */
    CHECK_STR(StateName(hash::Open), "Open");
    CHECK_STR(StateName(hash::Hidden), "Hidden");
    CHECK_STR(StateName(0x1234), "?");
}

static void TestStampsAndBuds() {
    CHECK_STR(StampName(hash::StampSword), "Sword");
    CHECK_STR(StampName(hash::StampOre), "Ore");
    CHECK(StampName(hash::Invalid) == nullptr);
    CHECK_STR(StampIcon(hash::StampHeart), "stamp_heart");
    CHECK_STR(StampIcon(hash::StampTreasureBox), "stamp_treasurebox");
    CHECK_STR(StampIcon(hash::StampOre), "stamp_ore");
    CHECK_STR(StampIcon(hash::StampSword), "stamp_sword");
    CHECK_STR(StampIcon(0x1234), "pin");
    {
        CHECK_STR(PinIconName(0x6e1a9181u), "red"); CHECK_STR(PinIconName(0xe2911abau), "blue"); CHECK_STR(PinIconName(0xc03f6678u), "yellow");
        CHECK_STR(PinIconName(0x7c9b6ddbu), "green"); CHECK_STR(PinIconName(0x7f0ae256u), "purple"); CHECK_STR(PinIconName(0x01666931u), "lightblue");
        CHECK_STR(PinIconName(hash::Invalid), "pin"); CHECK_STR(PinIconName(0), "pin");
        CHECK_STR(StampLayerName(0xb1085c38u), "Sky"); CHECK_STR(StampLayerName(0x24950135u), "Ground"); CHECK_STR(StampLayerName(0xf0235d8du), "Underground");
        CHECK(StampLayerName(0) == nullptr);
        CHECK(LayerFromStampEnum(0xb1085c38u) == Layer::Sky); CHECK(LayerFromStampEnum(0x24950135u) == Layer::Surface);
        CHECK(LayerFromStampEnum(0xf0235d8du) == Layer::Depths); CHECK(LayerFromStampEnum(0) == Layer::Unknown);
        CHECK_STR(LayerName(LayerFromStampEnum(0x24950135u)), "surface"); CHECK(LayerName(LayerFromStampEnum(7)) == nullptr);
        char mid[64];
        MedallionId(2, 100.4f, -200.6f, mid, sizeof mid); CHECK_STR(mid, "medallion:2:100:-201");
        MedallionId(0, 0.0f, 0.0f, mid, sizeof mid); CHECK_STR(mid, "medallion:0:0:0");
    }
    {   /* The step enum values that are known numerically */
        CHECK(MainQuestStepIndex(1389697148u) == 6 && MainQuestStepIndex(398436934u) == 1 && MainQuestStepIndex(4081619147u) == 2 &&
              MainQuestStepIndex(1471695344u) == 0);
        CHECK_STR(MainQuestStepName(1389697148u), "GoToBackOfTempleOfTimeAfterWD");
        CHECK_STR(MainQuestStepName(398436934u), "Ready");
        CHECK(MainQuestStepName(0) == nullptr && MainQuestStepIndex(0x52d5187cu) == 6 && Murmur3Str("GoToBackOfTempleOfTimeAfterWD") == 0x52d5187cu);
        CHECK(kMainQuestStepFlag == 0x3ee80d28u && Murmur3Str("Complete") != 0);
    }
    char id[96];
    PinId(0xabcdu, 100.4f, -200.6f, id, sizeof id);
    CHECK_STR(id, "pin:abcd:100:-201");
    StampId("Star", -1033.5f, 1792.0f, id, sizeof id);
    CHECK_STR(id, "stamp:Star:-1034:1792");

    /* Brightbloom bud decoding: coord = (field - 0x100000) * 5000 / 1048575 */
    float p[3];
    DecodeBud((uint64_t)0x100000 | ((uint64_t)0x100000 << 21) | ((uint64_t)0x100000 << 42), p);
    CHECK(p[0] == 0.0f && p[1] == 0.0f && p[2] == 0.0f);
    DecodeBud(0, p);
    CHECK(p[0] < -5000.0f && p[0] > -5000.01f);
    DecodeBud((uint64_t)0x1FFFFF | ((uint64_t)0x1FFFFF << 21) | ((uint64_t)0x1FFFFF << 42), p);
    CHECK(p[0] > 4999.99f && p[0] <= 5000.0f && p[1] > 4999.99f && p[2] > 4999.99f);
    /* fields are independent: x = 0x100000 + 1000, y = 0x100000 - 1000, z = 0x100000 */
    const uint64_t packed = (uint64_t)(0x100000 + 1000) | ((uint64_t)(0x100000 - 1000) << 21) | ((uint64_t)0x100000 << 42);
    DecodeBud(packed, p);
    CHECK(p[0] > 4.76f && p[0] < 4.78f);
    CHECK(p[1] < -4.76f && p[1] > -4.78f);
    CHECK(p[2] == 0.0f);
    float depth[3] = {0, -100, 0}, surf[3] = {0, 100, 0}, edge[3] = {0, -50, 0};
    CHECK(IsDepthsBud(depth) && !IsDepthsBud(surf) && !IsDepthsBud(edge));
}

/* A made-up word for every offset of the fake image (no game code: the real rows are checked against the game's code by
   check_entry_words.py). */
static uint32_t FakeWord(uint32_t off) { return off * 2654435761u ^ 0x5bd1e995u; }

static void TestBuildCheck() {
    /* The real table's layout with fingerprints of the fake image's words: rows matched, then each failure kind */
    std::vector<EntryWords> rows(kEntryWords, kEntryWords + kEntryWordCount);
    std::vector<ExtraWord> extra(kExtraWords, kExtraWords + kExtraWordCount);
    for (auto& r : rows) {
        uint32_t w[4];
        for (int k = 0; k < r.words; k++) w[k] = FakeWord(r.off + 4u * (uint32_t)k);
        r.hash = cmpcommon::CodeHash(w, r.words);
    }
    for (auto& x : extra) {
        const uint32_t w = FakeWord(x.off);
        x.hash = cmpcommon::CodeHash(&w, 1);
    }
    struct Mem {
        uint8_t id[kBuildIdSize];
        bool unreadable = false;
        uint32_t unreadableOff = ~0u;
        uint32_t wrongOff = ~0u;   /* the word at this offset is flipped */
    } mem;
    std::memcpy(mem.id, kBuildId, kBuildIdSize);
    MemoryReader r;
    r.ctx = &mem;
    r.readBytes = [](void* c, uint32_t off, uint8_t* out, size_t n) {
        Mem* m = (Mem*)c;
        if (m->unreadable || off != (uint32_t)kBuildIdOffset) return false;
        std::memcpy(out, m->id, n);
        return true;
    };
    r.readWord = [](void* c, uint32_t off, uint32_t* out) {
        Mem* m = (Mem*)c;
        if (off == m->unreadableOff) return false;
        *out = FakeWord(off) ^ (off == m->wrongOff ? 1u : 0u);
        return true;
    };
    const auto first = [&] { return FirstEntryMismatchIn(r, rows.data(), (int)rows.size(), extra.data(), (int)extra.size()); };
    CHECK(BuildIdMatches(r));
    CHECK(first() == -1);
    mem.id[19] ^= 1;
    CHECK(!BuildIdMatches(r));
    mem.id[19] ^= 1;
    mem.unreadable = true;
    CHECK(!BuildIdMatches(r));
    mem.unreadable = false;
    for (int row : {0, 7, 17, kEntryWordCount - 1}) {
        mem.wrongOff = rows[row].off + 4;   /* the second word */
        CHECK(first() == row);
    }
    mem.wrongOff = ~0u;
    {   /* rows of four words (Gmd_GetVec2: shared prologue) are checked on all four */
        int vec2 = -1;
        for (int i = 0; i < kEntryWordCount; i++) if (!std::strcmp(kEntryWords[i].name, "Gmd_GetVec2")) vec2 = i;
        CHECK(vec2 >= 0 && kEntryWords[vec2].words == 4 && kEntryWords[vec2].off == 0x2aa72e4);
        for (uint32_t at : {0u, 4u, 8u, 12u}) { mem.wrongOff = rows[vec2].off + at; CHECK(first() == vec2); }
        mem.wrongOff = ~0u;
    }
    mem.wrongOff = extra[3].off;   /* an extra word (shared prologues) */
    CHECK(first() == kEntryWordCount + 3);
    CHECK_STR(EntryRowName(kEntryWordCount + 3), kExtraWords[3].name);
    mem.wrongOff = ~0u;
    mem.unreadableOff = rows[5].off;
    CHECK(first() == 5);
    mem.unreadableOff = ~0u;
    /* the real fingerprints do not match the fake image */
    CHECK(FirstEntryMismatch(r) == 0);

    /* the table itself: unique names and offsets, aligned, 2 or 4 words, and the frame hook is row 0 */
    CHECK(kEntryWordCount == 79);   /* every function the module calls or hooks, and the read-only hooks' sites */
    CHECK(kExtraWordCount == 15);
    int four = 0;
    for (int i = 0; i < kEntryWordCount; i++) {
        CHECK(kEntryWords[i].off % 4 == 0);
        CHECK(kEntryWords[i].off < 0x3568440u);
        CHECK(kEntryWords[i].words == 2 || kEntryWords[i].words == 4);
        four += kEntryWords[i].words == 4;
        for (int j = i + 1; j < kEntryWordCount; j++) {
            CHECK(kEntryWords[i].off != kEntryWords[j].off);
            CHECK(std::strcmp(kEntryWords[i].name, kEntryWords[j].name) != 0);
        }
    }
    CHECK(four == 33);
    CHECK(kEntryWords[0].off == 0x2daa20 && kEntryWords[0].words == 2);
    CHECK(kBuildIdOffset == 0x3568440 && kBuildIdSize == 20);
    CHECK(kBuildId[0] == 0x27 && kBuildId[19] == 0xF5);
    {   /* CodeHash: FNV-1a 64 over the words' little-endian bytes (made-up words) */
        const uint32_t w[2] = {0x11223344u, 0x55667788u};
        CHECK(cmpcommon::CodeHash(w, 2) == 0x532e4449aed56475ull);
        CHECK(cmpcommon::CodeHash(w, 1) == 0x3c1b247411d7b2b5ull);
    }
}

/* ------------------------------------------------------------------ JSON output against the app's protocol draft */
static std::string Json(void (*fn)(JsonWriter&)) {
    char buf[8192];
    JsonWriter w(buf, sizeof buf);
    w.BeginObject();
    fn(w);
    w.EndObject();
    CHECK(w.Ok());
    return std::string(w.Data(), w.Size());
}

static void TestJson() {
    {   /* player: x y z 0.1, facing, layer */
        const std::string s = Json([](JsonWriter& w) {
            PlayerOut p; p.valid = true; p.x = -1033.54f; p.y = 241.2f; p.z = 1792.0f; p.facing = 135; p.layer = "surface";
            WritePlayer(w, p);
        });
        CHECK_STR(s, "{\"player\":{\"x\":-1033.5,\"y\":241.2,\"z\":1792.0,\"facing\":135,\"layer\":\"surface\",\"interior\":false}}");
        CHECK(ValidJson(s));
        const std::string s2 = Json([](JsonWriter& w) {
            PlayerOut p; p.valid = true; p.x = 1; p.y = -0.04f; p.z = 2; p.facing = 0; p.layer = nullptr;
            WritePlayer(w, p);
        });
        CHECK_STR(s2, "{\"player\":{\"x\":1.0,\"y\":0.0,\"z\":2.0,\"facing\":0,\"interior\":false}}");   /* no layer when unknown */
        for (const char* l : {"sky", "surface", "depths"}) {
            char buf[256];
            JsonWriter w(buf, sizeof buf);
            w.BeginObject();
            PlayerOut p; p.valid = true; p.layer = l;
            WritePlayer(w, p);
            w.EndObject();
            CHECK(std::strstr(w.Data(), l) != nullptr);
            CHECK(ValidJson(w.Data()));
        }
    }
    {   /* status: quarter hearts, wheels, extras; busy/canWarp always present */
        const std::string s = Json([](JsonWriter& w) {
            StatusOut st;
            st.hasHearts = true; st.hearts = 41; st.hasHeartsMax = true; st.heartsMax = 52;
            st.hasBroken = true; st.broken = 4; st.hasExtraHearts = true; st.extraHearts = 8;
            st.hasStamina = true; st.stamina = 1.5f; st.hasStaminaMax = true; st.staminaMax = 2.0f;
            st.hasExtraStamina = true; st.extraStamina = 0.333333f;
            st.hasRupees = true; st.rupees = 1230; st.canWarp = true; st.busy = false;
            WriteStatus(w, st);
        });
        CHECK_STR(s, "{\"status\":{\"hearts\":41,\"heartsMax\":52,\"heartsBroken\":4,\"extraHearts\":8,\"stamina\":1.500,"
                     "\"staminaMax\":2.000,\"extraStamina\":0.333,\"rupees\":1230,\"inCombat\":false,\"canWarp\":true,\"busy\":false}}");
        CHECK(ValidJson(s));
        const std::string s2 = Json([](JsonWriter& w) { StatusOut st; WriteStatus(w, st); });
        CHECK_STR(s2, "{\"status\":{\"inCombat\":false,\"canWarp\":false,\"busy\":true}}");   /* nothing read: nothing invented */
    }
    {   /* a weapon with a fuse and a modifier */
        const std::string s = Json([](JsonWriter& w) {
            ItemFields it = Gear(0, "Weapon_Sword_001", 70);
            it.hasExtraLife = true; it.extraLife = 5;
            it.hasFuse = true; CopyStr(it.fuseName, sizeof it.fuseName, "Item_Enemy_Keese_Wing");
            it.hasEffectType = true; it.effectType = hash::AttackUp; it.hasEffectValue = true; it.effectValue = 9;
            it.equipped = true;
            w.Key("item");
            WriteItem(w, it, "item:Weapon_Sword_001|l:70", kActUnequip | kActDrop, nullptr);
        });
        CHECK_STR(s, "{\"item\":{\"key\":\"item:Weapon_Sword_001|l:70\",\"category\":\"weapons\",\"count\":1,"
                     "\"durability\":{\"value\":70,\"extra\":5},\"fused\":{\"name\":\"Item_Enemy_Keese_Wing\"},"
                     "\"modifier\":{\"kind\":\"attack_up\",\"value\":9,\"typeHash\":2839039084},\"equipped\":true,"
                     "\"actions\":[\"unequip\",\"drop\"]}}");
        CHECK(ValidJson(s));
        CHECK(s.find("\"name\":\"Weapon") == std::string::npos);   /* no display name: the app fills it in */
    }
    {   /* a stack of materials; no actions offered here */
        const std::string s = Json([](JsonWriter& w) {
            ItemFields it;
            it.tab = 5; CopyStr(it.name, sizeof it.name, "Item_Fruit_A"); it.hasStock = true; it.stock = 12;
            w.Key("item");
            WriteItem(w, it, "item:Item_Fruit_A|-|n:1", 0, nullptr);
        });
        CHECK_STR(s, "{\"item\":{\"key\":\"item:Item_Fruit_A|-|n:1\",\"category\":\"materials\",\"count\":12,\"equipped\":false,\"actions\":[]}}");
        CHECK(ValidJson(s));
    }
    {   /* food with a buff: effect kind from the table name when matched, else from the hash; heart recovery also sent */
        const std::string s = Json([](JsonWriter& w) {
            ItemFields it;
            it.tab = 6; CopyStr(it.name, sizeof it.name, "Item_Cook_C_17"); it.hasStock = true; it.stock = 2;
            it.hasEffectType = true; it.effectType = Murmur3Str("AllSpeed"); it.hasEffectValue = true; it.effectValue = 2;
            it.hasEffectLevel = true; it.effectLevel = 3; it.hasEffectTime = true; it.effectTime = 150;
            it.hasRecover = true; it.recover = 12;
            w.Key("item");
            WriteItem(w, it, "k", kActEat, "AllSpeed");
        });
        CHECK(ValidJson(s));
        CHECK(s.find("\"effect\":{\"kind\":\"speed\",\"value\":2,\"duration\":150,\"level\":3,\"typeHash\":") != std::string::npos);
        CHECK(s.find("\"typeName\":\"AllSpeed\"") != std::string::npos);
        CHECK(s.find("\"recover\":12") != std::string::npos);
        CHECK(s.find("\"actions\":[\"eat\"]") != std::string::npos);
        const std::string s2 = Json([](JsonWriter& w) {   /* no buff: the effect is the heart recovery, as in botw/1 */
            ItemFields it;
            it.tab = 6; CopyStr(it.name, sizeof it.name, "Item_Cook_C_17"); it.hasStock = true; it.stock = 2;
            it.hasEffectType = true; it.effectType = hash::None; it.hasRecover = true; it.recover = 12;
            w.Key("item");
            WriteItem(w, it, "k", 0, nullptr);
        });
        CHECK(ValidJson(s2));
        CHECK(s2.find("\"effect\":{\"kind\":\"hearts\",\"value\":12,\"duration\":0}") != std::string::npos);
        const std::string s3 = Json([](JsonWriter& w) {   /* unreadable effect type: no effect object, nothing invented */
            ItemFields it;
            it.tab = 6; CopyStr(it.name, sizeof it.name, "Item_Cook_C_17"); it.hasStock = true; it.stock = 2;
            w.Key("item");
            WriteItem(w, it, "k", 0, nullptr);
        });
        CHECK(s3.find("effect") == std::string::npos);
    }
    {   /* armor */
        const std::string s = Json([](JsonWriter& w) {
            ItemFields it;
            it.tab = 4; CopyStr(it.name, sizeof it.name, "Armor_001_Upper"); it.hasLevel = true; it.level = 2;
            it.hasDye = true; it.dye = 7;
            w.Key("item");
            WriteItem(w, it, "k", kActEquip, nullptr);
        });
        CHECK(ValidJson(s));
        CHECK(s.find("\"level\":2,\"dye\":7") != std::string::npos);
        CHECK(s.find("durability") == std::string::npos);
    }
    {   /* a fused arrow */
        const std::string s = Json([](JsonWriter& w) {
            ItemFields it;
            it.tab = 2; CopyStr(it.name, sizeof it.name, "NormalArrow"); it.hasStock = true; it.stock = 20;
            it.hasFuse = true; CopyStr(it.fuseName, sizeof it.fuseName, "Item_Fruit_A");
            w.Key("item");
            WriteItem(w, it, "k", 0, nullptr);
        });
        CHECK(s.find("\"fused\":{\"name\":\"Item_Fruit_A\"}") != std::string::npos);
    }
    {   /* points, pins, regions, markers, buds */
        const std::string s = Json([](JsonWriter& w) {
            w.Key("points");
            w.BeginArray();
            PointOut p;
            CopyStr(p.id, sizeof p.id, "Dungeon001");
            p.unlocked = Tri::True; p.discovered = Tri::True; p.cleared = Tri::False; p.travel = true;
            WritePoint(w, p);
            PointOut q;
            CopyStr(q.id, sizeof q.id, "Tower03");
            q.unlocked = Tri::Unknown; q.travel = true;
            WritePoint(w, q);
            w.EndArray();
            w.Key("pins");
            w.BeginArray();
            PinOut pin;
            CopyStr(pin.id, sizeof pin.id, "stamp:Star:100:-200");
            pin.icon = "star"; pin.kind = 0x55511229; pin.x = 100.04f; pin.y = 12.0f; pin.z = -200.0f; pin.layer = "depths";
            WritePin(w, pin);
            w.EndArray();
            w.Key("regions");
            w.BeginArray();
            WriteRegion(w, 3, true);
            WriteRegion(w, 12, false);
            w.EndArray();
            w.Key("markers");
            w.BeginArray();
            WriteMarker(w, MarkerOut{2, 1.0f, 2.0f, 3.0f});
            w.EndArray();
            w.Key("lightBuds");
            w.BeginArray();
            WriteBud(w, BudOut{-120.4f, -300.6f, 15.0f});
            w.EndArray();
        });
        CHECK(ValidJson(s));
        CHECK_STR(s, "{\"points\":[{\"id\":\"Dungeon001\",\"unlocked\":true,\"discovered\":true,\"travel\":true,\"cleared\":false},"
                     "{\"id\":\"Tower03\",\"travel\":true}],"
                     "\"pins\":[{\"id\":\"stamp:Star:100:-200\",\"icon\":\"star\",\"kind\":1431376425,\"x\":100.0,\"y\":12.0,\"z\":-200.0,\"layer\":\"depths\"}],"
                     "\"regions\":[{\"id\":\"rg:03\",\"revealed\":true},{\"id\":\"rg:12\",\"revealed\":false}],"
                     "\"markers\":[{\"index\":2,\"x\":1.0,\"y\":2.0,\"z\":3.0}],"
                     "\"lightBuds\":[{\"x\":-120,\"y\":-301,\"z\":15}]}");
    }
    {   /* a whole state envelope in the protocol's shape, valid JSON, sections as the protocol names them */
        char buf[16384];
        JsonWriter w(buf, sizeof buf);
        w.BeginObject();
        w.KInt("v", 1); w.KStr("type", "state"); w.KStr("schema", "totk/1"); w.KInt("seq", 7); w.KBool("full", true);
        w.Key("payload");
        w.BeginObject();
        PlayerOut p; p.valid = true; p.layer = "sky";
        WritePlayer(w, p);
        StatusOut st; st.hasHearts = true; st.hearts = 4;
        WriteStatus(w, st);
        w.Key("map");
        w.BeginObject();
        w.Key("points"); w.BeginArray(); w.EndArray();
        w.Key("pins"); w.BeginArray(); w.EndArray();
        w.Key("regions"); w.BeginArray(); w.EndArray();
        w.EndObject();
        w.Key("inventory");
        w.BeginObject();
        w.Key("categories");
        w.BeginArray();
        for (int t = 0; t < kTabCount; t++) {
            w.BeginObject();
            w.KStr("id", kCategoryIds[t]);
            if (TabHasSlotsMax(t)) w.KInt("slotsMax", 20);
            w.Key("items"); w.BeginArray(); w.EndArray();
            w.EndObject();
        }
        w.EndArray();
        w.Key("held"); w.BeginArray(); w.EndArray();
        w.EndObject();
        w.EndObject();
        w.EndObject();
        CHECK(w.Ok());
        CHECK(ValidJson(w.Data()));
        const std::string s = w.Data();
        /* the draft's category ids, in its order */
        const char* order[] = {"weapons", "bows", "arrows", "shields", "armor", "materials", "food", "devices", "key"};
        size_t pos = 0;
        for (const char* id : order) {
            const size_t at = s.find(std::string("\"id\":\"") + id + "\"", pos);
            CHECK(at != std::string::npos);
            pos = at;
        }
        CHECK(s.find("\"schema\":\"totk/1\"") != std::string::npos);
    }
    {   /* escaping and overflow */
        char buf[64];
        JsonWriter w(buf, sizeof buf);
        w.BeginObject();
        w.KStr("k", "a\"b\\c\nd\x01");
        w.EndObject();
        CHECK_STR(w.Data(), "{\"k\":\"a\\\"b\\\\c\\nd\\u0001\"}");
        char tiny[16];
        JsonWriter t(tiny, sizeof tiny);
        t.BeginObject();
        t.KStr("key", "a very long value that does not fit");
        t.EndObject();
        CHECK(t.Overflow() && !t.Ok());
    }
}

/* ------------------------------------------------------------------ common: command parser, envelopes */
static void TestCommands() {
    Command c;
    const char* ok = "{\"v\":1,\"type\":\"command\",\"id\":\"c-17\",\"basedOn\":412,\"action\":\"hold\",\"args\":{\"item\":\"item:X|-|n:1\",\"count\":3}}";
    CHECK(ParseCommand(ok, std::strlen(ok), &c));
    CHECK_STR(c.type, "command"); CHECK_STR(c.id, "c-17"); CHECK(c.hasId && c.idIsString);
    CHECK(c.hasBasedOn && c.basedOn == 412); CHECK_STR(c.action, "hold"); CHECK(c.hasAction);
    CHECK(c.hasItem); CHECK_STR(c.item, "item:X|-|n:1"); CHECK(c.hasCount && c.countValid && c.count == 3);
    CHECK(!c.hasPoint);

    const char* travel = "{\"type\":\"command\",\"id\":\"c-2\",\"basedOn\":3,\"action\":\"travel\",\"args\":{\"point\":\"Tower03\",\"layer\":\"sky\"}}";
    CHECK(ParseCommand(travel, std::strlen(travel), &c));
    CHECK(c.hasPoint); CHECK_STR(c.point, "Tower03");
    CHECK(!c.hasItem);

    const char* frac = "{\"type\":\"command\",\"action\":\"hold\",\"args\":{\"count\":1.5}}";
    CHECK(ParseCommand(frac, std::strlen(frac), &c));
    CHECK(c.hasCount && !c.countValid);
    const char* strc = "{\"type\":\"command\",\"action\":\"hold\",\"args\":{\"count\":\"2\"}}";
    CHECK(ParseCommand(strc, std::strlen(strc), &c));
    CHECK(c.hasCount && !c.countValid);

    const char* hello = "{\"v\":1,\"type\":\"hello\",\"client\":\"jinx-companion\",\"schemas\":[\"botw/1\",\"totk/1\"]}";
    CHECK(ParseCommand(hello, std::strlen(hello), &c));
    CHECK_STR(c.type, "hello");

    const char* bad[] = {"", "[]", "{", "{\"type\":}", "{\"type\":\"command\"", "{\"type\":\"command\"} x", "{\"a\":1,}", "nope",
                         "{\"type\":\"command\",\"args\":{\"item\":}}", "{\"id\":\"\\u12\"}"};
    for (const char* b : bad) {
        const bool r = ParseCommand(b, std::strlen(b), &c);
        CHECK(!r);
        CHECK(c.type[0] == 0);
    }
    /* a value longer than its field is marked absent, not truncated */
    std::string longItem = "{\"type\":\"command\",\"args\":{\"item\":\"";
    longItem += std::string(400, 'a');
    longItem += "\"}}";
    CHECK(ParseCommand(longItem.data(), longItem.size(), &c));
    CHECK(!c.hasItem);
    /* numeric id is not echoed */
    const char* numid = "{\"type\":\"command\",\"id\":7,\"action\":\"eat\"}";
    CHECK(ParseCommand(numid, std::strlen(numid), &c));
    CHECK(!c.hasId && !c.idIsString);
    /* unknown nested fields are skipped */
    const char* extra = "{\"type\":\"command\",\"x\":{\"y\":[1,2,{\"z\":null}],\"w\":\"q\"},\"action\":\"equip\"}";
    CHECK(ParseCommand(extra, std::strlen(extra), &c));
    CHECK_STR(c.action, "equip");

    char buf[512];
    JsonWriter w(buf, sizeof buf);
    ParseCommand(ok, std::strlen(ok), &c);
    WriteResult(w, c, "refused", "unknown", kMsgProbeBuild);
    CHECK_STR(w.Data(), "{\"v\":1,\"type\":\"result\",\"id\":\"c-17\",\"status\":\"refused\",\"reason\":\"unknown\",\"message\":\"probe build\"}");
    CHECK(ValidJson(w.Data()));
    WriteResult(w, c, "done", nullptr, nullptr);
    CHECK_STR(w.Data(), "{\"v\":1,\"type\":\"result\",\"id\":\"c-17\",\"status\":\"done\"}");
    WriteAck(w, c);
    CHECK_STR(w.Data(), "{\"v\":1,\"type\":\"ack\",\"id\":\"c-17\"}");
    WriteLoadingEvent(w, true);
    CHECK_STR(w.Data(), "{\"v\":1,\"type\":\"event\",\"kind\":\"loading\",\"active\":true}");
    WriteLoadingEvent(w, false);
    CHECK_STR(w.Data(), "{\"v\":1,\"type\":\"event\",\"kind\":\"loading\",\"active\":false}");
}

/* ------------------------------------------------------------------ common: trackers, rates, load */
static void TestTrackers() {
    ItemTracker t;
    t.Clear();
    t.BeginBuild();
    t.Observe(11, 5, false, 0, 1);
    t.Observe(22, 1, true, 0, 1);
    t.EndBuild();
    CHECK(t.Size() == 2);
    // basedOn >= lastChange: fresh
    CHECK(!ItemStaleTracked(1, 1, t.Find(11)));
    CHECK(ItemStaleTracked(1, 1, t.Find(99)));      // never pushed
    CHECK(ItemStaleTracked(2, 1, t.Find(11)));      // basedOn from the future
    CHECK(ItemStaleTracked(-1, 1, t.Find(11)));
    // the count changes in seq 3
    t.BeginBuild();
    t.Observe(11, 4, false, 0, 3);
    t.Observe(22, 1, true, 0, 3);
    t.EndBuild();
    CHECK(ItemStaleTracked(2, 3, t.Find(11)));      // client built on 2, changed in 3
    CHECK(!ItemStaleTracked(3, 3, t.Find(11)));
    CHECK(!ItemStaleTracked(2, 3, t.Find(22)));     // unchanged item stays valid
    // an item that disappears is dropped
    t.BeginBuild();
    t.Observe(22, 1, true, 0, 4);
    t.EndBuild();
    CHECK(t.Find(11) == nullptr && t.Size() == 1);
    // count zero is stale
    t.BeginBuild(); t.Observe(22, 0, true, 0, 5); t.EndBuild();
    CHECK(ItemStaleTracked(5, 5, t.Find(22)));
    // fresh read differs from the last push
    t.BeginBuild(); t.Observe(22, 2, true, 1, 6); t.EndBuild();
    CHECK(!ItemStale(6, 6, t.Find(22), ItemNow{true, 2, true, 1}));
    CHECK(ItemStale(6, 6, t.Find(22), ItemNow{true, 1, true, 1}));
    CHECK(ItemStale(6, 6, t.Find(22), ItemNow{true, 2, false, 1}));
    CHECK(ItemStale(6, 6, t.Find(22), ItemNow{true, 2, true, 0}));
    CHECK(ItemStale(6, 6, t.Find(22), ItemNow{false, 0, false, 0}));
    // capacity: past kMax an item is untracked (stale)
    ItemTracker big;
    big.Clear();
    big.BeginBuild();
    for (int i = 0; i < ItemTracker::kMax + 10; i++) big.Observe((uint64_t)i + 1, 1, false, 0, 1);
    big.EndBuild();
    CHECK(big.Size() == ItemTracker::kMax);
    CHECK(big.Find((uint64_t)ItemTracker::kMax + 5) == nullptr);

    PointTracker pt;
    pt.Clear();
    CHECK(!pt.Known(5));
    pt.Observe(5, false, 1);
    pt.Observe(6, true, 1);
    CHECK(pt.Known(5) && !pt.Unlocked(5) && pt.Unlocked(6));
    CHECK(!PointStale(1, 1, pt, 5, Tri::False));
    CHECK(PointStale(1, 1, pt, 5, Tri::True));      // unlocked since the push
    CHECK(PointStale(2, 1, pt, 5, Tri::False));     // basedOn from the future
    pt.Observe(5, true, 3);
    CHECK(PointStale(2, 3, pt, 5, Tri::True));      // changed after basedOn
    CHECK(!PointStale(3, 3, pt, 5, Tri::True));
    CHECK(!PointStale(3, 3, pt, 5, Tri::Unknown));
    CHECK(!PointStale(1, 3, pt, 77, Tri::True));    // never pushed: the pre-checks decide
    CHECK(PointStale(-1, 3, pt, 77, Tri::True));
    PointTracker bigp;
    bigp.Clear();
    for (int i = 0; i < PointTracker::kMax + 5; i++) bigp.Observe((uint64_t)i + 1, true, 1);
    CHECK(bigp.Known(PointTracker::kMax) && !bigp.Known(PointTracker::kMax + 3));
    CHECK(PointTracker::kMax >= 400);   // 150 shrines + towers + lightroots + other arrival points
}

static void TestRates() {
    PlayerRate r;
    PlayerSample s{10, 0, 10, 90, true};
    CHECK(r.ShouldPush(s, 1000, 100));
    r.Pushed(s, 1000);
    PlayerSample moved = s; moved.x += 1.0f;
    CHECK(!r.ShouldPush(moved, 1050, 100));         // inside 100 ms
    CHECK(r.ShouldPush(moved, 1100, 100));          // moved more than 0.5
    PlayerSample tiny = s; tiny.x += 0.4f;
    CHECK(!r.ShouldPush(tiny, 2000, 100));
    PlayerSample turned = s; turned.facing = 92;
    CHECK(r.ShouldPush(turned, 2000, 100));         // 2 degrees
    PlayerSample turned1 = s; turned1.facing = 91;
    CHECK(!r.ShouldPush(turned1, 2000, 100));
    PlayerSample wrap = s; wrap.facing = 270;
    PlayerRate r2;
    r2.Pushed(PlayerSample{0, 0, 0, 359, true}, 0);
    wrap.facing = 1; wrap.x = 0; wrap.z = 0;
    CHECK(r2.ShouldPush(wrap, 1000, 100));          // 359 -> 1 is 2 degrees across the wrap
    PlayerSample invalid{0, 0, 0, 0, false};
    CHECK(!r.ShouldPush(invalid, 5000, 100));
    r.Reset();
    CHECK(r.ShouldPush(s, 5000, 100));
    CHECK(EveryN(0, 10) && EveryN(10, 10) && !EveryN(5, 10) && !EveryN(5, 0));
}

static void TestLoadTracker() {
    CHECK(PositionJumped(0, 0, 0, 101, 0, 0, 100.0f));
    CHECK(!PositionJumped(0, 0, 0, 100, 0, 0, 100.0f));
    CHECK(PositionJumped(0, 0, 0, 0, 0, -150, 100.0f));
    CHECK(!PositionJumped(0, 0, 0, 1, 1, 1, 100.0f));
    CHECK(!PositionJumped(0, 0, 0, NAN, 0, 0, 100.0f));
    FrameLoadTracker t(30);
    CHECK(!t.Active());
    // first appearance counts as a change: loading until stable for 30 frames
    t.Update({true, true, false});
    CHECK(t.Active());
    for (int i = 0; i < 29; i++) t.Update({true, false, false});
    CHECK(t.Active());
    t.Update({true, false, false});
    CHECK(!t.Active());
    // a jump over the threshold starts a load; a jump while loading restarts the wait
    t.Update({true, false, true});
    CHECK(t.Active());
    for (int i = 0; i < 20; i++) t.Update({true, false, false});
    t.Update({true, false, true});
    for (int i = 0; i < 29; i++) t.Update({true, false, false});
    CHECK(t.Active());
    t.Update({true, false, false});
    CHECK(!t.Active());
    // the player vanishing marks loading and keeps it until it is back and stable
    t.Update({false, false, false});
    CHECK(t.Active());
    for (int i = 0; i < 100; i++) t.Update({false, false, false});
    CHECK(t.Active());
    t.Update({true, true, false});
    for (int i = 0; i < 29; i++) t.Update({true, false, false});
    CHECK(t.Active());
    t.Update({true, false, false});
    CHECK(!t.Active());
    // the actor pointer changing is a load too
    t.Update({true, true, false});
    CHECK(t.Active());
    t.Reset();
    CHECK(!t.Active());
    // a tracker that never saw a player does not start a load by "vanishing"
    FrameLoadTracker u(30);
    u.Update({false, false, false});
    CHECK(!u.Active());
}

static void TestUtil() {
    CHECK(RoundF(0.5f) == 1 && RoundF(-0.5f) == -1 && RoundF(2.4f) == 2 && RoundF(NAN) == 0);
    CHECK(StrEq("a", "a") && !StrEq("a", "b") && !StrEq(nullptr, "a") && !StrEq("a", nullptr));
    CHECK(StartsWith("StartPos_X", "StartPos_") && !StartsWith("Start", "StartPos_") && !StartsWith(nullptr, "a"));
    char b[6];
    CHECK(CopyStr(b, sizeof b, "abcdefgh") == 5);
    CHECK_STR(b, "abcde");
    CHECK(CopyStr(b, 0, "x") == 0);
    CHECK(FnvStr("ab") != FnvStr("a"));
    CHECK(FnvU64(1, kFnvOffset) != FnvU64(2, kFnvOffset));
    TextBuf t(b, sizeof b);
    t.S("abc"); t.U(1234);
    CHECK(t.bad);
    char h[32];
    TextBuf th(h, sizeof h);
    th.H(0); th.C('|'); th.H(0xDEADBEEF); th.C('|'); th.I(-45); th.C('|'); th.U(0);
    CHECK_STR(h, "0|deadbeef|-45|0");
    CHECK(Atan2Deg(1, 1) > 44.99f && Atan2Deg(1, 1) < 45.01f);
    CHECK(Atan2Deg(0, -1) > 179.99f && Atan2Deg(-1, 0) < -89.99f);
}

/* ------------------------------------------------------------------ inventory and map parity, hold start */
static ItemFields Mat(const char* name, int stock) {
    ItemFields m;
    m.tab = 5;
    CopyStr(m.name, sizeof m.name, name);
    m.hasStock = true; m.stock = stock;
    return m;
}
static void TestPopup() {
    const ActionContext c = Ctx();
    EatWord e;
    CHECK(EatWordFor(5, "EatFood", &e) && StrEq(e.word, "Eat") && e.labelId == 1006 && e.actionId == 6 && !e.energy);
    CHECK(EatWordFor(6, "EatCookingSkewer", &e) && e.labelId == 1006);
    CHECK(EatWordFor(6, "Drink", &e) && StrEq(e.word, "Drink") && e.labelId == 1005 && e.actionId == 5);
    CHECK(EatWordFor(5, "UseFairy", &e) && StrEq(e.word, "Use") && e.labelId == 1009 && e.actionId == 9);
    CHECK(EatWordFor(5, "UseEnergyRecoverMaterial", &e) && e.labelId == 1028 && e.energy);
    CHECK(!EatWordFor(6, "UseEnergyRecoverMaterial", &e));   /* the materials tab only */
    CHECK(!EatWordFor(0, "EatFood", &e) && !EatWordFor(5, "Eat", &e) && !EatWordFor(5, nullptr, &e));

    /* weapons: Equip / Remove follow W bit 33; Drop: CanDropNow, no Master Sword, equipped needs bit 33, no event block */
    ItemFields w = Gear(0, "Weapon_Sword_001", 70);
    ActorFacts sw = Facts("None");
    Buttons b = GameButtons(w, sw, c, 0);
    CHECK(b.shown == (kActEquip | kActDrop) && b.enabled == b.shown && b.greyed == 0);
    ActionContext nw = c;
    nw.w33 = Tri::False;
    b = GameButtons(w, sw, nw, 0);
    CHECK(b.greyed == kActEquip && b.enabled == kActDrop);
    w.equipped = true;
    b = GameButtons(w, sw, nw, 0);
    CHECK(b.shown == (kActUnequip | kActDrop) && b.greyed == (kActUnequip | kActDrop));
    CHECK(ActionsFor(w, sw, nw, 0) == 0);
    w.equipped = false;
    ActionContext nd = c;
    nd.canDrop = Tri::False;
    CHECK(GameButtons(w, sw, nd, 0).greyed == kActDrop);
    nd.canDrop = Tri::Unknown;
    b = GameButtons(w, sw, nd, 0);
    CHECK((b.greyed & kActDrop) == 0 && (b.enabled & kActDrop) == 0);   /* unreadable: neither offered nor greyed */
    ActionContext ev = c;
    ev.dropEventBlock = Tri::True;
    CHECK(GameButtons(w, sw, ev, 0).greyed == kActDrop);
    CHECK(GameButtons(w, Facts("MasterSword"), c, 0).greyed == kActDrop);
    /* bows: no destroy, same rules; arrows: Equip always enabled; armor: always enabled, no Drop */
    CHECK(GameButtons(Gear(1, "Weapon_Bow_001", 30), sw, nw, 0).greyed == kActEquip);
    ItemFields ar; ar.tab = 2; CopyStr(ar.name, sizeof ar.name, "NormalArrow"); ar.hasStock = true; ar.stock = 5;
    CHECK(GameButtons(ar, sw, nw, 0).enabled == kActEquip);
    ItemFields arm; arm.tab = 4; CopyStr(arm.name, sizeof arm.name, "Armor_001_Head");
    CHECK(GameButtons(arm, sw, nw, 0).shown == kActEquip && GameButtons(arm, sw, nw, 0).enabled == kActEquip);
    arm.equipped = true;
    CHECK(GameButtons(arm, sw, nw, 0).shown == kActUnequip);
    /* materials: eat (hearts > 0, +0x15c, free units) and Hold (free units, CanHoldNow) */
    ItemFields m = Mat("Item_Fruit_A", 2);
    ActorFacts fruit = Facts("None", "EatFood");
    b = GameButtons(m, fruit, c, 0);
    CHECK(b.shown == (kActEat | kActHold) && b.enabled == b.shown);
    b = GameButtons(m, fruit, c, 2);   /* all units carried */
    CHECK(b.greyed == (kActEat | kActHold));
    ActorFacts noEd = fruit;
    noEd.edible = 0;
    CHECK(GameButtons(m, noEd, c, 0).greyed == kActEat);
    ActionContext nh = c;
    nh.canHold = Tri::False;
    CHECK(GameButtons(m, fruit, nh, 0).greyed == kActHold);
    CHECK(GameButtons(m, Facts("None"), c, 0).shown == kActHold);   /* no use kind: no eat button */
    /* HasFreeUnits: non-stackable items count by their name */
    ActorFacts single = fruit;
    single.stack = 0;
    CHECK(HasFreeUnits(m, single, 5));
    CHECK(!HasFreeUnits(m, fruit, 2) && HasFreeUnits(m, fruit, 1));
    /* food: eat always enabled; devices and key items: no popup the module uses */
    ItemFields dish; dish.tab = 6; CopyStr(dish.name, sizeof dish.name, "Item_Cook_A_01"); dish.hasStock = true; dish.stock = 1;
    CHECK(GameButtons(dish, Facts("None", "EatCookingDish"), nw, 0).enabled == kActEat);
    ItemFields dev; dev.tab = 7; CopyStr(dev.name, sizeof dev.name, "SpObj_Fan"); dev.hasStock = true; dev.stock = 3;
    CHECK(GameButtons(dev, sw, c, 0).shown == 0);

    /* the game asks at full hearts and at the gloom cap; a dish with an effect never asks; stamina plays no part */
    ActionContext full = c;
    full.life = 40;
    EatConfirm q = EatConfirmFor(m, kActIdEat, full);
    CHECK(q.need && q.labelId == 2000 && StrEq(q.variant, "full"));
    CHECK_STR(q.text, "Your hearts are already full. Do you still want to eat this?");
    CHECK(!EatConfirmFor(m, kActIdEat, c).need);
    ActionContext gloom = c;
    gloom.breakLife = 8; gloom.life = 32;
    q = EatConfirmFor(m, kActIdEat, gloom);
    CHECK(q.need && q.labelId == 2002 && StrEq(q.variant, "gloom"));
    CHECK(EatConfirmFor(m, kActIdUse, full).labelId == 2001 && EatConfirmFor(m, kActIdUse, gloom).labelId == 2003);
    CHECK(EatConfirmFor(dish, kActIdDrink, full).labelId == 2005 && EatConfirmFor(dish, kActIdDrink, gloom).labelId == 2006);
    CHECK_STR(EatConfirmFor(dish, kActIdDrink, gloom).text, "Gloom damage will not be recovered. Do you still want to drink it?");
    CHECK(!EatConfirmFor(m, kActIdUseEnergy, full).need);
    dish.hasEffectType = true; dish.effectType = Murmur3Str("AttackUp");
    CHECK(!EatConfirmFor(dish, kActIdEat, full).need);
    dish.effectType = hash::None;
    CHECK(EatConfirmFor(dish, kActIdEat, full).need);
    ItemFields m2 = m;
    m2.hasEffectType = true; m2.effectType = Murmur3Str("AttackUp");   /* tab 5 never reads Effect.Type */
    CHECK(EatConfirmFor(m2, kActIdEat, full).need);
    ActionContext noRead = full;
    noRead.maxOk = false;
    CHECK(!EatConfirmFor(m, kActIdEat, noRead).need);
    ActionContext noBreak = gloom;
    noBreak.breakOk = false;
    CHECK(!EatConfirmFor(m, kActIdEat, noBreak).need);
    ActionContext fullNoBreak = full;
    fullNoBreak.breakOk = false;
    CHECK(EatConfirmFor(m, kActIdEat, fullNoBreak).need);

    /* labels JSON: BotW's words plus label ids and the greyed list */
    char buf[2048];
    JsonWriter jw(buf, sizeof buf);
    jw.BeginObject();
    ItemUi ui;
    ui.buttons = GameButtons(m, fruit, c, 2);
    ui.confirm = EatConfirmFor(m, kActIdEat, full);
    jw.Key("item");
    WriteItem(jw, m, "item:Item_Fruit_A|-|n:1", 0, nullptr, &ui);
    jw.EndObject();
    const std::string js(jw.Data(), jw.Size());
    CHECK(js.find("\"labels\":{\"eat\":\"Eat\",\"hold\":\"Hold\"}") != std::string::npos);
    CHECK(js.find("\"labelIds\":{\"eat\":1006,\"hold\":1004}") != std::string::npos);
    CHECK(js.find("\"greyed\":[\"eat\",\"hold\"]") != std::string::npos);
    CHECK(js.find("\"confirm\":true,\"confirmText\":\"Your hearts are already full. Do you still want to eat this?\",\"confirmLabel\":2000") != std::string::npos);
    CHECK(ValidJson(js));
    JsonWriter jw2(buf, sizeof buf);
    jw2.BeginObject();
    ItemUi ui2;
    ui2.buttons = GameButtons(Gear(0, "Weapon_Sword_001", 70), sw, c, 0);
    jw2.Key("item");
    WriteItem(jw2, Gear(0, "Weapon_Sword_001", 70), "k", kActEquip | kActDrop, nullptr, &ui2);
    jw2.EndObject();
    const std::string js2(jw2.Data(), jw2.Size());
    CHECK(js2.find("\"labels\":{\"equip\":\"Equip\",\"drop\":\"Drop\"},\"labelIds\":{\"equip\":1001,\"drop\":1003}") != std::string::npos);
    CHECK(js2.find("greyed") == std::string::npos && js2.find("confirm") == std::string::npos);
    CHECK(ValidJson(js2));
}

static void TestMenu() {
    /* pages */
    CHECK(PageOfTab(4) == 0 && PageOfTab(1) == 1 && PageOfTab(2) == 1 && PageOfTab(3) == 2 && PageOfTab(0) == 3 && PageOfTab(5) == 4 &&
          PageOfTab(6) == 5 && PageOfTab(7) == 6 && PageOfTab(8) == 7 && PageOfTab(11) == 7 && PageOfTab(9) == -1);
    CHECK(TabOnPage(2, 1) && !TabOnPage(2, 8) && !TabOnPage(0, 1));
    CHECK_STR(PageCategory(1), "bows");
    CHECK_STR(PageCategory(8), "system");
    CHECK(PageCategory(9) == nullptr);
    Tri v[kPouchTabsWithPower];
    for (Tri& t : v) t = Tri::False;
    CHECK(CategoryVisible(0, v) == Tri::False);
    v[2] = Tri::True;                                    /* an arrow ever received shows the Bows page */
    CHECK(CategoryVisible(1, v) == Tri::True && CategoryVisible(2, v) == Tri::True);
    v[11] = Tri::True;
    CHECK(CategoryVisible(8, v) == Tri::True);           /* key items follow page 7 (key OR special power) */
    v[3] = Tri::Unknown;
    CHECK(CategoryVisible(3, v) == Tri::Unknown);
    CHECK(CellIndexFor(2, 4, 20) == 24 && CellIndexFor(1, 4, 20) == 4);

    /* menu gate */
    MenuGateIn g;
    g.screenFound = g.vtableOk = true; g.state16e = 2; g.lock1fcc3 = g.popupOpen = g.s6c0 = g.s308 = Tri::False;
    g.carryMode = g.takeMode = g.backMode = Tri::False; g.playerOk = true; g.event = g.loading = Tri::False; g.page = 3;
    CHECK(MenuGateBlocker(g) == nullptr);
    MenuGateIn x = g; x.state16e = 1;            CHECK_STR(MenuGateBlocker(x), "in_menu");   /* opening */
    x = g; x.state16e = 3;                       CHECK_STR(MenuGateBlocker(x), "in_menu");   /* closing */
    x = g; x.state16e = 0;                       CHECK_STR(MenuGateBlocker(x), "in_menu");
    x = g; x.request16d = -1;                    CHECK_STR(MenuGateBlocker(x), "in_menu");   /* close requested */
    x = g; x.request16d = 1;                     CHECK(MenuGateBlocker(x) == nullptr);       /* open requested: still active */
    x = g; x.s6c0 = Tri::True;                   CHECK_STR(MenuGateBlocker(x), "in_menu");
    x = g; x.s308 = Tri::True;                   CHECK_STR(MenuGateBlocker(x), "in_menu");
    x = g; x.s308 = Tri::Unknown;                CHECK_STR(MenuGateBlocker(x), "in_menu");
    x = g; x.lock1fcc3 = Tri::True;              CHECK_STR(MenuGateBlocker(x), "in_menu");
    x = g; x.vtableOk = false;                   CHECK_STR(MenuGateBlocker(x), "in_menu");
    x = g; x.popupOpen = Tri::True;              CHECK_STR(MenuGateBlocker(x), "in_menu");
    x = g; x.popupOpen = Tri::Unknown;           CHECK_STR(MenuGateBlocker(x), "in_menu");
    x = g; x.carryMode = Tri::True;              CHECK_STR(MenuGateBlocker(x), "in_menu");
    x = g; x.recipeOpen = true;                  CHECK_STR(MenuGateBlocker(x), "in_menu");
    x = g; x.otherScreenOpen = true;             CHECK_STR(MenuGateBlocker(x), "in_menu");
    x = g; x.event = Tri::True;                  CHECK_STR(MenuGateBlocker(x), "in_cutscene");
    x = g; x.loading = Tri::True;                CHECK_STR(MenuGateBlocker(x), "loading");
    x = g; x.playerOk = false;                   CHECK_STR(MenuGateBlocker(x), "unknown");
    x = g; x.page = 8;                           CHECK(MenuGateBlocker(x) == nullptr);

    /* menu paths */
    MenuChoice mc = MenuPathFor(kActEquip, 0, 3, 0, false);
    CHECK(mc.path == MenuPath::Handler && mc.actionId == 1);
    mc = MenuPathFor(kActDrop, 3, 3, 0, false);
    CHECK(mc.path == MenuPath::Silent && mc.actionId == 3);
    CHECK(MenuPathFor(kActUnequip, 4, 0, 0, false).path == MenuPath::Handler && MenuPathFor(kActUnequip, 4, 0, 0, false).actionId == 2);
    CHECK(MenuPathFor(kActEat, 5, 4, kActIdEat, false).path == MenuPath::Handler);
    CHECK(MenuPathFor(kActEat, 5, 4, kActIdEat, true).path == MenuPath::Silent);     /* the question: silent after the app's confirm */
    CHECK(MenuPathFor(kActEat, 6, 0, kActIdDrink, false).path == MenuPath::Silent && MenuPathFor(kActEat, 6, 0, kActIdDrink, false).actionId == 5);
    CHECK(MenuPathFor(kActEat, 5, 4, kActIdUseEnergy, false).path == MenuPath::Refuse);
    mc = MenuPathFor(kActHold, 5, 4, 0, false);
    CHECK(mc.path == MenuPath::Handler && mc.actionId == 4);
    mc = MenuPathFor(kActHold, 5, 3, 0, false);
    CHECK(mc.path == MenuPath::Refuse && StrEq(mc.reason, "in_menu") && StrEq(mc.message, kMsgCloseToHold));
    CHECK(MenuPathFor(kActEquip, 2, 1, 0, false).path == MenuPath::Handler);
    CHECK(MenuPathFor(kActEquip, 2, 3, 0, false).path == MenuPath::Refuse);
    CHECK(MenuPathFor(kActEquip, 0, 8, 0, false).path == MenuPath::Silent);           /* System page: every tab is "other" */

    /* actions with the menu open */
    ActionContext mcx = Ctx();
    mcx.inGameplay = false;
    mcx.menuOpen = true;
    mcx.flag4fe = Tri::True;   /* the menu sets it; hold through the handler does not need it clear */
    ItemFields m = Mat("Item_Fruit_A", 2);
    ActorFacts fruit = Facts("None", "EatFood");
    mcx.menuPage = 4;
    CHECK(ActionsFor(m, fruit, mcx, 0) == (kActEat | kActHold));
    mcx.menuPage = 3;
    CHECK(ActionsFor(m, fruit, mcx, 0) == kActEat);
    ItemFields ar; ar.tab = 2; CopyStr(ar.name, sizeof ar.name, "NormalArrow"); ar.hasStock = true; ar.stock = 5;
    CHECK(ActionsFor(ar, Facts("None"), mcx, 0) == 0);
    mcx.menuPage = 1;
    CHECK(ActionsFor(ar, Facts("None"), mcx, 0) == kActEquip);
    ActionContext closed = mcx;
    closed.menuOpen = false;
    CHECK(ActionsFor(m, fruit, closed, 0) == 0);
}

/* Add to the carry Link already holds */
static void TestHoldAdd() {
    const uint32_t S1 = 0x1234, S2 = 0x9999;
    const uint64_t SL = 0x7100aa0000ull;
    /* classification: lift 2/3 and the box serial and slot match and the lists say held */
    CHECK(ClassifyCarry(0, S1, SL, S1, SL, 1, 2) == CarryClass::NotLifting);
    CHECK(ClassifyCarry(1, S1, SL, S1, SL, 1, 2) == CarryClass::NotLifting);
    CHECK(ClassifyCarry(2, S1, SL, S1, SL, 1, 1) == CarryClass::Held);
    CHECK(ClassifyCarry(3, S1, SL, S1, SL, 1, 5) == CarryClass::Held);
    CHECK(ClassifyCarry(3, S2, SL, S1, SL, 1, 0) == CarryClass::Other);          /* a rock: another serial */
    CHECK(ClassifyCarry(3, S1, SL + 8, S1, SL, 1, 2) == CarryClass::Other);      /* same serial, another slot */
    CHECK(ClassifyCarry(3, kNoSerial, 0, kNoSerial, 0, 1, 2) == CarryClass::Other);   /* no box entry: never equal by accident */
    CHECK(ClassifyCarry(3, S1, SL, S1, SL, 0, 2) == CarryClass::Ending);         /* the box, mode already 0 */
    CHECK(ClassifyCarry(3, S1, SL, S1, SL, 1, 0) == CarryClass::Ending);         /* the box, no units left */
    /* gate and refusal table */
    CHECK(AddGate(CarryClass::Held, 3, Tri::False).go && AddGate(CarryClass::Held, 3, Tri::Unknown).go);
    CHECK(!AddGate(CarryClass::Held, 0, Tri::False).go && StrEq(AddGate(CarryClass::Held, 0, Tri::False).reason, "hands_full"));
    CHECK_STR(AddGate(CarryClass::Held, 0, Tri::False).message, "You can't hold any more.");
    CHECK_STR(AddGate(CarryClass::Held, 0, Tri::True).message, "You can't hold any more.");   /* the table lists room first */
    CHECK_STR(AddGate(CarryClass::Held, 2, Tri::True).message, "Stand up first.");
    CHECK_STR(AddGate(CarryClass::Other, 3, Tri::False).message, "Link is holding something else.");
    CHECK(StrEq(AddGate(CarryClass::Other, 3, Tri::False).reason, "unknown"));
    CHECK_STR(AddGate(CarryClass::Ending, 3, Tri::False).message, "Link cannot hold items right now.");
    /* clip: room and free units */
    CHECK(AddUnits(3, 5, 10) == 3 && AddUnits(5, 2, 10) == 2 && AddUnits(5, 5, 1) == 1 && AddUnits(3, 0, 10) == 0 && AddUnits(3, -1, 10) == 0 && AddUnits(3, 5, 0) == 0);
    /* an add that put in nothing */
    CHECK(StrEq(AddNoneAdded(1, CarryClass::Held).reason, "hands_full"));
    CHECK_STR(AddNoneAdded(0, CarryClass::Other).message, "Link is holding something else.");
    CHECK_STR(AddNoneAdded(0, CarryClass::NotLifting).message, "Link put the items away.");
    CHECK_STR(AddNoneAdded(0, CarryClass::Ending).message, "Link cannot hold items right now.");
    /* H2: the first call checks, a failed check ends with nothing added, no CarryAdd */
    H2Plan pl = H2Decide(kMbPosted, 0, 0, 3, -1, 1, -1, 0);
    CHECK(pl.act == H2Act::Check && pl.next == kMbRunning);
    pl = H2Decide(kMbRunning, 0, 0, 3, -1, 1, 0, 0);
    CHECK(pl.act == H2Act::None && pl.next == kMbDone);
    pl = H2Decide(kMbRunning, 0, 0, 3, -1, 1, 1, 0);
    CHECK(pl.act == H2Act::Add && pl.next == kMbRunning);
    CHECK(H2Decide(kMbPosted, 2, 0, 3, -1, 1, -1, 0).act == H2Act::None);           /* phase 2: nothing, also no check */
    CHECK(H2Decide(kMbRunning, 4, 1, 3, 1, 1, 1, 0).act == H2Act::None);
    CHECK(H2Decide(kMbRunning, 0, 3, 3, 1, 1, 1, 0).act == H2Act::Push);
    CHECK(H2Decide(kMbPosted, 0, 0, 3, -1).act == H2Act::Add);                      /* kind 0 ignores held */
    /* undo: one Pouch_CarryRemoveIndex per added unit, one per call, never Cancel, then done */
    CHECK(H2Decide(kMbCancelPosted, 0, 3, 3, 1, 1, 1, 0).act == H2Act::Undo && H2Decide(kMbCancelPosted, 0, 3, 3, 1, 1, 1, 0).next == kMbCancelPosted);
    CHECK(H2Decide(kMbCancelPosted, 0, 3, 3, 1, 1, 1, 2).act == H2Act::Undo && H2Decide(kMbCancelPosted, 0, 3, 3, 1, 1, 1, 2).next == kMbCancelDone);
    CHECK(H2Decide(kMbCancelPosted, 0, 3, 3, 1, 1, 1, 3).act == H2Act::None && H2Decide(kMbCancelPosted, 0, 3, 3, 1, 1, 1, 3).next == kMbCancelDone);
    CHECK(H2Decide(kMbCancelPosted, 0, 0, 3, -1, 1, 1, 0).act == H2Act::None);      /* nothing added: nothing to undo */
    CHECK(H2Decide(kMbCancelPosted, 4, 3, 3, 1, 1, 1, 0).act == H2Act::None);       /* phase != 0 */
    CHECK(H2Decide(kMbCancelPosted, 0, 3, 3, 1).act == H2Act::Cancel);              /* the first hold keeps Pouch_CancelCarry */
    /* H1 judgement */
    const CarryClass H = CarryClass::Held;
    CHECK(AddJobStep(kMbPosted, 29, 0, false, 0, -1, H, false) == AddJob::Wait);
    CHECK(AddJobStep(kMbPosted, 30, 0, false, 0, -1, H, false) == AddJob::NoH2);
    CHECK(AddJobStep(kMbPosted, 30, 0, true, 0, -1, H, false) == AddJob::Wait);
    CHECK(AddJobStep(kMbRunning, 299, 0, true, 1, -1, H, false) == AddJob::Wait);
    CHECK(AddJobStep(kMbRunning, 300, 0, true, 1, -1, H, false) == AddJob::UndoStuck);
    CHECK(AddJobStep(kMbDone, 5, 0, true, 2, 1, H, true) == AddJob::Success);
    CHECK(AddJobStep(kMbDone, 5, 0, true, 0, -1, H, false) == AddJob::NoneAdded);
    CHECK(AddJobStep(kMbDone, 5, 0, true, 2, 0, H, true) == AddJob::UndoNoPush);
    CHECK(AddJobStep(kMbDone, 5, 0, true, 2, 1, H, false) == AddJob::Wait);         /* the count may lag a few frames */
    CHECK(AddJobStep(kMbDone, 29, 29, true, 2, 1, H, false) == AddJob::Wait);
    CHECK(AddJobStep(kMbDone, 40, 30, true, 2, 1, H, false) == AddJob::UndoNoCount);
    CHECK(AddJobStep(kMbDone, 40, 30, true, 2, 1, H, true) == AddJob::Success);     /* a late rise still wins */
    CHECK(AddJobStep(kMbDone, 5, 1, true, 2, 1, CarryClass::NotLifting, false) == AddJob::Ended);   /* put away: no undo */
    CHECK(AddJobStep(kMbDone, 5, 1, true, 2, 0, CarryClass::Other, true) == AddJob::Ended);
    CHECK(AddJobStep(kMbDone, 5, 1, true, 2, 1, CarryClass::Ending, true) == AddJob::Ended);
    CHECK(AddJobStep(kMbCancelPosted, 400, 0, true, 2, 0, H, false) == AddJob::Wait);
    CHECK(AddJobStep(kMbCancelDone, 400, 0, true, 2, 0, H, false) == AddJob::Finish);
    /* the two sides together: 2 of 3 units go in (the third CarryAdd is refused), the push fails, the undo removes exactly 2 */
    {
        uint32_t st = kMbPosted;
        int added = 0, last = -1, held = -1, undone = 0, check = 0, adds = 0, removes = 0, cancels = 0;
        int pushOk = -1;
        bool posted = false;
        for (int call = 0; call < 40 && st != kMbCancelDone; call++) {
            const H2Plan p = H2Decide(st, 0, added, 3, last, 1, held, undone);
            if (p.act == H2Act::Check) { check++; held = 1; }
            if (p.act == H2Act::Add) { adds++; if (added < 2) { added++; last = 1; } else last = 0; }
            if (p.act == H2Act::Push) pushOk = 0;
            if (p.act == H2Act::Undo) { removes++; undone++; }
            if (p.act == H2Act::Cancel) cancels++;
            st = p.next;
            if (st == kMbDone && !posted) {
                const AddJob j = AddJobStep(st, 10, 1, true, added, pushOk, H, false);
                CHECK(j == AddJob::UndoNoPush);
                st = kMbCancelPosted;
                posted = true;
            }
        }
        CHECK(check == 1 && adds == 3 && added == 2 && removes == 2 && undone == 2 && cancels == 0 && st == kMbCancelDone && posted);
        CHECK(AddJobStep(st, 20, 3, true, added, pushOk, H, false) == AddJob::Finish);
    }
    /* a clean add of 2 units: check, add, add, push, done; the mode is not touched (the push alone) */
    {
        uint32_t st = kMbPosted;
        int added = 0, last = -1, held = -1, calls = 0, pushes = 0, checks = 0;
        for (int call = 0; call < 20 && st != kMbDone; call++) {
            const H2Plan p = H2Decide(st, 0, added, 2, last, 1, held, 0);
            if (p.act == H2Act::Check) { checks++; held = 1; }
            if (p.act == H2Act::Add) { added++; last = 1; }
            if (p.act == H2Act::Push) pushes++;
            calls += p.act != H2Act::None;
            st = p.next;
        }
        CHECK(st == kMbDone && added == 2 && pushes == 1 && checks == 1 && calls == 4);
    }
}

static void TestHoldStart() {
    bool ok = false;
    CHECK(PlayerVerb(0x28, false, 0, &ok) == 0x28 && ok);
    CHECK(PlayerVerb(0x11c, true, 0xc, &ok) == 0xc && ok);
    PlayerVerb(0x11c, false, 0, &ok);
    CHECK(!ok);
    CHECK(IsCrouching(true, 0x28, false, 0) == Tri::False);
    CHECK(IsCrouching(true, 0xc, true, 0) == Tri::True);
    CHECK(IsCrouching(true, 0x3f, true, 0) == Tri::True);
    CHECK(IsCrouching(true, 0x3f, true, 0x10) == Tri::False);
    CHECK(IsCrouching(true, 0xc, false, 0) == Tri::Unknown);
    CHECK(IsCrouching(false, 0x28, true, 0) == Tri::Unknown);
    CHECK(HoldGateRefusal(Tri::False, Tri::False, Tri::False, Tri::False) == nullptr);
    CHECK_STR(HoldGateRefusal(Tri::False, Tri::True, Tri::False, Tri::False), "Stand up first.");
    CHECK_STR(HoldGateRefusal(Tri::True, Tri::False, Tri::False, Tri::False), "Link cannot hold items right now.");
    CHECK_STR(HoldGateRefusal(Tri::False, Tri::False, Tri::True, Tri::False), kMsgCannotHold);
    CHECK_STR(HoldGateRefusal(Tri::False, Tri::False, Tri::False, Tri::True), kMsgCannotHold);
    CHECK_STR(HoldGateRefusal(Tri::Unknown, Tri::False, Tri::False, Tri::False), kMsgCannotHold);
    CHECK(LifterLifting(2) && LifterLifting(3) && !LifterLifting(0) && !LifterLifting(1));
    /* carry box H2: one call = at most one game call, none while an actor phase runs */
    CHECK(H2Decide(kMbIdle, 0, 0, 3, -1).act == H2Act::None);
    CHECK(H2Decide(kMbPosted, 2, 0, 3, -1).act == H2Act::None && H2Decide(kMbPosted, 2, 0, 3, -1).next == kMbPosted);
    CHECK(H2Decide(kMbRunning, 4, 1, 3, 1).act == H2Act::None);
    CHECK(H2Decide(kMbCancelPosted, 4, 0, 0, -1).act == H2Act::None && H2Decide(kMbCancelPosted, 4, 0, 0, -1).next == kMbCancelPosted);
    CHECK(H2Decide(kMbPosted, 0, 0, 3, -1).act == H2Act::Add && H2Decide(kMbPosted, 0, 0, 3, -1).next == kMbRunning);
    CHECK(H2Decide(kMbRunning, 0, 2, 3, 1).act == H2Act::Add && H2Decide(kMbRunning, 0, 2, 3, 1).next == kMbRunning);
    CHECK(H2Decide(kMbRunning, 0, 3, 3, 1).act == H2Act::Push && H2Decide(kMbRunning, 0, 3, 3, 1).next == kMbDone);   /* the push is its own call */
    CHECK(H2Decide(kMbRunning, 0, 2, 3, 0).act == H2Act::Push);       /* stop at the first refusal; the units that went in are pushed */
    CHECK(H2Decide(kMbPosted, 0, 0, 3, 0).act == H2Act::None && H2Decide(kMbPosted, 0, 0, 3, 0).next == kMbDone);   /* nothing added: no push */
    CHECK(H2Decide(kMbRunning, 0, 0, 0, -1).next == kMbDone);
    CHECK(H2Decide(kMbDone, 0, 3, 3, 1).act == H2Act::None && H2Decide(kMbDone, 0, 3, 3, 1).next == kMbDone);
    CHECK(H2Decide(kMbCancelPosted, 0, 3, 3, 1).act == H2Act::Cancel && H2Decide(kMbCancelPosted, 0, 3, 3, 1).next == kMbCancelDone);
    CHECK(H2Decide(kMbCancelDone, 0, 0, 0, -1).act == H2Act::None);
    /* carry box H1: the job watch */
    CHECK(HoldJobStep(kMbPosted, 29, 0, false, 0, -1, false) == HoldJob::Wait);
    CHECK(HoldJobStep(kMbPosted, 30, 0, false, 0, -1, false) == HoldJob::NoH2);      /* H2 did not run for 30 frames */
    CHECK(HoldJobStep(kMbPosted, 30, 0, true, 0, -1, false) == HoldJob::Wait);
    CHECK(HoldJobStep(kMbRunning, 299, 0, true, 1, -1, false) == HoldJob::Wait);
    CHECK(HoldJobStep(kMbRunning, 300, 0, true, 1, -1, false) == HoldJob::CancelStuck);
    CHECK(HoldJobStep(kMbDone, 40, 0, true, 3, 1, false) == HoldJob::Wait);
    CHECK(HoldJobStep(kMbDone, 40, 5, true, 3, 1, true) == HoldJob::Lifted);
    CHECK(HoldJobStep(kMbDone, 140, 90, true, 3, 1, true) == HoldJob::Lifted);        /* a lift wins over the timeout */
    CHECK(HoldJobStep(kMbDone, 140, 89, true, 3, 1, false) == HoldJob::Wait);
    CHECK(HoldJobStep(kMbDone, 140, 90, true, 3, 1, false) == HoldJob::CancelNoLift);
    CHECK(HoldJobStep(kMbDone, 40, 1, true, 0, -1, false) == HoldJob::CancelNoAdd);
    CHECK(HoldJobStep(kMbDone, 40, 1, true, 2, 0, false) == HoldJob::CancelNoPush);
    CHECK(HoldJobStep(kMbDone, 40, 1, true, 2, -1, false) == HoldJob::CancelNoPush);
    CHECK(HoldJobStep(kMbCancelPosted, 400, 0, true, 2, 0, false) == HoldJob::Wait);
    CHECK(HoldJobStep(kMbCancelDone, 400, 0, true, 2, 0, false) == HoldJob::Finish);
    CHECK(HoldJobStep(kMbIdle, 5, 0, false, 0, -1, false) == HoldJob::Wait);
    /* the two sides together: 3 units, H2 runs on every 2nd H1 frame (phase 0), the first CarryAdd after the post, lift 12 frames after Done */
    {
        uint32_t st = kMbPosted, ph = 0;
        int added = 0, last = -1, pushOk = -1, doneAt = -1, calls = 0, caddCalls = 0, pushCalls = 0;
        bool lifted = false;
        for (int f = 1; f < 200 && !lifted; f++) {
            if (f % 2 == 0) {
                const H2Plan pl = H2Decide(st, (uint8_t)ph, added, 3, last);
                if (pl.act == H2Act::Add) { caddCalls++; last = 1; added++; }
                if (pl.act == H2Act::Push) { pushCalls++; pushOk = 1; }
                calls += pl.act != H2Act::None;
                st = pl.next;
                if (st == kMbDone && doneAt < 0) doneAt = f;
            }
            const bool lift = doneAt >= 0 && f >= doneAt + 12;
            if (HoldJobStep(st, f, doneAt < 0 ? 0 : f - doneAt, f >= 2, added, pushOk, lift) == HoldJob::Lifted) lifted = true;
        }
        CHECK(lifted && added == 3 && caddCalls == 3 && pushCalls == 1 && calls == 4 && st == kMbDone);
    }
    /* the phase is nonzero for the first 3 H2 calls, then 0: nothing runs until it is 0 (H2 skips) */
    {
        uint32_t st = kMbPosted;
        int added = 0, last = -1, ran = 0;
        for (int call = 0; call < 12; call++) {
            const uint8_t ph = call < 3 ? (call % 2 ? 4 : 2) : 0;
            const H2Plan pl = H2Decide(st, ph, added, 1, last);
            if (pl.act == H2Act::Add) { added++; last = 1; }
            if (call < 3) CHECK(pl.act == H2Act::None);
            ran += pl.act != H2Act::None;
            st = pl.next;
        }
        CHECK(added == 1 && ran == 2 && st == kMbDone);
    }
    /* the failure path: H2 adds nothing (CarryAdd 0), H1 posts the cancel, H2 runs it once */
    {
        uint32_t st = kMbPosted;
        H2Plan pl = H2Decide(st, 0, 0, 2, -1);
        CHECK(pl.act == H2Act::Add);
        st = pl.next;
        pl = H2Decide(st, 0, 0, 2, 0);   /* CarryAdd refused */
        CHECK(pl.act == H2Act::None && pl.next == kMbDone);
        st = pl.next;
        CHECK(HoldJobStep(st, 10, 1, true, 0, -1, false) == HoldJob::CancelNoAdd);
        st = kMbCancelPosted;
        pl = H2Decide(st, 0, 0, 2, 0);
        CHECK(pl.act == H2Act::Cancel && pl.next == kMbCancelDone);
        CHECK(H2Decide(pl.next, 0, 0, 2, 0).act == H2Act::None);   /* only once */
        CHECK(HoldJobStep(pl.next, 12, 3, true, 0, -1, false) == HoldJob::Finish);
    }
    TestHoldAdd();
}

static void TestFood() {
    ItemFields d; d.tab = 6; CopyStr(d.name, sizeof d.name, "Item_Cook_A_01");
    d.hasRecover = true; d.recover = 0; d.hasEffectType = true; d.effectType = Murmur3Str("AttackUp");
    CHECK(IsBuffOnlyDish(d, 14) && !IsBuffOnlyDish(d, 36) && IsBuffOnlyDish(d, 43) && !IsBuffOnlyDish(d, 35));
    CHECK(IsBuffOnlyDish(d, -1));
    d.effectType = Murmur3Str("LifeMaxUp");
    CHECK(!IsBuffOnlyDish(d, -1));
    d.effectType = Murmur3Str("ExStaminaMaxUp");
    CHECK(!IsBuffOnlyDish(d, -1));
    d.effectType = Murmur3Str("AttackUp");
    d.recover = 4;
    CHECK(!IsBuffOnlyDish(d, 14));   /* hearts rise: the normal check */
    d.recover = 0; d.effectType = hash::None;
    CHECK(!IsBuffOnlyDish(d, -1));
    d.effectType = Murmur3Str("AttackUp"); d.tab = 5;
    CHECK(!IsBuffOnlyDish(d, 14));
}

static void TestMapParity() {
    char out[64];
    CHECK(StemFromPath("Work/Banc/Scene/SmallDungeon/Dungeon083.bcett.json", out, sizeof out));
    CHECK_STR(out, "Dungeon083");
    CHECK(StemFromPath("a\\b\\Dungeon001.x", out, sizeof out));
    CHECK_STR(out, "Dungeon001");
    CHECK(!StemFromPath("dir/", out, sizeof out));
    CHECK(!StemFromPath(nullptr, out, sizeof out));
    /* names behind the 16.x hashes (the hash is the fact; these confirm the module's own copy) */
    CHECK(Murmur3Str("ChallengeIcon") == kChallengeIcon);
    CHECK(Murmur3Str("MapData.IsMiniMapEnable") == kIsMiniMapEnable && Murmur3Str("IsDisplay") == kIsDisplay);
    CHECK(Murmur3Str("Step_SageOfFire") == 0xeea87aecu && Murmur3Str("Step_SageOfSoul") == 0x2b47272eu);   /* the two names that were measured */
    CHECK(Murmur3Str("IsGetCaveMasterMedal") == kIsGetCaveMasterMedal);
    CHECK(Murmur3Str("Complete") == kStepComplete);
    CHECK(Murmur3Str("LargeDungeonWind") == 0x011af2fdu && Murmur3Str("LargeDungeonHyruleCastle") == 0xd98391f0u);
    CHECK(Murmur3Str("Step_SageOfWind") == 0x683b1363u && Murmur3Str("Step_SageOfZora") == 0x16c8291du && Murmur3Str("Step_SageOfGerudo") == 0xc2bf4337u);
    CHECK(Murmur3Str("Cave_Akkala_0000") == 0x20c2e910u && Murmur3Str("Well_0001") == 0xbaee52d9u);
    /* temples */
    CHECK(TempleIndex("LargeDungeonFire") == 1 && TempleIndex("LargeDungeonHyruleCastle") == 5 && TempleIndex("Dungeon001") == -1);
    for (int i = 0; i < kTempleCount; i++) {
        CHECK(Murmur3Str(kTemples[i].id) != 0);
        char sp[72];
        CHECK(StartPosName(kPlaceLargeDungeon, kTemples[i].id, sp, sizeof sp));
    }
    CHECK_STR(TempleState(0, true, Murmur3Str("NotReady")), "locked");
    CHECK_STR(TempleState(0, true, Murmur3Str("GoToHebra")), "quest");
    CHECK_STR(TempleState(0, true, Murmur3Str("BossBattle")), "active");
    CHECK_STR(TempleState(0, true, kStepComplete), "complete");
    CHECK_STR(TempleState(3, true, Murmur3Str("DungeonBossDead")), "active");
    CHECK_STR(TempleState(3, true, Murmur3Str("BossBattle")), "quest");    /* a Wind step name is not a Lightning one */
    CHECK_STR(TempleState(4, true, Murmur3Str("Dungeon_Entrance")), "active");
    CHECK(TempleState(0, false, 0) == nullptr && TempleState(5, true, kStepComplete) == nullptr);
    /* pins and stamps from the app */
    CHECK(PinColourFromIcon("red") == 0 && PinColourFromIcon("lightblue") == 5 && PinColourFromIcon("pin") == -1 && PinColourFromIcon("stamp_star") == -2);
    CHECK(PinColourFromIcon(nullptr) == -2);
    for (int c = 0; c < 6; c++) CHECK(PinColourIndex(PinColourHash(c)) == c);
    CHECK(PinColourHash(0) == hash::PinRed && PinColourHash(2) == hash::PinYellow && PinColourHash(3) == hash::PinGreen && PinColourHash(6) == 0);
    CHECK(PinColourIndex(hash::Invalid) == -1);
    CHECK(StampTypeFromIcon("stamp_sword") == hash::StampSword && StampTypeFromIcon("stamp_treasurebox") == hash::StampTreasureBox);
    CHECK(StampTypeFromIcon("stamp_9") == 0 && StampTypeFromIcon("red") == 0 && StampTypeFromIcon(nullptr) == 0);
    CHECK(LayerFromName("sky") == Layer::Sky && LayerFromName("depths") == Layer::Depths && LayerFromName("x") == Layer::Unknown);
    CHECK(StampLayerHash(Layer::Surface) == hash::LayerGround && StampLayerHash(Layer::Depths) == hash::LayerUnderground && StampLayerHash(Layer::Unknown) == 0);
    CHECK(PinDefaultY(Layer::Surface) == 0.0f && PinDefaultY(Layer::Depths) == -800.0f && PinDefaultY(Layer::Sky) == 2500.0f);
    CHECK(LayerGameId(Layer::Depths) == 2 && LayerGameId(Layer::Sky) == 0 && LayerGameId(Layer::Unknown) == 0xffffffffu);
    CHECK(InMapBounds(0, 0) && !InMapBounds(6000, 0) && !InMapBounds(0, -5000));
    MarkerId("death", -1, out, sizeof out);
    CHECK_STR(out, "death");
    MarkerId("challenge", 2, out, sizeof out);
    CHECK_STR(out, "challenge:2");

    /* JSON: temple point, cave point, fixed marker, interior player */
    char buf[1024];
    JsonWriter w(buf, sizeof buf);
    w.BeginObject();
    w.Key("p");
    w.BeginArray();
    PointOut t;
    CopyStr(t.id, sizeof t.id, "LargeDungeonWind");
    t.type = "temple"; t.unlocked = Tri::True; t.discovered = Tri::True; t.cleared = Tri::False; t.travel = true; t.state = "active"; t.map = Tri::True;
    WritePoint(w, t);
    PointOut cv;
    CopyStr(cv.id, sizeof cv.id, "Cave_Akkala_0000");
    cv.discovered = Tri::True; cv.cleared = Tri::False; cv.omitTravel = true;
    WritePoint(w, cv);
    PinOut d;
    CopyStr(d.id, sizeof d.id, "death");
    d.icon = "death"; d.hasKind = false; d.x = 10; d.y = 20; d.z = 30; d.layer = "surface"; d.fixed = true;
    WritePin(w, d);
    w.EndArray();
    PlayerOut pl;
    pl.valid = true; pl.x = 1; pl.y = 2; pl.z = 3; pl.facing = 90; pl.layer = "sky"; pl.interior = true;
    CopyStr(pl.place, sizeof pl.place, "Dungeon083");
    WritePlayer(w, pl);
    w.EndObject();
    const std::string js(w.Data(), w.Size());
    CHECK(ValidJson(js));
    CHECK(js.find("{\"id\":\"LargeDungeonWind\",\"type\":\"temple\",\"unlocked\":true,\"discovered\":true,\"travel\":true,\"cleared\":false,\"state\":\"active\",\"map\":true}") != std::string::npos);
    CHECK(js.find("{\"id\":\"Cave_Akkala_0000\",\"discovered\":true,\"cleared\":false}") != std::string::npos);
    CHECK(js.find("{\"id\":\"death\",\"icon\":\"death\",\"x\":10.0,\"y\":20.0,\"z\":30.0,\"layer\":\"surface\",\"fixed\":true}") != std::string::npos);
    CHECK(js.find("\"layer\":\"sky\",\"interior\":true,\"place\":\"Dungeon083\"}") != std::string::npos);
}

static void TestCommandArgs() {
    Command c;
    const char* j = R"({"type":"command","id":"a","basedOn":3,"action":"pin_place","args":{"x":-120.5,"z":3e2,"icon":"stamp_star","layer":"depths"}})";
    CHECK(ParseCommand(j, std::strlen(j), &c));
    CHECK(c.hasX && c.hasZ && c.x == -120.5 && c.z == 300.0);
    CHECK(c.hasIcon && StrEq(c.icon, "stamp_star") && c.hasLayer && StrEq(c.layer, "depths") && !c.confirmed);
    j = R"({"type":"command","id":"b","basedOn":3,"action":"eat","args":{"item":"k","confirmed":true}})";
    CHECK(ParseCommand(j, std::strlen(j), &c) && c.confirmed && c.hasItem);
    j = R"({"type":"command","id":"b","basedOn":3,"action":"eat","args":{"item":"k","confirmed":false}})";
    CHECK(ParseCommand(j, std::strlen(j), &c) && !c.confirmed);
    j = R"({"type":"command","id":"b","basedOn":3,"action":"eat","args":{"item":"k","confirmed":"yes"}})";
    CHECK(ParseCommand(j, std::strlen(j), &c) && !c.confirmed);
    j = R"({"type":"command","id":"c","basedOn":3,"action":"pin_remove","args":{"pin":"pin:6e1a9181:300:2300"}})";
    CHECK(ParseCommand(j, std::strlen(j), &c) && c.hasPin && StrEq(c.pin, "pin:6e1a9181:300:2300"));
    j = R"({"type":"command","id":"d","basedOn":3,"action":"pin_place","args":{"x":"1","z":null,"icon":3}})";
    CHECK(ParseCommand(j, std::strlen(j), &c) && !c.hasX && !c.hasZ && !c.hasIcon);
    j = R"({"type":"command","args":{"x":1.}})";
    CHECK(!ParseCommand(j, std::strlen(j), &c));
}

int main() {
    TestMurmur3();
    TestLayerAndFacing();
    TestStatusMath();
    TestItemKeys();
    TestEffects();
    TestHeld();
    TestActions();
    TestRefusals();
    TestGates();
    TestTravel();
    TestPlaces();
    TestPointStates();
    TestStampsAndBuds();
    TestBuildCheck();
    TestJson();
    TestCommands();
    TestTrackers();
    TestRates();
    TestLoadTracker();
    TestUtil();
    TestPopup();
    TestMenu();
    TestHoldStart();
    TestFood();
    TestMapParity();
    TestCommandArgs();
    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
