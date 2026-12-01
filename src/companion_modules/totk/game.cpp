// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* TotK 1.4.3 companion module: game memory reads and game function calls. Device only. */
#include "lib.hpp"
#include "game.hpp"
#include "game_memory.hpp"

namespace totkcmp::game {

using namespace cmpcommon;
using mem::Fn;
using mem::Ptr;
using mem::Rd;

namespace {
/* A Gmd call returns its bool in the low bit of w0 only. */
inline bool Bit0(uint32_t r) { return (r & 1) != 0; }
inline bool HandleReadable(const Handle* h) { return h && mem::Readable(reinterpret_cast<uintptr_t>(h), sizeof(Handle)); }
}  // namespace

void ReadObjects(Objects& o) {
    o.S = mem::Global(off::GameDataStore);
    o.P = mem::Global(off::PouchModel);
    o.SYS = mem::Global(off::SceneSystem);
    o.EM = mem::Global(off::EventManager);
    o.UI = mem::Global(off::UiSystem);
    o.H0 = mem::Global(off::DataHolder);
    o.W = mem::Global(off::WorldHolder);
    o.E = o.P ? Ptr(o.P + pf::EquipmentUser) : 0;
    o.A = o.E ? Ptr(o.E + ef::Actor) : 0;
}

/* ================================================================== build check */
namespace {
bool ReadBytesAt(void*, uint32_t offset, uint8_t* out, size_t n) {
    const uintptr_t a = mem::Base() + offset;
    if (!mem::Readable(a, n)) return false;
    const volatile uint8_t* p = reinterpret_cast<const volatile uint8_t*>(a);
    for (size_t i = 0; i < n; i++) out[i] = p[i];
    return true;
}
bool ReadWordAt(void*, uint32_t offset, uint32_t* out) { return Rd<uint32_t>(mem::Base() + offset, *out); }
const MemoryReader kReader = {nullptr, ReadBytesAt, ReadWordAt};
}  // namespace

bool BuildIdMatches() { return totkcmp::BuildIdMatches(kReader); }
int FirstEntryMismatch() { return totkcmp::FirstEntryMismatch(kReader); }

/* ================================================================== the GameData store */
bool GetStruct(const Objects& o, Handle* out, uint32_t sh) {
    *out = Handle{};
    if (!o.S) return false;
    return Bit0(Fn<uint32_t (*)(uintptr_t, Handle*, uint32_t)>(off::GmdGetStruct)(o.S, out, sh));
}
bool GetStructAt(const Objects& o, Handle* out, uint32_t sh, int index) {
    *out = Handle{};
    if (!o.S) return false;
    return Bit0(Fn<uint32_t (*)(uintptr_t, Handle*, uint32_t, int)>(off::GmdGetStructAt)(o.S, out, sh, index));
}
bool GetMember(const Objects& o, Handle* out, const Handle* parent, uint32_t mh) {
    *out = Handle{};
    if (!o.S || !HandleReadable(parent)) return false;
    return Bit0(Fn<uint32_t (*)(uintptr_t, Handle*, const Handle*, uint32_t)>(off::GmdGetMember)(o.S, out, parent, mh));
}
bool GetElement(const Objects& o, Handle* out, const Handle* parent, uint32_t ah, int index) {
    *out = Handle{};
    if (!o.S || !HandleReadable(parent) || index < 0) return false;
    return Bit0(Fn<uint32_t (*)(uintptr_t, Handle*, const Handle*, uint32_t, int)>(off::GmdGetElement)(o.S, out, parent, ah, index));
}
bool GetArrayLength(const Objects& o, int* out, const Handle* parent, uint32_t ah) {
    int v = 0;
    if (!o.S || !HandleReadable(parent)) return false;
    if (!Bit0(Fn<uint32_t (*)(uintptr_t, int*, const Handle*, uint32_t)>(off::GmdGetArrayLength)(o.S, &v, parent, ah))) return false;
    *out = v;
    return true;
}
bool GetS32(const Objects& o, int32_t* out, const Handle* h, uint32_t mh) {
    int v = 0;
    if (!o.S || !HandleReadable(h)) return false;
    if (!Bit0(Fn<uint32_t (*)(uintptr_t, int*, const Handle*, uint32_t)>(off::GmdGetS32)(o.S, &v, h, mh))) return false;
    *out = v;
    return true;
}
bool GetBool(const Objects& o, bool* out, const Handle* h, uint32_t mh) {
    uint8_t v = 0;
    if (!o.S || !HandleReadable(h)) return false;
    if (!Bit0(Fn<uint32_t (*)(uintptr_t, uint8_t*, const Handle*, uint32_t)>(off::GmdGetBool)(o.S, &v, h, mh))) return false;
    *out = v != 0;
    return true;
}
bool GetF32(const Objects& o, float* out, const Handle* h, uint32_t mh) {
    float v = 0;
    if (!o.S || !HandleReadable(h)) return false;
    if (!Bit0(Fn<uint32_t (*)(uintptr_t, float*, const Handle*, uint32_t)>(off::GmdGetF32)(o.S, &v, h, mh))) return false;
    *out = v;
    return true;
}
bool GetVec3(const Objects& o, float out[3], const Handle* h, uint32_t mh) {
    float v[3] = {0, 0, 0};
    if (!o.S || !HandleReadable(h)) return false;
    if (!Bit0(Fn<uint32_t (*)(uintptr_t, float*, const Handle*, uint32_t)>(off::GmdGetVec3)(o.S, v, h, mh))) return false;
    if (!Finite(v[0]) || !Finite(v[1]) || !Finite(v[2])) return false;
    out[0] = v[0]; out[1] = v[1]; out[2] = v[2];
    return true;
}
bool GetVec2(const Objects& o, float out[2], const Handle* h, uint32_t mh) {
    float v[2] = {0, 0};
    if (!o.S || !HandleReadable(h)) return false;
    if (!Bit0(Fn<uint32_t (*)(uintptr_t, float*, const Handle*, uint32_t)>(off::GmdGetVec2)(o.S, v, h, mh))) return false;
    if (!Finite(v[0]) || !Finite(v[1])) return false;
    out[0] = v[0]; out[1] = v[1];
    return true;
}
bool GetStringHash(const Objects& o, uint32_t* out, const Handle* h, uint32_t mh) {
    uint32_t v = 0;
    if (!o.S || !HandleReadable(h)) return false;
    if (!Bit0(Fn<uint32_t (*)(uintptr_t, uint32_t*, const Handle*, uint32_t)>(off::GmdGetStringHash)(o.S, &v, h, mh))) return false;
    *out = v;
    return true;
}
bool GetU64(const Objects& o, uint64_t* out, const Handle* h, uint32_t mh) {
    uint64_t v = 0;
    if (!o.S || !HandleReadable(h)) return false;
    if (!Bit0(Fn<uint32_t (*)(uintptr_t, uint64_t*, const Handle*, uint32_t)>(off::GmdGetU64)(o.S, &v, h, mh))) return false;
    *out = v;
    return true;
}
bool GetString(const Objects& o, char* out, size_t cap, const Handle* h, uint32_t mh) {
    static const char kEmpty[1] = {0};
    const char* p = kEmpty;   /* the call may leave it untouched: it must point at a NUL */
    if (!cap) return false;
    out[0] = 0;
    if (!o.S || !HandleReadable(h)) return false;
    if (!Bit0(Fn<uint32_t (*)(uintptr_t, const char**, const Handle*, uint32_t)>(off::GmdGetString)(o.S, &p, h, mh))) return false;
    return mem::ReadCStr(reinterpret_cast<uintptr_t>(p), out, cap);
}
bool GetBoolFlag(const Objects& o, bool* out, uint32_t flagHash) {
    uint8_t v = 0;
    if (!o.S) return false;
    if (!Bit0(Fn<uint32_t (*)(uintptr_t, uint8_t*, uint32_t)>(off::GmdGetBoolFlag)(o.S, &v, flagHash))) return false;
    *out = v != 0;
    return true;
}

/* ================================================================== gates */
uintptr_t SceneManager(const Objects& o, int id, uintptr_t typeKeyFn) {
    if (!o.SYS) return 0;
    const uintptr_t holder = Fn<uintptr_t (*)(uintptr_t, int)>(off::SceneComponentTableGet)(o.SYS, id);
    if (!holder) return 0;
    const uintptr_t vtable = Ptr(holder);
    const uintptr_t method = vtable ? Ptr(vtable) : 0;   /* the holder's first virtual method */
    if (!method || !mem::Executable(method)) return 0;
    const uintptr_t key = Fn<uintptr_t (*)()>(typeKeyFn)();
    return reinterpret_cast<uintptr_t (*)(uintptr_t, uintptr_t)>(method)(holder, key);
}
bool EventActive(const Objects& o, bool* out) {
    if (!o.EM) return false;
    *out = Bit0(Fn<uint32_t (*)(uintptr_t, bool)>(off::EventMgrIsEventActive)(o.EM, false));
    return true;
}
uint64_t EventListHolder(const Objects& o) { return o.EM ? mem::RdOr<uint64_t>(o.EM + 0x58, 0) : 0; }
uint32_t EventFlags(const Objects& o) { return o.EM ? mem::RdOr<uint32_t>(o.EM + 0xa8, 0) : 0; }
bool Flag4fe(bool* out) {
    *out = Bit0(Fn<uint32_t (*)()>(off::SystemFlag4fe69c14)());
    return true;
}
uintptr_t FindScreen(const Objects& o, uint32_t nameHash) {
    if (!o.UI) return 0;
    return Fn<uintptr_t (*)(uintptr_t, uint32_t)>(off::UiSystemFindScreen)(o.UI, nameHash);
}
bool ScreenOpen(uintptr_t s) {
    if (!s) return false;
    return Bit0(Fn<uint32_t (*)(uintptr_t)>(off::UiScreenIsOpenOrBusy)(s)) ||
           Bit0(Fn<uint32_t (*)(uintptr_t)>(off::UiScreenIsOpening)(s));
}
ScreenBytes ReadScreenBytes(uintptr_t s) {
    ScreenBytes b{false, 0, 0};
    if (!s) return b;
    int8_t d = 0;
    uint8_t e = 0;
    if (Rd<int8_t>(s + 0x16d, d) && Rd<uint8_t>(s + 0x16e, e)) b = ScreenBytes{true, d, e};
    return b;
}
uint32_t ScreenCount(const Objects& o) { return o.UI ? mem::RdOr<uint32_t>(o.UI + 8, 0) : 0; }

/* ================================================================== player status */
bool PlayerStatus(const Objects& o, Handle* ps) { return GetStruct(o, ps, hash::PlayerStatus); }
bool PlayerPos(const Objects& o, const Handle* ps, float out[3]) { return GetVec3(o, out, ps, hash::CurrentPos); }
bool PlayerDir(const Objects& o, const Handle* ps, float out[3]) { return GetVec3(o, out, ps, hash::CurrentDir); }
bool GetEnumFlag(const Objects& o, uint32_t* out, uint32_t flagHash) {
    if (!o.S) return false;
    uint32_t v = 0;
    if (!Bit0(Fn<uint32_t (*)(uintptr_t, uint32_t*, uint32_t)>(off::GmdGetEnumFlag)(o.S, &v, flagHash))) return false;
    *out = v;
    return true;
}
bool ReadStringAt(uintptr_t p, int cap, char* out, size_t outCap) {
    if (!outCap) return false;
    out[0] = 0;
    if (!p || cap <= 0) return false;
    size_t n = (size_t)cap < outCap ? (size_t)cap : outCap;   /* ReadCStr stops at n - 1 characters */
    if (!mem::ReadCStr(p, out, n)) { out[0] = 0; return false; }
    out[n - 1] = 0;
    PrintableOnly(out);
    return true;
}
bool ReadSafeString(uintptr_t at, char* out, size_t outCap) {
    if (outCap) out[0] = 0;
    int32_t cap = 0;
    if (!at || !Rd<int32_t>(at + 8, cap)) return false;
    return ReadStringAt(Ptr(at), cap, out, outCap);
}
int ReadPendingEvents(const Objects& o, char (*names)[48], int cap, int* count, int* max) {
    *count = -1; *max = -1;
    if (!o.EM) return 0;
    int32_t v = 0;
    if (Rd<int32_t>(o.EM + 0x300, v)) *count = v;
    if (Rd<int32_t>(o.EM + 0x318, v)) *max = v;
    const uintptr_t sentinel = o.EM + 0x2f0;
    uintptr_t n = Ptr(o.EM + 0x2f8);
    int walked = 0;
    while (n && n != sentinel && walked < 64) {
        if (walked < cap) {
            if (n < 0xeb0 || !ReadSafeString(n - 0xeb0 + 8, names[walked], sizeof names[walked])) { names[walked][0] = '?'; names[walked][1] = 0; }
        }
        walked++;
        n = Ptr(n + 8);
    }
    return walked;
}
bool ReadAbyssData(uintptr_t action, AbyssData* o) {
    *o = AbyssData{};
    if (!action || !mem::Readable(action, 8)) return false;
    const uintptr_t pd = reinterpret_cast<uintptr_t>(Fn<void* (*)(uintptr_t)>(off::ActionGetPlayerData)(reinterpret_cast<uintptr_t>(action)));
    if (!pd) return false;
    o->pd = pd;
    o->f28 = Rd<uint64_t>(pd + 0x28, o->v28);
    o->a = Rd<uint32_t>(pd + 0xad8, o->ad8);
    o->b = Rd<uint32_t>(pd + 0xaf0, o->af0);
    o->c = Rd<uint32_t>(pd + 0x1244, o->v1244);
    o->e = Rd<uint8_t>(pd + 0xe50, o->e50);
    return true;
}
bool ReadRequestName(uintptr_t block, char* out, size_t outCap) { return block && ReadSafeString(block + 0x1a90, out, outCap); }
int ReadRequestKeys(uintptr_t block, char (*keys)[24], int cap) {
    uint32_t capacity = 0, used = 0;
    if (!block || !Rd<uint32_t>(block, capacity) || !Rd<uint32_t>(block + 0x10, used)) return 0;
    const uintptr_t entries = Ptr(block + 8);
    if (!entries) return 0;
    uint32_t n = used < capacity ? used : capacity;
    if (n > 16) n = 16;
    int k = 0;
    for (uint32_t i = 0; i < n && k < cap; i++) {
        const uintptr_t e = entries + 0xc8ull * i;
        const uintptr_t key = Ptr(e + 8);
        if (!key || !mem::ReadCStr(key, keys[k], sizeof keys[k])) continue;
        PrintableOnly(keys[k]);
        k++;
    }
    return k;
}
uint32_t MapLayerId(const float pos[3], bool force) {
    return Fn<uint32_t (*)(const float*, bool)>(off::MapLayerFromPosition)(pos, force);
}
bool ActorPos(const Objects& o, float out[3]) {
    if (!o.A) return false;
    float v[3];
    if (!Rd<float>(o.A + 0x2b4, v[0]) || !Rd<float>(o.A + 0x2b8, v[1]) || !Rd<float>(o.A + 0x2bc, v[2])) return false;
    if (!Finite(v[0]) || !Finite(v[1]) || !Finite(v[2])) return false;
    out[0] = v[0]; out[1] = v[1]; out[2] = v[2];
    return true;
}

/* ================================================================== inventory */
const Handle* TabHandle(const Objects& o, int tab) {
    if (!o.P || tab < 0 || tab >= kTabCount) return nullptr;
    const Handle* h = Fn<const Handle* (*)(uintptr_t, uint32_t)>(off::PouchModelGetTabHandle)(o.P, (uint32_t)tab);
    return HandleReadable(h) ? h : nullptr;
}
bool ReadTabInfo(const Objects& o, int tab, TabInfo* info) {
    *info = TabInfo{};
    const Handle* t = TabHandle(o, tab);
    if (!t) return false;
    int cap = 0;
    if (!GetArrayLength(o, &cap, t, hash::Content) || cap < 0) return false;
    info->ok = true;
    info->rawCapacity = cap;
    info->capacity = cap > kMaxEntriesPerTab ? kMaxEntriesPerTab : cap;   /* guard: stop after 450 entries per tab */
    if (TabHasSlotsMax(tab)) info->hasValid = GetS32(o, &info->valid, t, hash::ValidNum);
    if (tab <= 3) {
        info->hasEquip = GetS32(o, &info->equip, t, hash::EquipIndex);
    } else if (tab == 4) {
        Handle ae;
        if (GetMember(o, &ae, t, hash::ArmorEquipStruct)) {
            const bool h = GetS32(o, &info->head, &ae, hash::Head);
            const bool u = GetS32(o, &info->upper, &ae, hash::Upper);
            const bool b = GetS32(o, &info->bottom, &ae, hash::Bottom);
            info->hasArmor = h || u || b;
            if (!h) info->head = -1;       /* a slot that could not be read matches no entry */
            if (!u) info->upper = -1;
            if (!b) info->bottom = -1;
        }
    }
    return true;
}

bool ReadEntry(const Objects& o, int tab, int index, const TabInfo& info, bool markers, ItemFields* it, bool* empty) {
    *it = ItemFields{};
    *empty = false;
    it->tab = tab;
    it->index = index;
    const Handle* t = TabHandle(o, tab);
    if (!t) return false;
    Handle e;
    if (!GetElement(o, &e, t, hash::Content, index)) return false;
    if (!GetString(o, it->name, sizeof it->name, &e, hash::Name)) return false;
    if (it->name[0] == 0) { *empty = true; return true; }   /* a free cell */

    if (TabHasStock(tab)) it->hasStock = GetS32(o, &it->stock, &e, hash::StockNum);
    if (TabIsGear(tab)) {
        it->hasLife = GetS32(o, &it->life, &e, hash::Life);
        it->hasExtraLife = GetS32(o, &it->extraLife, &e, hash::ExtraLife);
    }
    if (tab <= 3) {   /* the fused material: an empty Name = no fuse */
        Handle c;
        if (GetMember(o, &c, &e, hash::Combined)) {
            it->hasFuse = GetString(o, it->fuseName, sizeof it->fuseName, &c, hash::Name);
            if (tab != 2) it->hasFuseLife = GetS32(o, &it->fuseLife, &c, hash::Life);
        }
    }
    if (TabIsGear(tab) || tab == 6) {
        Handle eff;
        if (GetMember(o, &eff, &e, hash::Effect)) {
            it->hasEffectType = GetStringHash(o, &it->effectType, &eff, hash::Type);
            it->hasEffectValue = GetS32(o, &it->effectValue, &eff, hash::Value);
            if (tab == 6) {
                it->hasEffectLevel = GetS32(o, &it->effectLevel, &eff, hash::Level);
                it->hasEffectTime = GetS32(o, &it->effectTime, &eff, hash::Time);
            }
        }
    }
    if (tab == 4) {
        it->hasLevel = GetS32(o, &it->level, &e, hash::Level);
        it->hasDye = GetStringHash(o, &it->dye, &e, hash::ColorVariation);
    }
    if (tab == 6) it->hasRecover = GetS32(o, &it->recover, &e, hash::LifeRecover);
    if (markers) {
        it->hasNew = GetBool(o, &it->isNew, &e, hash::IsNew);
        it->hasFavorite = GetBool(o, &it->isFavorite, &e, hash::IsFavorite);
        it->hasSerial = GetS32(o, &it->serial, &e, hash::SerialNumber);
    }
    /* equipped: the tab's EquipIndex (armor: one of the three slot indexes) equals the cell index */
    if (tab <= 3) it->equipped = info.hasEquip && info.equip == index;
    else if (tab == 4) it->equipped = info.hasArmor && (info.head == index || info.upper == index || info.bottom == index);
    return true;
}

bool PouchLayout(const Objects& o, uint32_t* layout) { return o.P && Rd<uint32_t>(o.P + pf::Layout, *layout); }
uint32_t PouchPage(const Objects& o) { return o.P ? mem::RdOr<uint32_t>(o.P + pf::Page, 0xFFFFFFFFu) : 0xFFFFFFFFu; }
Tri TabHandleCrossCheck(const Objects& o, int tab) {
    uint32_t layout = 0;
    const Handle* t = TabHandle(o, tab);
    if (!t || !PouchLayout(o, &layout)) return Tri::Unknown;
    Handle r, m;
    if (!GetStructAt(o, &r, hash::Pouch, (int)layout) || !GetMember(o, &m, &r, kTabHash[tab])) return Tri::Unknown;
    return m.entry == t->entry ? Tri::True : Tri::False;
}

CarryState ReadCarry(const Objects& o) {
    CarryState c;
    if (!o.P) return c;
    c.ok = Rd<uint8_t>(o.P + pf::CarryMode, c.mode) && Rd<int32_t>(o.P + pf::CarryCount, c.count) &&
           Rd<int32_t>(o.P + pf::CarryCapacity, c.capacity) && Rd<int32_t>(o.P + pf::CarryRingCount, c.ringCount);
    c.widget = Ptr(o.P + pf::CarryWidget) != 0;
    Rd<int32_t>(o.P + pf::EatOwnerId, c.owner);
    Rd<int32_t>(o.P + pf::EatMotionKind, c.eatKind);
    return c;
}
int ReadCarryRing(const Objects& o, int32_t* out, int cap) {
    if (!o.P) return 0;
    const uintptr_t header = o.P + pf::CarryRingHeader;
    uintptr_t n = Ptr(o.P + pf::CarryRingFirst);
    int count = 0;
    for (int steps = 0; n && n != header && steps < 64 && count < cap; steps++) {
        uint32_t idx = 0;
        if (!Rd<uint32_t>(n - 8, idx)) break;
        out[count++] = (int32_t)idx;
        n = Ptr(n + 8);
    }
    return count;
}

/* ================================================================== actor info */
bool ReadActorInfo(const Objects& o, const char* name, ActorRaw* r) {
    *r = ActorRaw{};
    if (!o.H0 || !name || !name[0]) return false;
    const uintptr_t table = Ptr(o.H0 + 0x60);
    if (!table) return false;
    const char* nameRef = name;   /* the call takes the address of a const char* holding the actor name */
    const uintptr_t rec = Fn<uintptr_t (*)(uintptr_t, const char* const*)>(off::ActorInfoFind)(table, &nameRef);
    if (!rec || !mem::Readable(rec, 0x160)) return false;
    r->found = true;
    mem::ReadCStr(Ptr(rec + 0x80), r->category, sizeof r->category);
    mem::ReadCStr(Ptr(rec + 0x90), r->kind, sizeof r->kind);
    mem::ReadCStr(Ptr(rec + 0x98), r->use, sizeof r->use);
    r->hasHearts = Rd<int32_t>(rec + 0x130, r->hearts);
    r->hasStack = Rd<uint8_t>(rec + 0x15d, r->stack);
    r->hasEdible = Rd<uint8_t>(rec + 0x15c, r->edible);
    return true;
}
ActorFacts FactsOf(const ActorRaw& r) {
    ActorFacts f;
    f.found = r.found;
    if (r.found && r.kind[0]) { f.kindKnown = true; CopyStr(f.kind, sizeof f.kind, r.kind); }
    if (r.found && r.use[0]) { f.useKnown = true; CopyStr(f.useKind, sizeof f.useKind, r.use); }
    f.hasHearts = r.found && r.hasHearts; f.hearts = r.hearts;
    f.hasEdible = r.found && r.hasEdible; f.edible = r.edible;
    f.hasStack = r.found && r.hasStack; f.stack = r.stack;
    return f;
}

namespace {
char g_effectNames[kFoodEffectTableSize][32];
uint32_t g_effectHashes[kFoodEffectTableSize];
bool g_effectLoaded[kFoodEffectTableSize];
int g_effectCount = 0;
bool g_effectTried = false;
}  // namespace
const char* FoodEffectName(const Objects& o, uint32_t typeHash) {
    (void)o;
    if (!g_effectTried) {   /* once: the table is static data of the game */
        g_effectTried = true;
        for (int i = 0; i < kFoodEffectTableSize; i++) {
            const uintptr_t p = Ptr(mem::Base() + off::FoodEffectNameTable + 8ull * i);
            if (mem::ReadCStr(p, g_effectNames[i], sizeof g_effectNames[i]) && g_effectNames[i][0]) {
                g_effectHashes[i] = Murmur3Str(g_effectNames[i]);
                g_effectLoaded[i] = true;
                g_effectCount++;
            }
        }
    }
    if (g_effectCount < kFoodEffectTableSize / 2) return nullptr;   /* the table did not read as names: do not trust it */
    for (int i = 0; i < kFoodEffectTableSize; i++)
        if (g_effectLoaded[i] && g_effectHashes[i] == typeHash) return g_effectNames[i];
    return nullptr;
}
int FoodEffectIndex(const Objects& o, uint32_t typeHash) {
    if (!FoodEffectName(o, typeHash)) return -1;   /* loads the table once */
    for (int i = 0; i < kFoodEffectTableSize; i++)
        if (g_effectLoaded[i] && g_effectHashes[i] == typeHash) return i;
    return -1;
}
const char* FoodEffectNameAt(int index) {
    return index >= 0 && index < kFoodEffectTableSize && g_effectLoaded[index] ? g_effectNames[index] : nullptr;
}

/* ================================================================== status */
void ReadStatus(const Objects& o, const Handle* ps, StatusRaw* s) {
    *s = StatusRaw{};
    if (!ps) return;
    s->life = GetS32(o, &s->lifeV, ps, hash::Life);
    s->maxLife = GetS32(o, &s->maxLifeV, ps, hash::MaxLife);
    s->broke = GetS32(o, &s->breakV, ps, hash::BreakLife);
    s->extra = GetS32(o, &s->extraV, ps, hash::ExtraLife);
    s->stamina = GetF32(o, &s->staminaV, ps, hash::Stamina);
    s->maxStamina = GetF32(o, &s->maxStaminaV, ps, hash::MaxStamina);
    s->extraStamina = GetF32(o, &s->extraStaminaV, ps, hash::ExtraStamina);
    s->rupees = GetS32(o, &s->rupeesV, ps, hash::CurrentRupee);
    s->maxEnergy = GetF32(o, &s->maxEnergyV, ps, hash::MaxEnergy);
}

/* ================================================================== places */
namespace {
constexpr int kMaxPlaces = 1500;
uintptr_t LocationTable(const Objects& o) { return o.H0 ? Ptr(o.H0 + 0x20) : 0; }
}  // namespace

int PlaceCount(const Objects& o) {
    const uintptr_t t = LocationTable(o);
    uint32_t n = 0;
    if (!t || !Rd<uint32_t>(t + 0x20, n)) return 0;
    return n > (uint32_t)kMaxPlaces ? kMaxPlaces : (int)n;
}
bool ReadPlace(const Objects& o, int i, PlaceRec* p) {
    *p = PlaceRec{};
    const uintptr_t t = LocationTable(o);
    if (!t || i < 0 || i >= PlaceCount(o)) return false;
    const uintptr_t entries = Ptr(t + 0x28);
    if (!entries) return false;
    const uintptr_t e = entries + 0x30ull * (uintptr_t)i;
    char path[160];
    if (!mem::ReadCStr(Ptr(e), path, sizeof path)) return false;
    if (!PlaceNameFromPath(path, p->name, sizeof p->name)) return false;
    if (!Rd<uint32_t>(e + 0x10, p->type) || !Rd<uint32_t>(e + 0x14, p->key14)) return false;
    p->nameHash = Murmur3Str(p->name);
    p->ok = true;
    return true;
}
void ReadPoint(const Objects& o, const PlaceRec& pl, PointRead* r) {
    *r = PointRead{};
    const bool arrival = pl.type == kPlaceArrivalPoint;
    const bool dungeon = pl.type == kPlaceDungeon || pl.type == kPlaceLargeDungeon;
    if (!arrival && !dungeon) return;
    Handle st;
    if (!GetStruct(o, &st, arrival ? hash::ArrivalPointState : hash::DungeonState)) return;
    /* The state key is entry +0x14 or Murmur3(name); only one of them is right. Take the one that answers;
       two answers that differ are ambiguous and leave the state unknown. */
    uint32_t v14 = 0, v3 = 0;
    const bool ok14 = GetStringHash(o, &v14, &st, pl.key14);
    const bool ok3 = GetStringHash(o, &v3, &st, pl.nameHash);
    uint32_t key = 0;
    if (ok14 && ok3) {
        r->keyUsed = v14 == v3 ? 1 : 3;
        key = pl.key14;
        r->stateHash = v14;
        r->stateOk = r->keyUsed == 1;
    } else if (ok14) {
        r->keyUsed = 1; key = pl.key14; r->stateHash = v14; r->stateOk = true;
    } else if (ok3) {
        r->keyUsed = 2; key = pl.nameHash; r->stateHash = v3; r->stateOk = true;
    }
    if (!r->stateOk) return;
    if (dungeon && (r->stateHash == hash::Hidden || r->stateHash == hash::Appear)) {
        Handle kc;
        if (GetStruct(o, &kc, hash::KeyCrystalDungeonState)) r->kcOk = GetStringHash(o, &r->kcHash, &kc, key);
    }
    r->state = PointStateFor(pl.type, r->stateOk, r->stateHash, r->kcOk, r->kcHash);
    Handle vis;
    bool b = false;
    if (GetStruct(o, &vis, hash::IsVisitLocation) && GetBool(o, &b, &vis, key)) r->visited = b ? Tri::True : Tri::False;
}

void ReadTowers(const Objects& o, bool found[kTowerCount], bool value[kTowerCount]) {
    Handle ta;
    for (int i = 0; i < kTowerCount; i++) { found[i] = false; value[i] = false; }
    if (!GetStruct(o, &ta, hash::TowerAreaStruct)) return;
    char name[16];
    for (int i = 0; i < kTowerCount; i++) {
        TowerMemberName(i, name, sizeof name);
        bool b = false;
        found[i] = GetBool(o, &b, &ta, Murmur3Str(name));
        value[i] = b;
    }
}

void ReadTowerPoints(const Objects& o, Tri activated[kSkyviewTowers], Tri open[kSkyviewTowers]) {
    for (int i = 0; i < kSkyviewTowers; i++) {
        bool a = false, b = false;
        activated[i] = GetBoolFlag(o, &a, kTowerActivateFlat[i]) ? (a ? Tri::True : Tri::False) : Tri::Unknown;
        open[i] = GetBoolFlag(o, &b, kTowerOpenFlat[i]) ? (b ? Tri::True : Tri::False) : Tri::Unknown;
    }
}

namespace {
bool IconArray(const Objects& o, Handle* ic) {
    Handle md;
    return GetStruct(o, &md, hash::MapData) && GetMember(o, ic, &md, hash::IconData);
}
/* Pins and stamps share the layout: Type (hashed string, Invalid = free slot) and Pos (vec3). */
int ReadIconArray(const Objects& o, uint32_t arrayHash, MapItem* out, int cap, int* len, int* used, bool* ok) {
    *len = 0; *used = 0; *ok = false;
    Handle ic;
    if (!IconArray(o, &ic)) return 0;
    int n = 0;
    if (!GetArrayLength(o, &n, &ic, arrayHash) || n < 0) return 0;
    *ok = true;
    *len = n;
    int count = 0;
    for (int i = 0; i < n && i < 512; i++) {
        Handle e;
        uint32_t type = 0;
        if (!GetElement(o, &e, &ic, arrayHash, i) || !GetStringHash(o, &type, &e, hash::Type)) continue;
        if (type == hash::Invalid) continue;
        (*used)++;
        if (count >= cap) continue;
        MapItem& m = out[count];
        m.type = type;
        if (arrayHash == hash::StampData) {   /* Pos is a Vector2 {x, z}; no height: y = 0 */
            float xz[2];
            m.hasPos = GetVec2(o, xz, &e, hash::Pos);
            m.pos[0] = m.hasPos ? xz[0] : 0; m.pos[1] = 0; m.pos[2] = m.hasPos ? xz[1] : 0;
        } else {
            m.hasPos = GetVec3(o, m.pos, &e, hash::Pos);
        }
        m.layer = 0;
        m.hasLayer = arrayHash == hash::StampData && GetStringHash(o, &m.layer, &e, hash::Layer);   /* Layer is an Enum */
        count++;
    }
    return count;
}
}  // namespace

int ReadPins(const Objects& o, MapItem* out, int cap, MapLists* l) {
    return ReadIconArray(o, hash::MapPinData, out, cap, &l->pinLen, &l->pinUsed, &l->pinsOk);
}
int ReadStamps(const Objects& o, MapItem* out, int cap, MapLists* l) {
    return ReadIconArray(o, hash::StampData, out, cap, &l->stampLen, &l->stampUsed, &l->stampsOk);
}
int ReadMarkers(const Objects& o, Marker* out, int cap, MapLists* l) {
    l->markerLen = 0; l->markersOk = false;
    Handle ic;
    if (!IconArray(o, &ic)) return 0;
    int n = 0;
    if (!GetArrayLength(o, &n, &ic, hash::WarpMarkerData) || n < 0) return 0;
    l->markersOk = true;
    l->markerLen = n;
    int count = 0;
    for (int i = 0; i < n && i < 64 && count < cap; i++) {
        Handle e;
        Marker m{};
        if (!GetElement(o, &e, &ic, hash::WarpMarkerData, i)) continue;
        if (!GetS32(o, &m.index, &e, hash::Index)) m.index = -1;
        if (!GetVec3(o, m.pos, &e, hash::Pos)) continue;
        out[count++] = m;
    }
    return count;
}
int ReadBuds(const Objects& o, float (*out)[3], int cap, int* validTotal) {
    *validTotal = 0;
    int count = 0;
    for (int i = 0; i < kBudCapacity; i++) {
        Handle e;
        bool valid = false;
        uint64_t packed = 0;
        if (!GetStructAt(o, &e, hash::LightBallBud, i) || !GetBool(o, &valid, &e, hash::IsValid) || !valid) continue;
        if (!GetU64(o, &packed, &e, hash::Pos)) continue;
        (*validTotal)++;
        if (count < cap) { DecodeBud(packed, out[count]); count++; }
    }
    return count;
}

bool GridBase(const Objects& o, uintptr_t* g) {
    if (!o.W) return false;
    const uintptr_t v = Ptr(o.W + 0x5d0);
    if (!v) return false;
    const uintptr_t base = Ptr(v + 0x10);
    if (!base) return false;
    *g = base;
    return true;
}
bool ReadGridCell(uintptr_t g, int col, int row, GridCell* c) {
    *c = GridCell{};
    if (col < 0 || col >= 12 || row < 0 || row >= 10) return false;
    const uintptr_t cell = g + 0x18 + (uintptr_t)col * 400 + (uintptr_t)row * 0x28;
    uint32_t n = 0;
    if (!Rd<uint32_t>(cell + 8, n)) return false;
    c->count = n;
    const uintptr_t arr = Ptr(cell + 0x10);
    for (uint32_t i = 0; i < n && i < 4 && arr; i++)
        if (!Rd<uint32_t>(arr + 4ull * i, c->hashes[i])) break;
    return true;
}

/* ================================================================== popup terms and hidden tabs */
int ReadCarryRing2(const Objects& o, int32_t* out, int cap) {
    if (!o.P) return 0;
    const uintptr_t header = o.P + pf::CarryRing2Header;
    uintptr_t n = Ptr(o.P + pf::CarryRing2First);
    int count = 0;
    for (int steps = 0; n && n != header && steps < 64 && count < cap; steps++) {
        uint32_t idx = 0;
        if (!Rd<uint32_t>(n - 8, idx)) break;
        out[count++] = (int32_t)idx;
        n = Ptr(n + 8);
    }
    return count;
}
Tri CanDropNow() { return Bit0(Fn<uint32_t (*)()>(off::PouchCanDropNow)()) ? Tri::True : Tri::False; }
Tri CanHoldNow() { return Bit0(Fn<uint32_t (*)()>(off::PouchCanHoldNow)()) ? Tri::True : Tri::False; }
Tri TabValid(const Objects& o, int tab) {
    if (!o.P || tab < 0 || tab >= kPouchTabsWithPower) return Tri::Unknown;
    const Handle* h = reinterpret_cast<const Handle*>(o.P + pf::TabHandlesLayout0 + 0x10ull * (uintptr_t)tab);
    bool b = false;
    return GetBool(o, &b, h, hash::IsValid) ? (b ? Tri::True : Tri::False) : Tri::Unknown;
}

/* ================================================================== the pouch screen */
namespace {
Tri ByteTri(uintptr_t a) { uint8_t v = 0; return Rd<uint8_t>(a, v) ? (v ? Tri::True : Tri::False) : Tri::Unknown; }
}  // namespace
void ReadMenu(const Objects& o, uintptr_t S, MenuRaw* m) {
    *m = MenuRaw{};
    m->S = S;
    if (!S || !o.P) return;
    m->vtOk = Ptr(S) == mem::Base() + off::PouchScreenVtable;
    m->bytesOk = Rd<uint8_t>(S + 0x16e, m->st16e) && Rd<int8_t>(S + 0x16d, m->st16d);
    m->p18cOk = Rd<uint32_t>(o.P + pf::Page, m->p18c);
    if (m->vtOk) {
        const uint32_t pg = Fn<uint32_t (*)(uintptr_t)>(off::PouchModelGetCurrentPage)(o.P);
        if (pg <= 8) m->page = (int)pg;
    }
    if (m->page >= 0) m->curOk = Rd<int32_t>(o.P + pf::PageCursor + 4ull * (uintptr_t)m->page, m->cur);
    m->lock = ByteTri(o.P + pf::MenuLock);
    m->popupFlag = ByteTri(o.P + pf::MenuPopupFlag);
    const uintptr_t win = Ptr(S + 0x1f0);
    const uintptr_t part = win ? Ptr(win + 0x20) : 0;
    if (part && Rd<uint8_t>(part + 0x91, m->popupState)) m->popupOpen = m->popupState != 0 ? Tri::True : Tri::False;
    const uintptr_t textIn = win ? Ptr(win + 0x38) : 0;
    m->textInOk = textIn && Rd<float>(textIn + 0x20, m->textIn) && Finite(m->textIn);
    m->carry = ByteTri(o.P + pf::CarryMode);
    m->take = ByteTri(o.P + pf::TakeMode);
    m->back = ByteTri(o.P + pf::MenuBackMode);
    m->s6c0 = ByteTri(S + 0x6c0);
    m->s308 = ByteTri(S + 0x308);
    m->gridHolder = Ptr(S + 0x1e0);
}

/* ================================================================== hold start */
void ReadHoldGate(const Objects& o, HoldGateRaw* g) {
    *g = HoldGateRaw{};
    const uintptr_t a228 = o.A ? Ptr(o.A + 0x228) : 0;
    g->lifter = a228 ? Ptr(a228 + 0x308) : 0;
    g->pd = a228 ? Ptr(a228 + 0x3a8) : 0;
    g->liftOk = g->lifter && Rd<uint32_t>(g->lifter + 0x98, g->lift);
    g->lserOk = g->lifter && Rd<uint32_t>(g->lifter + 0xe0, g->lser) && Rd<uint64_t>(g->lifter + 0xd8, g->lslot);
    if (g->pd) {
        g->b00Ok = Rd<uint8_t>(g->pd + 0xb00, g->b00);
        g->e50Ok = Rd<uint8_t>(g->pd + 0xe50, g->e50);
        g->af4Ok = Rd<uint32_t>(g->pd + 0xaf4, g->af4);
        const uintptr_t p1 = Ptr(g->pd + 0x18);
        const uintptr_t p2 = p1 ? Ptr(p1 + 0x228) : 0;
        const uintptr_t p3 = p2 ? Ptr(p2 + 0x158) : 0;
        const uintptr_t act = p3 ? Ptr(p3 + 0x1f0) : 0;
        int32_t v28 = 0, v4c = 0;
        if (act && Rd<int32_t>(act + 0x28, v28)) {
            const bool ok4c = Rd<int32_t>(act + 0x4c, v4c);
            g->verb = PlayerVerb(v28, ok4c, v4c, &g->verbOk);
        }
    }
    bool b = false;
    if (o.S) g->g1 = EvalBoolExp(o, 0xee03132d, &b) ? (b ? Tri::True : Tri::False) : Tri::False;   /* missing = false */
}
Tri CarryBoxActive() { return Bit0(Fn<uint32_t (*)()>(off::PlayerIsCarryBoxActive)()) ? Tri::True : Tri::False; }
Tri CarryCreationFinished(const Objects& o) {
    if (!o.P) return Tri::Unknown;
    return Bit0(Fn<uint32_t (*)(uintptr_t)>(off::PouchIsCarryBoxCreationFinished)(o.P)) ? Tri::True : Tri::False;
}
bool SceneSys468(uint8_t* v) {
    const uintptr_t var = mem::Global(off::SceneSysSlot);
    const uintptr_t sys = var ? Ptr(var) : 0;
    return sys && Rd<uint8_t>(sys + 0x468, *v);
}
bool ReadActorPhase(uint8_t* phase, uint32_t* owner) {
    const uintptr_t as = mem::Global(off::ActorSysVar);
    return as && Rd<uint8_t>(as + 0x424, *phase) && Rd<uint32_t>(as + 0x428, *owner);
}
bool EvalBoolExp(const Objects& o, uint32_t h, bool* out) {
    uint8_t v = 0;
    if (!o.S) return false;
    if (!Bit0(Fn<uint32_t (*)(uintptr_t, uint8_t*, uint32_t)>(off::BoolExpEval)(o.S, &v, h))) return false;
    *out = (v & 1) != 0;
    return true;
}

/* ================================================================== map parity */
Tri FlatFlag(const Objects& o, uint32_t h) {
    bool b = false;
    return GetBoolFlag(o, &b, h) ? (b ? Tri::True : Tri::False) : Tri::Unknown;
}
Tri MiniMapEnabled(const Objects& o) { return FlatFlag(o, kIsMiniMapEnable); }
bool MapPlayerPos(float out[3]) {
    float v[3] = {__builtin_nanf(""), __builtin_nanf(""), __builtin_nanf("")};
    Fn<void (*)(float*)>(off::MapPlayerGetMapPos)(v);
    if (!Finite(v[0]) || !Finite(v[1]) || !Finite(v[2])) return false;
    out[0] = v[0]; out[1] = v[1]; out[2] = v[2];
    return true;
}
bool StageName(const Objects& o, char* out, size_t cap) {
    if (cap) out[0] = 0;
    const uintptr_t mgr = SceneManager(o, off::IdBancLoadMgr, off::TypeKeyBancLoadMgr);
    if (!mgr) return false;
    const uintptr_t a = Ptr(mgr + 0xecf8);
    if (!a || !Ptr(a + 0x150)) return false;
    static char buf[256];
    struct { char* buf; int32_t cap; int32_t pad; } str = {buf, (int32_t)sizeof buf, 0};
    buf[0] = 0;
    Fn<void (*)(uintptr_t, void*, uintptr_t)>(off::BancLoadMgrGetStageName)(mgr, &str, 0);
    buf[sizeof buf - 1] = 0;
    CopyStr(out, cap, buf);
    PrintableOnly(out);
    return out[0] != 0;
}
namespace {
bool IconArrayHandle(const Objects& o, Handle* ic) {
    Handle md;
    return GetStruct(o, &md, hash::MapData) && GetMember(o, ic, &md, hash::IconData);
}
}  // namespace
void ReadDeadMarker(const Objects& o, DeadMarker* d) {
    *d = DeadMarker{};
    Handle ic, dh;
    if (!IconArrayHandle(o, &ic) || !GetMember(o, &dh, &ic, hash::DeadIcon)) return;
    bool v = false;
    if (GetBool(o, &v, &dh, hash::IsValid)) d->valid = v ? Tri::True : Tri::False;
    d->hasPos = GetVec3(o, d->pos, &dh, hash::Pos);
}
int ReadQuestMarkers(const Objects& o, QuestMarker* out, int cap) {
    Handle ic;
    if (!IconArrayHandle(o, &ic)) return 0;
    int n = 0;
    for (int i = 0; i < kQuestSlots && i < cap; i++) {
        out[i] = QuestMarker{};
        Handle e;
        if (!GetElement(o, &e, &ic, kChallengeIcon, i)) { n = i + 1; continue; }
        bool v = false;
        if (GetBool(o, &v, &e, kIsDisplay)) out[i].shown = v ? Tri::True : Tri::False;
        out[i].hasPos = GetVec3(o, out[i].pos, &e, hash::Pos);
        n = i + 1;
    }
    return n;
}
Tri VisitFlag(const Objects& o, uint32_t nh) {
    Handle st;
    bool b = false;
    if (!GetStruct(o, &st, hash::IsVisitLocation) || !GetBool(o, &b, &st, nh)) return Tri::Unknown;
    return b ? Tri::True : Tri::False;
}
Tri CaveGemFlag(const Objects& o, uint32_t nh) {
    Handle st;
    bool b = false;
    if (!GetStruct(o, &st, kIsGetCaveMasterMedal) || !GetBool(o, &b, &st, nh)) return Tri::Unknown;
    return b ? Tri::True : Tri::False;
}
uintptr_t LargeDungeonMgr(const Objects& o) { return SceneManager(o, off::IdLargeDungeonMapMgr, off::TypeKeyLargeDungeonMapMgr); }
bool TempleRecord(uintptr_t mgr, int index, uint32_t* h, int32_t* k) {
    if (!mgr || index < 0 || index > 15) return false;
    const uintptr_t rec = mgr + 0x18 + 0x208ull * (uintptr_t)index;
    return Rd<uint32_t>(rec + 0x54, *h) && Rd<int32_t>(rec + 0x58, *k);
}
bool IconSlot(const Objects& o, uint32_t arrayHash, int index, Handle* out) {
    Handle ic;
    return IconArrayHandle(o, &ic) && GetElement(o, out, &ic, arrayHash, index);
}
int IconLength(const Objects& o, uint32_t arrayHash) {
    Handle ic;
    int n = 0;
    if (!IconArrayHandle(o, &ic) || !GetArrayLength(o, &n, &ic, arrayHash) || n < 0) return -1;
    return n;
}

/* ================================================================== calls that act */
bool EquipFromPouch(const Objects& o, int tab, int index) {
    return Bit0(Fn<uint32_t (*)(uintptr_t, uint32_t, int, uint32_t)>(off::PouchModelEquipFromPouch)(o.P, (uint32_t)tab, index, 0xFFFFFFFFu));
}
uint64_t UnequipTab(const Objects& o, int tab, int index) {
    return Fn<uint64_t (*)(uintptr_t, uint32_t, uint32_t, uint32_t, uint8_t, uint8_t)>(off::PouchModelUnequipTab)(
        o.P, (uint32_t)tab, (uint32_t)index, 0xFFFFFFFFu, 0, 1);
}
uint32_t ApplyEquipmentToPlayer(const Objects& o) {
    return Fn<uint32_t (*)(uintptr_t)>(off::PouchModelApplyEquipmentToPlayer)(o.P);
}
uint64_t RemoveByKind(const Objects& o, int tab, int index) {
    return Fn<uint64_t (*)(uintptr_t, uint32_t, uint32_t, uint32_t, int, int)>(off::PouchModelRemoveByKind)(
        o.P, (uint32_t)tab, (uint32_t)index, 0, 3, 0);
}
bool UseItem(const Objects& o, int tab, int index) {
    return Bit0(Fn<uint32_t (*)(uintptr_t, int, int)>(off::PouchUseItem)(o.P, tab, index));
}
bool CarryAdd(const Objects& o, int index) {
    return Bit0(Fn<uint32_t (*)(uintptr_t, uint32_t, uint32_t, uint32_t)>(off::PouchCarryAdd)(o.P, 5, (uint32_t)index, 1));
}
bool CancelCarry(const Objects& o) {
    return Bit0(Fn<uint32_t (*)(uintptr_t, uint64_t)>(off::PouchCancelCarry)(o.P, 0));
}
bool CarryRemoveIndex(uintptr_t P, int index) {
    return Bit0(Fn<uint32_t (*)(uintptr_t, uint32_t, uint32_t, uint64_t)>(off::PouchCarryRemoveIndex)(P, 5, (uint32_t)index, 1));
}
void WarpToLocation(uintptr_t warpMgr, const char* startPosName) {
    const char* namePtr = startPosName;   /* the call takes the address of a const char* that points at the name */
    Fn<void (*)(uintptr_t, const char* const*)>(off::WarpMgrWarpToLocation)(warpMgr, &namePtr);
}
bool WriteCarryMode(const Objects& o, uint8_t v) { return o.P && mem::Wr<uint8_t>(o.P + pf::CarryMode, v); }
bool WriteEatKind(const Objects& o, int32_t v) { return o.P && mem::Wr<int32_t>(o.P + pf::EatMotionKind, v); }
bool ReadEatOwner(const Objects& o, int32_t* v) { return o.P && Rd<int32_t>(o.P + pf::EatOwnerId, *v); }
bool WriteEatOwner(const Objects& o, int32_t v) { return o.P && mem::Wr<int32_t>(o.P + pf::EatOwnerId, v); }
bool ReadPlayerRequestId(const Objects& o, int32_t* v) { return o.A && Rd<int32_t>(o.A + 0x380, *v); }
uint32_t PushCarryToBox(const Objects& o) { return Fn<uint32_t (*)(uintptr_t, uint32_t)>(off::PouchPushCarryToBox)(o.P, 1); }
namespace {
inline uintptr_t RawPtr(uintptr_t a) { return *reinterpret_cast<const volatile uint64_t*>(a); }
inline bool Plausible(uintptr_t p) { return p >= 0x10000 && p < (1ull << 39) && (p & 7) == 0; }
}  // namespace
uintptr_t H2Pouch() {
    const uintptr_t p = RawPtr(mem::Base() + off::PouchModel);
    return Plausible(p) ? p : 0;
}
bool H2Phase(uint8_t* phase) {
    const uintptr_t as = RawPtr(mem::Base() + off::ActorSysVar);
    if (!Plausible(as)) return false;
    *phase = *reinterpret_cast<const volatile uint8_t*>(as + 0x424);
    return true;
}
void H2SetCarryMode(uintptr_t P) {
    volatile uint8_t* m = reinterpret_cast<volatile uint8_t*>(P + pf::CarryMode);
    if (*m == 0) *m = 1;
}
void H2ReadCarry(uintptr_t P, H2Carry* r) {
    *r = H2Carry{};
    const uintptr_t e = RawPtr(P + pf::EquipmentUser);
    const uintptr_t a = Plausible(e) ? RawPtr(e + ef::Actor) : 0;
    const uintptr_t a228 = Plausible(a) ? RawPtr(a + 0x228) : 0;
    const uintptr_t l = Plausible(a228) ? RawPtr(a228 + 0x308) : 0;
    if (!Plausible(l)) return;
    r->ok = true;
    r->lift = *reinterpret_cast<const volatile uint32_t*>(l + 0x98);
    r->lser = *reinterpret_cast<const volatile uint32_t*>(l + 0xe0);
    r->lslot = *reinterpret_cast<const volatile uint64_t*>(l + 0xd8);
    r->mode = *reinterpret_cast<const volatile uint8_t*>(P + pf::CarryMode);
    r->n = *reinterpret_cast<const volatile int32_t*>(P + pf::CarryCount);
    if (!LifterLifting(r->lift)) return;
    const uintptr_t box = Fn<uintptr_t (*)()>(off::PlayerGetCarryBoxEntry)();   /* a static empty entry (serial -1) when there is none */
    r->boxAsked = true;
    if (!Plausible(box)) return;
    r->bser = *reinterpret_cast<const volatile uint32_t*>(box + 0x10);
    r->bslot = *reinterpret_cast<const volatile uint64_t*>(box + 8);
}
bool H2SceneSys468(uint8_t* v) {
    const uintptr_t var = RawPtr(mem::Base() + off::SceneSysSlot);
    if (!Plausible(var)) return false;
    const uintptr_t sys = RawPtr(var);
    if (!Plausible(sys)) return false;
    *v = *reinterpret_cast<const volatile uint8_t*>(sys + 0x468);
    return true;
}
bool DispatchAction(uintptr_t S, int id) { return Bit0(Fn<uint32_t (*)(uintptr_t, uint32_t)>(off::PouchScreenDispatchAction)(S, (uint32_t)id)); }
uintptr_t FindCell(uintptr_t S, int cell) { return Fn<uintptr_t (*)(uintptr_t, int)>(off::PouchScreenFindCell)(S, cell); }
void CellSetCount(uintptr_t cell, int n) { Fn<void (*)(uintptr_t, int)>(off::PouchCellSetCount)(cell, n); }
void CellClear(uintptr_t cell) { Fn<void (*)(uintptr_t)>(off::PouchCellClear)(cell); }
bool ReadCursor(const Objects& o, int page, int32_t* v) { return o.P && page >= 0 && page <= 8 && Rd<int32_t>(o.P + pf::PageCursor + 4ull * (uintptr_t)page, *v); }
bool WriteCursor(const Objects& o, int page, int32_t v) { return o.P && page >= 0 && page <= 8 && mem::Wr<int32_t>(o.P + pf::PageCursor + 4ull * (uintptr_t)page, v); }
void SetStringHash(const Objects& o, const Handle* h, uint32_t m, uint32_t v) {
    Fn<uint32_t (*)(uintptr_t, uint32_t, const Handle*, uint32_t)>(off::GmdSetStringHash)(o.S, v, h, m);
}
void SetVec2(const Objects& o, const Handle* h, uint32_t m, const float in[2]) {
    Fn<uint32_t (*)(uintptr_t, const float*, const Handle*, uint32_t)>(off::GmdSetVec2)(o.S, in, h, m);
}
void SetVec3(const Objects& o, const Handle* h, uint32_t m, const float in[3]) {
    Fn<uint32_t (*)(uintptr_t, const float*, const Handle*, uint32_t)>(off::GmdSetVec3)(o.S, in, h, m);
}
void SetBool(const Objects& o, const Handle* h, uint32_t m, bool v) {
    Fn<uint32_t (*)(uintptr_t, uint32_t, const Handle*, uint32_t)>(off::GmdSetBool)(o.S, v ? 1u : 0u, h, m);
}

/* ================================================================== reads for the log lines */
uint32_t GameMurmur3(const char* s) { return Fn<uint32_t (*)(const char*, uint32_t)>(off::Murmur3Hash32)(s, 0); }
bool ReadEqSlot(const Objects& o, int k, uint32_t* state, uint64_t* handle) {
    if (!o.E) return false;
    const bool a = Rd<uint32_t>(o.E + ef::SlotState + 8ull * (uintptr_t)k, *state);
    const bool b = Rd<uint64_t>(o.E + ef::SlotHandle + 8ull * (uintptr_t)k, *handle);
    return a && b;
}
bool WorldFlags(const Objects& o, uint64_t* bits) { return o.W && Rd<uint64_t>(o.W + 0x658, *bits); }
bool WorldPos660(const Objects& o, float out[3]) {
    return o.W && Rd<float>(o.W + 0x660, out[0]) && Rd<float>(o.W + 0x664, out[1]) && Rd<float>(o.W + 0x668, out[2]);
}
bool MenuByte(const Objects& o, uint8_t* v) { return o.P && Rd<uint8_t>(o.P + pf::MenuByte, *v); }

}  // namespace totkcmp::game
