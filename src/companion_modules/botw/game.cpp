// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* BotW 1.9.0 companion module: game memory reads and game function calls. Device only. */
#include "lib.hpp"
#include "game.hpp"

namespace botwcmp::game {

namespace {
uintptr_t g_base = 0;

struct Region {
    uintptr_t start, end;
    uint32_t perm;
};
Region g_cache[8];
int g_cacheN = 0, g_cacheNext = 0;

bool Lookup(uintptr_t addr, size_t len, uint32_t need) {
    if (addr < 0x10000 || addr >= (1ull << 39) || addr + len < addr) return false;
    for (int i = 0; i < g_cacheN; i++) {
        const Region& r = g_cache[i];
        if (addr >= r.start && addr + len <= r.end) return (r.perm & need) == need;
    }
    MemoryInfo mi{};
    u32 pi = 0;
    if (R_FAILED(svcQueryMemory(&mi, &pi, addr))) return false;
    if (mi.type == MemType_Unmapped) return false;
    Region r{mi.addr, mi.addr + mi.size, mi.perm};
    g_cache[g_cacheNext] = r;
    g_cacheNext = (g_cacheNext + 1) % 8;
    if (g_cacheN < 8) g_cacheN++;
    return addr + len <= r.end && (r.perm & need) == need;
}

/* Game function pointer at base + off. */
template <typename F> F Fn(uintptr_t o) { return reinterpret_cast<F>(g_base + o); }

/* The 16-byte name object the game builds for flag lookups (4, H). */
struct NameArg {
    uintptr_t vt;
    const char* str;
};
bool MakeName(const char* name, NameArg& n) {
    const uintptr_t slot = Ptr(g_base + off::SafeStringVtableSlot);
    if (!slot) return false;
    n.vt = slot + 0x10;
    n.str = name;
    return true;
}
bool Store(const Objects& o, uintptr_t& store, uint32_t& perm) {
    if (!o.gdt) return false;
    const uintptr_t p1 = Ptr(o.gdt + 0xbe0);
    if (!p1) return false;
    store = Ptr(p1);
    if (!store) return false;
    uint8_t pb = 0;
    if (!Rd<uint8_t>(o.gdt + 0xbe8, pb)) return false;
    perm = pb;
    return true;
}
}  // namespace

void SetBase(uintptr_t b) { g_base = b; }
uintptr_t Base() { return g_base; }
void NewFrame() { g_cacheN = 0; g_cacheNext = 0; }
bool Readable(uintptr_t a, size_t n) { return Lookup(a, n, Perm_R); }
bool Writable(uintptr_t a, size_t n) { return Lookup(a, n, Perm_R | Perm_W); }
uintptr_t Ptr(uintptr_t a) { return RdOr<uint64_t>(a, 0); }
uintptr_t Global(uintptr_t o) { return Ptr(g_base + o); }
uintptr_t ActorInfoObject() {
    const uintptr_t slot = Global(off::ActorInfoSlot);   /* pointer to a variable, not the object */
    return slot ? Ptr(slot) : 0;
}

bool ReadCStr(uintptr_t a, char* out, size_t cap) {
    if (!cap) return false;
    out[0] = 0;
    if (!a) return false;
    size_t n = 0;
    while (n + 1 < cap) {
        if (!Readable(a + n, 1)) { out[n] = 0; return false; }
        const char c = *reinterpret_cast<const volatile char*>(a + n);
        if (!c) break;
        out[n++] = c;
    }
    out[n] = 0;
    return true;
}

static const uint8_t kBuildId[16] = {0xCD, 0x57, 0xB2, 0x3F, 0xA4, 0xBB, 0xAD, 0x65,
                                     0x80, 0x3D, 0x97, 0x88, 0xC0, 0x18, 0x21, 0xEE};
bool BuildIdMatches() {
    const uintptr_t a = g_base + off::BuildIdBytes;
    if (!Readable(a, 16)) return false;
    const volatile uint8_t* p = reinterpret_cast<const volatile uint8_t*>(a);
    for (int i = 0; i < 16; i++)
        if (p[i] != kBuildId[i]) return false;
    return true;
}
bool BlTargets(uintptr_t callOff, uintptr_t targetOff) {
    uint32_t insn = 0;
    if (!Rd<uint32_t>(g_base + callOff, insn)) return false;
    if ((insn & 0xFC000000u) != 0x94000000u) return false;
    int64_t imm = (int64_t)(insn & 0x03FFFFFFu);
    if (imm & 0x02000000) imm -= 0x04000000;
    return (uintptr_t)((int64_t)callOff + imm * 4) == targetOff;
}

void ReadObjects(Objects& o) {
    o.gdt = Global(off::GameDataManager);
    o.playerInfo = Global(off::PlayerInfoHolder);
    o.player = o.playerInfo ? Ptr(o.playerInfo + 0x60) : 0;
    o.pmdm = Global(off::Pmdm);
    o.ui = Global(off::UiManager);
    o.screenMgr = Global(off::ScreenManager);
    o.evt = Global(off::EventManager);
    o.mapIcon = Global(off::MapIconManager);
    o.actorInfo = ActorInfoObject();
    o.holdMgr = Global(off::PausePreviewManagerH);
    o.runState = 0xFFFFFFFFu;
    Rd<uint32_t>(g_base + off::RunStateWord, o.runState);
}

uintptr_t Screen(const Objects& o, uint32_t type) {
    if (!o.screenMgr) return 0;
    uint32_t count = 0;
    if (!Rd<uint32_t>(o.screenMgr + 0x28, count) || type >= count) return 0;
    const uintptr_t arr = Ptr(o.screenMgr + 0x30);
    return arr ? Ptr(arr + 8ull * type) : 0;
}

static bool UiGate(const Objects& o, uintptr_t fnOff) {
    if (!o.ui) return false;
    const uint32_t r = Fn<uint32_t (*)(uintptr_t, uint32_t)>(fnOff)(o.ui, 0);
    return (r & 1) != 0;
}
bool MenuGate(const Objects& o) { return UiGate(o, off::UiMenuGate); }
bool InvGate(const Objects& o) { return UiGate(o, off::InventoryMayOpenGate); }
bool MapGate(const Objects& o) { return UiGate(o, off::MapMayOpenGate); }
uint32_t PauseMode(const Objects& o) { return o.ui ? RdOr<uint32_t>(o.ui + 0x64c24, 0xFFFFFFFFu) : 0xFFFFFFFFu; }
uint32_t SubState(const Objects& o) { return o.ui ? RdOr<uint32_t>(o.ui + 0x64c2c, 0xFFFFFFFFu) : 0xFFFFFFFFu; }
uint32_t WorldPaused() { return RdOr<uint32_t>(g_base + off::WorldPausedWord, 1); }

GameplayInputs Gameplay(const Objects& o) {
    GameplayInputs in;
    in.playerInfo = o.playerInfo != 0;
    in.playerActor = o.player != 0;
    in.evtMgr = o.evt != 0;
    if (o.evt) {
        uint64_t ev = 1;
        uint8_t lb = 1;
        in.eventRunning = !Rd<uint64_t>(o.evt + 0x1d2b8, ev) || ev != 0;
        in.eventLockBit = !Rd<uint8_t>(o.evt + 0x1d2f5, lb) || (lb & 1);
    }
    in.uiMgr = o.ui != 0;
    in.pauseMode = PauseMode(o);
    in.subState = SubState(o);
    /* check 5 (the gate call) is made by the caller, only when GateMayRun */
    return in;
}
bool PlayerPos(const Objects& o, float* x, float* y, float* z) {
    if (!o.player) return false;
    float a = 0, b = 0, c = 0;
    if (!Rd<float>(o.player + 0x3a4, a) || !Rd<float>(o.player + 0x3b4, b) || !Rd<float>(o.player + 0x3c4, c)) return false;
    if (!(a - a == 0) || !(b - b == 0) || !(c - c == 0)) return false;   /* NaN / inf */
    *x = a; *y = b; *z = c;
    return true;
}

/* ---- flags ---- */
bool FlagBool(const Objects& o, const char* name, bool* out) {
    uintptr_t store; uint32_t perm; NameArg n;
    if (!Store(o, store, perm) || !MakeName(name, n)) return false;
    uint8_t v = 0;
    const uint32_t r = Fn<uint32_t (*)(uintptr_t, uint8_t*, const NameArg*, uint32_t)>(off::FlagGetBool)(store, &v, &n, perm);
    if (!(r & 1)) return false;
    *out = v != 0;
    return true;
}
bool FlagS32(const Objects& o, const char* name, int32_t* out) {
    uintptr_t store; uint32_t perm; NameArg n;
    if (!Store(o, store, perm) || !MakeName(name, n)) return false;
    int32_t v = 0;
    const uint32_t r = Fn<uint32_t (*)(uintptr_t, int32_t*, const NameArg*, uint32_t)>(off::FlagGetS32)(store, &v, &n, perm);
    if (!(r & 1)) return false;
    *out = v;
    return true;
}
bool FlagF32(const Objects& o, const char* name, float* out) {
    uintptr_t store; uint32_t perm; NameArg n;
    if (!Store(o, store, perm) || !MakeName(name, n)) return false;
    float v = 0;
    const uint32_t r = Fn<uint32_t (*)(uintptr_t, float*, const NameArg*, uint32_t)>(off::FlagGetF32)(store, &v, &n, perm);
    if (!(r & 1)) return false;
    *out = v;
    return true;
}
bool FlagS32Elem(const Objects& o, const char* name, int32_t idx, int32_t* out) {
    uintptr_t store; uint32_t perm; NameArg n;
    if (!Store(o, store, perm) || !MakeName(name, n)) return false;
    int32_t v = 0;
    const uint32_t r = Fn<uint32_t (*)(uintptr_t, int32_t*, const NameArg*, int32_t, uint32_t)>(off::FlagGetS32Array)(
        store, &v, &n, idx, perm);
    if (!(r & 1)) return false;
    *out = v;
    return true;
}
bool FlagVec3Elem(const Objects& o, uint32_t arrayIndex, int32_t idx, float out[3]) {
    uintptr_t store; uint32_t perm;
    if (!Store(o, store, perm)) return false;
    float v[3] = {0, 0, 0};
    const uint32_t r = Fn<uint32_t (*)(uintptr_t, float*, uint32_t, int32_t, uint32_t)>(off::FlagGetVec3ArrayElement)(
        store, v, arrayIndex, idx, perm);
    if (!(r & 1)) return false;
    out[0] = v[0]; out[1] = v[1]; out[2] = v[2];
    return true;
}
Tri FlagTri(const Objects& o, const char* name) {
    bool v = false;
    return FlagBool(o, name, &v) ? (v ? Tri::True : Tri::False) : Tri::Unknown;
}

/* ---- gates and tags ---- */
bool CallBoolNoArgs(uintptr_t fnOff, bool* out) {
    *out = (Fn<uint32_t (*)()>(fnOff)() & 1) != 0;
    return true;
}
bool CallBool1(uintptr_t fnOff, uintptr_t a0, bool* out) {
    *out = (Fn<uint32_t (*)(uintptr_t)>(fnOff)(a0) & 1) != 0;
    return true;
}

void ReadHeld(const Objects& o, uintptr_t out[5], uint8_t b8[5], uint8_t b9[5]) {
    for (int i = 0; i < 5; i++) {
        out[i] = 0; b8[i] = 0; b9[i] = 0;
        if (!o.pmdm) continue;
        const uintptr_t s = o.pmdm + 0x444a0 + 16ull * i;
        out[i] = Ptr(s);
        b8[i] = RdOr<uint8_t>(s + 8, 0);
        b9[i] = RdOr<uint8_t>(s + 9, 0);
    }
}

void ReadGates(const Objects& o, PlayerGates& g) {
    g = PlayerGates{};
    g.none = o.player == 0;
    if (o.player) {
        uint8_t b = 0;
        g.wlock = Rd<uint8_t>(o.player + 0xcf8, b) ? ((b & 4) ? Tri::True : Tri::False) : Tri::Unknown;
        bool v = true;
        CallBool1(off::PlayerBusyDrop, o.player, &v);
        g.busyDrop = v ? Tri::True : Tri::False;
        v = true;
        CallBool1(off::PlayerBusyHold, o.player, &v);
        g.busyHold = v ? Tri::True : Tri::False;
    } else {
        g.wlock = Tri::Unknown;
        g.busyDrop = Tri::True;
        g.busyHold = Tri::True;
    }
    bool v = true;
    CallBoolNoArgs(off::PlayerWeaponChangeBlocked, &v);
    g.ms = v ? Tri::True : Tri::False;
    v = true;
    CallBoolNoArgs(off::PlayerStateS11, &v);
    g.s11 = v ? Tri::True : Tri::False;
    const uintptr_t hx = Ptr(g_base + off::HeldItemManagerSlot);
    if (hx) {   /* null argument: not called, Hold stays blocked (safest) */
        v = true;
        CallBool1(off::HoldxFlagTest, hx, &v);
        g.holdx = v ? Tri::True : Tri::False;
    }
    uintptr_t held[5]; uint8_t b8[5], b9[5];
    ReadHeld(o, held, b8, b9);
    g.heldUsed = 0;
    for (int i = 0; i < 5; i++) if (held[i]) g.heldUsed++;
    g.changeEquipProhibition = FlagTri(o, "ChangeEquipProhibition");
    g.trashProhibition = FlagTri(o, "TrashProhibition");
    g.carryProhibition = FlagTri(o, "CarryProhibition");
    g.eatProhibition = FlagTri(o, "EatProhibition");
    g.useProhibition = FlagTri(o, "UseProhibition");
}

bool TagTest(const Objects& o, const char* name, uint32_t crc, bool* out) {
    if (!o.actorInfo || !name || !name[0]) return false;
    *out = (Fn<uint32_t (*)(uintptr_t, const char*, uint32_t)>(off::ActorInfoTagTest)(o.actorInfo, name, crc) & 1) != 0;
    return true;
}
void ReadTags(const Objects& o, const ItemFields& it, ItemTags& t) {
    t = ItemTags{};
    auto one = [&](uint32_t crc) {
        bool v = false;
        return TagTest(o, it.name, crc, &v) ? (v ? Tri::True : Tri::False) : Tri::Unknown;
    };
    t.heroSoul = one(kTagHeroSoul);
    t.warpIcon = one(kTagWarpIcon);
    t.canUse = one(kTagCanUse);
    t.eatItem = one(kTagEatItem);
    if (it.type == 0 || it.type == 1 || it.type == 3) t.important = one(kTagImportant);
    if (it.type == 7 || it.type == 8) t.drinkItem = one(kTagDrinkItem);
    if (it.type == 8) t.cookResult = one(kTagCookResult);
    if (it.type == 7) t.noHold = one(kTagNoHold);
    if (it.type == 7) t.fairy = one(kTagFairy);
}

bool ReadItem(uintptr_t item, ItemFields& f, bool* inInv) {
    if (!Readable(item, 0x94)) return false;
    const volatile uint8_t* p = reinterpret_cast<const volatile uint8_t*>(item);
    auto s32 = [&](size_t o) { return *reinterpret_cast<const volatile int32_t*>(p + o); };
    f.type = s32(0x18);
    f.value = s32(0x20);
    f.equipped = p[0x24] != 0;
    *inInv = p[0x25] != 0;
    f.f80 = s32(0x80);
    f.f84 = s32(0x84);
    f.f88 = (uint32_t)s32(0x88);
    f.f8c = *reinterpret_cast<const volatile float*>(p + 0x8c);
    f.f90 = *reinterpret_cast<const volatile float*>(p + 0x90);
    size_t n = 0;
    for (; n < 63; n++) {
        const char c = (char)p[0x3c + n];
        if (!c) break;
        /* actor names are plain identifiers; anything else ends the name */
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) break;
        f.name[n] = c;
    }
    f.name[n] = 0;
    return n > 0;
}

int32_t TabCount(const Objects& o, int32_t tab) {
    return Fn<int32_t (*)(uintptr_t, int32_t)>(off::PouchTabItemCount)(o.pmdm, tab);
}
uintptr_t TabItem(const Objects& o, int32_t tab, int32_t slot) {
    return Fn<uintptr_t (*)(uintptr_t, int32_t, int32_t)>(off::PouchTabItemAt)(o.pmdm, tab, slot);
}
uintptr_t EquipMgr() { return Global(off::PlayerEquipmentManagerX); }
uintptr_t NameObject(uintptr_t item) { return item + 0x28; }
uint64_t PmdmEquip(const Objects& o, int32_t tab, int32_t slot) {
    return Fn<uint64_t (*)(uintptr_t, int32_t, int32_t)>(off::PouchEquip)(o.pmdm, tab, slot);
}
uint64_t PmdmUnequip(const Objects& o, int32_t tab, int32_t slot) {
    return Fn<uint64_t (*)(uintptr_t, int32_t, int32_t)>(off::PouchUnequip)(o.pmdm, tab, slot);
}
uint64_t PmdmTrash(const Objects& o, int32_t tab, int32_t slot) {
    return Fn<uint64_t (*)(uintptr_t, int32_t, int32_t)>(off::PouchTrash)(o.pmdm, tab, slot);
}
uintptr_t DefaultName(const Objects& o, int32_t type) {
    return Fn<uintptr_t (*)(uintptr_t, int32_t)>(off::PouchDefaultNameForType)(o.pmdm, type);
}
uint64_t ModelForItem(uintptr_t item) { return Fn<uint32_t (*)(uintptr_t)>(off::EquipmentModelForItem)(item) & 1; }
uint64_t HeadHoodTest(uintptr_t headName, uintptr_t upperName) {
    return Fn<uint32_t (*)(uintptr_t, uintptr_t)>(off::HeadHoodVariantTest)(headName, upperName) & 1;
}
uint64_t HeadHoodCreate(uintptr_t x, uintptr_t headName, int32_t headValue) {
    return Fn<uint64_t (*)(uintptr_t, uintptr_t, int32_t)>(off::HeadHoodModelCreate)(x, headName, headValue);
}
uint64_t DefaultArmor(uintptr_t x, int32_t slot) { return Fn<uint64_t (*)(uintptr_t, int32_t)>(off::DefaultArmorModel)(x, slot); }
/* Void f(uint32 bit), ONE argument; it finds UiMgr itself */
void UiRequest(uint32_t bit) { Fn<void (*)(uint32_t)>(off::UiEquipmentChangedRequest)(bit); }
uint64_t PlayerUnequipModel(uintptr_t player, uintptr_t defaultName) {
    uint64_t zero8 = 0;
    return Fn<uint64_t (*)(uintptr_t, uintptr_t, int32_t, int32_t, uint64_t*)>(off::PlayerUnequipWeaponRecord)(player, defaultName, 0x1e, -1, &zero8);
}
uint64_t ModelRelease(uintptr_t x, int32_t slot) { return Fn<uint64_t (*)(uintptr_t, int32_t)>(off::EquipmentModelRelease)(x, slot); }
int32_t HeldCount(const Objects& o) { return Fn<int32_t (*)(uintptr_t)>(off::PouchHeldEntryCount)(o.pmdm); }
uintptr_t ItemOfType(const Objects& o, int32_t type) { return Fn<uintptr_t (*)(uintptr_t, uint32_t)>(off::PouchEquippedItemOfType)(o.pmdm, (uint32_t)type); }
void MenuClosed(uintptr_t ui, uint32_t id) { Fn<void (*)(uintptr_t, const uint32_t*)>(off::SendMenuClosedMessage)(ui, &id); }
void ConsumeEquipment(uintptr_t player) { Fn<void (*)(uintptr_t)>(off::PlayerTakeLoadedEquipment)(player); }
int32_t FoodReadHeartsCall(uintptr_t nameObj) { return (int32_t)Fn<uint32_t (*)(uintptr_t)>(off::FoodReadHearts)(nameObj); }
int32_t FoodHeartBonusCall(int32_t hearts) {
    const uintptr_t table = Global(off::FoodTableObject);
    if (!table) return -1;   /* no food table: the caller stops before healing or using the item */
    return Fn<int32_t (*)(uintptr_t, int32_t)>(off::FoodHeartBonus)(table, hearts);
}
void PlayerHealCall(uintptr_t player, int32_t total) { Fn<void (*)(uintptr_t, int32_t)>(off::PlayerHeal)(player, total); }
void PouchUseItemCall(const Objects& o, int32_t tab, int32_t slot, int32_t count) {
    Fn<void (*)(uintptr_t, uint32_t, int32_t, int32_t)>(off::PouchMgrUseItem)(o.pmdm, (uint32_t)tab, slot, count);
}
void FoodReadRawEffectCall(uintptr_t nameObj, int32_t* out) { Fn<void (*)(uintptr_t, int32_t*)>(off::FoodReadRawEffect)(nameObj, out); }
void FoodReadCookedEffectCall(uintptr_t item, int32_t* out) { Fn<void (*)(uintptr_t, int32_t*)>(off::FoodReadCookedEffect)(item, out); }
uintptr_t FoodTable() { return Global(off::FoodTableObject); }
bool PouchSlotHas(const Objects& o, int32_t tab, int32_t slot) { return (Fn<uint32_t (*)(uintptr_t, uint32_t, int32_t)>(off::PouchSlotHasItem)(o.pmdm, (uint32_t)tab, slot) & 1) != 0; }
int32_t PouchSlotCountOf(const Objects& o, int32_t tab, int32_t slot) { return (int32_t)Fn<uint32_t (*)(uintptr_t, uint32_t, int32_t)>(off::PouchSlotCount)(o.pmdm, (uint32_t)tab, slot); }
bool MenuCellFind(uintptr_t S, int32_t tab, int32_t slot, CellInfo* ci) {
    *ci = CellInfo{};
    for (int p = 0; p < 3; p++) {
        const uintptr_t panel = S ? Ptr(S + 0x3a18 + 8ull * p) : 0;
        uint32_t pt = 0;
        if (!panel || !Rd<uint32_t>(panel + 0x130, pt) || (int32_t)pt != tab) continue;
        int32_t slots[20];
        bool ok = true;
        for (int k = 0; k < 20; k++) ok &= Rd<int32_t>(panel + 0xc78 + 4ull * k, slots[k]);
        if (!ok) continue;
        const int k = botwcmp::FindCellIndex(slots, 20, slot);
        ci->panel = p;
        ci->panelPtr = panel;
        if (k >= 0) { ci->k = k; ci->before = slots[k]; return true; }
        return false;
    }
    return false;
}
void MenuRefreshCell(const Objects& o, uintptr_t S, int32_t tab, int32_t slot, CellInfo* ci) {
    if (!MenuCellFind(S, tab, slot, ci)) return;   /* no cell shows the slot: nothing to patch */
    ci->has = PouchSlotHas(o, tab, slot);
    if (ci->has) {
        ci->count = PouchSlotCountOf(o, tab, slot);
        Fn<void (*)(uintptr_t, int32_t)>(off::PauseGridSetCellCount)(ci->panelPtr + 0x138 + 0x90ull * (uint32_t)ci->k, ci->count);
    } else {
        Fn<void (*)(uintptr_t, uint32_t)>(off::PauseGridRemoveCell)(ci->panelPtr, (uint32_t)ci->k);
    }
}
void MenuMoveCursorCall(uintptr_t S, int32_t id) { Fn<void (*)(uintptr_t, int32_t)>(off::MenuMoveCursor)(S, id); }
void MenuEatCall(uintptr_t S, const char* itemName) {
    Fn<void (*)(uintptr_t)>(off::MenuEatHandlerFn)(S);
    const uintptr_t H = Global(off::PausePreviewManagerH);
    if (H) Fn<void (*)(uintptr_t, const char*)>(off::PreviewPlayEatMessage)(H, itemName);
}
void MenuEquipCall(uintptr_t S, bool equip) { Fn<void (*)(uintptr_t, int32_t)>(off::MenuEquipUnequip)(S, equip ? 1 : 0); }
void MenuDropCall(uintptr_t S) {
    Fn<void (*)(uintptr_t)>(off::MenuDrop)(S);
    const uintptr_t vt = Ptr(S);
    const uintptr_t fn = vt ? Ptr(vt + 0x210) : 0;
    if (fn) reinterpret_cast<void (*)(uintptr_t, const char*)>(fn)(S, "mc_discard");   /* the discard sound, as the game does */
}
void MenuHoldStartCall(uintptr_t S) { Fn<void (*)(uintptr_t)>(off::MenuHoldStart)(S); }
void MenuHoldUnitCall(uintptr_t S) { Fn<void (*)(uintptr_t)>(off::MenuHoldUnit)(S); }
/* The entry code of the functions below, checked by fingerprint: `n` words at base + fn must have `hash` (CodeHash). */
struct CodeCheck { uintptr_t fn; int n; uint64_t hash; };
static bool CodeMatches(const CodeCheck& e) {
    uint32_t w[4] = {};
    for (int i = 0; i < e.n && i < 4; i++)
        if (!Rd<uint32_t>(g_base + e.fn + 4ull * i, w[i])) return false;
    return e.n <= 4 && botwcmp::CodeHash(w, e.n) == e.hash;
}
bool MapPinEntryWordsOk(uintptr_t* badOff) {
    static const CodeCheck kEntries[] = {
        {off::MapIconPlaceBySlot, 4, 0x073520fcf5b66d34ull},
        {off::StampIconCommit, 4, 0x7acd2364aeffe06dull},
        {off::PinIconCommit, 4, 0x7acd2364aeffe06dull},
    };
    for (const CodeCheck& e : kEntries)
        if (!CodeMatches(e)) { *badOff = e.fn; return false; }
    return true;
}
void MapPlaceBySlotCall(uintptr_t mgr, int32_t slot, float x, float z) {
    float pos[3] = {x, 0.0f, z};
    Fn<void (*)(uintptr_t, int32_t, float*, int32_t)>(off::MapIconPlaceBySlot)(mgr, slot, pos, 0);
}
bool MapIconHideCall(uintptr_t icon, bool stamp) {
    const uintptr_t vt = icon ? Ptr(icon) : 0;
    const uintptr_t fn = vt ? Ptr(vt + 0xc8) : 0;
    if (fn != g_base + (stamp ? off::StampIconCommit : off::PinIconCommit)) return false;
    reinterpret_cast<void (*)(uintptr_t, int32_t)>(fn)(icon, 0);
    return true;
}
bool MenuVisibleEntryWordsOk(uintptr_t* badOff) {
    static const CodeCheck kEntries[] = {
        {off::MenuMoveCursor, 4, 0xe33460a652949825ull},
        {off::MenuEatHandlerFn, 4, 0xf948478bb0f4d0c6ull},
        {off::PreviewPlayEatMessage, 4, 0x8360067f76a429ceull},
        {off::MenuEquipUnequip, 4, 0xf948478bb0f4d0c6ull},
        {off::MenuDrop, 4, 0x1d0f0e44c17c0f59ull},
        {off::MenuHoldStart, 4, 0x527f23c1843242f1ull},
        {off::MenuHoldUnit, 4, 0x5cfaa3bcd44db9dcull},
    };
    for (const CodeCheck& e : kEntries)
        if (!CodeMatches(e)) { *badOff = e.fn; return false; }
    return true;
}
uint64_t MenuRecordEquip(uintptr_t S, uintptr_t item) { return Fn<uint32_t (*)(uintptr_t, uintptr_t)>(off::PauseMenuRecordEquip)(S, item); }
uint64_t MenuRecordUnequip(uintptr_t S, uintptr_t item) { Fn<void (*)(uintptr_t, uintptr_t)>(off::PauseMenuRecordUnequip)(S, item); return 0; }
int MenuRefreshAllEquipMarks(uintptr_t S) {
    int n = 0;
    for (int p = 0; p < 3; p++) {
        const uintptr_t panel = S ? Ptr(S + 0x3a18 + 8ull * p) : 0;
        if (!panel) continue;
        Fn<void (*)(uintptr_t)>(off::PanelRefreshEquipMarks)(panel);
        n++;
    }
    return n;
}
int MenuRefreshArmorMarks(uintptr_t S, int32_t tab) {
    uint32_t tabs[3] = {};
    bool present[3] = {};
    for (int p = 0; p < 3; p++) {
        const uintptr_t panel = S ? Ptr(S + 0x3a18 + 8ull * p) : 0;
        present[p] = panel && Rd<uint32_t>(panel + 0x130, tabs[p]);
    }
    const int idx = botwcmp::PanelIndexForTab(tabs, present, 3, tab);
    if (idx >= 0) Fn<void (*)(uintptr_t, int32_t, int32_t)>(off::PauseMenuRefreshArmorMarks)(S, tab, idx);
    return idx;
}
/* menu function entry words (PauseMenu_RecordEquip's fourth word is an adrp and is not compared) */
bool MenuEntryWordsOk(uintptr_t* badOff) {
    static const CodeCheck kEntries[] = {
        {off::PouchSlotHasItem, 4, 0x1a7a3adf5be888e4ull},
        {off::PouchSlotCount, 4, 0x1a7a3adf5be888e4ull},
        {off::PauseGridSetCellCount, 4, 0xfb15e9170e309d30ull},
        {off::PauseGridRemoveCell, 4, 0x0e5e9f218762a17bull},
        {off::PauseMenuRecordEquip, 3, 0x9af999320434ff4cull},
        {off::PauseMenuRecordUnequip, 4, 0x0e5e9f218762a17bull},
        {off::PanelRefreshEquipMarks, 4, 0x8c1123ae56afea42ull},
    };
    for (const CodeCheck& e : kEntries)
        if (!CodeMatches(e)) { *badOff = e.fn; return false; }
    return true;
}
bool FoodLifeFull(bool* full) {
    const uintptr_t t = FoodTable();
    if (!t) return false;
    *full = (Fn<uint32_t (*)(uintptr_t)>(off::FoodIsLifeFull)(t) & 1) != 0;
    return true;
}
void StatsIncrement() {
    const uintptr_t obj = Global(off::StatsCounterObject);
    if (!obj) return;   /* the game tests the same pointer */
    Fn<void (*)(uintptr_t, int32_t, int32_t)>(off::StatsIncrementCounter)(obj + 0x28, 13, 1);
}
void PlayerClearFoodEffectsCall(uintptr_t player, bool all) { Fn<void (*)(uintptr_t, uint32_t)>(off::PlayerClearFoodEffects)(player, all ? 1u : 0u); }
uint64_t GdtResetOne(uintptr_t resetOff) { return Fn<uint64_t (*)(int32_t, float)>(resetOff)(0, 0.0f); }
uint64_t GdtSetInt(uintptr_t setterOff, int32_t v) { return Fn<uint64_t (*)(int32_t, int32_t)>(setterOff)(v, 0); }
uint64_t GdtSetFloat(uintptr_t setterOff, float v) { return Fn<uint64_t (*)(float, int32_t)>(setterOff)(v, 0); }
uintptr_t GdtMgrPtr() { const uintptr_t p = Global(off::GdtMgrSlot); return p ? Ptr(p) : 0; }
bool GdtLockByte(uint8_t* v) { const uintptr_t m = GdtMgrPtr(); return m && Rd<uint8_t>(m + 0xbea, *v); }
bool GdtFlags18(uint32_t* v) { const uintptr_t m = GdtMgrPtr(); uint32_t w = 0; if (!m || !Rd<uint32_t>(m + 0xc18, w)) return false; *v = (w >> 18) & 1; return true; }
void PlayerBuffCall(uintptr_t methodOff, uintptr_t player, int32_t level, float duration) {
    Fn<void (*)(uintptr_t, int32_t, float)>(methodOff)(player, level, duration);
}
int32_t FoodConvertMaxLifeAddCall(int32_t out3) {
    return Fn<int32_t (*)(uintptr_t, int32_t)>(off::FoodConvertMaxLifeAdd)(FoodTable(), out3);
}
void PlayerAddMaxLifeCall(uintptr_t player, int32_t amount) { Fn<void (*)(uintptr_t, int32_t, float)>(off::PlayerAddMaxLife)(player, amount, 0.0f); }
void PlayerRestoreStaminaCall(uintptr_t player, float amount) { Fn<void (*)(uintptr_t, float)>(off::PlayerRestoreStamina)(player, amount); }
void PlayerAddMaxStaminaCall(uintptr_t player, float amount) { Fn<void (*)(uintptr_t, float, float)>(off::PlayerAddMaxStamina)(player, amount, 0.0f); }
void PlayerRefreshFoodEffectsCall(uintptr_t player) { Fn<void (*)(uintptr_t, uint32_t)>(off::PlayerRefreshFoodEffects)(player, 0u); }
void PlayerRefillStaminaFullCall(uintptr_t player) { Fn<void (*)(uintptr_t)>(off::PlayerRefillStaminaFull)(player); }
const char* PlayEatSoundKeys(uintptr_t player, const char* const* keys, int n) {
    /* sound: component = u64 at player + 0x568; SLink user = u64 at component + 0x50 */
    const uintptr_t comp = player ? Ptr(player + 0x568) : 0;
    const uintptr_t user = comp ? Ptr(comp + 0x50) : 0;
    const uintptr_t vt = Global(off::XLinkKeyVtableSlot);
    if (!user || !vt || !keys) return nullptr;
    for (int i = 0; i < n; i++) {
        uint64_t keyObj[3] = {vt + 0x10, 0, 0};   /* 24 bytes, byte at +0x10 = 0 */
        const bool ok = (Fn<uint32_t (*)(uintptr_t, uint64_t*, const char*)>(off::XLinkUserResolveKey)(user, keyObj, keys[i]) & 1) != 0;
        if (!ok) continue;
        uint64_t handle[2] = {0, 0};
        Fn<void (*)(uintptr_t, uint64_t*, uint64_t*)>(off::XLinkUserEmit)(user, keyObj, handle);
        uint32_t id = 0;
        if (handle[0] && Rd<uint32_t>((uintptr_t)handle[0] + 0x20, id) && id == (uint32_t)handle[1]) {   /* one shot, as the demo action does */
            const uintptr_t inner = Ptr((uintptr_t)handle[0] + 400);
            uint32_t w = 0;
            if (inner && Writable(inner + 0x20, 4) && Rd<uint32_t>(inner + 0x20, w)) *reinterpret_cast<volatile uint32_t*>(inner + 0x20) = w | 0x10u;
        }
        return keys[i];
    }
    return nullptr;
}
bool HolderUsable(const Objects& o) { (void)o; return HeldMgr() != 0; }
void SpawnHeldActors(const Objects& o) { Fn<void (*)(uintptr_t)>(off::HeldActorsSpawn)(o.pmdm); }
uintptr_t HeldMgr() { return Global(off::HeldItemManagerSlot); }
bool HoldxWordSet(bool* set) {
    const uintptr_t m = HeldMgr();
    uint64_t w = 0;
    if (!m || !Rd<uint64_t>(m + 0xa78, w)) return false;
    *set = (w & 1) != 0;
    return true;
}
uint32_t HoldFlags(const Objects& o) { return o.holdMgr ? RdOr<uint32_t>(o.holdMgr + 500, 0) : 0; }

}  // namespace botwcmp::game
