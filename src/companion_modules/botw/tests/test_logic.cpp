// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Host tests for the pure logic of the BotW 1.9.0 companion module (any host with clang). */
#include "../logic.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <initializer_list>

using namespace botwcmp;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                                  \
    do {                                                                             \
        if (cond) g_pass++;                                                          \
        else { g_fail++; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)
#define CHECK_STR(a, b)                                                                              \
    do {                                                                                             \
        const char* _a = (a); const char* _b = (b);                                                  \
        if (_a && _b && std::strcmp(_a, _b) == 0) g_pass++;                                          \
        else { g_fail++; std::printf("FAIL %s:%d  got [%s] want [%s]\n", __FILE__, __LINE__, _a ? _a : "(null)", _b ? _b : "(null)"); } \
    } while (0)

static ItemFields Item(int type, const char* name, int value = 1, bool eq = false) {
    ItemFields f{};
    f.type = type;
    f.value = value;
    f.equipped = eq;
    std::snprintf(f.name, sizeof f.name, "%s", name);
    return f;
}
static ItemTags Tags(bool canUse, bool eat) {
    ItemTags t;
    t.canUse = canUse ? Tri::True : Tri::False;
    t.eatItem = eat ? Tri::True : Tri::False;
    t.important = t.heroSoul = t.warpIcon = t.drinkItem = t.noHold = Tri::False;
    return t;
}
static PlayerGates FreeGates() {
    PlayerGates g;
    g.none = false;
    g.wlock = g.busyDrop = g.busyHold = g.ms = g.s11 = g.holdx = Tri::False;
    g.heldUsed = 0;
    g.changeEquipProhibition = g.trashProhibition = g.carryProhibition = g.eatProhibition = g.useProhibition = Tri::False;
    return g;
}

static void TestJson() {
    char buf[512];
    JsonWriter w(buf, sizeof buf);
    w.BeginObject();
    w.KInt("v", 1);
    w.KStr("s", "a\"b\\c\n\x01");
    w.Key("arr");
    w.BeginArray();
    w.Int(-6000); w.Int(0); w.UInt(42); w.Bool(true); w.Null();
    w.BeginObject(); w.EndObject();
    w.BeginArray(); w.EndArray();
    w.EndArray();
    w.KFloat("x", -1033.46f, 1);
    w.KFloat("y", 0.04f, 1);
    w.KFloat("z", -0.04f, 1);
    w.KFloat("st", 1.6f, 3);
    w.KFloat("nan", NAN, 1);
    w.Key("fx"); w.Fixed(-5, 2);
    w.Key("o");
    w.BeginObject(); w.KBool("t", false); w.KInt("n", -7); w.EndObject();
    w.EndObject();
    CHECK(w.Ok());
    CHECK_STR(w.Data(),
              "{\"v\":1,\"s\":\"a\\\"b\\\\c\\n\\u0001\",\"arr\":[-6000,0,42,true,null,{},[]],\"x\":-1033.5,\"y\":0.0,"
              "\"z\":0.0,\"st\":1.600,\"nan\":null,\"fx\":-0.05,\"o\":{\"t\":false,\"n\":-7}}");
    CHECK(w.Size() == std::strlen(w.Data()));

    /* "-0.0" never appears: -0.04 rounds to 0 */
    char small[16];
    JsonWriter o(small, sizeof small);
    o.BeginObject();
    o.KStr("key", "0123456789");
    o.EndObject();
    CHECK(o.Overflow());
    CHECK(!o.Ok());
    o.Reset();
    o.BeginObject();
    o.EndObject();
    CHECK(o.Ok());
    CHECK_STR(o.Data(), "{}");

    /* unbalanced is not Ok */
    JsonWriter u(buf, sizeof buf);
    u.BeginObject();
    CHECK(!u.Ok());
}

static void TestParse() {
    Command c;
    const char* j = R"({"v":1,"type":"command","id":"k1-7","basedOn":412,"action":"eat","args":{"item":"item:Item_Fruit_A|-|n:1","x":[1,{"y":null}]},"extra":{"a":[true,false]}})";
    CHECK(ParseCommand(j, std::strlen(j), &c));
    CHECK_STR(c.type, "command");
    CHECK(c.hasId && c.idIsString);
    CHECK_STR(c.id, "k1-7");
    CHECK(c.hasBasedOn && c.basedOn == 412);
    CHECK(c.hasAction);
    CHECK_STR(c.action, "eat");
    CHECK(c.hasItem);
    CHECK_STR(c.item, "item:Item_Fruit_A|-|n:1");
    CHECK(!c.hasPoint && !c.hasCount);

    j = R"( { "type" : "command", "id":"a\"b\u00e9\ud83d\ude00", "basedOn": 3, "action":"hold", "args": {"item":"k","count":3} } )";
    CHECK(ParseCommand(j, std::strlen(j), &c));
    CHECK_STR(c.id, "a\"b\xc3\xa9\xf0\x9f\x98\x80");
    CHECK(c.hasCount && c.countValid && c.count == 3);

    j = R"({"type":"command","id":"x","action":"hold","args":{"count":2.5}})";
    CHECK(ParseCommand(j, std::strlen(j), &c));
    CHECK(c.hasCount && !c.countValid);
    CHECK(!c.hasBasedOn);

    j = R"({"type":"command","id":"x","action":"travel","basedOn":1.5,"args":{"point":"Dungeon118"}})";
    CHECK(ParseCommand(j, std::strlen(j), &c));
    CHECK(!c.hasBasedOn);
    CHECK(c.hasPoint);
    CHECK_STR(c.point, "Dungeon118");

    j = R"({"v":1,"type":"hello","client":"jinx-companion","schemas":["botw/1"]})";
    CHECK(ParseCommand(j, std::strlen(j), &c));
    CHECK_STR(c.type, "hello");

    /* too long for the field: absent, not truncated */
    char longj[400];
    std::snprintf(longj, sizeof longj, R"({"type":"command","id":"x","action":"%0200d"})", 0);
    CHECK(ParseCommand(longj, std::strlen(longj), &c));
    CHECK(!c.hasAction);

    /* malformed */
    const char* bad[] = {
        "", "[]", "{", "{\"type\":}", "{\"type\":\"command\",}", "{\"type\":\"command\"} x", "{\"a\":tru}",
        "{\"a\":\"\\x\"}", "{\"a\":\"unterminated}", "{\"a\":01}", "{\"a\":-}", "{\"a\":\"\\ud800\"}", "{\"a\":[1,]}",
        "{\"a\":\"\x01\"}",
    };
    for (const char* b : bad) {
        const bool ok = ParseCommand(b, std::strlen(b), &c);
        if (ok) std::printf("  accepted malformed: %s\n", b);
        CHECK(!ok);
    }
    /* id given as a number: parsed, not a string, not echoed */
    j = R"({"type":"command","id":17,"action":"eat"})";
    CHECK(ParseCommand(j, std::strlen(j), &c));
    CHECK(!c.hasId && !c.idIsString);
    /* NUL escape in a string makes it absent */
    j = R"({"type":"command","id":"a\u0000b"})";
    CHECK(ParseCommand(j, std::strlen(j), &c));
    CHECK(!c.hasId);
    /* deep nesting is refused */
    char deep[200] = "{\"a\":";
    for (int i = 0; i < 40; i++) std::strcat(deep, "[");
    for (int i = 0; i < 40; i++) std::strcat(deep, "]");
    std::strcat(deep, "}");
    CHECK(!ParseCommand(deep, std::strlen(deep), &c));
}

static void TestKeys() {
    char k[176];
    ItemFields w = Item(0, "Weapon_Sword_001", 2350);
    w.f88 = 0x1a;
    w.f80 = 10;
    size_t n = ItemKeyPrefix(w, k, sizeof k);
    CHECK(n > 0);
    CHECK_STR(k, "item:Weapon_Sword_001|m:1a.10|d:23");
    CHECK(ItemKeyFinish(k, n, sizeof k, 1) > 0);
    CHECK_STR(k, "item:Weapon_Sword_001|m:1a.10|d:23|n:1");

    ItemFields f = Item(8, "Item_Cook_C_17", 1);
    f.f8c = 13.0f;
    f.f90 = 1.5f;
    f.f80 = 12;
    f.f84 = 150;
    f.f88 = 40;
    n = ItemKeyPrefix(f, k, sizeof k);
    CHECK_STR(k, "item:Item_Cook_C_17|f:13.150.12.150.40");
    f.f8c = -1.0f;
    ItemKeyPrefix(f, k, sizeof k);
    CHECK_STR(k, "item:Item_Cook_C_17|f:-1.150.12.150.40");

    ItemFields m = Item(7, "Item_Fruit_A", 12);
    n = ItemKeyPrefix(m, k, sizeof k);
    CHECK_STR(k, "item:Item_Fruit_A|-");
    CHECK(ItemCount(m) == 12);
    CHECK(ItemCount(w) == 1);
    CHECK(ItemCount(Item(2, "Arrow", 30)) == 30);
    CHECK(ItemCount(Item(4, "Armor_001_Head", 0)) == 1);

    /* ordinal / matching */
    const char* earlier[] = {"item:Weapon_Sword_001|m:0.0|d:23|n:1", "item:Weapon_Sword_001|m:0.0|d:2|n:1",
                             "item:Weapon_Sword_001|m:0.0|d:23|n:2", "item:Weapon_Sword_0010|m:0.0|d:23|n:1"};
    const char* p = "item:Weapon_Sword_001|m:0.0|d:23";
    CHECK(KeyOrdinal(earlier, 4, p, std::strlen(p)) == 3);
    const char* p2 = "item:Weapon_Sword_001|m:0.0|d:2";
    CHECK(KeyOrdinal(earlier, 4, p2, std::strlen(p2)) == 2);   /* "d:23" must not count as "d:2" */
    CHECK(!KeyHasPrefix("item:A|-", "item:A|-", 8));
    CHECK(KeyHasPrefix("item:A|-|n:4", "item:A|-", 8));

    /* overflow */
    char tiny[10];
    CHECK(ItemKeyPrefix(m, tiny, sizeof tiny) == 0);

    CHECK_STR(EffectKind(-1), "hearts");
    CHECK_STR(EffectKind(1), "unknown");   /* ids 1 and 3 do not exist */
    CHECK_STR(EffectKind(3), "unknown");
    CHECK_STR(EffectKind(16), "fire_resist");
    CHECK_STR(EffectKind(4), "heat_resist");
    CHECK_STR(EffectKind(5), "cold_resist");
    CHECK_STR(EffectKind(6), "shock_resist");
    CHECK_STR(CategoryFor(5), "armor");
    CHECK(CategoryFor(10) == nullptr);
    CHECK(CategoryIndex(9) == 7);
}

static void TestActions() {
    PlayerGates g = FreeGates();
    /* material: eat (CanUse+EatItem) and hold */
    ItemFields fruit = Item(7, "Item_Fruit_A", 3);
    CHECK(ActionsFor(fruit, Tags(true, true), g) == (kActEat | kActHold));
    /* material without CanUse: hold only */
    ItemFields ore = Item(7, "Ore_A", 2);
    CHECK(ActionsFor(ore, Tags(false, false), g) == kActHold);
    /* "Use" item (CanUse without EatItem): nothing in v1 */
    CHECK(ActionsFor(ore, Tags(true, false), g) == 0);
    /* elixir / drink (type 8, CookResult, DrinkItem, CanUse without EatItem): `eat` is offered, and only eat (never hold) */
    ItemFields elixir = Item(8, "Item_Cook_C_17", 2);
    ItemTags et = Tags(true, false);
    et.drinkItem = Tri::True;
    et.cookResult = Tri::True;
    CHECK(ActionsFor(elixir, et, g) == kActEat);
    CHECK(EatEnabledForItem(8, "Item_Cook_C_17", et));   /* kind Drink, switches on */
    CHECK(OfferedActionsFor(ActionsFor(elixir, et, g), EatEnabledForItem(8, "Item_Cook_C_17", et)) == kActEat);
    {   /* elixirs with a buff: the effect read decides the case, the kind is confirmed */
        CHECK(EatDecide(EatKind::Drink, 13) == EatDecision::Buff && EatDecide(EatKind::Drink, 16) == EatDecision::Buff);
        PlayerGates gp = g;
        gp.useProhibition = Tri::True;   /* a Use/Drink item follows UseProhibition */
        CHECK(ActionsFor(elixir, et, gp) == 0);
        gp = g;
        gp.eatProhibition = Tri::True;   /* EatProhibition does not apply to it */
        CHECK(ActionsFor(elixir, et, gp) == kActEat);
        gp = g;
        gp.heldUsed = 1;
        CHECK(ActionsFor(elixir, et, gp) == 0);
        ItemTags nd = Tags(true, false);   /* no DrinkItem tag: still a plain "Use" item */
        nd.drinkItem = Tri::False;
        CHECK(ActionsFor(elixir, nd, g) == 0);
    }
    /* the fairy (type 7, CanUse without EatItem): eat only */
    ItemFields fairy = Item(7, "Animal_Insect_F", 1);
    ItemTags fta = Tags(true, false);
    fta.fairy = Tri::True;
    CHECK(ActionsFor(fairy, fta, g) == kActEat);
    /* unknown tag test result: nothing */
    ItemTags unk = Tags(true, true);
    unk.canUse = Tri::Unknown;
    CHECK(ActionsFor(fruit, unk, g) == 0);
    /* holding something blocks eat */
    g.heldUsed = 1;
    CHECK(ActionsFor(fruit, Tags(true, true), g) == kActHold);
    g.heldUsed = 5;
    CHECK(ActionsFor(fruit, Tags(true, true), g) == 0);
    CHECK_STR(RefuseReasonForItem(kActHold, fruit, g), "hands_full");
    g.heldUsed = 0;
    /* prohibitions */
    g.eatProhibition = Tri::True;
    CHECK(ActionsFor(fruit, Tags(true, true), g) == kActHold);
    g.eatProhibition = Tri::Unknown;   /* flag not found: refuse */
    CHECK(ActionsFor(fruit, Tags(true, true), g) == kActHold);
    g = FreeGates();
    g.useProhibition = Tri::True;   /* EatItem uses EatProhibition: UseProhibition does not matter */
    CHECK(ActionsFor(fruit, Tags(true, true), g) == (kActEat | kActHold));
    g = FreeGates();
    g.carryProhibition = Tri::True;
    CHECK(ActionsFor(fruit, Tags(true, true), g) == kActEat);
    g = FreeGates();
    ItemTags t = Tags(true, true);
    t.drinkItem = Tri::True;   /* DrinkItem only changes the label */
    CHECK(ActionsFor(fruit, t, g) == (kActEat | kActHold));
    t = Tags(true, true);
    t.noHold = Tri::True;
    CHECK(ActionsFor(fruit, t, g) == kActEat);   /* tag 0x80e484a4 blocks Hold only */
    g.holdx = Tri::True;
    CHECK(ActionsFor(fruit, Tags(true, true), g) == kActEat);
    g = FreeGates();
    g.s11 = Tri::True;
    CHECK(ActionsFor(fruit, Tags(true, true), g) == kActEat);
    /* count 0 */
    g = FreeGates();
    ItemFields empty = Item(7, "Item_Fruit_A", 0);
    CHECK(ActionsFor(empty, Tags(true, true), g) == 0);

    /* weapon */
    ItemFields sw = Item(0, "Weapon_Sword_001", 2300);
    CHECK(ActionsFor(sw, Tags(false, false), g) == (kActEquip | kActDrop));
    sw.equipped = true;
    CHECK(ActionsFor(sw, Tags(false, false), g) == (kActUnequip | kActDrop));
    CHECK_STR(RefuseReasonForItem(kActEquip, sw, g), "already_equipped");
    sw.equipped = false;
    CHECK_STR(RefuseReasonForItem(kActUnequip, sw, g), "not_equipped");
    CHECK_STR(RefuseReasonForItem(kActEquip, sw, g), "cannot_equip");
    CHECK_STR(RefuseReasonForItem(kActEat, sw, g), "not_edible");
    CHECK_STR(RefuseReasonForItem(kActDrop, sw, g), "cannot_drop");
    g.wlock = Tri::True;
    CHECK(ActionsFor(sw, Tags(false, false), g) == 0);
    g = FreeGates();
    g.ms = Tri::True;
    CHECK(ActionsFor(sw, Tags(false, false), g) == kActDrop);
    ItemFields ms = Item(0, "Weapon_Sword_502", 4000);
    CHECK(ActionsFor(ms, Tags(false, false), g) == 0);
    g = FreeGates();
    ItemTags imp = Tags(false, false);
    imp.important = Tri::True;
    CHECK(ActionsFor(ms, imp, g) == kActEquip);
    g.busyDrop = Tri::True;
    CHECK(ActionsFor(sw, Tags(false, false), g) == kActEquip);
    g = FreeGates();
    g.changeEquipProhibition = Tri::True;
    CHECK(ActionsFor(sw, Tags(false, false), g) == kActDrop);
    g = FreeGates();
    g.trashProhibition = Tri::True;
    CHECK(ActionsFor(sw, Tags(false, false), g) == kActEquip);
    /* bow and shield like weapons; ms only blocks type 0 + 502 */
    g = FreeGates();
    g.ms = Tri::True;
    CHECK(ActionsFor(Item(1, "Weapon_Bow_001", 100), Tags(false, false), g) == (kActEquip | kActDrop));
    CHECK(ActionsFor(Item(3, "Weapon_Shield_001", 100), Tags(false, false), g) == (kActEquip | kActDrop));
    /* arrows: equip, never unequip/drop */
    g = FreeGates();
    CHECK(ActionsFor(Item(2, "NormalArrow", 20), Tags(false, false), g) == kActEquip);
    CHECK(ActionsFor(Item(2, "NormalArrow", 20, true), Tags(false, false), g) == 0);
    /* armor: wlock does not apply; no drop */
    g.wlock = Tri::True;
    CHECK(ActionsFor(Item(4, "Armor_001_Head"), Tags(false, false), g) == kActEquip);
    CHECK(ActionsFor(Item(5, "Armor_001_Upper", 1, true), Tags(false, false), g) == kActUnequip);
    /* HeroSoul / WarpIcon / key items: nothing */
    g = FreeGates();
    ItemTags hs = Tags(false, false);
    hs.heroSoul = Tri::True;
    CHECK(ActionsFor(sw, hs, g) == 0);
    hs = Tags(false, false);
    hs.warpIcon = Tri::Unknown;
    CHECK(ActionsFor(sw, hs, g) == 0);
    CHECK(ActionsFor(Item(9, "Obj_KeySmall", 1), Tags(true, true), g) == 0);
    /* no player */
    PlayerGates np;   /* defaults: none, busy, unknown */
    CHECK(ActionsFor(fruit, Tags(true, true), np) == 0);
    CHECK(ActionsFor(sw, Tags(false, false), np) == 0);

    char list[48];
    ActionList(kActEat | kActHold, list, sizeof list);
    CHECK_STR(list, "eat,hold");
    ActionList(0, list, sizeof list);
    CHECK_STR(list, "-");
    char buf[64];
    JsonWriter w(buf, sizeof buf);
    WriteActions(w, kActEquip | kActDrop);
    CHECK_STR(w.Data(), "[\"equip\",\"drop\"]");
    CHECK(ActionBit("unequip") == kActUnequip);
    CHECK(ActionBit("travel") == 0);
    CHECK(ActionBit("") == 0);
}

static void TestGameplay() {
    GameplayInputs in;
    in.playerInfo = in.playerActor = true;
    in.loading = false;
    in.evtMgr = true;
    in.eventRunning = false;
    in.eventLockBit = false;
    in.uiMgr = true;
    in.pauseMode = 0;
    in.subState = 0;
    in.menuGate = true;
    CHECK(GameplayBlocker(in) == nullptr);
    GameplayInputs a = in; a.menuGate = false;
    CHECK_STR(GameplayBlocker(a), "unknown");
    a = in; a.pauseMode = 1;
    CHECK_STR(GameplayBlocker(a), "in_menu");
    a = in; a.subState = 4;
    CHECK_STR(GameplayBlocker(a), "in_menu");
    a = in; a.eventLockBit = true; a.pauseMode = 2;
    CHECK_STR(GameplayBlocker(a), "in_cutscene");   /* first failing check decides */
    a = in; a.loading = true; a.eventRunning = true;
    CHECK_STR(GameplayBlocker(a), "loading");
    a = in; a.playerActor = false; a.loading = true;
    CHECK_STR(GameplayBlocker(a), "unknown");

    /* the gate call and the other game calls */
    CHECK(GateMayRun(in));
    CHECK(GameCallsAllowed(in));
    a = in; a.loading = true;
    CHECK(!GateMayRun(a) && !GameCallsAllowed(a));
    a = in; a.eventRunning = true;
    CHECK(!GateMayRun(a) && !GameCallsAllowed(a));      /* evt=1 during the warp event */
    a = in; a.eventLockBit = true;
    CHECK(!GateMayRun(a) && !GameCallsAllowed(a));
    a = in; a.pauseMode = 1; a.subState = 0;
    CHECK(!GateMayRun(a) && GameCallsAllowed(a));       /* an open menu is no load; the gate is not asked */
    a = in; a.playerActor = false;
    CHECK(!GateMayRun(a) && !GameCallsAllowed(a));
    a = in; a.evtMgr = false;
    CHECK(!GateMayRun(a) && !GameCallsAllowed(a));
}

static void Menu(MenuTracker& m, uint32_t mode, uint32_t sub) { m.Update(mode, sub); }

/* Logged menu timelines: open 0->3 for one frame then 3->0; close 0->5 then 5->0. */
static void TestMenuTracker() {
    MenuTracker m;
    CHECK(!m.InventoryOpen());
    Menu(m, 0, 0);
    CHECK(!m.InventoryOpen());
    Menu(m, 1, 3);                       /* mode 0->1 sub 0->3 */
    CHECK(m.InventoryOpen());
    Menu(m, 1, 0);                       /* mode 1->1 sub 3->0: still open */
    CHECK(m.InventoryOpen());
    for (int i = 0; i < 100; i++) Menu(m, 1, 0);
    CHECK(m.InventoryOpen());
    Menu(m, 1, 2);                       /* sub 2 is also open */
    CHECK(m.InventoryOpen());
    Menu(m, 1, 0);
    CHECK(m.InventoryOpen());
    Menu(m, 0, 5);                       /* mode 1->0 sub 0->5: closing */
    CHECK(!m.InventoryOpen());
    Menu(m, 0, 0);                       /* sub 5->0 */
    CHECK(!m.InventoryOpen());
    /* mode 1 with sub 0 without ever having seen the open: not accepted */
    MenuTracker n;
    Menu(n, 0, 0);
    Menu(n, 1, 0);
    CHECK(!n.InventoryOpen());
    /* the map (mode 2) and the quick-select wheel (mode 3) are never the inventory */
    Menu(n, 2, 3); Menu(n, 2, 0);
    CHECK(!n.InventoryOpen());
    Menu(n, 3, 3); Menu(n, 3, 0); Menu(n, 3, 4);
    CHECK(!n.InventoryOpen());
    /* inventory -> map without passing mode 0 in between does not carry the open state over */
    MenuTracker q;
    Menu(q, 1, 3); Menu(q, 1, 0);
    CHECK(q.InventoryOpen());
    Menu(q, 2, 0);
    CHECK(!q.InventoryOpen());
    Menu(q, 1, 0);                       /* back to mode 1 at sub 0 without an open: not open */
    CHECK(!q.InventoryOpen());
    /* a close request (sub 4) or an open request (sub 1) ends the earlier open state */
    MenuTracker r;
    Menu(r, 1, 3); Menu(r, 1, 0); Menu(r, 1, 4); Menu(r, 1, 0);
    CHECK(!r.InventoryOpen());
    /* unreadable values */
    MenuTracker u;
    Menu(u, 1, 3); Menu(u, 1, 0xFFFFFFFFu);
    CHECK(!u.InventoryOpen());
}

static LoadTracker::In Quiet() {
    LoadTracker::In i;
    i.playerPresent = true; i.playerChanged = false; i.eventRunning = false; i.menuOpen = false; i.jumped = false;
    return i;
}

/* A logged fast travel by hand: warp event 8 s (evt=1), quiet 7 s with the position jump in it, arrival event 6 s,
   then gameplay. Ticks: 1 tick = 1 ms here (ticksPerMs = 1). */
static void TestLoadTracker() {
    const uint64_t T = 1;
    LoadTracker l;
    uint64_t t = 1000;
    LoadTracker::In q = Quiet();
    /* walking and menus: never a load */
    for (int i = 0; i < 100; i++, t += 16) l.Update(q, t, T);
    CHECK(!l.Active());
    LoadTracker::In menu = q; menu.menuOpen = true;
    for (int i = 0; i < 100; i++, t += 16) l.Update(menu, t, T);
    CHECK(!l.Active());
    LoadTracker::In ev = q; ev.eventRunning = true;       /* a plain cutscene or the warp event by hand: not yet */
    for (int i = 0; i < 100; i++, t += 16) l.Update(ev, t, T);
    CHECK(!l.Active());
    for (int i = 0; i < 300; i++, t += 16) l.Update(q, t, T);
    CHECK(!l.Active());
    /* the jump starts it */
    LoadTracker::In j = q; j.jumped = true;
    l.Update(j, t, T); t += 16;
    CHECK(l.Active());
    CHECK(!l.ReadyToProbe());
    for (int i = 0; i < 40; i++, t += 16) l.Update(q, t, T);    /* 640 ms quiet: not ready */
    CHECK(l.Active() && !l.ReadyToProbe());
    for (int i = 0; i < 40; i++, t += 16) l.Update(q, t, T);    /* > 1 s quiet after the jump */
    CHECK(l.ReadyToProbe());
    for (int i = 0; i < 10; i++, t += 16) l.Update(ev, t, T);   /* the arrival event */
    CHECK(l.Active() && !l.ReadyToProbe());
    for (int i = 0; i < 80; i++, t += 16) l.Update(q, t, T);
    CHECK(l.ReadyToProbe());
    l.Finish();                                                  /* the in-gameplay test passed */
    CHECK(!l.Active() && !l.ReadyToProbe());
    for (int i = 0; i < 100; i++, t += 16) l.Update(q, t, T);
    CHECK(!l.Active());

    /* the module's own travel: armed at its event, no jump yet -> not ready before 12 s */
    LoadTracker m;
    t = 5000;
    m.ArmTravel(t);
    CHECK(m.Active() && !m.ReadyToProbe());
    for (int i = 0; i < 100; i++, t += 16) m.Update(ev, t, T);
    for (int i = 0; i < 200; i++, t += 16) m.Update(q, t, T);   /* ~3 s quiet, no jump (a jump can come 4 s later) */
    CHECK(m.Active() && !m.ReadyToProbe());
    m.Update(j, t, T); t += 16;                                  /* the jump */
    for (int i = 0; i < 80; i++, t += 16) m.Update(q, t, T);
    CHECK(m.ReadyToProbe());
    /* armed, no jump at all (a warp to a nearby spot): ready after 12 s and 1 s quiet */
    LoadTracker n;
    t = 9000;
    n.ArmTravel(t);
    uint64_t t0 = t;
    while (t - t0 < 11000) { n.Update(q, t, T); t += 16; }
    CHECK(!n.ReadyToProbe());
    while (t - t0 < 13000) { n.Update(q, t, T); t += 16; }
    CHECK(n.ReadyToProbe());

    /* the actor vanishing mid-session (stage change) and a new actor */
    LoadTracker v;
    t = 1000;
    for (int i = 0; i < 10; i++, t += 16) v.Update(q, t, T);
    LoadTracker::In gone = q; gone.playerPresent = false;
    v.Update(gone, t, T); t += 16;
    CHECK(v.Active());
    for (int i = 0; i < 200; i++, t += 16) v.Update(gone, t, T);
    CHECK(!v.ReadyToProbe());                                    /* no player: never ready */
    LoadTracker::In chg = q; chg.playerChanged = true;
    v.Update(chg, t, T); t += 16;
    for (int i = 0; i < 100; i++, t += 16) v.Update(q, t, T);
    CHECK(v.ReadyToProbe());
    /* a title screen with no player yet is no load */
    LoadTracker w;
    for (int i = 0; i < 100; i++, t += 16) w.Update(gone, t, T);
    CHECK(!w.Active());
    /* ticks: a real counter (19.2 MHz) */
    LoadTracker x;
    uint64_t k = 19200 * 10;
    x.Update(j, k, 19200); k += 19200 * 500;
    x.Update(q, k, 19200);
    CHECK(x.Active() && !x.ReadyToProbe());
    k += 19200 * 600;
    x.Update(q, k, 19200);
    CHECK(x.ReadyToProbe());

    /* the jump signal: a shrine warp is ~314 units; walking and gliding stay far below */
    CHECK(PositionJumped(-562.5f, 246.4f, 1694.5f, -455.9f, 180.0f, 1990.2f));
    CHECK(!PositionJumped(10, 10, 10, 10.3f, 10.0f, 10.4f));
    CHECK(!PositionJumped(0, 0, 0, 19.0f, 0, 0));
    CHECK(PositionJumped(0, 0, 0, 0, 0, 21.0f));
    CHECK(!PositionJumped(0, 0, 0, __builtin_nanf(""), 0, 0));
}

static void TestEatConditions() {
    char c[200];
    PlayerGates g = FreeGates();
    ItemFields shroom = Item(7, "Item_Mushroom_E", 19);
    EatConditions(shroom, Tags(true, true), g, c, sizeof c);
    CHECK_STR(c, "type78=1 canuse=1 eatitem=1 drink=0 hs=0 wi=0 held0=1 eatP=0 useP=0 prohibit=eatP:0 n=19");
    g.useProhibition = Tri::Unknown;
    ItemTags t = Tags(false, true);
    EatConditions(Item(8, "Item_Cook_A_01", 1), t, g, c, sizeof c);
    CHECK_STR(c, "type78=1 canuse=0 eatitem=1 drink=0 hs=0 wi=0 held0=1 eatP=0 useP=? prohibit=eatP:0 n=1");
    g.heldUsed = 2;
    t.canUse = Tri::Unknown;
    EatConditions(Item(0, "Weapon_Sword_001", 100), t, g, c, sizeof c);
    CHECK_STR(c, "type78=0 canuse=? eatitem=1 drink=0 hs=0 wi=0 held0=0 eatP=0 useP=? prohibit=eatP:0 n=1");
    char tiny[14];
    EatConditions(shroom, Tags(true, true), FreeGates(), tiny, sizeof tiny);
    CHECK(std::strlen(tiny) < sizeof tiny);
    /* each single failing condition is the one the line points at (same rule as ActionsFor) */
    PlayerGates f = FreeGates();
    CHECK((ActionsFor(shroom, Tags(true, true), f) & kActEat) != 0);
    f.useProhibition = Tri::Unknown;   /* not the flag of an EatItem item */
    CHECK((ActionsFor(shroom, Tags(true, true), f) & kActEat) != 0);
    f = FreeGates(); f.eatProhibition = Tri::Unknown;
    CHECK((ActionsFor(shroom, Tags(true, true), f) & kActEat) == 0);
    ItemTags d = Tags(true, true); d.drinkItem = Tri::Unknown;   /* label only: unknown does not matter */
    CHECK((ActionsFor(shroom, d, FreeGates()) & kActEat) != 0);
}

/* every rule that uses a tag, with the tag present and absent */
static void TestTagRules() {
    const PlayerGates g = FreeGates();
    ItemFields food = Item(7, "Item_Mushroom_E", 3), sword = Item(0, "Weapon_Sword_001", 100);
    ItemFields cook = Item(8, "Item_Cook_C_07", 1), bow = Item(1, "Weapon_Bow_001", 100), shield = Item(3, "Weapon_Shield_001", 100);
    ItemFields ore = Item(7, "Ore_A", 2), fire = Item(7, "Obj_FireWoodBundle", 2);
    /* eat: CanUse required (EatItem alone is not enough: FireWoodBundle / ore / Item_Enemy_*) */
    ItemTags t = Tags(false, true);
    CHECK((ActionsFor(fire, t, g) & kActEat) == 0);
    CHECK((ActionsFor(fire, t, g) & kActHold) != 0);
    t = Tags(true, true);
    CHECK((ActionsFor(food, t, g) & kActEat) != 0);
    /* eat: DrinkItem present or absent, same outcome (type 8 too) */
    t.drinkItem = Tri::True;
    CHECK((ActionsFor(cook, t, g) & kActEat) != 0);
    CHECK((ActionsFor(cook, t, g) & kActHold) == 0);   /* type 8: no hold */
    t.drinkItem = Tri::False;
    CHECK((ActionsFor(cook, t, g) & kActEat) != 0);
    /* eat: EatProhibition applies with EatItem, UseProhibition does not */
    PlayerGates p = g;
    p.eatProhibition = Tri::True;
    CHECK((ActionsFor(food, Tags(true, true), p) & kActEat) == 0);
    p = g; p.useProhibition = Tri::True;
    CHECK((ActionsFor(food, Tags(true, true), p) & kActEat) != 0);
    /* eat: CanUse without EatItem is the "Use" button: no actions in v1 (UseProhibition would apply to it) */
    CHECK(ActionsFor(food, Tags(true, false), g) == 0);
    /* eat: tag test could not run */
    ItemTags u;
    CHECK(ActionsFor(food, u, g) == 0);
    u = Tags(true, true); u.eatItem = Tri::Unknown;
    CHECK(ActionsFor(food, u, g) == 0);
    /* hold: tag 0x80e484a4 present blocks, absent allows (type 7 only) */
    t = Tags(false, false);
    CHECK(ActionsFor(ore, t, g) == kActHold);
    t.noHold = Tri::True;
    CHECK(ActionsFor(ore, t, g) == 0);
    t.noHold = Tri::Unknown;
    CHECK(ActionsFor(ore, t, g) == 0);
    /* drop: Important present blocks, absent allows (types 0, 1, 3) */
    for (const ItemFields* w : {&sword, &bow, &shield}) {
        t = Tags(false, false);
        CHECK((ActionsFor(*w, t, g) & kActDrop) != 0);
        t.important = Tri::True;
        CHECK((ActionsFor(*w, t, g) & kActDrop) == 0);
        CHECK((ActionsFor(*w, t, g) & kActEquip) != 0);   /* Important does not stop equip */
        t.important = Tri::Unknown;
        CHECK((ActionsFor(*w, t, g) & kActDrop) == 0);
    }
    /* equip / unequip / drop: HeroSoul or WarpIcon present = no actions, absent = normal */
    t = Tags(false, false);
    CHECK(ActionsFor(sword, t, g) == (kActEquip | kActDrop));
    t.heroSoul = Tri::True;
    CHECK(ActionsFor(sword, t, g) == 0);
    t = Tags(false, false); t.warpIcon = Tri::True;
    CHECK(ActionsFor(sword, t, g) == 0);
    t.warpIcon = Tri::Unknown;
    CHECK(ActionsFor(sword, t, g) == 0);
    ItemFields eq = Item(0, "Weapon_Sword_001", 100, true);
    t = Tags(false, false);
    CHECK(ActionsFor(eq, t, g) == (kActUnequip | kActDrop));
    t.heroSoul = Tri::True;
    CHECK(ActionsFor(eq, t, g) == 0);
    /* a Use/Drink item (CanUse, no EatItem) of any type gets nothing, with the tag absent it is a normal item */
    CHECK(ActionsFor(sword, Tags(true, false), g) == 0);
}

/* eat by item type alone (the older rule): raw type 7 only */
static void TestEatOff() {
    CHECK(EatEnabledForType(7) && !EatEnabledForType(8) && !EatEnabledForType(0) && !EatEnabledForType(2));
    CHECK(OfferedActions(kActEat | kActHold, 7) == (kActEat | kActHold));
    CHECK(OfferedActions(kActEat | kActHold, 8) == kActHold);
    CHECK(OfferedActions(kActEat, 8) == 0);
    CHECK(OfferedActions(kActEquip | kActDrop, 0) == (kActEquip | kActDrop));
    char buf[128];
    JsonWriter w(buf, sizeof buf);
    WriteActions(w, OfferedActions(kActEat | kActHold, 7));
    CHECK_STR(w.Data(), "[\"eat\",\"hold\"]");
    w.Reset();
    WriteActions(w, OfferedActions(kActEat | kActHold, 8));
    CHECK_STR(w.Data(), "[\"hold\"]");
    CHECK_STR(kEatNotEnabledMessage, "Eating this from the app is not enabled yet.");
    /* the type 7 sequence: read hearts, convert, heal, use (the use call last), one group */
    Plan p;
    BuildPlan(kActEat, 7, false, 1, &p);
    CHECK(p.n == 1 && p.g[0].n == 4 && p.g[0].ops[0] == Op::EatReadHearts && p.g[0].ops[1] == Op::EatConvert &&
          p.g[0].ops[2] == Op::EatHeal && p.g[0].ops[3] == Op::PouchUse && p.g[0].checkAction);
    BuildPlan(kActEat, 8, false, 1, &p);
    CHECK(p.n == 0);
    BuildPlan(kActEat, 0, false, 1, &p);
    CHECK(p.n == 0);
    CHECK(!ActionNeedsHolder(kActEat, false) && !ActionNeedsTrigger(kActEat, 7, false));
    /* heal total */
    CHECK(EatHealTotal(2, 2) == 2 && EatHealTotal(0, 5) == 0 && EatHealTotal(-1, 3) == 0 && EatHealTotal(2, 0) == 0 && EatHealTotal(4, -2) == 0);
    /* heal verify: flag 6 -> 8 */
    CHECK(EatHeartsCheck(6, 8, 2, 20, 100) == EatHearts::Ok);
    CHECK(EatHeartsCheck(6, 6, 2, 20, 100) == EatHearts::Pending);        /* the flag may lag */
    CHECK(EatHeartsCheck(6, 6, 2, 20, 1000) == EatHearts::NotHealed);
    CHECK(EatHeartsCheck(6, 7, 2, 20, 1000) == EatHearts::Ok);            /* clamped at the maximum */
    CHECK(EatHeartsCheck(20, 20, 2, 20, 1000) == EatHearts::Ok);          /* already full */
    CHECK(EatHeartsCheck(6, 6, 0, 20, 0) == EatHearts::Ok);               /* nothing to heal */
}

/* the eat rules: switches as built; the ON paths run with a test copy of the switches */
static ItemTags CookTags(Tri cook, Tri drink) {
    ItemTags t = Tags(true, true);
    t.cookResult = cook;
    t.drinkItem = drink;
    return t;
}
static EatConfirms AllOff() {
    EatConfirms c;
    c.raw8 = c.cookedPlain = c.drink = c.fairy = c.effect15 = c.sound = false;
    for (bool& b : c.buff) b = false;
    return c;
}
static void TestEatCandidates() {
    const EatConfirms off = AllOff();
    /* as built: everything on except the sound */
    CHECK(kEatRaw8Confirmed && kEatCookedPlainConfirmed && kEatDrinkConfirmed && kEatFairyConfirmed && kEatEffect15Confirmed && !kEatSoundConfirmed);
    for (int id : {2, 4, 5, 6, 10, 11, 12, 13, 14, 15, 16}) CHECK(EatBuffConfirmed(id));
    for (int id : {-1, 0, 1, 3, 7, 8, 9, 17, 20}) CHECK(!EatBuffConfirmed(id));
    CHECK(!off.AnyBuff() && EatConfirms{}.AnyBuff());
    /* kinds */
    CHECK(EatKindOf(7, "Item_Mushroom_E", Tags(true, true)) == EatKind::Raw7);
    CHECK(EatKindOf(7, "Animal_Insect_F", Tags(true, false)) == EatKind::Fairy);
    CHECK(EatKindOf(8, "Item_Roast_01", CookTags(Tri::False, Tri::False)) == EatKind::Raw8);
    CHECK(EatKindOf(8, "Item_Cook_A_01", CookTags(Tri::True, Tri::False)) == EatKind::Cooked);
    CHECK(EatKindOf(8, "Item_Cook_C_01", CookTags(Tri::True, Tri::True)) == EatKind::Drink);
    CHECK(EatKindOf(8, "Item_Cook_A_01", CookTags(Tri::Unknown, Tri::False)) == EatKind::Unsupported);   /* unknown tag: never */
    CHECK(EatKindOf(8, "Item_Cook_A_01", CookTags(Tri::True, Tri::Unknown)) == EatKind::Unsupported);
    CHECK(EatKindOf(0, "Weapon_Sword_001", CookTags(Tri::False, Tri::False)) == EatKind::Unsupported);
    /* as built: every kind but Unsupported is enabled */
    CHECK(EatEnabledForItem(7, "Item_Mushroom_E", Tags(true, true)));
    CHECK(EatEnabledForItem(7, "Animal_Insect_F", Tags(true, false)));
    CHECK(EatEnabledForItem(8, "Item_Roast_01", CookTags(Tri::False, Tri::False)));
    CHECK(EatEnabledForItem(8, "Item_Cook_A_01", CookTags(Tri::True, Tri::False)));
    CHECK(EatEnabledForItem(8, "Item_Cook_C_01", CookTags(Tri::True, Tri::True)));
    CHECK(!EatEnabledForItem(8, "Item_Cook_A_01", CookTags(Tri::Unknown, Tri::False)));
    CHECK(!EatEnabledForItem(0, "Weapon_Sword_001", Tags(true, true)));
    CHECK(OfferedActionsFor(kActEat | kActHold, false) == kActHold && OfferedActionsFor(kActEat | kActHold, true) == (kActEat | kActHold));
    /* effect decisions as built */
    CHECK(EatDecide(EatKind::Cooked, -1) == EatDecision::Plain && EatDecide(EatKind::Raw8, -1) == EatDecision::Plain);
    for (int id : {2, 4, 5, 6, 10, 11, 12, 13, 14, 15, 16}) CHECK(EatDecide(EatKind::Cooked, id) == EatDecision::Buff && EatDecide(EatKind::Drink, id) == EatDecision::Buff);
    for (int id : {1, 3, 7, 8, 9, 17}) CHECK(EatDecide(EatKind::Cooked, id) == EatDecision::Refuse);
    CHECK(EatDecide(EatKind::Raw7, -1) == EatDecision::Refuse && EatDecide(EatKind::Unsupported, -1) == EatDecision::Refuse);
    /* op lists as built, one per case */
    Plan p;
    BuildPlan(kActEat, 7, false, 1, &p, EatKind::Raw7);   /* raw type 7 */
    CHECK(p.n == 1 && p.g[0].n == 4 && p.g[0].ops[0] == Op::EatReadHearts && p.g[0].ops[1] == Op::EatConvert && p.g[0].ops[2] == Op::EatHeal && p.g[0].ops[3] == Op::PouchUse);
    BuildPlan(kActEat, 7, false, 1, &p, EatKind::Fairy);  /* fairy = the raw type 7 sequence */
    CHECK(p.n == 1 && p.g[0].n == 4 && p.g[0].ops[0] == Op::EatReadHearts && p.g[0].ops[3] == Op::PouchUse);
    for (EatKind k : {EatKind::Raw8, EatKind::Cooked, EatKind::Drink}) {   /* type 8: stats, clear, case, heal, use; no sound group */
        BuildPlan(kActEat, 8, false, 1, &p, k);
        CHECK(p.n == 1 && p.g[0].n == 6 && p.g[0].ops[0] == Op::EatReadOut && p.g[0].ops[1] == Op::EatStats && p.g[0].ops[2] == Op::EatClear &&
              p.g[0].ops[3] == Op::EatBuff && p.g[0].ops[4] == Op::EatHealOut && p.g[0].ops[5] == Op::PouchUse && p.g[0].checkAction);
    }
    BuildPlan(kActEat, 7, false, 1, &p, EatKind::Raw8);   /* kind and type must agree */
    CHECK(p.n == 0);
    BuildPlan(kActEat, 8, false, 1, &p, EatKind::Unsupported);
    CHECK(p.n == 0);
    /* all switches off: nothing but raw type 7 */
    CHECK(!EatEnabledForItem(7, "Animal_Insect_F", Tags(true, false), off) && !EatEnabledForItem(8, "Item_Roast_01", CookTags(Tri::False, Tri::False), off));
    CHECK(EatDecide(EatKind::Cooked, -1, off) == EatDecision::Refuse && EatDecide(EatKind::Cooked, 10, off) == EatDecision::Refuse);
    BuildPlan(kActEat, 8, false, 1, &p, EatKind::Cooked, off);
    CHECK(p.n == 0);
    BuildPlan(kActEat, 7, false, 1, &p, EatKind::Fairy, off);
    CHECK(p.n == 0);
    /* sound group only with its switch */
    EatConfirms snd;
    snd.sound = true;
    BuildPlan(kActEat, 8, false, 1, &p, EatKind::Cooked, snd);
    CHECK(p.n == 2 && p.g[1].n == 1 && p.g[1].ops[0] == Op::EatSound && !p.g[1].checkAction);
    /* ON copy: each case on its own */
    EatConfirms c = AllOff();
    c.raw8 = true;
    CHECK(EatEnabledForItem(8, "Item_Roast_01", CookTags(Tri::False, Tri::False), c));
    CHECK(!EatEnabledForItem(8, "Item_Cook_A_01", CookTags(Tri::True, Tri::False), c));   /* cooked needs its own switch */
    CHECK(EatDecide(EatKind::Raw8, -1, c) == EatDecision::Plain);
    CHECK(EatDecide(EatKind::Raw8, 10, c) == EatDecision::Refuse);                         /* a buff of a raw 8 needs its id switch */
    c.buff[10] = true;
    CHECK(EatDecide(EatKind::Raw8, 10, c) == EatDecision::Buff && EatDecide(EatKind::Raw8, 11, c) == EatDecision::Refuse);
    BuildPlan(kActEat, 8, false, 1, &p, EatKind::Raw8, c);
    CHECK(p.n == 1 && p.g[0].n == 6 && p.g[0].ops[0] == Op::EatReadOut && p.g[0].ops[1] == Op::EatStats && p.g[0].ops[2] == Op::EatClear &&
          p.g[0].ops[3] == Op::EatBuff && p.g[0].ops[4] == Op::EatHealOut && p.g[0].ops[5] == Op::PouchUse && p.g[0].checkAction);
    BuildPlan(kActEat, 7, false, 1, &p, EatKind::Raw8, c);   /* kind and type must agree */
    CHECK(p.n == 0);
    c.sound = true;
    BuildPlan(kActEat, 8, false, 1, &p, EatKind::Raw8, c);
    CHECK(p.n == 2 && p.g[1].n == 1 && p.g[1].ops[0] == Op::EatSound && !p.g[1].checkAction);
    EatConfirms d = AllOff();
    d.cookedPlain = true;
    CHECK(EatDecide(EatKind::Cooked, -1, d) == EatDecision::Plain && EatDecide(EatKind::Cooked, 4, d) == EatDecision::Refuse);
    CHECK(!EatKindConfirmed(EatKind::Drink, d));   /* the drink switch is separate */
    d.drink = true;
    CHECK(EatKindConfirmed(EatKind::Drink, d));
    EatConfirms e = AllOff();
    e.buff[2] = true;
    CHECK(EatKindConfirmed(EatKind::Cooked, e) && EatDecide(EatKind::Cooked, -1, e) == EatDecision::Refuse);   /* no plain switch */
    CHECK(EatDecide(EatKind::Cooked, 2, e) == EatDecision::Buff);
    EatConfirms f = AllOff();
    f.fairy = true;
    CHECK(EatEnabledForItem(7, "Animal_Insect_F", Tags(true, false), f));
    BuildPlan(kActEat, 7, false, 1, &p, EatKind::Fairy, f);
    CHECK(p.n == 1 && p.g[0].ops[0] == Op::EatReadHearts);
    EatConfirms g = AllOff();
    g.effect15 = true;
    CHECK(g.Buff(15) && !g.Buff(14) && !g.Buff(3) && !g.Buff(17) && !g.Buff(-1));
    /* clear block */
    CHECK(!EatNeedsClear(-1, 60.0f) && !EatNeedsClear(10, 0.0f) && !EatNeedsClear(10, 0.01f) && !EatNeedsClear(10, -0.01f));
    CHECK(EatNeedsClear(10, 300.0f) && EatNeedsClear(4, -5.0f) && EatNeedsClear(2, 0.02f));
    /* case classes */
    CHECK(EatBuffCase(2) == BuffCase::MaxLife && EatBuffCase(13) == BuffCase::Speed && EatBuffCase(14) == BuffCase::RestoreStamina &&
          EatBuffCase(15) == BuffCase::ExtraStamina);
    for (int id : {4, 5, 6, 10, 11, 12, 16}) CHECK(EatBuffCase(id) == BuffCase::Simple);
    for (int id : {-1, 0, 1, 3, 7, 8, 9, 17, 99}) CHECK(EatBuffCase(id) == BuffCase::None);
    /* id 2 skip, id 15 compare */
    CHECK(EatMaxLifeSkip(8, 4) && !EatMaxLifeSkip(4, 4) && !EatMaxLifeSkip(0, 4) && EatMaxLifeSkip(1, -1) == false);
    CHECK(EatExtraStaminaChoice(true, 0.0f, 0.4f) == ExtraStamina::Raise && EatExtraStaminaChoice(true, 0.4f, 0.4f) == ExtraStamina::RefillOnly &&
          EatExtraStaminaChoice(false, 0.0f, 0.4f) == ExtraStamina::RefillOnly);
    /* heal total: out[3] + converted when out[2] >= 1, else no heal call */
    CHECK(EatOutHealTotal(4, 4) == 4 && EatOutHealTotal(120, 22) == 22 && EatOutHealTotal(0, 0) == -1 && EatOutHealTotal(-1, 3) == -1);
    /* Hearty: out = [2,2,120,8,..], life 2 of max 16: AddMaxLife(8) first, THEN the clamp gives 24 - 2 = 22 (before the max rises it would be 14) */
    CHECK(EatClampHeal(120, 2, 16) == 14 && EatClampHeal(120, 2, 16 + 8) == 22 && EatClampHeal(12, 24, 24) == 0 && EatClampHeal(12, 30, 24) == 0 && EatClampHeal(4, 20, 24) == 4);
    Plan hp;
    BuildPlan(kActEat, 8, false, 1, &hp, EatKind::Cooked);
    int iBuff = -1, iHeal = -1;
    for (int i = 0; i < hp.g[0].n; i++) { if (hp.g[0].ops[i] == Op::EatBuff) iBuff = i; if (hp.g[0].ops[i] == Op::EatHealOut) iHeal = i; }
    CHECK(iBuff >= 0 && iHeal > iBuff);   /* the max life rises before the clamp is evaluated */
    /* sound kind order of 0xd4279c and keys */
    CHECK(EatMessageKind("Item_Cook_O_02", false, false, false, false, true) == 0x8000096u);
    CHECK(EatMessageKind("Animal_Insect_F", true, false, false, false, false) == 0x8000098u);
    CHECK(EatMessageKind("Item_Cook_C_01", false, true, false, false, true) == 0x8000097u);
    CHECK(EatMessageKind("Item_Cook_X", false, false, true, false, true) == 0x8000095u);
    CHECK(EatMessageKind("Item_Cook_Y", false, false, false, true, true) == 0x8000094u);
    CHECK(EatMessageKind("Item_Cook_A_01", false, false, false, false, true) == 0x8000093u);
    CHECK(EatMessageKind("Item_Mushroom_E", false, false, false, false, false) == 0x8000092u);
    int n = 0;
    const char* const* k = EatSoundKeys(0x8000092u, &n);
    CHECK(n == 3 && std::strcmp(k[0], "Eat_OneHand_R") == 0 && std::strcmp(k[2], "Eat") == 0);
    k = EatSoundKeys(0x8000094u, &n);
    CHECK(n == 1 && std::strcmp(k[0], "Eat_BBQ") == 0);
    k = EatSoundKeys(0x8000091u, &n);
    CHECK(n == 0 && k == nullptr);
    CHECK(EatSoundKeys(0x8000099u, &n) == nullptr && n == 0);
}

/* Kinds, derived fields, JSON shape */
static std::string EffJson(const FoodEffect& e) {
    char buf[400];
    JsonWriter w(buf, sizeof buf);
    w.BeginObject();
    WriteEffect(w, e);
    w.EndObject();
    return w.Data();
}
static void TestFoodEffect() {
    const struct { int id; const char* kind; } kinds[] = {{-1, "hearts"}, {2, "extra_hearts"}, {4, "heat_resist"}, {5, "cold_resist"}, {6, "shock_resist"},
        {10, "attack_up"}, {11, "defense_up"}, {12, "stealth"}, {13, "speed"}, {14, "stamina"}, {15, "extra_stamina"}, {16, "fire_resist"},
        {1, "unknown"}, {3, "unknown"}, {7, "unknown"}, {99, "unknown"}};
    for (auto& k : kinds) CHECK_STR(EffectKind(k.id), k.kind);
    /* derived fields */
    CHECK(StaminaWheels(200) == 0.2f && StaminaWheels(800) == 0.8f && StaminaWheels(3000) == 3.0f && StaminaWheels(9000) == 3.0f && StaminaWheels(-5) == 0.0f);
    CHECK(ExtraHeartsOf(1) == 1 && ExtraHeartsOf(4) == 1 && ExtraHeartsOf(5) == 2 && ExtraHeartsOf(8) == 2 && ExtraHeartsOf(0) == 0 && ExtraHeartsOf(-3) == 0);
    CHECK(ExtraStaminaWheels(1) == 0.2f && ExtraStaminaWheels(5) == 1.0f && ExtraStaminaWheels(10) == 2.0f && ExtraStaminaWheels(20) == 2.0f);
    /* one example per kind (the exact JSON the app sees) */
    CHECK(EffJson(MakeFoodEffect(-1, 8, 0, 0))== "{\"effect\":{\"kind\":\"hearts\",\"hearts\":8,\"value\":8,\"level\":0,\"duration\":0,\"typeId\":-1}}");
    CHECK(EffJson(MakeFoodEffect(2, 8, 5, 0))== "{\"effect\":{\"kind\":\"extra_hearts\",\"hearts\":120,\"value\":120,\"level\":5,\"duration\":0,\"typeId\":2,\"extraHearts\":2}}");
    CHECK(EffJson(MakeFoodEffect(4, 4, 2, 300))== "{\"effect\":{\"kind\":\"heat_resist\",\"hearts\":4,\"value\":4,\"level\":2,\"duration\":300,\"typeId\":4}}");
    CHECK(EffJson(MakeFoodEffect(5, 0, 1, 750))== "{\"effect\":{\"kind\":\"cold_resist\",\"hearts\":0,\"value\":0,\"level\":1,\"duration\":750,\"typeId\":5}}");
    CHECK(EffJson(MakeFoodEffect(14, 8, 800, 0))== "{\"effect\":{\"kind\":\"stamina\",\"hearts\":8,\"value\":8,\"level\":800,\"duration\":0,\"typeId\":14,\"wheels\":0.8}}");
    CHECK(EffJson(MakeFoodEffect(15, 0, 5, 0))== "{\"effect\":{\"kind\":\"extra_stamina\",\"hearts\":0,\"value\":0,\"level\":5,\"duration\":0,\"typeId\":15,\"extraWheels\":1.0}}");
    CHECK(EffJson(MakeFoodEffect(10, 12, 3, 1800))== "{\"effect\":{\"kind\":\"attack_up\",\"hearts\":12,\"value\":12,\"level\":3,\"duration\":1800,\"typeId\":10}}");
    CHECK(EffJson(MakeFoodEffect(3, 4, 1, 60))== "{\"effect\":{\"kind\":\"unknown\",\"hearts\":4,\"value\":4,\"level\":1,\"duration\":60,\"typeId\":3}}");
    /* hearts kind keeps level/duration 0 even when the source has stale values; negative inputs are clamped */
    FoodEffect h = MakeFoodEffect(-1, -4, 77, 99);
    CHECK(h.hearts == 0 && h.level == 0 && h.duration == 0);
    /* the fairy is found by tag first, name as fallback */
    ItemTags ft = Tags(true, false);
    ft.fairy = Tri::True;
    CHECK(EatKindOf(7, "Animal_Insect_Z", ft) == EatKind::Fairy);
}

/* Verify flags per case, confirm rule, effect 15 branch */
static void TestEatVerifyAndConfirm() {
    EatFlagCheck f[6];
    CHECK(EatExpectedFlags(2, 0, 0.0f, 8, 0.0f, false, f) == 2 && std::strcmp(f[0].name, "Item_LifeMaxAdd") == 0 && !f[0].f32 && f[0].expect == 8.0f &&
          std::strcmp(f[1].name, "Item_LifeMaxAddTime") == 0 && f[1].f32 && f[1].expect == 0.0f);
    CHECK(EatExpectedFlags(10, 2, 4500.0f, 0, 0.0f, false, f) == 2 && std::strcmp(f[0].name, "Item_AttackRate") == 0 && f[0].expect == 2.0f &&
          std::strcmp(f[1].name, "Item_AttackTime") == 0 && f[1].expect == 4500.0f);
    CHECK(EatExpectedFlags(5, 2, 13500.0f, 0, 0.0f, false, f) == 2 && std::strcmp(f[0].name, "Item_ColdResistLevelAdd") == 0 && std::strcmp(f[1].name, "Item_ColdLevelAddTime") == 0);
    CHECK(EatExpectedFlags(4, 1, 30.0f, 0, 0.0f, false, f) == 2 && std::strcmp(f[0].name, "Item_HotLevelAdd") == 0);
    CHECK(EatExpectedFlags(6, 1, 30.0f, 0, 0.0f, false, f) == 2 && std::strcmp(f[0].name, "Item_ElectricLevelAdd") == 0);
    CHECK(EatExpectedFlags(11, 1, 30.0f, 0, 0.0f, false, f) == 2 && std::strcmp(f[0].name, "Item_DefenceRate") == 0);
    CHECK(EatExpectedFlags(12, 1, 30.0f, 0, 0.0f, false, f) == 2 && std::strcmp(f[0].name, "Item_NoiseRate") == 0);
    CHECK(EatExpectedFlags(16, 1, 30.0f, 0, 0.0f, false, f) == 2 && std::strcmp(f[0].name, "Item_BurnLevelAdd") == 0);
    CHECK(EatExpectedFlags(13, 1, 2700.0f, 0, 0.0f, false, f) == 6 && std::strcmp(f[0].name, "Item_VelRate") == 0 && std::strcmp(f[2].name, "Item_SwimVelRate") == 0 &&
          std::strcmp(f[4].name, "Item_ClimbVelRate") == 0 && f[5].expect == 2700.0f && f[5].f32 && !f[4].f32);
    CHECK(EatExpectedFlags(14, 1, 0.0f, 0, 200.0f, false, f) == 0);                     /* stamina: no flag */
    CHECK(EatExpectedFlags(15, 2, 0.0f, 0, 400.0f, false, f) == 0);                     /* refill branch: no flag */
    CHECK(EatExpectedFlags(15, 2, 0.0f, 0, 400.0f, true, f) == 2 && std::strcmp(f[0].name, "Item_EnergyMaxAdd") == 0 && f[0].f32 && f[0].expect == 400.0f && f[1].expect == 0.0f);
    CHECK(EatExpectedFlags(-1, 0, 0.0f, 0, 0.0f, false, f) == 0 && EatExpectedFlags(3, 1, 1.0f, 0, 0.0f, false, f) == 0);
    /* time flags count down (Mighty skewer: expect 4500, 3 s later 4410): match while 0 < value <= expect + 0.5; level flags stay exact */
    CHECK(EatExpectedFlags(10, 2, 4500.0f, 0, 0.0f, false, f) == 2 && !f[0].countdown && f[1].countdown);
    CHECK(EatFlagMatches(f[1], true, 4500.0f) && EatFlagMatches(f[1], true, 4410.0f) && EatFlagMatches(f[1], true, 0.5f) && !EatFlagMatches(f[1], true, 0.0f) &&
          !EatFlagMatches(f[1], true, 4501.0f) && EatFlagMatches(f[1], false, 0.0f));
    CHECK(EatFlagMatches(f[0], true, 2.0f) && !EatFlagMatches(f[0], true, 1.0f));
    CHECK(EatExpectedFlags(13, 1, 2700.0f, 0, 0.0f, false, f) == 6 && f[1].countdown && f[3].countdown && f[5].countdown && !f[0].countdown);
    CHECK(EatExpectedFlags(2, 0, 0.0f, 8, 0.0f, false, f) == 2 && !f[1].countdown && EatFlagMatches(f[1], true, 0.0f) && !EatFlagMatches(f[1], true, 3.0f));
    CHECK(EatExpectedFlags(15, 2, 0.0f, 0, 400.0f, true, f) == 2 && !f[0].countdown && !f[1].countdown);
    EatFlagCheck c{"x", false, 2.0f};
    CHECK(EatFlagMatches(c, true, 2.0f) && !EatFlagMatches(c, true, 1.0f) && EatFlagMatches(c, false, 99.0f));
    /* effect 15: raise only when the current value is known and below out[4]; equal refills */
    CHECK(EatExtraStaminaChoice(true, 0.0f, 400.0f) == ExtraStamina::Raise && EatExtraStaminaChoice(true, 400.0f, 400.0f) == ExtraStamina::RefillOnly &&
          EatExtraStaminaChoice(true, 800.0f, 400.0f) == ExtraStamina::RefillOnly && EatExtraStaminaChoice(false, 0.0f, 400.0f) == ExtraStamina::RefillOnly);
    /* confirm rule */
    CHECK(EatNeedsConfirm(-1, 8, true, false) && !EatNeedsConfirm(-1, 8, false, true) && !EatNeedsConfirm(-1, 0, true, true));
    CHECK(EatNeedsConfirm(14, 8, true, true) && EatNeedsConfirm(14, 0, false, true) && !EatNeedsConfirm(14, 8, false, true) && !EatNeedsConfirm(14, 0, true, false));
    for (int id : {2, 4, 5, 6, 10, 11, 12, 13, 15, 16}) CHECK(!EatNeedsConfirm(id, 8, true, true));   /* never for the other buffs */
    CHECK(EatConfirmPossible(-1, 4) && !EatConfirmPossible(-1, 0) && EatConfirmPossible(14, 0) && !EatConfirmPossible(10, 4));
}

/* Setter acceptance and the refuse-before-use ordering */
static void TestEatSetterRules() {
    CHECK(EatSetAccepted(1) && EatSetAccepted(0xffffff01ull) && !EatSetAccepted(0) && !EatSetAccepted(2));
    CHECK(EatResetRefused(0, true, 1, true, 0) && EatResetRefused(0, true, 0, true, 1) && !EatResetRefused(0, true, 0, true, 0) &&
          !EatResetRefused(1, true, 1, true, 1) && !EatResetRefused(0, false, 1, false, 1));
    /* every type 8 plan: the case (which checks its setters and stops the run) comes before the heal and the use call; nothing writes after the use call */
    for (EatKind k : {EatKind::Raw8, EatKind::Cooked, EatKind::Drink}) {
        Plan p;
        BuildPlan(kActEat, 8, false, 1, &p, k);
        int iRead = -1, iClear = -1, iBuff = -1, iHeal = -1, iUse = -1;
        for (int i = 0; i < p.g[0].n; i++) {
            const Op o = p.g[0].ops[i];
            if (o == Op::EatReadOut) iRead = i;
            if (o == Op::EatClear) iClear = i;
            if (o == Op::EatBuff) iBuff = i;
            if (o == Op::EatHealOut) iHeal = i;
            if (o == Op::PouchUse) iUse = i;
        }
        CHECK(iRead == 0 && iClear < iBuff && iBuff < iHeal && iHeal < iUse && iUse == p.g[0].n - 1);
    }
}

/* Derived-field table per id, refresh rule, pass test, op order */
static void TestEatDerivedFields() {
    BuffFieldSet f[3];
    CHECK(EatBuffFields(11, f) == 1 && f[0].baseLevel == 0x11b0 && f[0].baseTime == 0x11b4 && f[0].derLevel == 0x2008 && f[0].derTime == 0x1f24 && !f[0].levelF32);
    CHECK(EatBuffFields(10, f) == 1 && f[0].baseLevel == 0x11a8 && f[0].derLevel == 0x2004 && f[0].derTime == 0x1f18);
    CHECK(EatBuffFields(4, f) == 1 && f[0].baseLevel == 0x11b8 && f[0].derLevel == 0x200c && f[0].derTime == 0x1f30);
    CHECK(EatBuffFields(5, f) == 1 && f[0].baseLevel == 0x11c0 && f[0].derLevel == 0x2010 && f[0].derTime == 0x1f3c);
    CHECK(EatBuffFields(6, f) == 1 && f[0].baseLevel == 0x11d8 && f[0].derLevel == 0x201c && f[0].derTime == 0x1f60);
    CHECK(EatBuffFields(16, f) == 1 && f[0].baseLevel == 0x11c8 && f[0].derLevel == 0x2014 && f[0].derTime == 0x1f48);
    CHECK(EatBuffFields(13, f) == 3 && f[0].derLevel == 0x1ff0 && f[0].derTime == 0x1edc && f[1].derLevel == 0x1ff4 && f[1].derTime == 0x1ee8 &&
          f[2].derLevel == 0x1ff8 && f[2].derTime == 0x1ef4 && f[0].baseLevel == 0x1180 && f[1].baseLevel == 0x1188 && f[2].baseLevel == 0x1190);
    CHECK(EatBuffFields(2, f) == 1 && f[0].baseLevel == 0x1198 && f[0].derLevel == 0x1ffc && f[0].derTime == 0x1f00 && EatDerivedVerifiable(f[0]) && f[0].atLeast);
    CHECK(EatBuffFields(15, f) == 1 && f[0].baseLevel == 0x11a0 && f[0].derLevel == 0x2000 && f[0].derTime == 0x1f0c && f[0].levelF32 && EatDerivedVerifiable(f[0]) && f[0].atLeast);
    CHECK(EatBuffFields(12, f) == 1 && f[0].baseLevel == 0x11e8 && f[0].baseTime == 0x11ec && f[0].derLevel == 0x2024 && f[0].derTime == 0x1f78 && EatDerivedVerifiable(f[0]) && !f[0].atLeast);
    /* extra hearts (Hearty 8 quarter hearts) and extra stamina (400 units): pass when level >= expected and time 0; a larger earlier value still passes */
    BuffFieldSet h = f[0];
    EatBuffFields(2, f);
    h = f[0];
    CHECK(EatDerivedPass(h, 8, 0, 8, 0) && EatDerivedPass(h, 12, 0, 8, 0) && !EatDerivedPass(h, 4, 0, 8, 0) && !EatDerivedPass(h, 8, 30, 8, 0));
    EatBuffFields(15, f);
    h = f[0];
    CHECK(EatDerivedPass(h, 400.0f, 0, 400.0f, 0) && EatDerivedPass(h, 800.0f, 0, 400.0f, 0) && !EatDerivedPass(h, 0, 0, 400.0f, 0));
    EatBuffFields(11, f);
    CHECK(EatDerivedPass(f[0], 2, 4410, 2, 4500) && !EatDerivedPass(f[0], 2, 0, 2, 4500));   /* timed buffs unchanged */
    CHECK(EatBuffFields(14, f) == 0 && EatBuffFields(-1, f) == 0 && EatBuffFields(3, f) == 0);
    for (int id : {4, 5, 6, 10, 11, 13, 16}) { EatBuffFields(id, f); CHECK(EatDerivedVerifiable(f[0])); }
    /* Refresh after the Add* of every buff id except 14 */
    for (int id : {2, 4, 5, 6, 10, 11, 12, 13, 15, 16}) CHECK(EatNeedsRefresh(id));
    for (int id : {14, -1, 3, 7, 17}) CHECK(!EatNeedsRefresh(id));
    /* pass: Tough skewer level 2, time 4500 frames, counting down */
    CHECK(EatDerivedMatches(2, 4500, 2, 4500) && EatDerivedMatches(2, 4410, 2, 4500) && !EatDerivedMatches(0, 0, 2, 4500) && !EatDerivedMatches(2, 0, 2, 4500) &&
          !EatDerivedMatches(1, 4500, 2, 4500) && !EatDerivedMatches(2, 4600, 2, 4500));
    /* op order: Add* + Refresh happen inside EatBuff (one group), before EatHealOut and PouchUse */
    Plan p;
    BuildPlan(kActEat, 8, false, 1, &p, EatKind::Cooked);
    int ib = -1, ih = -1, iu = -1;
    for (int i = 0; i < p.g[0].n; i++) { if (p.g[0].ops[i] == Op::EatBuff) ib = i; if (p.g[0].ops[i] == Op::EatHealOut) ih = i; if (p.g[0].ops[i] == Op::PouchUse) iu = i; }
    CHECK(ib >= 0 && ib < ih && ih < iu && p.n == 1);
}

/* Labels and offered actions per kind, confirm text, the menu-open gate */
static std::string LabelsJson(uint32_t mask, const char* word) {
    char buf[200];
    JsonWriter w(buf, sizeof buf);
    w.BeginObject();
    WriteLabels(w, mask, word);
    w.EndObject();
    return w.Data();
}
static void TestLabelsAndMenuGate() {
    PlayerGates g = FreeGates();
    auto offered = [&](const ItemFields& it, const ItemTags& tg) { return OfferedActionsFor(ActionsFor(it, tg, g), EatEnabledForItem(it.type, it.name, tg)); };
    ItemTags eatTag = Tags(true, true);
    ItemTags drink = Tags(true, false); drink.drinkItem = Tri::True; drink.cookResult = Tri::True;
    ItemTags useOnly = Tags(true, false); useOnly.fairy = Tri::True;
    ItemTags cooked = Tags(true, true); cooked.cookResult = Tri::True; cooked.drinkItem = Tri::False;
    ItemTags roast = Tags(true, true); roast.cookResult = Tri::False; roast.drinkItem = Tri::False;
    CHECK_STR(EatWord(eatTag), "Eat");
    CHECK_STR(EatWord(drink), "Drink");
    CHECK_STR(EatWord(useOnly), "Use");
    ItemTags both = eatTag; both.drinkItem = Tri::True;
    CHECK_STR(EatWord(both), "Drink");   /* DrinkItem wins over EatItem */
    /* material (type 7): [eat-word, Hold] */
    CHECK(offered(Item(7, "Item_Fruit_A", 3), eatTag) == (kActEat | kActHold));
    CHECK(LabelsJson(kActEat | kActHold, "Eat") == "{\"labels\":{\"eat\":\"Eat\",\"hold\":\"Hold\"}}");
    /* fairy: [Use], no Hold */
    CHECK(offered(Item(7, "Animal_Insect_F", 1), useOnly) == kActEat && LabelsJson(kActEat, EatWord(useOnly)) == "{\"labels\":{\"eat\":\"Use\"}}");
    /* roasted / boiled / frozen type 8: [eat-word], no Hold; cooked dish: [eat-word], no Hold */
    CHECK(offered(Item(8, "Item_Roast_03", 2), roast) == kActEat);
    CHECK(offered(Item(8, "Item_Cook_A_01", 1), cooked) == kActEat);
    /* elixir: [Drink] */
    CHECK(offered(Item(8, "Item_Cook_C_17", 1), drink) == kActEat && LabelsJson(kActEat, EatWord(drink)) == "{\"labels\":{\"eat\":\"Drink\"}}");
    /* weapons / bows / shields: [Equip|Remove, Drop]; armor + arrows: [Equip|Remove], no Drop */
    ItemTags none = Tags(false, false);
    CHECK(offered(Item(0, "Weapon_Sword_001", 1), none) == (kActEquip | kActDrop));
    CHECK(offered(Item(0, "Weapon_Sword_001", 1, true), none) == (kActUnequip | kActDrop));
    CHECK(offered(Item(1, "Weapon_Bow_001", 1), none) == (kActEquip | kActDrop));
    CHECK(offered(Item(3, "Weapon_Shield_001", 1), none) == (kActEquip | kActDrop));
    CHECK(offered(Item(4, "Armor_001_Head", 1), none) == kActEquip && offered(Item(5, "Armor_001_Upper", 1, true), none) == kActUnequip);
    CHECK(offered(Item(2, "NormalArrow", 5), none) == kActEquip);
    CHECK(LabelsJson(kActEquip | kActDrop, "Eat") == "{\"labels\":{\"equip\":\"Equip\",\"drop\":\"Drop\"}}");
    CHECK(LabelsJson(kActUnequip | kActDrop, "Eat") == "{\"labels\":{\"unequip\":\"Remove\",\"drop\":\"Drop\"}}");
    CHECK(LabelsJson(kActUnequip, "Eat") == "{\"labels\":{\"unequip\":\"Remove\"}}");
    CHECK(LabelsJson(0, "Eat") == "{}");
    /* key items, medallion, champion abilities: nothing */
    CHECK(offered(Item(9, "Obj_DungeonClearSeal", 1), none) == 0);
    ItemTags medal = Tags(true, false); medal.warpIcon = Tri::True;
    CHECK(offered(Item(7, "Obj_WarpDLC", 1), medal) == 0);
    ItemTags hero = Tags(false, false); hero.heroSoul = Tri::True;
    CHECK(offered(Item(7, "Obj_HeroSoul_Zora", 1), hero) == 0);
    /* confirm text */
    CHECK_STR(ConfirmText(-1), "You cannot recover any more hearts.");
    CHECK_STR(ConfirmText(14), "You cannot recover any more stamina.");
    CHECK(ConfirmText(10) == nullptr && ConfirmText(2) == nullptr);
    /* menu-open gate; the logged sample pause=1 sub=0 s46=1 popup57=0 confirm60=0 popupMode=20 evt=0 passes (popupMode is no gate term) */
    MenuGateIn gi;
    gi.uiMgr = true; gi.pauseMode = 1; gi.phase = 0; gi.screen46 = true;
    CHECK(MenuActionBlocker(gi) == nullptr);
    MenuGateIn x = gi; x.pauseMode = 2; CHECK_STR(MenuActionBlocker(x), "in_menu");   /* map */
    x = gi; x.pauseMode = 3; CHECK_STR(MenuActionBlocker(x), "in_menu");              /* wheel */
    x = gi; x.pauseMode = 4; CHECK_STR(MenuActionBlocker(x), "in_menu");
    x = gi; x.pauseMode = 0; CHECK_STR(MenuActionBlocker(x), "in_menu");
    for (uint32_t ph : {1u, 2u, 3u, 4u, 5u, 6u, 8u}) { x = gi; x.phase = ph; CHECK_STR(MenuActionBlocker(x), "in_menu"); }   /* only phase 0 passes */
    x = gi; x.screen46 = false; CHECK_STR(MenuActionBlocker(x), "in_menu");
    x = gi; x.popupPresent = true; CHECK_STR(MenuActionBlocker(x), "in_menu");
    x = gi; x.confirmPresent = true; CHECK_STR(MenuActionBlocker(x), "in_menu");
    x = gi; x.eventRunning = true; CHECK_STR(MenuActionBlocker(x), "in_cutscene");
    x = gi; x.uiMgr = false; CHECK_STR(MenuActionBlocker(x), "unknown");
}

static TravelInputs TravelOk() {
    TravelInputs t;
    t.gameplayBlocker = nullptr;
    t.pointKnown = true;
    t.unlocked = Tri::True;
    t.mapGate = true;
    t.hasSlate = Tri::True;
    t.warpProhibited = Tri::False;
    t.uiBit64c31_4 = t.uiBit64c32_5 = false;
    t.sheikPadDemo = t.telescopeDemo = Tri::False;
    t.pairEmpty = true;
    t.worldPaused = false;
    return t;
}

static void TestTravel() {
    TravelInputs t = TravelOk();
    CHECK(TravelPrecheck(t, false).status == nullptr);
    CHECK(TravelPrecheck(t, true).status == nullptr);
    TravelInputs a = t; a.gameplayBlocker = "in_cutscene"; a.unlocked = Tri::False;
    Verdict v = TravelPrecheck(a, false);
    CHECK_STR(v.status, "busy"); CHECK_STR(v.reason, "in_cutscene");
    a = t; a.pointKnown = false;
    v = TravelPrecheck(a, false);
    CHECK_STR(v.status, "error");
    a = t; a.unlocked = Tri::False; a.warpProhibited = Tri::True;
    v = TravelPrecheck(a, false);
    CHECK_STR(v.status, "refused"); CHECK_STR(v.reason, "not_unlocked"); CHECK_STR(v.message, "Not activated yet.");
    CHECK(TravelPrecheck(a, true).status == nullptr ? false : true);   /* point-independent part still sees the prohibition */
    a = t; a.unlocked = Tri::Unknown;
    v = TravelPrecheck(a, false);
    CHECK_STR(v.reason, "unknown");
    a = t; a.mapGate = false; a.hasSlate = Tri::False;
    v = TravelPrecheck(a, false);
    CHECK_STR(v.reason, "not_unlocked"); CHECK_STR(v.message, "You don't have the Sheikah Slate yet.");
    a = t; a.mapGate = false;
    v = TravelPrecheck(a, false);
    CHECK_STR(v.status, "busy");
    a = t; a.warpProhibited = Tri::True;
    v = TravelPrecheck(a, false);
    CHECK_STR(v.reason, "cannot_warp_here"); CHECK_STR(v.message, "You can't travel from here.");
    a = t; a.uiBit64c32_5 = true;
    CHECK_STR(TravelPrecheck(a, false).reason, "cannot_warp_here");
    a = t; a.uiBit64c31_4 = true;
    CHECK_STR(TravelPrecheck(a, true).reason, "cannot_warp_here");
    a = t; a.telescopeDemo = Tri::True;
    v = TravelPrecheck(a, false);
    CHECK_STR(v.reason, "cannot_warp_here"); CHECK_STR(v.message, "Not available yet.");
    a = t; a.sheikPadDemo = Tri::Unknown;
    CHECK_STR(TravelPrecheck(a, false).reason, "unknown");
    a = t; a.pairEmpty = false;
    v = TravelPrecheck(a, false);
    CHECK_STR(v.status, "busy"); CHECK_STR(v.reason, "in_menu");
    CHECK(TravelPrecheck(a, true).status == nullptr);   /* pair state is not part of canWarp */
    a = t; a.worldPaused = true;
    CHECK_STR(TravelPrecheck(a, false).status, "busy");
}

static void TestStale() {
    ItemTracker tr;
    tr.Clear();
    const uint64_t A = 0xA, B = 0xB;
    tr.BeginBuild();
    tr.Observe(A, 3, false, 0, 5);
    tr.Observe(B, 1, false, 0, 5);
    tr.EndBuild();
    CHECK(tr.Find(A)->lastChange == 5);
    /* unchanged in the next push: lastChange stays */
    tr.BeginBuild();
    tr.Observe(A, 3, false, 0, 6);
    tr.Observe(B, 1, true, 0, 6);
    tr.EndBuild();
    CHECK(tr.Find(A)->lastChange == 5);
    CHECK(tr.Find(B)->lastChange == 6);
    /* B gone */
    tr.BeginBuild();
    tr.Observe(A, 2, false, 0, 7);
    tr.EndBuild();
    CHECK(tr.Find(B) == nullptr);
    CHECK(tr.Find(A)->lastChange == 7);
    CHECK(tr.Size() == 1);

    const ItemTracker::Entry* e = tr.Find(A);
    ItemNow now{true, 2, false, 0};
    CHECK(!ItemStale(7, 7, e, now));
    CHECK(!ItemStale(9, 9, e, now));
    CHECK(ItemStale(6, 9, e, now));           /* changed after basedOn */
    CHECK(ItemStale(10, 9, e, now));          /* basedOn in the future */
    CHECK(ItemStale(-1, 9, e, now));
    CHECK(ItemStale(8, 9, nullptr, now));     /* key not in the last state */
    ItemNow gone{false, 0, false, 0};
    CHECK(ItemStale(8, 9, e, gone));
    ItemNow zero{true, 0, false, 0};
    CHECK(ItemStale(8, 9, e, zero));
    ItemNow moved{true, 1, false, 0};         /* changed since the last push */
    CHECK(ItemStale(8, 9, e, moved));
    ItemNow held{true, 2, false, 1};
    CHECK(ItemStale(8, 9, e, held));
    CHECK(!ItemStaleTracked(8, 9, e));
    tr.BeginBuild();
    tr.Observe(A, 0, false, 0, 10);
    tr.EndBuild();
    CHECK(ItemStaleTracked(10, 10, tr.Find(A)));   /* count 0 */

    PointTracker pt;
    pt.Clear();
    pt.Observe(3, false, 4);
    CHECK(!PointStale(4, 4, pt, 3, Tri::False));
    pt.Observe(3, false, 5);
    CHECK(pt.LastChange(3) == 4);
    pt.Observe(3, true, 8);
    CHECK(PointStale(7, 9, pt, 3, Tri::True));
    CHECK(!PointStale(8, 9, pt, 3, Tri::True));
    CHECK(PointStale(8, 9, pt, 3, Tri::False));   /* changed since the last push */
    CHECK(!PointStale(8, 9, pt, 3, Tri::Unknown));
    CHECK(PointStale(10, 9, pt, 3, Tri::True));
    CHECK(!PointStale(1, 9, pt, 7, Tri::True));   /* never pushed */
}

static void TestRates() {
    PlayerRate r;
    PlayerSample s{0, 0, 0, 0, true};
    const uint64_t t100 = 1920000;
    CHECK(r.ShouldPush(s, 0, t100));
    r.Pushed(s, 0);
    PlayerSample m = s;
    m.x = 1.0f;
    CHECK(!r.ShouldPush(m, t100 - 1, t100));   /* at most every 100 ms */
    CHECK(r.ShouldPush(m, t100, t100));
    m = s;
    m.x = 0.4f;                                 /* 0.4 <= 0.5: no */
    CHECK(!r.ShouldPush(m, t100 * 5, t100));
    m.x = 0.3f; m.z = 0.41f;                    /* 0.508 > 0.5 */
    CHECK(r.ShouldPush(m, t100 * 5, t100));
    m = s;
    m.facing = 1;
    CHECK(!r.ShouldPush(m, t100 * 5, t100));
    m.facing = 358;                             /* wraps: 2 degrees */
    CHECK(r.ShouldPush(m, t100 * 5, t100));
    PlayerSample inv = s;
    inv.valid = false;
    CHECK(!r.ShouldPush(inv, t100 * 5, t100));
    r.Reset();
    CHECK(r.ShouldPush(s, 1, t100));

    CHECK(EveryN(0, 6) && EveryN(12, 6) && !EveryN(13, 6));
    CHECK(!EveryN(5, 0));
    CHECK(AngleDiff(359, 1) == 2);
    CHECK(AngleDiff(0, 180) == 180);
    CHECK(AngleDiff(90, 270) == 180);
    CHECK(AngleDiff(10, 350) == 20);
}

static void TestGeometry() {
    CHECK(FacingDeg(0.0f, -1.0f) == 0);    /* forward -z: north */
    CHECK(FacingDeg(1.0f, 0.0f) == 90);    /* +x: east */
    CHECK(FacingDeg(0.0f, 1.0f) == 180);
    CHECK(FacingDeg(-1.0f, 0.0f) == 270);
    CHECK(FacingDeg(0.7071f, -0.7071f) == 45);
    CHECK(FacingDeg(-0.0001f, -1.0f) == 0);   /* 359.99 rounds to 360 -> 0 */
    CHECK(FacingDeg(NAN, 1.0f) == 0);
    double worst = 0;
    for (int i = 0; i < 3600; i++) {
        const double a = (i / 10.0 - 180.0) * M_PI / 180.0;
        for (double r : {0.001, 1.0, 1000.0}) {
            const float y = (float)(std::sin(a) * r), x = (float)(std::cos(a) * r);
            double ref = std::atan2((double)y, (double)x) * 180.0 / M_PI;
            double got = Atan2Deg(y, x);
            double d = std::fabs(got - ref);
            if (d > 180) d = 360 - d;
            if (d > worst) worst = d;
        }
    }
    std::printf("  atan2 worst error %.5f deg\n", worst);
    CHECK(worst < 0.01);

    CHECK_STR(AreaFor("MainField", "MainField"), "overworld");
    CHECK_STR(AreaFor("CDungeon", "Dungeon000"), "shrine");
    CHECK_STR(AreaFor("MainFieldDungeon", "RemainsWind"), "divine_beast");
    CHECK_STR(AreaFor("MainFieldDungeon", "FinalTrial"), "trial");
    CHECK_STR(AreaFor("AocField", "AocField"), "trial");
    CHECK_STR(AreaFor("MainFieldDungeon", "Other"), "trial");
    CHECK(AreaFor("Something", "x") == nullptr);
    CHECK(AreaFor(nullptr, nullptr) == nullptr);
}

static void TestEnvelopes() {
    char buf[512];
    JsonWriter w(buf, sizeof buf);
    Command c{};
    std::strcpy(c.id, "k1-\"2");
    c.hasId = true;
    WriteResult(w, c, "refused", "not_unlocked", "Not activated yet.");
    CHECK_STR(w.Data(), R"({"v":1,"type":"result","id":"k1-\"2","status":"refused","reason":"not_unlocked","message":"Not activated yet."})");
    WriteResult(w, c, "done", nullptr, nullptr);
    CHECK_STR(w.Data(), R"({"v":1,"type":"result","id":"k1-\"2","status":"done"})");
    WriteAck(w, c);
    CHECK_STR(w.Data(), R"({"v":1,"type":"ack","id":"k1-\"2"})");
    WriteLoadingEvent(w, true);
    CHECK_STR(w.Data(), R"({"v":1,"type":"event","kind":"loading","active":true})");
    /* the id round-trips through the parser unchanged */
    char cmd[256];
    std::snprintf(cmd, sizeof cmd, R"({"type":"command","id":"k3-\u0041\\x","action":"eat"})");
    Command p;
    CHECK(ParseCommand(cmd, std::strlen(cmd), &p));
    WriteAck(w, p);
    CHECK_STR(w.Data(), R"({"v":1,"type":"ack","id":"k3-A\\x"})");
}

static bool Seq(const Group& g, std::initializer_list<Op> ops) {
    if (g.n != (int)ops.size()) return false;
    int i = 0;
    for (Op o : ops) if (g.ops[i++] != o) return false;
    return true;
}
static void CheckOneNotify(const Plan& p) {   /* shape only: no notify op exists; groups are 1..6 ops */
    for (int i = 0; i < p.n; i++) CHECK(p.g[i].n >= 1 && p.g[i].n <= 6);
}
static void TestMenuFree() {
    Plan p;
    /* equip: weapon/shield/bow/armor = one group in the game's order; arrows only the pouch call (no notification) */
    for (int type : {0, 1, 3, 4, 5, 6}) {
        BuildPlan(kActEquip, type, false, 1, &p);
        CHECK(p.n == 1);
        CHECK(Seq(p.g[0], {Op::PmdmEquip, Op::ModelEquip, Op::UiRequest}));
        CHECK(p.g[0].checkAction);
        CheckOneNotify(p);
    }
    BuildPlan(kActEquip, 2, false, 1, &p);
    CHECK(p.n == 1 && Seq(p.g[0], {Op::PmdmEquip}));
    BuildPlan(kActEquip, 7, false, 1, &p);
    CHECK(p.n == 0);
    BuildPlan(kActEquip, 8, false, 1, &p);
    CHECK(p.n == 0);
    /* unequip: pouch first, model after */
    for (int type : {0, 1, 3, 4, 5, 6}) {
        BuildPlan(kActUnequip, type, true, 1, &p);
        CHECK(p.n == 1 && Seq(p.g[0], {Op::PmdmUnequip, Op::ModelUnequip, Op::UiRequest}));
    }
    BuildPlan(kActUnequip, 2, true, 1, &p);
    CHECK(p.n == 0);
    /* drop: unequip group first when equipped, trash in its own later frame */
    BuildPlan(kActDrop, 0, true, 1, &p);
    CHECK(p.n == 2 && Seq(p.g[0], {Op::PmdmUnequip, Op::ModelUnequip, Op::UiRequest}) && Seq(p.g[1], {Op::PmdmTrash}));
    CHECK(p.g[1].checkAction && !p.g[1].hold);
    CheckOneNotify(p);
    BuildPlan(kActDrop, 1, false, 1, &p);
    CHECK(p.n == 1 && Seq(p.g[0], {Op::PmdmTrash}));
    BuildPlan(kActDrop, 4, false, 1, &p);   /* armor cannot be dropped */
    CHECK(p.n == 0);
    BuildPlan(kActDrop, 7, false, 1, &p);
    CHECK(p.n == 0);
    /* hold: one unit = pmdm_trash only; no hold mode, no held-set call, no return functions */
    BuildPlan(kActHold, 7, false, 3, &p);
    CHECK(p.n == 3);
    for (int i = 0; i < p.n; i++) CHECK(Seq(p.g[i], {Op::PmdmTrash}) && p.g[i].hold && p.g[i].checkAction == (i == 0));
    CheckOneNotify(p);
    BuildPlan(kActHold, 7, false, 9, &p);
    CHECK(p.n == 5);   /* clipped to 5 units */
    BuildPlan(kActHold, 7, false, 0, &p);
    CHECK(p.n == 1);
    BuildPlan(kActHold, 2, false, 1, &p);
    CHECK(p.n == 0);
    BuildPlan(kActEat, 8, false, 1, &p);
    CHECK(p.n == 0);
    /* every group of every plan is within the array and has at most one notify */
    for (uint32_t a : {kActEquip, kActUnequip, kActDrop, kActHold})
        for (int type = 0; type < 10; type++)
            for (int eq = 0; eq < 2; eq++) { BuildPlan(a, type, eq, 5, &p); CHECK(p.n <= 8); CheckOneNotify(p); }
    /* hold manager required */
    CHECK(ActionNeedsHolder(kActHold, false) && ActionNeedsHolder(kActHold, true));   /* the H == 0 refusal (sender H + 0x198) */
    CHECK(!ActionNeedsHolder(kActEquip, false) && !ActionNeedsHolder(kActUnequip, true) && !ActionNeedsHolder(kActDrop, true) &&
          !ActionNeedsHolder(kActDrop, false) && !ActionNeedsHolder(kActEat, false));
    CHECK_STR(kNoHolderMessage, "The game can't hold items right now.");
    /* model slots */
    CHECK(ModelSlotForType(0) == 0 && ModelSlotForType(3) == 1 && ModelSlotForType(1) == 2 && ModelSlotForType(4) == 3 &&
          ModelSlotForType(5) == 4 && ModelSlotForType(6) == 5 && ModelSlotForType(2) == -1 && ModelSlotForType(7) == -1);
    /* capacity: the game would lose a unit when five slots are full */
    CHECK(HoldUnits(3, 0, 10) == 3);
    CHECK(HoldUnits(3, 3, 10) == 2);
    CHECK(HoldUnits(3, 5, 10) == 0);
    CHECK(HoldUnits(5, 0, 2) == 2);
    CHECK(HoldUnits(1, 4, 1) == 1);
    CHECK(HoldUnits(1, 6, 1) == 0);
    CHECK(HoldUnits(2, 0, 0) == 0);
    CHECK(HoldUnitOk(0, 1, Tri::False));
    CHECK(HoldUnitOk(4, 3, Tri::False));
    CHECK(!HoldUnitOk(5, 3, Tri::False));
    CHECK(!HoldUnitOk(2, 0, Tri::False));
    CHECK(!HoldUnitOk(2, 1, Tri::True));
    CHECK(!HoldUnitOk(2, 1, Tri::Unknown));
    /* stale / refused re-check */
    CHECK(RecheckItem(true, true, true, true, kActEquip | kActDrop, kActEquip) == Recheck::Ok);
    CHECK(RecheckItem(false, true, true, true, kActEquip, kActEquip) == Recheck::Stale);
    CHECK(RecheckItem(true, false, true, true, kActEquip, kActEquip) == Recheck::Stale);   /* moved */
    CHECK(RecheckItem(true, true, false, true, kActEquip, kActEquip) == Recheck::Stale);   /* key changed */
    CHECK(RecheckItem(true, true, true, false, kActEquip, kActEquip) == Recheck::Stale);   /* count/equipped/held changed */
    CHECK(RecheckItem(true, true, true, true, kActDrop, kActEquip) == Recheck::Refused);
    CHECK(RecheckItem(true, true, true, true, 0, kActHold) == Recheck::Refused);
    /* stamina: PlayerInfo + 0xa4 raw / 1000 (408334 -> 1000000 was seen) */
    float w = -1;
    CHECK(StaminaWheels(408334.0f, &w) && std::fabs(w - 408.334f) < 0.01f);
    CHECK(StaminaWheels(1000000.0f, &w) && std::fabs(w - 1000.0f) < 0.001f);
    CHECK(StaminaWheels(0.0f, &w) && w == 0.0f);
    CHECK(!StaminaWheels(-1.0f, &w));
    CHECK(!StaminaWheels(std::nanf(""), &w));
    CHECK(!StaminaWheels(INFINITY, &w));
}

void TestDiscovered() {
    /* s32 > 0 = discovered; 0, negative = not; unreadable = unknown (field omitted) */
    CHECK(DiscoveredFromLocation(true, 1) == Tri::True);
    CHECK(DiscoveredFromLocation(true, 2) == Tri::True);
    CHECK(DiscoveredFromLocation(true, 0) == Tri::False);
    CHECK(DiscoveredFromLocation(true, -1) == Tri::False);
    CHECK(DiscoveredFromLocation(false, 5) == Tri::Unknown);

    /* hash: stable for the same input, changes on a flip and on unknown <-> known */
    Tri d[4] = {Tri::True, Tri::False, Tri::Unknown, Tri::False};
    const uint64_t seed = 0x1234;
    const uint64_t h0 = HashDiscovered(d, 4, seed);
    CHECK(HashDiscovered(d, 4, seed) == h0);
    d[1] = Tri::True;
    const uint64_t h1 = HashDiscovered(d, 4, seed);
    CHECK(h1 != h0);
    d[1] = Tri::False;
    CHECK(HashDiscovered(d, 4, seed) == h0);
    d[2] = Tri::False;
    CHECK(HashDiscovered(d, 4, seed) != h0);
    d[2] = Tri::Unknown;
    d[0] = Tri::Unknown;
    const uint64_t h2 = HashDiscovered(d, 4, seed);
    CHECK(h2 != h0 && h2 != h1);
    CHECK(HashDiscovered(d, 3, seed) != HashDiscovered(d, 4, seed));   /* every point counts */
    CHECK(HashDiscovered(d, 0, seed) == seed);

    /* name rule */
    char n[64];
    CHECK(FoundFlagName("Dungeon000", n, sizeof n)); CHECK_STR(n, "Location_Dungeon000");
    CHECK(FoundFlagName("Dungeon119", n, sizeof n)); CHECK_STR(n, "Location_Dungeon119");
    CHECK(FoundFlagName("Tower01", n, sizeof n)); CHECK_STR(n, "Location_MapTower01");
    CHECK(FoundFlagName("Tower15", n, sizeof n)); CHECK_STR(n, "Location_MapTower15");
    CHECK(FoundFlagName("TamurulHatago_02", n, sizeof n)); CHECK_STR(n, "Location_TamourHatago2");
    CHECK(FoundFlagName("TamourHatago", n, sizeof n)); CHECK_STR(n, "Location_TamourHatago");
    CHECK(FoundFlagName("Hateno", n, sizeof n)); CHECK_STR(n, "Location_Hateno");
    CHECK(FoundFlagName("RemainsWind", n, sizeof n)); CHECK_STR(n, "Location_RemainsWind");
    CHECK(FoundFlagName("RemainsWind@Clear_RemainsWind", n, sizeof n)); CHECK_STR(n, "Location_RemainsWind");
    CHECK(FoundFlagName("Towers", n, sizeof n)); CHECK_STR(n, "Location_Towers");   /* only TowerNN is special */
    CHECK(!FoundFlagName("", n, sizeof n));
    CHECK(!FoundFlagName("@x", n, sizeof n));
    CHECK(!FoundFlagName(nullptr, n, sizeof n));
    char tiny[14];
    CHECK(!FoundFlagName("Dungeon000", tiny, sizeof tiny));   /* does not fit: false, never overruns */
    CHECK(FoundFlagName("Mine", tiny, sizeof tiny)); CHECK_STR(tiny, "Location_Mine");

    /* change watcher: first read is a baseline, an unreadable flag keeps its value */
    LocWatch lw;
    lw.Clear();
    int32_t old = -9;
    CHECK(!lw.Observe(3, true, 0, &old));
    CHECK(!lw.Observe(3, true, 0, &old));
    CHECK(lw.Observe(3, true, 1, &old) && old == 0);
    CHECK(!lw.Observe(3, false, 7, &old));
    CHECK(!lw.Observe(3, true, 1, &old));
    CHECK(lw.Observe(3, true, 2, &old) && old == 1);
    CHECK(!lw.Observe(4, true, 5, &old));   /* other flags are independent */
    CHECK(!lw.Observe(-1, true, 5, &old));
    CHECK(!lw.Observe(LocWatch::kMax, true, 5, &old));
}

static void TestTrigger() {
    /* which actions trigger */
    CHECK(ActionNeedsTrigger(kActEquip, 0, false) && ActionNeedsTrigger(kActEquip, 1, false) && ActionNeedsTrigger(kActEquip, 5, false));
    CHECK(!ActionNeedsTrigger(kActEquip, 2, false));   /* arrows: no model */
    CHECK(ActionNeedsTrigger(kActUnequip, 3, true) && ActionNeedsTrigger(kActHold, 7, false));
    CHECK(ActionNeedsTrigger(kActDrop, 0, true) && !ActionNeedsTrigger(kActDrop, 0, false) && !ActionNeedsTrigger(kActEat, 7, false));
    /* preconditions: every one blocks, Unknown never passes */
    TriggerInputs in;
    in.pauseMode = 0; in.worldPaused = false; in.gameplay = true;
    in.wlock = in.busyDrop = in.busyHold = in.ms = in.s11 = Tri::False;
    CHECK(TriggerReady(in));
    { TriggerInputs x = in; x.pauseMode = 1; CHECK(!TriggerReady(x)); }
    { TriggerInputs x = in; x.worldPaused = true; CHECK(!TriggerReady(x)); }
    { TriggerInputs x = in; x.gameplay = false; CHECK(!TriggerReady(x)); }
    { TriggerInputs x = in; x.wlock = Tri::True; CHECK(!TriggerReady(x)); }
    { TriggerInputs x = in; x.busyDrop = Tri::True; CHECK(!TriggerReady(x)); }
    { TriggerInputs x = in; x.busyHold = Tri::True; CHECK(!TriggerReady(x)); }
    { TriggerInputs x = in; x.ms = Tri::True; CHECK(!TriggerReady(x)); }
    { TriggerInputs x = in; x.s11 = Tri::True; CHECK(!TriggerReady(x)); }
    { TriggerInputs x = in; x.s11 = Tri::Unknown; CHECK(!TriggerReady(x)); }
    { TriggerInputs x = in; x.otherAction = true; CHECK(!TriggerReady(x)); }
    using D = Trigger::Do;
    using O = Trigger::Outcome;
    auto mk = [](uint64_t f, uint64_t ms, bool ready, bool loaded, bool ver) { return Trigger::In{f, ms, ready, loaded, ver}; };
    /* equip: nothing on the frame of the last model call, send one frame later, no consumer when slots emptied */
    Trigger t;
    t.Begin(false, 10, 1000);
    CHECK(t.Active() && t.Step(mk(10, 1000, true, false, false)) == D::None);
    CHECK(t.Step(mk(11, 1016, true, false, false)) == D::SendClosed && t.Sent());
    CHECK(t.Step(mk(12, 1500, true, true, false)) == D::None);          /* before the 1 s */
    CHECK(t.Step(mk(70, 2030, true, false, true)) == D::Finish && t.Result() == O::Verified && !t.ConsumerCalled() && !t.Active());
    /* slot still loaded after 1 s: consumer once, then verify */
    t.Begin(false, 10, 1000);
    t.Step(mk(11, 1016, true, false, false));
    CHECK(t.Step(mk(70, 2030, true, true, false)) == D::CallConsumer && t.ConsumerCalled());
    CHECK(t.Step(mk(71, 2100, true, true, false)) == D::None);
    CHECK(t.Step(mk(140, 3100, true, false, true)) == D::Finish && t.Result() == O::Verified);
    /* consumer never twice; unverified after it = shows later */
    t.Begin(false, 10, 1000);
    t.Step(mk(11, 1016, true, false, false));
    t.Step(mk(70, 2030, true, true, false));
    CHECK(t.Step(mk(140, 3100, true, true, false)) == D::Finish && t.Result() == O::ShowsLater);
    /* consumer waits for the preconditions, gives up after 2 s */
    t.Begin(false, 10, 1000);
    t.Step(mk(11, 1016, true, false, false));
    CHECK(t.Step(mk(70, 2030, false, true, false)) == D::None);
    CHECK(t.Step(mk(200, 3100, false, true, false)) == D::None);
    CHECK(t.Step(mk(300, 4100, false, true, false)) == D::Finish && t.Result() == O::ShowsLater && !t.ConsumerCalled());
    /* step 1 preconditions never met: done after 2 s with the "shows later" message, nothing sent */
    t.Begin(false, 10, 1000);
    CHECK(t.Step(mk(11, 1016, false, false, false)) == D::None);
    CHECK(t.Step(mk(50, 2900, false, false, false)) == D::None);
    CHECK(t.Step(mk(90, 3100, false, false, false)) == D::Finish && t.Result() == O::ShowsLater && !t.Sent());
    /* hold: one 0xd9a67c call after the last unit, verified within 1 s, never repeated */
    auto mh = [](uint64_t f, uint64_t ms, bool ready, bool verified) { return Trigger::In{f, ms, ready, false, verified}; };
    t.Begin(true, 10, 1000);
    CHECK(t.Step(mh(10, 1000, true, false)) == D::None);                       /* the frame of the last unit: wait */
    CHECK(t.Step(mh(11, 1016, true, false)) == D::SendHold && t.Sent());
    CHECK(t.Step(mh(12, 1033, true, false)) == D::None);                       /* no resend while waiting */
    CHECK(t.Step(mh(40, 1500, true, true)) == D::Finish && t.Result() == O::Verified && !t.ConsumerCalled());
    CHECK(t.Step(mh(41, 1600, true, false)) == D::None);                       /* done stays done */
    t.Begin(true, 10, 1000);
    t.Step(mh(11, 1016, true, false));
    CHECK(t.Step(mh(40, 1500, true, false)) == D::None);
    CHECK(t.Step(mh(80, 2020, true, false)) == D::Finish && t.Result() == O::HoldNotStarted && !t.ConsumerCalled());
    t.Begin(true, 10, 1000);
    t.Step(mh(11, 1016, false, false));
    CHECK(t.Step(mh(200, 3100, false, false)) == D::Finish && t.Result() == O::HoldNeedsMenu && !t.Sent());
    CHECK(t.Step(mh(201, 3200, true, false)) == D::None);
    /* hold spawn preconditions */
    HoldSpawnInputs h;
    h.pauseMode = 0; h.gameplay = true; h.player = true; h.heldMgr = true; h.holdxClear = Tri::True; h.busyHold = Tri::False;
    CHECK(HoldSpawnReady(h));
    { HoldSpawnInputs x = h; x.pauseMode = 1; CHECK(!HoldSpawnReady(x)); }
    { HoldSpawnInputs x = h; x.gameplay = false; CHECK(!HoldSpawnReady(x)); }
    { HoldSpawnInputs x = h; x.player = false; CHECK(!HoldSpawnReady(x)); }
    { HoldSpawnInputs x = h; x.heldMgr = false; CHECK(!HoldSpawnReady(x)); }
    { HoldSpawnInputs x = h; x.holdxClear = Tri::False; CHECK(!HoldSpawnReady(x)); }     /* HOLDX set: the unit would be lost */
    { HoldSpawnInputs x = h; x.holdxClear = Tri::Unknown; CHECK(!HoldSpawnReady(x)); }
    { HoldSpawnInputs x = h; x.busyHold = Tri::True; CHECK(!HoldSpawnReady(x)); }
    { HoldSpawnInputs x = h; x.busyHold = Tri::Unknown; CHECK(!HoldSpawnReady(x)); }
}

static void TestSplitHearts() {
    HeartsSplit s{};
    /* no extra hearts: nothing changes */
    CHECK(SplitHearts(40, 52, 0, &s) && s.hearts == 40 && s.heartsMax == 52 && s.extraHearts == 0);
    CHECK(SplitHearts(52, 52, 0, &s) && s.hearts == 52 && s.heartsMax == 52 && s.extraHearts == 0);
    /* 13 containers + 3 yellow, full */
    CHECK(SplitHearts(64, 64, 12, &s) && s.hearts == 52 && s.heartsMax == 52 && s.extraHearts == 12);
    /* after a hit of 1 heart: yellow went first */
    CHECK(SplitHearts(60, 60, 8, &s) && s.hearts == 52 && s.heartsMax == 52 && s.extraHearts == 8);
    /* damage past the yellow hearts */
    CHECK(SplitHearts(44, 52, 0, &s) && s.hearts == 44 && s.heartsMax == 52 && s.extraHearts == 0);
    /* e not a multiple of 4 (partial yellow heart) */
    CHECK(SplitHearts(55, 55, 3, &s) && s.hearts == 52 && s.heartsMax == 52 && s.extraHearts == 3);
    /* clamps: E < 0 -> 0, E > total -> total, life above total / below 0 */
    CHECK(SplitHearts(20, 52, -5, &s) && s.hearts == 20 && s.heartsMax == 52 && s.extraHearts == 0);
    CHECK(SplitHearts(8, 8, 99, &s) && s.hearts == 0 && s.heartsMax == 0 && s.extraHearts == 8);
    CHECK(SplitHearts(70, 64, 12, &s) && s.hearts == 52 && s.heartsMax == 52 && s.extraHearts == 12);
    CHECK(SplitHearts(-3, 52, 0, &s) && s.hearts == -3 && s.heartsMax == 52 && s.extraHearts == 0);
    /* total < 0 = failed: the output is untouched */
    s = HeartsSplit{7, 8, 9};
    CHECK(!SplitHearts(10, -1, 4, &s) && s.hearts == 7 && s.heartsMax == 8 && s.extraHearts == 9);
    /* failed read of the extra value: the caller never calls SplitHearts; the status keeps the raw values and no extraHearts key (main.cpp) */
}

static void TestMenuOpenPlans() {
    /* equip / unequip / drop of an equipped weapon use the Menu* ops; eat has no sound group; arrows have no menu plan */
    Plan p;
    BuildPlan(kActEquip, 0, false, 1, &p, EatKind::Raw7, EatConfirms{}, true);
    CHECK(p.n == 1 && p.g[0].n == 2 && p.g[0].ops[0] == Op::MenuEquip && p.g[0].ops[1] == Op::UiRequest);
    BuildPlan(kActEquip, 5, false, 1, &p, EatKind::Raw7, EatConfirms{}, true);
    CHECK(p.n == 1 && p.g[0].ops[0] == Op::MenuEquip);
    BuildPlan(kActEquip, 2, false, 1, &p, EatKind::Raw7, EatConfirms{}, true);
    CHECK(p.n == 0);
    BuildPlan(kActEquip, 2, false, 1, &p);   /* menu closed: unchanged */
    CHECK(p.n == 1 && p.g[0].ops[0] == Op::PmdmEquip);
    BuildPlan(kActUnequip, 4, true, 1, &p, EatKind::Raw7, EatConfirms{}, true);
    CHECK(p.n == 1 && p.g[0].ops[0] == Op::MenuUnequip);
    BuildPlan(kActDrop, 0, true, 1, &p, EatKind::Raw7, EatConfirms{}, true);
    CHECK(p.n == 2 && p.g[0].ops[0] == Op::MenuUnequip && p.g[1].n == 1 && p.g[1].ops[0] == Op::PmdmTrash);
    BuildPlan(kActDrop, 0, false, 1, &p, EatKind::Raw7, EatConfirms{}, true);
    CHECK(p.n == 1 && p.g[0].ops[0] == Op::PmdmTrash);
    BuildPlan(kActDrop, 0, true, 1, &p);   /* menu closed: unchanged */
    CHECK(p.n == 2 && p.g[0].ops[0] == Op::PmdmUnequip && p.g[0].ops[1] == Op::ModelUnequip);
    BuildPlan(kActHold, 7, false, 3, &p, EatKind::Raw7, EatConfirms{}, true);
    CHECK(p.n == 3 && p.g[0].ops[0] == Op::PmdmTrash && p.g[2].ops[0] == Op::PmdmTrash);
    BuildPlan(kActEat, 7, false, 1, &p, EatKind::Raw7, EatConfirms{}, true);
    CHECK(p.n == 1 && p.g[0].ops[3] == Op::PouchUse);
    EatConfirms sound;
    sound.sound = true;
    BuildPlan(kActEat, 8, false, 1, &p, EatKind::Cooked, sound, false);
    const int withSound = p.n;
    BuildPlan(kActEat, 8, false, 1, &p, EatKind::Cooked, sound, true);
    CHECK(p.n == withSound - 1 || withSound == 0);   /* the sound group is not planned with the menu open */
    for (int i = 0; i < p.n; i++) CHECK(p.g[i].ops[0] != Op::EatSound);
}

static void TestMenuPathChoice() {
    CHECK(MenuPathVisible(2, 2, 2, 0.0f, true));
    CHECK(MenuPathVisible(2, 2, 2, 0.09f, true) && MenuPathVisible(2, 2, 2, -0.09f, true));
    CHECK(!MenuPathVisible(2, 2, 2, 0.1f, true));          /* slide not finished */
    CHECK(!MenuPathVisible(2, 2, 2, 0.0f / 0.0f, true));   /* unreadable offset */
    CHECK(!MenuPathVisible(2, 2, 3, 0.0f, true));          /* target != center: a tab change is running */
    CHECK(!MenuPathVisible(3, 2, 2, 0.0f, true));          /* the item is on another tab: silent path, never page */
    CHECK(!MenuPathVisible(2, 2, 2, 0.0f, false));         /* cell not on screen */
}

static void TestMapEntries() {
    char b[24];
    PinIconName(37, b, sizeof b); CHECK_STR(b, "red");
    PinIconName(41, b, sizeof b); CHECK_STR(b, "purple");
    PinIconName(27, b, sizeof b); CHECK_STR(b, "stamp_0");
    PinIconName(36, b, sizeof b); CHECK_STR(b, "stamp_9");
    PinIconName(5, b, sizeof b); CHECK_STR(b, "pin");
    /* map menu slot table */
    for (int k = 27; k <= 32; k++) CHECK(PinSlotForKind(k) == k - 27);
    for (int k = 37; k <= 41; k++) CHECK(PinSlotForKind(k) == 6 + (k - 37));
    for (int k = 33; k <= 35; k++) CHECK(PinSlotForKind(k) == 11 + (k - 33));
    CHECK(PinSlotForKind(36) == -1 && PinSlotForKind(26) == -1 && PinSlotForKind(42) == -1);
    int32_t kind = 0;
    CHECK(PinRequestFromIcon("pin", &kind) == PinReq::AnyPin);
    CHECK(PinRequestFromIcon("blue", &kind) == PinReq::Kind && kind == 38);
    CHECK(PinRequestFromIcon("stamp_3", &kind) == PinReq::Kind && kind == 30);
    CHECK(PinRequestFromIcon("stamp_9", &kind) == PinReq::Kind && kind == 36);
    CHECK(PinRequestFromIcon("stamp_10", &kind) == PinReq::Bad && PinRequestFromIcon("star", &kind) == PinReq::Bad && PinRequestFromIcon("", &kind) == PinReq::Bad);
    CHECK(PinRequestFromIcon(nullptr, &kind) == PinReq::Bad);
    bool used[5] = {true, true, false, true, false};
    CHECK(FirstFreePinColor(used) == 2);
    bool all[5] = {true, true, true, true, true};
    CHECK(FirstFreePinColor(all) == -1);
    char id[64];
    MapEntryId(id, sizeof id, "death", -1, 123.4f, -56.6f); CHECK_STR(id, "death:123:-57");
    MapEntryId(id, sizeof id, "guide", 3, -10.5f, 20.4f); CHECK_STR(id, "guide:3:-11:20");
    MapEntryId(id, sizeof id, "medallion", 0, 0.0f, 0.0f); CHECK_STR(id, "medallion:0:0:0");
    MapEntryId(id, sizeof id, "pin:37", -1, 1.0f, 2.0f); CHECK_STR(id, "pin:37:1:2");
    /* command arguments */
    Command c;
    const char* j1 = "{\"type\":\"command\",\"id\":\"c1\",\"action\":\"pin_place\",\"basedOn\":1,\"args\":{\"x\":-1234.56,\"z\":78e1,\"icon\":\"stamp_2\"}}";
    CHECK(ParseCommand(j1, strlen(j1), &c) && c.hasX && c.hasZ && c.hasIcon && !c.hasPin);
    CHECK(c.x < -1234.55 && c.x > -1234.57 && c.z > 779.9 && c.z < 780.1);
    CHECK_STR(c.icon, "stamp_2");
    const char* j2 = "{\"type\":\"command\",\"id\":\"c2\",\"action\":\"pin_remove\",\"args\":{\"pin\":\"pin:37:100:-200\"}}";
    CHECK(ParseCommand(j2, strlen(j2), &c) && c.hasPin && !c.hasX && !c.hasIcon);
    CHECK_STR(c.pin, "pin:37:100:-200");
    const char* j3 = "{\"type\":\"command\",\"action\":\"pin_place\",\"args\":{\"x\":\"a\",\"z\":5}}";
    CHECK(ParseCommand(j3, strlen(j3), &c) && !c.hasX && c.hasZ);
}

static void TestCellHelpers() {
    const int32_t slots[5] = {3, -1, 7, 7, 0};
    CHECK(FindCellIndex(slots, 5, 7) == 2);   /* first match */
    CHECK(FindCellIndex(slots, 5, 0) == 4);
    CHECK(FindCellIndex(slots, 5, -1) == 1);
    CHECK(FindCellIndex(slots, 5, 9) == -1);
    CHECK(FindCellIndex(slots, 0, 3) == -1);
    const uint32_t tabs[3] = {2, 3, 4};
    const bool present[3] = {true, false, true};
    CHECK(PanelIndexForTab(tabs, present, 3, 2) == 0);
    CHECK(PanelIndexForTab(tabs, present, 3, 3) == -1);   /* a null panel never matches */
    CHECK(PanelIndexForTab(tabs, present, 3, 4) == 2);
    CHECK(PanelIndexForTab(tabs, present, 3, 9) == -1);
}

static botw_points::Table g_tbl;
static bool LoadTable(const std::string& msg, const char** why) {
    return botw_points::ParseTable(msg.data(), msg.size(), &g_tbl, why);
}
static void TestPointsTable() {
    using namespace botw_points;
    const char* why = nullptr;
    const std::string rows = "P,Dungeon000,0,Open_Dungeon000,Clear_Dungeon000,MainField/H-4,StartPos_A,Location_Dungeon000;"
                             "P,Tower01,1,MapTower_01,,MainField/E-5,StartPos_B,;"
                             "E,Village_1,Location_Village_1;E,Remains@Pos_2,Location_Remains";
    std::string msg = "{\"format\":1,\"rows\":\"" + rows + "\",\"schema\":\"botw/1\",\"type\":\"points.table\",\"v\":1}";
    CHECK(IsTableMessage(msg.data(), msg.size()));
    CHECK(LoadTable(msg, &why));
    CHECK_STR(why, "ok");
    CHECK(g_tbl.count == 2 && g_tbl.extraCount == 2);
    CHECK_STR(g_tbl.points[0].id, "Dungeon000");
    CHECK(g_tbl.points[0].kind == Kind::Shrine);
    CHECK_STR(g_tbl.points[0].clearFlag, "Clear_Dungeon000");
    CHECK_STR(g_tbl.points[0].warpMap, "MainField/H-4");
    CHECK_STR(g_tbl.points[0].foundFlag, "Location_Dungeon000");
    CHECK(g_tbl.points[1].kind == Kind::Tower);
    CHECK(g_tbl.points[1].clearFlag == nullptr);
    CHECK(g_tbl.points[1].foundFlag == nullptr);
    CHECK_STR(g_tbl.points[1].warpPos, "StartPos_B");
    CHECK_STR(g_tbl.extra[1].id, "Remains@Pos_2");
    CHECK_STR(g_tbl.extra[1].foundFlag, "Location_Remains");

    /* all or nothing */
    const auto bad = [&](const std::string& r, const char* want) {
        const std::string m = "{\"format\":1,\"rows\":\"" + r + "\",\"type\":\"points.table\",\"v\":1}";
        const char* w = nullptr;
        CHECK(!LoadTable(m, &w));
        CHECK(g_tbl.count == 0 && g_tbl.extraCount == 0);
        CHECK_STR(w, want);
    };
    bad(rows + ";P,X,2,a,,b,c,", "bad kind");
    bad(rows + ";P,X,0,,,b,c,", "empty field");
    bad(rows + ";Q,X", "bad row");
    bad(rows + ";E,X", "bad row");
    bad("P,Dungeon 1,0,a,,b,c,", "unexpected character");
    bad("P,D\\\\1,0,a,,b,c,", "unexpected character");
    bad("", "no points");
    bad(rows + ";;", "bad row");
    std::string many;
    for (int i = 0; i <= kMaxPoints; i++) many += (i ? ";" : "") + std::string("P,D,0,a,,b,c,");
    bad(many, "too many points");
    std::string big(kPoolSize, 'a');
    bad("P," + big + ",0,a,,b,c,", "table too large");
    const std::string other = "{\"format\":2,\"rows\":\"" + rows + "\",\"type\":\"points.table\",\"v\":1}";
    CHECK(!LoadTable(other, &why));
    CHECK_STR(why, "unknown format");
    const std::string open = "{\"format\":1,\"rows\":\"" + rows;
    CHECK(!LoadTable(open + ",\"type\":\"points.table\"", &why));   /* the rows string never closes */
    const std::string cmd = "{\"v\":1,\"type\":\"command\",\"id\":\"c-1\",\"action\":\"travel\",\"note\":\"\\\"type\\\":\\\"points.table\\\"\"}";
    CHECK(!IsTableMessage(cmd.data(), cmd.size()));
}

static void TestCodeHash() {
    /* FNV-1a 64 over the words' little-endian bytes (made-up words; the module keeps only such hashes of game code) */
    const uint32_t w[2] = {0x11223344u, 0x55667788u};
    CHECK(CodeHash(w, 2) == 0x532e4449aed56475ull);
    CHECK(CodeHash(w, 1) == 0x3c1b247411d7b2b5ull);
    CHECK(CodeHash(w, 0) == 0xcbf29ce484222325ull);
    const uint32_t flipped[2] = {0x11223344u, 0x55667789u};
    CHECK(CodeHash(flipped, 2) != CodeHash(w, 2));
}

int main() {
    TestDiscovered();
    TestJson();
    TestParse();
    TestKeys();
    TestActions();
    TestGameplay();
    TestMenuTracker();
    TestLoadTracker();
    TestEatConditions();
    TestTagRules();
    TestEatOff();
    TestEatCandidates();
    TestFoodEffect();
    TestEatVerifyAndConfirm();
    TestEatSetterRules();
    TestEatDerivedFields();
    TestSplitHearts();
    TestMenuOpenPlans();
    TestCellHelpers();
    TestMapEntries();
    TestMenuPathChoice();
    TestLabelsAndMenuGate();
    TestTravel();
    TestStale();
    TestRates();
    TestGeometry();
    TestEnvelopes();
    TestMenuFree();
    TestTrigger();
    TestPointsTable();
    TestCodeHash();
    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
