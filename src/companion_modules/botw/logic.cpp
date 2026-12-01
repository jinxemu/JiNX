// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* BotW 1.9.0 companion module: pure logic. See logic.hpp. */
#include "logic.hpp"

#include <cstring>
#include <initializer_list>

namespace botwcmp {

/* ================================================================== JsonWriter */
void JsonWriter::Reset() {
    m_len = 0;
    m_overflow = false;
    m_depth = 0;
    m_needComma = 0;
    m_afterKey = false;
    if (m_cap) m_buf[0] = 0;
}

void JsonWriter::Put(char c) {
    if (m_len + 1 >= m_cap) { m_overflow = true; return; }
    m_buf[m_len++] = c;
    m_buf[m_len] = 0;
}

void JsonWriter::PutRaw(const char* s, size_t n) {
    for (size_t i = 0; i < n; i++) Put(s[i]);
}

void JsonWriter::Sep() {
    if (m_afterKey) { m_afterKey = false; return; }
    if (m_depth > 0 && (m_needComma & (1u << m_depth))) Put(',');
    if (m_depth > 0) m_needComma |= (1u << m_depth);
}

void JsonWriter::BeginObject() {
    Sep();
    Put('{');
    if (m_depth < 31) m_depth++; else m_overflow = true;
    m_needComma &= ~(1u << m_depth);
}
void JsonWriter::EndObject() {
    Put('}');
    if (m_depth > 0) m_depth--;
}
void JsonWriter::BeginArray() {
    Sep();
    Put('[');
    if (m_depth < 31) m_depth++; else m_overflow = true;
    m_needComma &= ~(1u << m_depth);
}
void JsonWriter::EndArray() {
    Put(']');
    if (m_depth > 0) m_depth--;
}
void JsonWriter::Key(const char* k) {
    Str(k);
    Put(':');
    m_afterKey = true;
}
void JsonWriter::Str(const char* s) { StrN(s, s ? StrLen(s) : 0); }
void JsonWriter::StrN(const char* s, size_t n) {
    Sep();
    Put('"');
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        const unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') { Put('\\'); Put((char)c); }
        else if (c == '\n') { Put('\\'); Put('n'); }
        else if (c == '\r') { Put('\\'); Put('r'); }
        else if (c == '\t') { Put('\\'); Put('t'); }
        else if (c < 0x20) { PutRaw("\\u00", 4); Put(hex[c >> 4]); Put(hex[c & 15]); }
        else Put((char)c);
    }
    Put('"');
}
void JsonWriter::UInt(uint64_t v) {
    Sep();
    char t[24];
    int n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) Put(t[--n]);
}
void JsonWriter::Int(int64_t v) {
    if (v < 0) {
        Sep();
        Put('-');
        m_afterKey = true;   /* the digits follow without a separator */
        UInt((uint64_t)0 - (uint64_t)v);
    } else {
        UInt((uint64_t)v);
    }
}
void JsonWriter::Bool(bool v) { Sep(); PutRaw(v ? "true" : "false", v ? 4 : 5); }
void JsonWriter::Null() { Sep(); PutRaw("null", 4); }
void JsonWriter::Fixed(int64_t scaled, int decimals) {
    if (decimals <= 0) { Int(scaled); return; }
    Sep();
    uint64_t mag = scaled < 0 ? (uint64_t)0 - (uint64_t)scaled : (uint64_t)scaled;
    uint64_t p = 1;
    for (int i = 0; i < decimals; i++) p *= 10;
    if (scaled < 0) Put('-');
    uint64_t ip = mag / p, fp = mag % p;
    char t[24];
    int n = 0;
    do { t[n++] = (char)('0' + ip % 10); ip /= 10; } while (ip);
    while (n) Put(t[--n]);
    Put('.');
    char f[20];
    for (int i = decimals - 1; i >= 0; i--) { f[i] = (char)('0' + fp % 10); fp /= 10; }
    PutRaw(f, (size_t)decimals);
}
void JsonWriter::Float(float v, int decimals) {
    if (!Finite(v) || v > 1.0e12f || v < -1.0e12f) { Null(); return; }
    float s = v;
    for (int i = 0; i < decimals; i++) s *= 10.0f;
    Fixed(RoundF(s), decimals);
}

/* ================================================================== helpers */
uint64_t Fnv1a(const void* data, size_t n, uint64_t h) {
    const unsigned char* p = (const unsigned char*)data;
    for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 0x100000001b3ull; }
    return h;
}
uint64_t FnvStr(const char* s, uint64_t h) {
    if (!s) return Fnv1a("\xff", 1, h);
    while (*s) { h ^= (unsigned char)*s++; h *= 0x100000001b3ull; }
    h ^= 0; h *= 0x100000001b3ull;   /* terminator, so "ab"+"c" != "a"+"bc" */
    return h;
}
uint64_t CodeHash(const uint32_t* words, int n) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (int i = 0; i < n; i++) {
        const uint8_t b[4] = {(uint8_t)words[i], (uint8_t)(words[i] >> 8), (uint8_t)(words[i] >> 16), (uint8_t)(words[i] >> 24)};
        h = Fnv1a(b, 4, h);
    }
    return h;
}
uint64_t FnvU64(uint64_t v, uint64_t h) { return Fnv1a(&v, sizeof v, h); }

bool Finite(float v) { return v == v && v - v == 0.0f; }
int64_t RoundF(float v) {
    if (!Finite(v)) return 0;
    double d = (double)v;
    if (d > 9.0e15) d = 9.0e15;
    if (d < -9.0e15) d = -9.0e15;
    return (int64_t)(d < 0 ? d - 0.5 : d + 0.5);
}
size_t StrLen(const char* s) {
    size_t n = 0;
    if (s) while (s[n]) n++;
    return n;
}
bool StrEq(const char* a, const char* b) {
    if (!a || !b) return false;
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
bool StartsWith(const char* s, const char* prefix) {
    if (!s || !prefix) return false;
    while (*prefix) if (*s++ != *prefix++) return false;
    return true;
}
size_t CopyStr(char* dst, size_t cap, const char* src) {
    if (!cap) return 0;
    size_t n = 0;
    if (src) while (src[n] && n + 1 < cap) { dst[n] = src[n]; n++; }
    dst[n] = 0;
    return n;
}

/* atan on [0, 1] by a minimax polynomial (error ~1e-5 rad), extended by symmetry. */
static float AtanUnit(float t) {
    const float t2 = t * t;
    return t * (0.99997726f + t2 * (-0.33262347f + t2 * (0.19354346f + t2 * (-0.11643287f + t2 * (0.05265332f + t2 * -0.01172120f)))));
}
float Atan2Deg(float y, float x) {
    constexpr float kPi = 3.14159265358979f;
    constexpr float kDeg = 57.2957795130823f;
    const float ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    if (ax == 0.0f && ay == 0.0f) return 0.0f;
    float a = ax >= ay ? AtanUnit(ay / ax) : (kPi / 2 - AtanUnit(ax / ay));
    if (x < 0) a = kPi - a;
    if (y < 0) a = -a;
    return a * kDeg;
}
int FacingDeg(float m02, float m22) {
    if (!Finite(m02) || !Finite(m22)) return 0;
    float d = Atan2Deg(m02, -m22);
    if (d < 0) d += 360.0f;
    int r = (int)RoundF(d);
    if (r >= 360) r -= 360;
    if (r < 0) r += 360;
    return r;
}
int AngleDiff(int a, int b) {
    int d = (a - b) % 360;
    if (d < 0) d += 360;
    return d > 180 ? 360 - d : d;
}

const char* AreaFor(const char* type, const char* name) {
    if (!type) return nullptr;
    if (StrEq(name, "FinalTrial") || StrEq(type, "AocField")) return "trial";
    if (StrEq(type, "MainField")) return "overworld";
    if (StrEq(type, "CDungeon")) return "shrine";
    if (StrEq(type, "MainFieldDungeon")) return StartsWith(name, "Remains") ? "divine_beast" : "trial";
    return nullptr;
}

const char* EffectKind(int id) {
    switch (id) {
    case -1: return "hearts";
    case 2: return "extra_hearts";
    case 4: return "heat_resist";
    case 5: return "cold_resist";
    case 6: return "shock_resist";
    case 10: return "attack_up";
    case 11: return "defense_up";
    case 12: return "stealth";
    case 13: return "speed";
    case 14: return "stamina";
    case 15: return "extra_stamina";
    case 16: return "fire_resist";
    default: return "unknown";
    }
}

const char* const kCategoryIds[kCategoryCount] = {"weapons", "bows", "arrows", "shields", "armor", "materials", "food", "key"};
int CategoryIndex(int type) {
    switch (type) {
    case 0: return 0;
    case 1: return 1;
    case 2: return 2;
    case 3: return 3;
    case 4: case 5: case 6: return 4;
    case 7: return 5;
    case 8: return 6;
    case 9: return 7;
    default: return -1;
    }
}
const char* CategoryFor(int type) {
    const int i = CategoryIndex(type);
    return i < 0 ? nullptr : kCategoryIds[i];
}

/* ================================================================== items */
int32_t ItemCount(const ItemFields& it) {
    switch (it.type) {
    case 2: case 7: case 8: case 9: return it.value;
    default: return 1;
    }
}

namespace {
struct Buf {
    char* p;
    size_t cap, n;
    bool bad;
    void C(char c) { if (n + 1 >= cap) { bad = true; return; } p[n++] = c; p[n] = 0; }
    void S(const char* s) { while (s && *s) C(*s++); }
    void U(uint64_t v) { char t[24]; int k = 0; do { t[k++] = (char)('0' + v % 10); v /= 10; } while (v); while (k) C(t[--k]); }
    void I(int64_t v) { if (v < 0) { C('-'); U((uint64_t)0 - (uint64_t)v); } else U((uint64_t)v); }
    void H(uint32_t v) {
        static const char hx[] = "0123456789abcdef";
        char t[8]; int k = 0;
        do { t[k++] = hx[v & 15]; v >>= 4; } while (v);
        while (k) C(t[--k]);
    }
};
}  // namespace

size_t ItemKeyPrefix(const ItemFields& it, char* out, size_t cap) {
    Buf b{out, cap, 0, false};
    if (cap) out[0] = 0;
    b.S("item:");
    b.S(it.name);
    b.C('|');
    if (it.type == 0 || it.type == 1 || it.type == 3) {
        b.S("m:"); b.H(it.f88); b.C('.'); b.I(it.f80);
        b.S("|d:"); b.I(it.value / 100);
    } else if (it.type == 8) {
        b.S("f:"); b.I(RoundF(it.f8c)); b.C('.'); b.I(RoundF(it.f90 * 100.0f)); b.C('.');
        b.I(it.f80); b.C('.'); b.I(it.f84); b.C('.'); b.I((int32_t)it.f88);
    } else {
        b.C('-');
    }
    return b.bad ? 0 : b.n;
}

bool KeyHasPrefix(const char* key, const char* prefix, size_t plen) {
    if (!key || !prefix) return false;
    for (size_t i = 0; i < plen; i++)
        if (key[i] != prefix[i] || !key[i]) return false;
    return key[plen] == '|' && key[plen + 1] == 'n' && key[plen + 2] == ':';
}
int KeyOrdinal(const char* const* keys, int n, const char* prefix, size_t plen) {
    int ord = 1;
    for (int i = 0; i < n; i++)
        if (KeyHasPrefix(keys[i], prefix, plen)) ord++;
    return ord;
}

size_t ItemKeyFinish(char* key, size_t len, size_t cap, int ordinal) {
    Buf b{key, cap, len, false};
    b.S("|n:");
    b.I(ordinal);
    return b.bad ? 0 : b.n;
}

/* ================================================================== actions */
static bool IsFalse(Tri t) { return t == Tri::False; }
static bool IsTrue(Tri t) { return t == Tri::True; }

/* The prohibition flag the eat/use button uses: EatProhibition when the item has EatItem, else UseProhibition. */
static Tri EatProhibitionFor(const ItemTags& tg, const PlayerGates& g) {
    if (tg.eatItem == Tri::Unknown) return Tri::Unknown;
    return IsTrue(tg.eatItem) ? g.eatProhibition : g.useProhibition;
}

uint32_t ActionsFor(const ItemFields& it, const ItemTags& tg, const PlayerGates& g) {
    /* No actions in v1: HeroSoul / WarpIcon items, key items, "Use" items (CanUse without EatItem).
       A tag that could not be tested (Unknown) counts against the item. */
    if (it.type == 9) return 0;
    if (!IsFalse(tg.heroSoul) || !IsFalse(tg.warpIcon)) return 0;
    if (tg.canUse == Tri::Unknown || tg.eatItem == Tri::Unknown) return 0;
    if (IsTrue(tg.canUse) && IsFalse(tg.eatItem)) {
        /* "Use" / "Drink" items (CanUse without EatItem): only elixirs/drinks (DrinkItem) and the fairy get `eat` (the popup button
           is Use / Drink and UseProhibition gates it); never Hold or anything else. Other "Use" items stay without actions. */
        const bool useKind = (it.type == 7 || it.type == 8) && (IsTrue(tg.drinkItem) || IsTrue(tg.fairy) || StrEq(it.name, kFairyName));
        return (useKind && ItemCount(it) > 0 && g.heldUsed == 0 && IsFalse(EatProhibitionFor(tg, g))) ? (uint32_t)kActEat : 0u;
    }

    const int32_t count = ItemCount(it);
    const bool sword502 = StrEq(it.name, "Weapon_Sword_502");
    const bool notHeld = g.heldUsed == 0;
    const bool canHold = g.heldUsed < 5;
    uint32_t m = 0;

    /* eat: count > 0, nothing held, tag CanUse, and the prohibition false: EatProhibition
       with tag EatItem, else UseProhibition. DrinkItem only relabels the button. (CanUse without EatItem returned
       above: the "Use" button is not exposed in v1.) */
    if ((it.type == 7 || it.type == 8) && count > 0 && notHeld && IsTrue(tg.canUse) && IsFalse(EatProhibitionFor(tg, g)))
        m |= kActEat;

    const bool equipOk = IsFalse(g.changeEquipProhibition) &&
                         !(it.type <= 3 && !IsFalse(g.wlock)) &&
                         !(!IsFalse(g.ms) && (it.type == 0 || sword502));
    if (it.type >= 0 && it.type <= 6 && !it.equipped && equipOk) m |= kActEquip;
    if ((it.type == 0 || it.type == 1 || (it.type >= 3 && it.type <= 6)) && it.equipped && equipOk) m |= kActUnequip;

    if ((it.type == 0 || it.type == 1 || it.type == 3) && IsFalse(tg.important) && IsFalse(g.wlock) &&
        IsFalse(g.busyDrop) && IsFalse(g.trashProhibition) && IsFalse(g.s11) && !(!IsFalse(g.ms) && sword502))
        m |= kActDrop;

    if (it.type == 7 && count > 0 && canHold && IsFalse(g.busyHold) && IsFalse(tg.noHold) && IsFalse(g.s11) &&
        IsFalse(g.holdx) && IsFalse(g.carryProhibition))
        m |= kActHold;

    if (g.none) m &= ~(kActDrop | kActHold);   /* P_busyDrop / P_busyHold are true without a player */
    return m;
}

static const struct { uint32_t bit; const char* name; } kActNames[] = {
    {kActEat, "eat"}, {kActEquip, "equip"}, {kActUnequip, "unequip"}, {kActDrop, "drop"}, {kActHold, "hold"},
};

void WriteActions(JsonWriter& w, uint32_t mask) {
    w.BeginArray();
    for (const auto& a : kActNames)
        if (mask & a.bit) w.Str(a.name);
    w.EndArray();
}
const char* EatWord(const ItemTags& t) {
    if (t.drinkItem == Tri::True) return "Drink";
    if (t.eatItem == Tri::True) return "Eat";
    return "Use";
}
void WriteLabels(JsonWriter& w, uint32_t mask, const char* eatWord) {
    if (!mask) return;
    w.Key("labels");
    w.BeginObject();
    if (mask & kActEat) w.KStr("eat", eatWord ? eatWord : "Eat");
    if (mask & kActEquip) w.KStr("equip", "Equip");
    if (mask & kActUnequip) w.KStr("unequip", "Remove");
    if (mask & kActDrop) w.KStr("drop", "Drop");
    if (mask & kActHold) w.KStr("hold", "Hold");
    w.EndObject();
}
const char* ConfirmText(int id) {
    if (id == -1) return "You cannot recover any more hearts.";
    if (id == 14) return "You cannot recover any more stamina.";
    return nullptr;
}
const char* MenuActionBlocker(const MenuGateIn& in) {
    if (!in.uiMgr) return "unknown";
    if (in.eventRunning) return "in_cutscene";
    if (in.pauseMode != 1 || in.phase != 0 || !in.screen46) return "in_menu";
    if (in.popupPresent || in.confirmPresent) return "in_menu";
    return nullptr;
}
void ActionList(uint32_t mask, char* out, size_t cap) {
    Buf b{out, cap, 0, false};
    if (cap) out[0] = 0;
    bool first = true;
    for (const auto& a : kActNames) {
        if (!(mask & a.bit)) continue;
        if (!first) b.C(',');
        b.S(a.name);
        first = false;
    }
    if (first) b.C('-');
}
uint32_t ActionBit(const char* name) {
    for (const auto& a : kActNames)
        if (StrEq(name, a.name)) return a.bit;
    return 0;
}

static char TriCh(Tri t) { return t == Tri::True ? '1' : (t == Tri::False ? '0' : '?'); }
void EatConditions(const ItemFields& it, const ItemTags& tg, const PlayerGates& g, char* out, size_t cap) {
    Buf b{out, cap, 0, false};
    if (cap) out[0] = 0;
    b.S("type78="); b.C((it.type == 7 || it.type == 8) ? '1' : '0');
    b.S(" canuse="); b.C(TriCh(tg.canUse));
    b.S(" eatitem="); b.C(TriCh(tg.eatItem));
    b.S(" drink="); b.C(TriCh(tg.drinkItem));
    b.S(" hs="); b.C(TriCh(tg.heroSoul));
    b.S(" wi="); b.C(TriCh(tg.warpIcon));
    b.S(" held0="); b.C(g.heldUsed == 0 ? '1' : '0');
    b.S(" eatP="); b.C(TriCh(g.eatProhibition));
    b.S(" useP="); b.C(TriCh(g.useProhibition));
    b.S(" prohibit="); b.S(IsTrue(tg.eatItem) ? "eatP:" : (IsFalse(tg.eatItem) ? "useP:" : "?:"));
    b.C(TriCh(EatProhibitionFor(tg, g)));
    b.S(" n="); b.I(ItemCount(it));
}

const char* RefuseReasonForItem(uint32_t action, const ItemFields& it, const PlayerGates& g) {
    switch (action) {
    case kActEat: return "not_edible";
    case kActEquip: return it.equipped ? "already_equipped" : "cannot_equip";
    case kActUnequip: return !it.equipped ? "not_equipped" : "cannot_equip";
    case kActDrop: return "cannot_drop";
    case kActHold: return g.heldUsed >= 5 ? "hands_full" : "unknown";
    default: return "unknown";
    }
}

/* ================================================================== menu-free item actions */
bool ActionNeedsHolder(uint32_t action, bool equipped) {
    (void)equipped;
    return action == kActHold;
}

int ModelSlotForType(int type) {
    switch (type) {
    case 0: return 0;
    case 1: return 2;
    case 3: return 1;
    case 4: return 3;
    case 5: return 4;
    case 6: return 5;
    default: return -1;
    }
}

namespace {
void AddGroup(Plan* p, bool check, bool hold, std::initializer_list<Op> ops) {
    Group& g = p->g[p->n++];
    g = Group{};
    g.checkAction = check;
    g.hold = hold;
    for (Op o : ops) {
        g.ops[g.n++] = o;
    }
}
}  // namespace

void BuildPlan(uint32_t action, int type, bool equipped, int units, Plan* out, EatKind eatKind, const EatConfirms& confirms, bool menu) {
    *out = Plan{};
    const bool gear = type == 0 || type == 1 || type == 3 || (type >= 4 && type <= 6);
    switch (action) {
    case kActEquip:
        if (type == 2) { if (!menu) AddGroup(out, true, false, {Op::PmdmEquip}); }   /* menu: arrows are refused */
        else if (gear) { if (menu) AddGroup(out, true, false, {Op::MenuEquip, Op::UiRequest}); else AddGroup(out, true, false, {Op::PmdmEquip, Op::ModelEquip, Op::UiRequest}); }
        break;
    case kActUnequip:
        if (gear) { if (menu) AddGroup(out, true, false, {Op::MenuUnequip, Op::UiRequest}); else AddGroup(out, true, false, {Op::PmdmUnequip, Op::ModelUnequip, Op::UiRequest}); }
        break;
    case kActDrop:
        if (type == 0 || type == 1 || type == 3) {
            if (equipped) { if (menu) AddGroup(out, true, false, {Op::MenuUnequip, Op::UiRequest}); else AddGroup(out, true, false, {Op::PmdmUnequip, Op::ModelUnequip, Op::UiRequest}); }
            AddGroup(out, true, false, {Op::PmdmTrash});
        }
        break;
    case kActEat:
        if (!EatKindConfirmed(eatKind, confirms)) break;
        if (eatKind == EatKind::Raw7 || eatKind == EatKind::Fairy) {   /* raw type 7; the fairy follows the same rule (OFF) */
            if (type == 7) AddGroup(out, true, false, {Op::EatReadHearts, Op::EatConvert, Op::EatHeal, Op::PouchUse});
        } else if (eatKind == EatKind::Raw8 || eatKind == EatKind::Cooked || eatKind == EatKind::Drink) {
            if (type == 8) {   /* type 8; the effect read refuses the cases that are not known to work */
                AddGroup(out, true, false, {Op::EatReadOut, Op::EatStats, Op::EatClear, Op::EatBuff, Op::EatHealOut, Op::PouchUse});
                if (confirms.sound && !menu) AddGroup(out, false, false, {Op::EatSound});   /* menu: no sound */
            }
        }
        break;
    case kActHold:
        if (type == 7) {
            if (units < 1) units = 1;
            if (units > 5) units = 5;
            for (int i = 0; i < units; i++) AddGroup(out, i == 0, true, {Op::PmdmTrash});
        }
        break;
    default: break;
    }
}

bool MenuPathVisible(int32_t itemTab, int32_t center, int32_t target, float off, bool cellFound) {
    const bool settled = target == center && off == off && off > -0.1f && off < 0.1f;
    return cellFound && settled && itemTab == center;
}
void PinIconName(int32_t kind, char* out, size_t cap) {
    static const char* const col[5] = {"red", "blue", "yellow", "green", "purple"};
    Buf b{out, cap, 0, false};
    if (cap) out[0] = 0;
    if (kind >= 37 && kind <= 41) b.S(col[kind - 37]);
    else if (kind >= 27 && kind <= 36) { b.S("stamp_"); b.C((char)('0' + (kind - 27))); }
    else b.S("pin");
}
int PinSlotForKind(int32_t kind) {
    if (kind >= 27 && kind <= 32) return kind - 27;
    if (kind >= 37 && kind <= 41) return 6 + (kind - 37);
    if (kind >= 33 && kind <= 35) return 11 + (kind - 33);
    return -1;
}
PinReq PinRequestFromIcon(const char* icon, int32_t* kind) {
    static const char* const col[5] = {"red", "blue", "yellow", "green", "purple"};
    if (!icon) return PinReq::Bad;
    if (StrEq(icon, "pin")) return PinReq::AnyPin;
    for (int i = 0; i < 5; i++) if (StrEq(icon, col[i])) { *kind = 37 + i; return PinReq::Kind; }
    if (icon[0] == 's' && icon[1] == 't' && icon[2] == 'a' && icon[3] == 'm' && icon[4] == 'p' && icon[5] == '_' && icon[6] >= '0' && icon[6] <= '9' && icon[7] == 0) {
        *kind = 27 + (icon[6] - '0');
        return PinReq::Kind;
    }
    return PinReq::Bad;
}
int FirstFreePinColor(const bool used[5]) {
    for (int i = 0; i < 5; i++) if (!used[i]) return i;
    return -1;
}
void MapEntryId(char* out, size_t cap, const char* prefix, int idx, float x, float z) {
    Buf b{out, cap, 0, false};
    if (cap) out[0] = 0;
    b.S(prefix);
    if (idx >= 0) { b.C(':'); b.I(idx); }
    b.C(':'); b.I(RoundF(x));
    b.C(':'); b.I(RoundF(z));
}
int FindCellIndex(const int32_t* slots, int n, int32_t slot) {
    for (int k = 0; k < n; k++) if (slots[k] == slot) return k;
    return -1;
}
int PanelIndexForTab(const uint32_t* tabs, const bool* present, int n, int32_t tab) {
    for (int i = 0; i < n; i++) if (present[i] && (int32_t)tabs[i] == tab) return i;
    return -1;
}

int EatHealTotal(int hearts, int converted) { return (hearts > 0 && converted > 0) ? converted : 0; }
EatHearts EatHeartsCheck(int before, int after, int total, int maxHearts, uint64_t elapsedMs) {
    if (total <= 0) return EatHearts::Ok;
    if (after >= before + total) return EatHearts::Ok;
    if (elapsedMs < 1000) return EatHearts::Pending;
    return (after > before || before >= maxHearts) ? EatHearts::Ok : EatHearts::NotHealed;
}

int HoldUnits(int wanted, int heldUsed, int count) {
    int n = wanted;
    const int freeSlots = 5 - heldUsed;
    if (n > freeSlots) n = freeSlots;
    if (n > count) n = count;
    return n < 0 ? 0 : n;
}
bool HoldUnitOk(int heldUsed, int count, Tri holdx) { return heldUsed >= 0 && heldUsed < 5 && count >= 1 && holdx == Tri::False; }

Recheck RecheckItem(bool found, bool samePtr, bool sameKey, bool sameState, uint32_t actions, uint32_t bit) {
    if (!found || !samePtr || !sameKey || !sameState) return Recheck::Stale;
    return (actions & bit) ? Recheck::Ok : Recheck::Refused;
}

bool StaminaWheels(float raw, float* out) {
    if (!Finite(raw) || raw < 0.0f) return false;
    *out = raw / 1000.0f;
    return true;
}

bool ActionNeedsTrigger(uint32_t action, int type, bool equipped) {
    const bool gear = type == 0 || type == 1 || type == 3 || (type >= 4 && type <= 6);
    switch (action) {
    case kActEquip:
    case kActUnequip: return gear;
    case kActDrop: return equipped && (type == 0 || type == 1 || type == 3);
    case kActHold: return type == 7;
    default: return false;
    }
}
bool HoldSpawnReady(const HoldSpawnInputs& in) {
    return in.pauseMode == 0 && in.gameplay && in.player && in.heldMgr && in.holdxClear == Tri::True && in.busyHold == Tri::False;
}
bool TriggerReady(const TriggerInputs& in) {
    return in.pauseMode == 0 && !in.worldPaused && in.gameplay && in.wlock == Tri::False && in.busyDrop == Tri::False &&
           in.busyHold == Tri::False && in.ms == Tri::False && in.s11 == Tri::False && !in.otherAction;
}
void Trigger::Begin(bool isHold, uint64_t lastModelFrame, uint64_t nowMs) {
    *this = Trigger{};
    m_state = State::Armed;
    m_hold = isHold;
    m_frame = lastModelFrame;
    m_beginMs = nowMs;
}
Trigger::Do Trigger::Step(const In& in) {
    switch (m_state) {
    case State::Armed:
        if (in.frame <= m_frame) return Do::None;   /* one frame after the last model call */
        m_state = State::WaitReady;
        [[fallthrough]];
    case State::WaitReady:
        if (in.ready) { m_state = State::Sent; m_sent = true; m_sentMs = in.nowMs; return m_hold ? Do::SendHold : Do::SendClosed; }
        if (in.nowMs - m_beginMs > kReadyWaitMs) return Done(m_hold ? Outcome::HoldNeedsMenu : Outcome::ShowsLater);
        return Do::None;
    case State::Sent:
        if (m_hold) {   /* one call, never repeated; verified within 1 s */
            if (in.verified) return Done(Outcome::Verified);
            if (in.nowMs - m_sentMs < kSettleMs) return Do::None;
            return Done(Outcome::HoldNotStarted);
        }
        if (in.nowMs - m_sentMs < kSettleMs) return Do::None;
        if (!in.anySlotLoaded) return Done(in.verified ? Outcome::Verified : Outcome::ShowsLater);
        if (in.ready) { m_state = State::Consumed; m_consumed = true; m_consMs = in.nowMs; return Do::CallConsumer; }
        if (in.nowMs - m_sentMs > kSettleMs + kReadyWaitMs) return Done(Outcome::ShowsLater);
        return Do::None;
    case State::Consumed:
        if (in.nowMs - m_consMs < kSettleMs) return Do::None;
        return Done(in.verified ? Outcome::Verified : Outcome::ShowsLater);
    default: return Do::None;
    }
}

/* ================================================================== in gameplay */
const char* GameplayBlocker(const GameplayInputs& in) {
    if (!in.playerInfo || !in.playerActor) return "unknown";
    if (in.loading) return "loading";
    if (!in.evtMgr || in.eventRunning || in.eventLockBit) return "in_cutscene";
    if (!in.uiMgr || in.pauseMode != 0 || in.subState != 0) return "in_menu";
    if (!in.menuGate) return "unknown";
    return nullptr;
}

bool GateMayRun(const GameplayInputs& in) {
    return in.playerInfo && in.playerActor && !in.loading && in.evtMgr && !in.eventRunning && !in.eventLockBit &&
           in.uiMgr && in.pauseMode == 0 && in.subState == 0;
}
bool GameCallsAllowed(const GameplayInputs& in) {
    return in.playerInfo && in.playerActor && !in.loading && in.evtMgr && !in.eventRunning && !in.eventLockBit &&
           in.uiMgr;
}

void MenuTracker::Update(uint32_t mode, uint32_t sub) {
    if (mode != m_mode) m_sawOpen = false;
    if (mode == 1 && (sub == 2 || sub == 3)) m_sawOpen = true;
    else if (sub == 1 || (sub >= 4 && sub <= 6)) m_sawOpen = false;
    m_mode = mode;
    m_sub = sub;
}
bool MenuTracker::InventoryOpen() const {
    return m_mode == 1 && (m_sub == 2 || m_sub == 3 || (m_sub == 0 && m_sawOpen));
}

bool PositionJumped(float x0, float y0, float z0, float x1, float y1, float z1) {
    const float dx = x1 - x0, dy = y1 - y0, dz = z1 - z0;
    const float d2 = dx * dx + dy * dy + dz * dz;
    return d2 > LoadTracker::kJumpUnits * LoadTracker::kJumpUnits;   /* NaN compares false */
}

void LoadTracker::ArmTravel(uint64_t now) {
    if (m_active) return;
    m_active = true;
    m_ready = false;
    m_jumpSeen = false;
    m_armedAt = now;
    m_quietSince = 0;
}
void LoadTracker::Update(const In& in, uint64_t now, uint64_t tpm) {
    const bool moved = in.jumped || in.playerChanged;
    if (!m_active) {
        const bool vanished = m_hadPlayer && !in.playerPresent;
        if (in.playerPresent) m_hadPlayer = true;
        if (!moved && !vanished) return;
        m_active = true;
        m_ready = false;
        m_jumpSeen = false;
        m_armedAt = now;
        m_quietSince = 0;
    }
    if (moved) { m_jumpSeen = true; m_quietSince = 0; m_ready = false; }
    if (!in.playerPresent) { m_quietSince = 0; m_ready = false; return; }
    m_hadPlayer = true;
    if (in.eventRunning || in.menuOpen) { m_quietSince = 0; m_ready = false; return; }
    if (m_quietSince == 0) m_quietSince = now ? now : 1;
    m_ready = now - m_quietSince >= kQuietMs * tpm && (m_jumpSeen || now - m_armedAt >= kNoJumpMs * tpm);
}

/* ================================================================== travel pre-checks */
Verdict TravelPrecheck(const TravelInputs& in, bool pointIndependent) {
    if (in.gameplayBlocker) return {"busy", in.gameplayBlocker, nullptr};
    if (!pointIndependent) {
        if (!in.pointKnown) return {"error", nullptr, "Unknown point."};
        if (in.unlocked == Tri::Unknown) return {"refused", "unknown", nullptr};
        if (in.unlocked == Tri::False) return {"refused", "not_unlocked", "Not activated yet."};
    }
    if (!in.mapGate) {
        if (in.hasSlate == Tri::False) return {"refused", "not_unlocked", "You don't have the Sheikah Slate yet."};
        if (in.hasSlate == Tri::Unknown) return {"refused", "unknown", nullptr};
        return {"busy", "unknown", nullptr};
    }
    if (in.warpProhibited != Tri::False) {
        if (in.warpProhibited == Tri::Unknown) return {"refused", "unknown", nullptr};
        return {"refused", "cannot_warp_here", "You can't travel from here."};
    }
    if (in.uiBit64c31_4 || in.uiBit64c32_5) return {"refused", "cannot_warp_here", "You can't travel from here."};
    if (in.sheikPadDemo == Tri::Unknown || in.telescopeDemo == Tri::Unknown) return {"refused", "unknown", nullptr};
    if (in.sheikPadDemo == Tri::True || in.telescopeDemo == Tri::True)
        return {"refused", "cannot_warp_here", "Not available yet."};
    if (!pointIndependent) {
        if (!in.pairEmpty || in.worldPaused) return {"busy", "in_menu", nullptr};
    }
    return {nullptr, nullptr, nullptr};
}

/* ================================================================== command parsing */
namespace {
struct Parser {
    const char* p;
    const char* e;
    int depth = 0;
    void Ws() { while (p < e && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++; }
    bool Lit(const char* s) {
        const char* q = p;
        while (*s) { if (q >= e || *q != *s) return false; q++; s++; }
        p = q;
        return true;
    }
    static int Hex(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }
    /* Decodes a string into out (cap incl. NUL). *fits=false when it did not fit (still consumed). */
    bool String(char* out, size_t cap, bool* fits) {
        if (p >= e || *p != '"') return false;
        p++;
        size_t n = 0;
        bool ok = true;
        auto put = [&](char c) { if (out && n + 1 < cap) out[n++] = c; else ok = false; };
        while (p < e && *p != '"') {
            unsigned char c = (unsigned char)*p++;
            if (c < 0x20) return false;
            if (c != '\\') { put((char)c); continue; }
            if (p >= e) return false;
            const char x = *p++;
            switch (x) {
            case '"': put('"'); break;
            case '\\': put('\\'); break;
            case '/': put('/'); break;
            case 'b': put('\b'); break;
            case 'f': put('\f'); break;
            case 'n': put('\n'); break;
            case 'r': put('\r'); break;
            case 't': put('\t'); break;
            case 'u': {
                if (e - p < 4) return false;
                uint32_t cp = 0;
                for (int i = 0; i < 4; i++) { int h = Hex(p[i]); if (h < 0) return false; cp = cp * 16 + (uint32_t)h; }
                p += 4;
                if (cp >= 0xD800 && cp <= 0xDBFF) {   /* surrogate pair */
                    if (e - p < 6 || p[0] != '\\' || p[1] != 'u') return false;
                    uint32_t lo = 0;
                    for (int i = 0; i < 4; i++) { int h = Hex(p[2 + i]); if (h < 0) return false; lo = lo * 16 + (uint32_t)h; }
                    if (lo < 0xDC00 || lo > 0xDFFF) return false;
                    p += 6;
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                    return false;
                }
                if (cp == 0) { ok = false; break; }   /* NUL never fits a C string */
                if (cp < 0x80) put((char)cp);
                else if (cp < 0x800) { put((char)(0xC0 | (cp >> 6))); put((char)(0x80 | (cp & 0x3F))); }
                else if (cp < 0x10000) { put((char)(0xE0 | (cp >> 12))); put((char)(0x80 | ((cp >> 6) & 0x3F))); put((char)(0x80 | (cp & 0x3F))); }
                else { put((char)(0xF0 | (cp >> 18))); put((char)(0x80 | ((cp >> 12) & 0x3F))); put((char)(0x80 | ((cp >> 6) & 0x3F))); put((char)(0x80 | (cp & 0x3F))); }
                break;
            }
            default: return false;
            }
        }
        if (p >= e) return false;
        p++;
        if (out && cap) out[n < cap ? n : cap - 1] = 0;
        if (fits) *fits = ok;
        return true;
    }
    /* Number: integer flag + value (only integers within +-2^53 are "integral"). */
    bool Number(int64_t* iv, bool* integral) {
        const char* s = p;
        bool neg = false;
        if (p < e && *p == '-') { neg = true; p++; }
        if (p >= e || *p < '0' || *p > '9') return false;
        if (*p == '0') { p++; }
        else { while (p < e && *p >= '0' && *p <= '9') p++; }
        bool isInt = true;
        if (p < e && *p == '.') {
            p++;
            if (p >= e || *p < '0' || *p > '9') return false;
            while (p < e && *p >= '0' && *p <= '9') p++;
            isInt = false;
        }
        if (p < e && (*p == 'e' || *p == 'E')) {
            p++;
            if (p < e && (*p == '+' || *p == '-')) p++;
            if (p >= e || *p < '0' || *p > '9') return false;
            while (p < e && *p >= '0' && *p <= '9') p++;
            isInt = false;
        }
        if (isInt) {
            const char* q = s + (neg ? 1 : 0);
            uint64_t v = 0;
            for (; q < p; q++) {
                v = v * 10 + (uint64_t)(*q - '0');
                if (v > (1ull << 53)) { isInt = false; break; }
            }
            if (isInt) *iv = neg ? -(int64_t)v : (int64_t)v;
        }
        *integral = isInt;
        return true;
    }
    bool Skip() {
        Ws();
        if (p >= e) return false;
        if (*p == '"') return String(nullptr, 0, nullptr);
        if (*p == '{' || *p == '[') {
            const char close = *p == '{' ? '}' : ']';
            const bool obj = *p == '{';
            if (++depth > 32) return false;
            p++;
            Ws();
            if (p < e && *p == close) { p++; depth--; return true; }
            for (;;) {
                Ws();
                if (obj) {
                    if (!String(nullptr, 0, nullptr)) return false;
                    Ws();
                    if (p >= e || *p++ != ':') return false;
                }
                if (!Skip()) return false;
                Ws();
                if (p < e && *p == ',') { p++; continue; }
                if (p < e && *p == close) { p++; depth--; return true; }
                return false;
            }
        }
        if (*p == 't') return Lit("true");
        if (*p == 'f') return Lit("false");
        if (*p == 'n') return Lit("null");
        int64_t iv;
        bool in;
        return Number(&iv, &in);
    }
};

template <size_t N>
bool ReadStrField(Parser& ps, char (&dst)[N], bool* has) {
    bool fits = false;
    ps.Ws();
    if (ps.p < ps.e && *ps.p == '"') {
        if (!ps.String(dst, N, &fits)) return false;
        *has = fits;
        if (!fits) dst[0] = 0;
        return true;
    }
    *has = false;
    return ps.Skip();
}
}  // namespace

namespace {
/* decimal text -> double (digits, optional fraction and exponent; the span was already validated by Parser::Number) */
double ParseDecimal(const char* s, const char* e) {
    bool neg = false;
    if (s < e && *s == '-') { neg = true; s++; }
    double v = 0;
    while (s < e && *s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    if (s < e && *s == '.') {
        s++;
        double f = 0.1;
        while (s < e && *s >= '0' && *s <= '9') { v += (*s++ - '0') * f; f /= 10; }
    }
    if (s < e && (*s == 'e' || *s == 'E')) {
        s++;
        bool en = false;
        if (s < e && (*s == '+' || *s == '-')) { en = *s == '-'; s++; }
        int ex = 0;
        while (s < e && *s >= '0' && *s <= '9' && ex < 400) ex = ex * 10 + (*s++ - '0');
        if (ex > 40) ex = 40;
        while (ex--) v = en ? v / 10 : v * 10;
    }
    return neg ? -v : v;
}
}  // namespace

bool ParseCommand(const char* json, size_t n, Command* c) {
    *c = Command{};
    Parser ps{json, json + n};
    ps.Ws();
    if (ps.p >= ps.e || *ps.p != '{') return false;
    ps.p++;
    ps.Ws();
    bool empty = ps.p < ps.e && *ps.p == '}';
    if (empty) ps.p++;
    while (!empty) {
        ps.Ws();
        char key[24];
        bool fits = false;
        if (!ps.String(key, sizeof key, &fits)) { c->type[0] = 0; return false; }
        if (!fits) key[0] = 0;
        ps.Ws();
        if (ps.p >= ps.e || *ps.p++ != ':') { c->type[0] = 0; return false; }
        ps.Ws();
        bool ok = true;
        if (StrEq(key, "type")) {
            bool has = false;
            ok = ReadStrField(ps, c->type, &has);
            if (!has) c->type[0] = 0;
        } else if (StrEq(key, "id")) {
            c->idIsString = ps.p < ps.e && *ps.p == '"';
            ok = ReadStrField(ps, c->id, &c->hasId);
        } else if (StrEq(key, "action")) {
            ok = ReadStrField(ps, c->action, &c->hasAction);
        } else if (StrEq(key, "basedOn")) {
            bool integral = false;
            int64_t v = 0;
            if (ps.p < ps.e && (*ps.p == '-' || (*ps.p >= '0' && *ps.p <= '9'))) {
                ok = ps.Number(&v, &integral);
                if (ok && integral) { c->basedOn = v; c->hasBasedOn = true; }
            } else {
                ok = ps.Skip();
            }
        } else if (StrEq(key, "args")) {
            if (ps.p < ps.e && *ps.p == '{') {
                ps.p++;
                ps.Ws();
                bool aempty = ps.p < ps.e && *ps.p == '}';
                if (aempty) ps.p++;
                while (ok && !aempty) {
                    ps.Ws();
                    char ak[16];
                    bool afits = false;
                    if (!ps.String(ak, sizeof ak, &afits)) { ok = false; break; }
                    if (!afits) ak[0] = 0;
                    ps.Ws();
                    if (ps.p >= ps.e || *ps.p++ != ':') { ok = false; break; }
                    ps.Ws();
                    if (StrEq(ak, "item")) ok = ReadStrField(ps, c->item, &c->hasItem);
                    else if (StrEq(ak, "point")) ok = ReadStrField(ps, c->point, &c->hasPoint);
                    else if (StrEq(ak, "icon")) ok = ReadStrField(ps, c->icon, &c->hasIcon);
                    else if (StrEq(ak, "pin")) ok = ReadStrField(ps, c->pin, &c->hasPin);
                    else if (StrEq(ak, "x") || StrEq(ak, "z")) {
                        const bool isX = ak[0] == 'x';
                        if (ps.p < ps.e && (*ps.p == '-' || (*ps.p >= '0' && *ps.p <= '9'))) {
                            const char* s0 = ps.p;
                            bool integral = false;
                            int64_t v = 0;
                            ok = ps.Number(&v, &integral);
                            if (ok) {
                                const double d = ParseDecimal(s0, ps.p);
                                if (isX) { c->x = d; c->hasX = true; } else { c->z = d; c->hasZ = true; }
                            }
                        } else {
                            ok = ps.Skip();
                        }
                    }
                    else if (StrEq(ak, "count")) {
                        if (ps.p < ps.e && (*ps.p == '-' || (*ps.p >= '0' && *ps.p <= '9'))) {
                            bool integral = false;
                            int64_t v = 0;
                            ok = ps.Number(&v, &integral);
                            c->hasCount = ok;
                            c->countValid = ok && integral;
                            c->count = integral ? v : 0;
                        } else {
                            c->hasCount = true;
                            c->countValid = false;
                            ok = ps.Skip();
                        }
                    } else ok = ps.Skip();
                    if (!ok) break;
                    ps.Ws();
                    if (ps.p < ps.e && *ps.p == ',') { ps.p++; continue; }
                    if (ps.p < ps.e && *ps.p == '}') { ps.p++; break; }
                    ok = false;
                }
            } else {
                ok = ps.Skip();
            }
        } else {
            ok = ps.Skip();
        }
        if (!ok) { c->type[0] = 0; return false; }
        ps.Ws();
        if (ps.p < ps.e && *ps.p == ',') { ps.p++; continue; }
        if (ps.p < ps.e && *ps.p == '}') { ps.p++; break; }
        c->type[0] = 0;
        return false;
    }
    ps.Ws();
    if (ps.p != ps.e) { c->type[0] = 0; return false; }
    return true;
}

/* ================================================================== trackers */
void ItemTracker::Clear() { m_n = 0; }
void ItemTracker::BeginBuild() {
    for (int i = 0; i < m_n; i++) m_e[i].seen = false;
}
void ItemTracker::Observe(uint64_t h, int32_t count, bool eq, int32_t held, uint64_t seq) {
    for (int i = 0; i < m_n; i++) {
        Entry& e = m_e[i];
        if (e.keyHash != h) continue;
        if (e.count != count || e.equipped != eq || e.held != held) {
            e.count = count;
            e.equipped = eq;
            e.held = held;
            e.lastChange = seq;
        }
        e.seen = true;
        return;
    }
    if (m_n >= kMax) return;   /* untracked keys count as stale (Find returns null) */
    m_e[m_n++] = Entry{h, count, held, eq, true, seq};
}
void ItemTracker::EndBuild() {
    int j = 0;
    for (int i = 0; i < m_n; i++)
        if (m_e[i].seen) m_e[j++] = m_e[i];
    m_n = j;
}
const ItemTracker::Entry* ItemTracker::Find(uint64_t h) const {
    for (int i = 0; i < m_n; i++)
        if (m_e[i].keyHash == h) return &m_e[i];
    return nullptr;
}

void PointTracker::Clear() {
    for (int i = 0; i < kMax; i++) { m_known[i] = false; m_unlocked[i] = false; m_last[i] = 0; }
}
void PointTracker::Observe(int i, bool unlocked, uint64_t seq) {
    if (i < 0 || i >= kMax) return;
    if (!m_known[i] || m_unlocked[i] != unlocked) { m_last[i] = seq; m_unlocked[i] = unlocked; }
    m_known[i] = true;
}

bool ItemStaleTracked(int64_t basedOn, uint64_t seq, const ItemTracker::Entry* t) {
    if (basedOn < 0 || (uint64_t)basedOn > seq) return true;
    if (!t) return true;                       /* the key was not in the last state */
    if (t->count <= 0) return true;
    if (t->lastChange > (uint64_t)basedOn) return true;
    return false;
}
bool ItemStale(int64_t basedOn, uint64_t seq, const ItemTracker::Entry* t, const ItemNow& now) {
    if (ItemStaleTracked(basedOn, seq, t)) return true;
    if (!now.exists || now.count <= 0) return true;
    /* changed since the last pushed state (not yet sent): also after basedOn */
    if (now.count != t->count || now.equipped != t->equipped || now.held != t->held) return true;
    return false;
}
Tri DiscoveredFromLocation(bool readOk, int32_t value) {
    if (!readOk) return Tri::Unknown;
    return value > 0 ? Tri::True : Tri::False;
}
uint64_t HashDiscovered(const Tri* d, int n, uint64_t h) {
    for (int i = 0; i < n; i++) h = FnvU64((uint64_t)d[i] | 0x100u, h);
    return h;
}
bool FoundFlagName(const char* id, char* out, size_t cap) {
    if (!id || !out || cap == 0) return false;
    size_t n = 0;
    while (id[n] && id[n] != '@') n++;
    if (n == 0) return false;
    char base[64];
    if (n >= sizeof base) return false;
    for (size_t i = 0; i < n; i++) base[i] = id[i];
    base[n] = 0;
    const char* mid = base;
    char tower[16];
    if (StrEq(base, "TamurulHatago_02")) {
        mid = "TamourHatago2";
    } else if (n == 7 && base[0] == 'T' && base[1] == 'o' && base[2] == 'w' && base[3] == 'e' && base[4] == 'r' &&
               base[5] >= '0' && base[5] <= '9' && base[6] >= '0' && base[6] <= '9') {
        tower[0] = 'M'; tower[1] = 'a'; tower[2] = 'p'; tower[3] = 'T'; tower[4] = 'o'; tower[5] = 'w'; tower[6] = 'e'; tower[7] = 'r';
        tower[8] = base[5]; tower[9] = base[6]; tower[10] = 0;
        mid = tower;
    }
    const char prefix[] = "Location_";
    size_t len = 0;
    for (; prefix[len]; len++) { if (len + 1 >= cap) return false; out[len] = prefix[len]; }
    for (size_t i = 0; mid[i]; i++) { if (len + 1 >= cap) return false; out[len++] = mid[i]; }
    out[len] = 0;
    return true;
}
void LocWatch::Clear() {
    for (int i = 0; i < kMax; i++) { m_known[i] = false; m_value[i] = 0; }
}
bool LocWatch::Observe(int i, bool readOk, int32_t value, int32_t* oldValue) {
    if (i < 0 || i >= kMax || !readOk) return false;
    const bool changed = m_known[i] && m_value[i] != value;
    if (changed && oldValue) *oldValue = m_value[i];
    m_known[i] = true;
    m_value[i] = value;
    return changed;
}
bool PointStale(int64_t basedOn, uint64_t seq, const PointTracker& t, int i, Tri unlockedNow) {
    if (basedOn < 0 || (uint64_t)basedOn > seq) return true;
    if (!t.Known(i)) return false;   /* never pushed: nothing the client could have based on; pre-checks decide */
    if (t.LastChange(i) > (uint64_t)basedOn) return true;
    if (unlockedNow != Tri::Unknown && (unlockedNow == Tri::True) != t.Unlocked(i)) return true;
    return false;
}

/* ================================================================== rates */
bool PlayerRate::ShouldPush(const PlayerSample& s, uint64_t now, uint64_t t100) const {
    if (!s.valid) return false;
    if (!m_have) return true;
    if (now - m_lastT < t100) return false;
    const float dx = s.x - m_last.x, dy = s.y - m_last.y, dz = s.z - m_last.z;
    if (dx * dx + dy * dy + dz * dz > 0.25f) return true;
    return AngleDiff(s.facing, m_last.facing) >= 2;
}

/* ================================================================== envelopes */
static void WriteId(JsonWriter& w, const Command& c) {
    if (c.hasId) w.KStr("id", c.id);
}
void WriteResult(JsonWriter& w, const Command& c, const char* status, const char* reason, const char* message) {
    w.Reset();
    w.BeginObject();
    w.KInt("v", 1);
    w.KStr("type", "result");
    WriteId(w, c);
    w.KStr("status", status);
    if (reason) w.KStr("reason", reason);
    if (message) w.KStr("message", message);
    w.EndObject();
}
void WriteAck(JsonWriter& w, const Command& c) {
    w.Reset();
    w.BeginObject();
    w.KInt("v", 1);
    w.KStr("type", "ack");
    WriteId(w, c);
    w.EndObject();
}
void WriteLoadingEvent(JsonWriter& w, bool active) {
    w.Reset();
    w.BeginObject();
    w.KInt("v", 1);
    w.KStr("type", "event");
    w.KStr("kind", "loading");
    w.KBool("active", active);
    w.EndObject();
}


/* ---- candidate eat rules (pure decisions; the switches are in logic.hpp and all false) ---- */
EatKind EatKindOf(int type, const char* name, const ItemTags& t) {
    if (type == 7) return (t.fairy == Tri::True || (name && std::strcmp(name, kFairyName) == 0)) ? EatKind::Fairy : EatKind::Raw7;
    if (type != 8) return EatKind::Unsupported;
    if (t.cookResult == Tri::Unknown) return EatKind::Unsupported;
    if (t.cookResult == Tri::False) return EatKind::Raw8;
    if (t.drinkItem == Tri::Unknown) return EatKind::Unsupported;
    return t.drinkItem == Tri::True ? EatKind::Drink : EatKind::Cooked;
}
bool EatKindConfirmed(EatKind k, const EatConfirms& c) {
    switch (k) {
    case EatKind::Raw7: return true;
    case EatKind::Raw8: return c.raw8;
    case EatKind::Cooked: return c.cookedPlain || c.AnyBuff();
    case EatKind::Drink: return c.drink && (c.cookedPlain || c.AnyBuff());
    case EatKind::Fairy: return c.fairy;
    case EatKind::Unsupported: break;
    }
    return false;
}
bool EatEnabledForItem(int type, const char* name, const ItemTags& t, const EatConfirms& c) {
    return EatKindConfirmed(EatKindOf(type, name, t), c);
}
EatDecision EatDecide(EatKind k, int effectId, const EatConfirms& c) {
    if (!EatKindConfirmed(k, c)) return EatDecision::Refuse;
    if (k != EatKind::Raw8 && k != EatKind::Cooked && k != EatKind::Drink) return EatDecision::Refuse;   /* raw 7 / fairy never use the effect read */
    if (effectId == -1) return (k == EatKind::Raw8 || c.cookedPlain) ? EatDecision::Plain : EatDecision::Refuse;
    return c.Buff(effectId) ? EatDecision::Buff : EatDecision::Refuse;
}
bool EatNeedsClear(int effectId, float duration) {
    return effectId != -1 && (duration < -0.01f || duration > 0.01f);
}
BuffCase EatBuffCase(int id) {
    switch (id) {
    case 2: return BuffCase::MaxLife;
    case 4: case 5: case 6: case 10: case 11: case 12: case 16: return BuffCase::Simple;
    case 13: return BuffCase::Speed;
    case 14: return BuffCase::RestoreStamina;
    case 15: return BuffCase::ExtraStamina;
    default: return BuffCase::None;   /* 3, 7, 8, 9, > 16, -1: the game's table does nothing */
    }
}
bool EatMaxLifeSkip(uint32_t tableField, int32_t out3) { return tableField > (uint32_t)out3; }
ExtraStamina EatExtraStaminaChoice(bool currentKnown, float current, float out4) {
    return (currentKnown && current < out4) ? ExtraStamina::Raise : ExtraStamina::RefillOnly;
}
/* the heal total is the clamp of out[2] ONLY; out[3] is consumed by Player_AddMaxLife (id 2) and is never added. */
int EatOutHealTotal(int out2, int converted) { return out2 >= 1 ? converted : -1; }
int EatClampHeal(int requested, int life, int maxLife) {
    const int missing = maxLife - life;
    return requested < missing ? requested : (missing > 0 ? missing : 0);
}
uint32_t EatMessageKind(const char* name, bool fairy, bool drink, bool bizarre, bool skewer, bool cookResult) {
    if (name && std::strcmp(name, "Item_Cook_O_02") == 0) return 0x8000096u;
    if (fairy) return 0x8000098u;
    if (drink) return 0x8000097u;
    if (bizarre) return 0x8000095u;
    if (skewer) return 0x8000094u;
    if (cookResult) return 0x8000093u;   /* tag 0xbc852122 or CookResult (the caller folds the first into cookResult) */
    return 0x8000092u;
}
const char* const* EatSoundKeys(uint32_t id, int* n) {
    static const char* const k92[] = {"Eat_OneHand_R", "Eat_Normal", "Eat"};
    static const char* const k93[] = {"Eat_Normal"};
    static const char* const k94[] = {"Eat_BBQ"};
    static const char* const k95[] = {"Eat_LookBad"};
    static const char* const k96[] = {"Eat_Hard"};
    static const char* const k97[] = {"Eat_Drink"};
    static const char* const k98[] = {"Eat_Fairy"};
    switch (id) {
    case 0x8000092u: *n = 3; return k92;
    case 0x8000093u: *n = 1; return k93;
    case 0x8000094u: *n = 1; return k94;
    case 0x8000095u: *n = 1; return k95;
    case 0x8000096u: *n = 1; return k96;
    case 0x8000097u: *n = 1; return k97;
    case 0x8000098u: *n = 1; return k98;
    default: *n = 0; return nullptr;
    }
}


/* ---- the effect object ---- */
float StaminaWheels(int level) { return (float)(level < 0 ? 0 : (level > 3000 ? 3000 : level)) / 1000.0f; }
float ExtraStaminaWheels(int level) {
    const float w = (float)(level < 0 ? 0 : level) * 0.2f;
    return w > 2.0f ? 2.0f : w;
}
int ExtraHeartsOf(int level) { return level <= 0 ? 0 : (level + 3) / 4; }
FoodEffect MakeFoodEffect(int effectId, int hearts, int level, int duration) {
    FoodEffect e;
    e.kind = EffectKind(effectId);
    e.typeId = effectId;
    e.hearts = hearts < 0 ? 0 : hearts;
    e.level = effectId == -1 ? 0 : (level < 0 ? 0 : level);
    e.duration = (effectId == -1 || duration < 0) ? 0 : duration;
    switch (effectId) {
    case 2: e.hasExtraHearts = true; e.extraHearts = ExtraHeartsOf(level); e.hearts = kAllHeartsQuarter; e.duration = 0; break;
    case 14: e.hasWheels = true; e.wheels = StaminaWheels(level); e.duration = 0; break;
    case 15: e.hasExtraWheels = true; e.extraWheels = ExtraStaminaWheels(level); e.duration = 0; break;
    default: break;
    }
    return e;
}
void WriteEffect(JsonWriter& w, const FoodEffect& e) {
    w.Key("effect");
    w.BeginObject();
    w.KStr("kind", e.kind);
    w.KInt("hearts", e.hearts);
    w.KInt("value", e.hearts);   /* old key, kept for compatibility: same number as hearts */
    w.KInt("level", e.level);
    w.KInt("duration", e.duration);
    w.KInt("typeId", e.typeId);
    if (e.hasWheels) w.KFloat("wheels", e.wheels, 1);
    if (e.hasExtraWheels) w.KFloat("extraWheels", e.extraWheels, 1);
    if (e.hasExtraHearts) w.KInt("extraHearts", e.extraHearts);
    w.EndObject();
}


/* ---- verify flags and the confirm rule ---- */
int EatExpectedFlags(int id, int level, float dur, int lifeConv, float out4, bool raise15, EatFlagCheck out[6]) {
    int n = 0;
    auto pair = [&](const char* lv, const char* tm) {
        out[n++] = {lv, false, (float)level};
        out[n++] = {tm, true, dur, true};
    };
    switch (id) {
    case 2: out[n++] = {"Item_LifeMaxAdd", false, (float)lifeConv}; out[n++] = {"Item_LifeMaxAddTime", true, 0.0f}; break;
    case 4: pair("Item_HotLevelAdd", "Item_HotLevelAddTime"); break;
    case 5: pair("Item_ColdResistLevelAdd", "Item_ColdLevelAddTime"); break;
    case 6: pair("Item_ElectricLevelAdd", "Item_ElectricLevelAddTime"); break;
    case 10: pair("Item_AttackRate", "Item_AttackTime"); break;
    case 11: pair("Item_DefenceRate", "Item_DefenceTime"); break;
    case 12: pair("Item_NoiseRate", "Item_NoiseTime"); break;
    case 13: pair("Item_VelRate", "Item_VelTime"); pair("Item_SwimVelRate", "Item_SwimVelTime"); pair("Item_ClimbVelRate", "Item_ClimbVelTime"); break;
    case 16: pair("Item_BurnLevelAdd", "Item_BurnLevelAddTime"); break;
    case 15:
        if (raise15) { out[n++] = {"Item_EnergyMaxAdd", true, out4}; out[n++] = {"Item_EnergyMaxAddTime", true, 0.0f}; }
        break;
    default: break;   /* 14 and everything else: no flag */
    }
    return n;
}
bool EatFlagMatches(const EatFlagCheck& c, bool readable, float value) {
    if (!readable) return true;
    if (c.countdown) return value > 0.0f && value <= c.expect + 0.5f;
    const float d = value - c.expect;
    return d <= 0.5f && d >= -0.5f;
}
bool EatConfirmPossible(int id, int hearts) { return (id == -1 && hearts > 0) || id == 14; }
bool EatNeedsConfirm(int id, int hearts, bool lifeFull, bool staminaFull) {
    if (id == -1) return hearts > 0 && lifeFull;
    if (id == 14) return staminaFull && (hearts < 1 || lifeFull);
    return false;
}


/* ---- buff field table ---- */
int EatBuffFields(int id, BuffFieldSet out[3]) {
    switch (id) {
    case 2: out[0] = {0x1198, 0x119c, 0x1ffc, 0x1f00, false, true}; return 1;
    case 4: out[0] = {0x11b8, 0x11bc, 0x200c, 0x1f30, false}; return 1;
    case 5: out[0] = {0x11c0, 0x11c4, 0x2010, 0x1f3c, false}; return 1;
    case 6: out[0] = {0x11d8, 0x11dc, 0x201c, 0x1f60, false}; return 1;
    case 10: out[0] = {0x11a8, 0x11ac, 0x2004, 0x1f18, false}; return 1;
    case 11: out[0] = {0x11b0, 0x11b4, 0x2008, 0x1f24, false}; return 1;
    case 12: out[0] = {0x11e8, 0x11ec, 0x2024, 0x1f78, false}; return 1;   /*  */
    case 13:
        out[0] = {0x1180, 0x1184, 0x1ff0, 0x1edc, false};
        out[1] = {0x1188, 0x118c, 0x1ff4, 0x1ee8, false};
        out[2] = {0x1190, 0x1194, 0x1ff8, 0x1ef4, false};
        return 3;
    case 15: out[0] = {0x11a0, 0x11a4, 0x2000, 0x1f0c, true, true}; return 1;
    case 16: out[0] = {0x11c8, 0x11cc, 0x2014, 0x1f48, false}; return 1;
    default: return 0;
    }
}
bool EatNeedsRefresh(int id) { return id == 2 || id == 4 || id == 5 || id == 6 || id == 10 || id == 11 || id == 12 || id == 13 || id == 15 || id == 16; }
bool EatDerivedMatches(float level, float time, float levelExpect, float timeExpect) {
    const float d = level - levelExpect;
    return d <= 0.5f && d >= -0.5f && time > 0.0f && time <= timeExpect + 0.5f;
}
bool EatDerivedVerifiable(const BuffFieldSet& s) { return s.derLevel != 0 && s.derTime != 0; }
bool EatDerivedPass(const BuffFieldSet& s, float level, float time, float levelExpect, float timeExpect) {
    if (!s.atLeast) return EatDerivedMatches(level, time, levelExpect, timeExpect);
    return level >= levelExpect - 0.5f && time <= 0.5f && time >= -0.5f;
}

bool SplitHearts(int32_t life, int32_t total, int32_t eRaw, HeartsSplit* out) {
    if (total < 0) return false;
    int64_t e = eRaw < 0 ? 0 : (eRaw > total ? total : eRaw);
    int64_t base = (int64_t)total - e;
    int64_t red = life < base ? life : base;
    int64_t extra = (int64_t)life - base;
    if (extra < 0) extra = 0;
    if (extra > e) extra = e;
    out->hearts = (int32_t)red;
    out->heartsMax = (int32_t)base;
    out->extraHearts = (int32_t)extra;
    return true;
}

}  // namespace botwcmp

/* ================================================================== the points table */
namespace botw_points {

namespace {

const char* Find(const char* s, size_t n, const char* needle) {
    const size_t k = std::strlen(needle);
    for (size_t i = 0; k <= n && i <= n - k; i++)
        if (std::memcmp(s + i, needle, k) == 0) return s + i;
    return nullptr;
}

bool FieldChar(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '/' ||
           c == '.' || c == '@';
}

bool Fail(Table* t, const char** why, const char* reason) {
    t->count = 0;
    t->extraCount = 0;
    if (why) *why = reason;
    return false;
}

}  // namespace

bool IsTableMessage(const char* json, size_t n) { return Find(json, n, "\"type\":\"points.table\"") != nullptr; }

bool ParseTable(const char* json, size_t n, Table* t, const char** why) {
    t->count = 0;
    t->extraCount = 0;
    if (!IsTableMessage(json, n)) return Fail(t, why, "not a points table");
    if (!Find(json, n, "\"format\":1,") && !Find(json, n, "\"format\":1}")) return Fail(t, why, "unknown format");
    const char* r = Find(json, n, "\"rows\":\"");
    if (!r) return Fail(t, why, "no rows");
    r += 8;
    const char* end = json + n;
    const char* q = r;
    while (q < end && *q != '"') q++;
    if (q >= end) return Fail(t, why, "rows not closed");
    const size_t len = (size_t)(q - r);
    if (len + 1 > kPoolSize) return Fail(t, why, "table too large");
    /* the pool: the rows with every ',' and ';' turned into a NUL */
    for (size_t i = 0; i < len; i++) {
        const char c = r[i];
        if (c == ',' || c == ';') t->pool[i] = 0;
        else if (FieldChar(c)) t->pool[i] = c;
        else return Fail(t, why, "unexpected character");
    }
    t->pool[len] = 0;
    /* walk the rows */
    size_t i = 0;
    while (i < len) {
        const char* f[8];
        int nf = 0;
        size_t j = i;
        bool rowEnd = false;
        while (!rowEnd) {
            if (nf == 8) return Fail(t, why, "too many fields");
            f[nf++] = t->pool + j;
            while (j < len && r[j] != ',' && r[j] != ';') j++;
            rowEnd = j >= len || r[j] == ';';
            j++;
        }
        i = j;
        auto opt = [](const char* s) -> const char* { return *s ? s : nullptr; };
        if (f[0][0] == 'P' && f[0][1] == 0 && nf == 8) {
            if (t->count == kMaxPoints) return Fail(t, why, "too many points");
            if (!*f[1] || !*f[3] || !*f[5] || !*f[6]) return Fail(t, why, "empty field");
            if ((f[2][0] != '0' && f[2][0] != '1') || f[2][1]) return Fail(t, why, "bad kind");
            Point& p = t->points[t->count++];
            p = Point{f[1], f[2][0] == '0' ? Kind::Shrine : Kind::Tower, f[3], opt(f[4]), f[5], f[6], opt(f[7])};
        } else if (f[0][0] == 'E' && f[0][1] == 0 && nf == 3) {
            if (t->extraCount == kMaxExtra) return Fail(t, why, "too many other points");
            if (!*f[1] || !*f[2]) return Fail(t, why, "empty field");
            t->extra[t->extraCount++] = Extra{f[1], f[2]};
        } else {
            return Fail(t, why, "bad row");
        }
    }
    if (t->count == 0) return Fail(t, why, "no points");
    if (why) *why = "ok";
    return true;
}

}  // namespace botw_points
