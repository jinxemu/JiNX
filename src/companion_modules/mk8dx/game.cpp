// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Mario Kart 8 Deluxe 4.0.1 companion module: game memory reads. Device only, read only. See game.hpp. */
#include "lib.hpp"
#include "game.hpp"
#include "game_memory.hpp"

namespace mem = cmpcommon::mem;

namespace mk8dxcmp::game {

using mem::Ptr;
using mem::Rd;

namespace {

bool ReadBuildBytes(uint8_t* out) {
    const uintptr_t a = mem::Base() + kBuildIdOffset;
    if (!mem::Readable(a, kBuildIdSize)) return false;
    const volatile uint8_t* p = reinterpret_cast<const volatile uint8_t*>(a);
    for (size_t i = 0; i < kBuildIdSize; i++) out[i] = p[i];
    return true;
}

/* the objects of the walk. Each link is tested for zero; a zero stops the walk at that link. */
void WalkObjects(Objects& o, RaceRaw& r) {
    o.F = mem::Global(off::RootObject);
    if (!o.F) return;
    o.SS = Ptr(o.F + ff::SceneSlot);
    o.RS = Ptr(o.F + ff::RootScene);
    if (o.RS) {
        o.A = Ptr(o.RS + rs::SettingsHolder);
        o.Cfg = o.A ? Ptr(o.A + 0x10) : 0;
        o.RSys = Ptr(o.RS + rs::Systems);
        o.LT = o.RSys ? Ptr(o.RSys + sy::LocalTable) : 0;
    }
    if (!o.SS) return;
    o.R = Ptr(o.SS + 0x08);
    if (!o.R) return;
    r.haveScene = Rd<uint32_t>(o.R + rf::Flags, r.flags) && Rd<int32_t>(o.R + rf::Kind, r.kind) && Rd<int32_t>(o.R + rf::State, r.sceneState);
}

/* The race objects, only for scene kind 4. Fills `ready` and the race words. */
void WalkRace(Objects& o, RaceRaw& r, int* n) {
    *n = 0;
    o.C = Ptr(o.R + rf::Core);
    if (!o.C) return;
    o.M = Ptr(o.C + cc::Manager);
    o.KD = Ptr(o.C + cc::KartDirector);
    o.ID = Ptr(o.C + cc::ItemDirector);
    if (!o.M || !o.KD || !o.RS || !o.Cfg) return;
    int32_t cnt = 0;
    if (!Rd<int32_t>(o.Cfg + cf::Count, cnt) || cnt < 1 || cnt > kMaxRacers) return;
    o.L = Ptr(o.M + mf::LapManager);
    o.CH = Ptr(o.M + mf::Checkers);
    o.S = Ptr(o.M + mf::Sequence);
    o.T = Ptr(o.M + mf::Timer);
    if (!o.L || !o.CH || !o.S || !o.T) return;
    int32_t mCount = 0, lCount = 0;
    uint32_t kCount = 0, recCount = 0;
    if (!Rd<int32_t>(o.M + mf::Count, mCount) || mCount != cnt) return;
    if (!Rd<int32_t>(o.L + lf::Count, lCount) || lCount != cnt) return;
    if (!Rd<uint32_t>(o.KD + kf::Count, kCount) || kCount != (uint32_t)cnt) return;
    if (!Ptr(o.L + lf::Records) || !Ptr(o.L + lf::Order) || !Ptr(o.KD + kf::Entries)) return;
    if (!Rd<uint32_t>(o.L + lf::RecCount, recCount) || recCount < (uint32_t)cnt) return;
    r.ready = true;
    *n = cnt;
}

/* The settings words (holder A is valid from the scene's creation). The racer count must be 1..12. */
void ReadCfgWords(const Objects& o, RaceRaw& r) {
    int32_t cnt = 0;
    if (!o.Cfg || !Rd<int32_t>(o.Cfg + cf::Count, cnt) || cnt < 1 || cnt > kMaxRacers) return;
    r.haveCfg = Rd<int32_t>(o.Cfg + cf::Net, r.net) && Rd<int32_t>(o.Cfg + cf::Mode, r.mode) && Rd<int32_t>(o.Cfg + cf::Class, r.cls) &&
                Rd<uint8_t>(o.Cfg + cf::Mirror, r.mirror) && Rd<int32_t>(o.Cfg + cf::Course, r.course);
}

void ReadRaceWords(const Objects& o, RaceRaw& r) {
    r.haveLaps = Rd<uint8_t>(o.L + lf::Laps, r.lapsRaw);
    r.haveSeq = Rd<int32_t>(o.S + sf::State, r.seqState);
    r.haveTimer = Rd<uint8_t>(o.T + tf::Time + tf::Min, r.timeMin) && Rd<uint8_t>(o.T + tf::Time + tf::Sec, r.timeSec) &&
                  Rd<uint16_t>(o.T + tf::Time + tf::Ms, r.timeMs);
}

/* which racer each split-screen view drives. */
void ReadLocals(const Objects& o, int n, int* screenOf) {
    for (int i = 0; i < n; i++) screenOf[i] = -1;
    if (!o.LT) return;
    for (int k = 0; k < 4; k++) {
        uint32_t e = 5;
        if (!Rd<uint32_t>(o.LT + sy::ScreenMap + 4 * k, e) || e >= 5) continue;
        uint32_t kind = 0;
        int32_t racer = -1;
        if (!Rd<uint32_t>(o.LT + sy::EntryKind + sy::EntryStride * e, kind) || (kind | 2u) != 3u) continue;
        if (!Rd<int32_t>(o.LT + sy::EntryRacer + sy::EntryStride * e, racer) || racer < 0 || racer >= n) continue;
        if (screenOf[racer] < 0) screenOf[racer] = k;
    }
}

bool ReadSlot(uintptr_t slot, ItemSlotRaw& s) {
    if (!slot) return false;
    uint8_t st = 0;
    int32_t type = 0, uses = 0;
    if (!Rd<uint8_t>(slot + idf::SlotState, st) || !Rd<int32_t>(slot + idf::SlotType, type) || !Rd<int32_t>(slot + idf::SlotUses, uses)) return false;
    s.have = true;
    s.state = st;
    s.type = type;
    s.uses = uses;
    return true;
}

/* owner of racer i, checked against its own racer index. */
void ReadItems(const Objects& o, int i, int n, RacerRaw& rr) {
    if (!o.ID) return;
    uint32_t owners = 0;
    if (!Rd<uint32_t>(o.ID + idf::OwnerCount, owners) || owners != (uint32_t)n) return;
    const uintptr_t arr = Ptr(o.ID + idf::OwnerArray);
    if (!arr) return;
    const uintptr_t owner = Ptr(arr + 8 * (uintptr_t)i);
    if (!owner) return;
    uint32_t idx = 0;
    if (!Rd<uint32_t>(owner + idf::OwnerRacer, idx) || idx != (uint32_t)i) return;
    const uintptr_t s0 = Ptr(owner + idf::Slot0), s1 = Ptr(owner + idf::Slot1), cur = Ptr(owner + idf::OwnerCurrent);
    if (!ReadSlot(s0, rr.slots[0])) return;
    rr.haveOwner = true;
    ReadSlot(s1, rr.slots[1]);   /* unreadable second slot stays "none" */
    rr.currentSlot = (cur && cur == s1 && rr.slots[1].have) ? 1 : 0;   /* neither: slot 0 first */
}

/* the position is read from a fresh V of this pass and checked against a second read of V. */
void ReadPosition(const Objects& o, int i, RacerRaw& rr) {
    const uintptr_t K = Ptr(o.KD + kf::Karts + 8 * (uintptr_t)i);
    if (!K) return;
    const uintptr_t V = Ptr(K + kf::Vehicle);
    if (!V) return;
    float v[6];
    for (int k = 0; k < 3; k++) {
        if (!Rd<float>(V + kf::Position + 4 * k, v[k]) || !Rd<float>(V + kf::Forward + 4 * k, v[3 + k])) return;
    }
    if (Ptr(K + kf::Vehicle) != V) return;
    if (!PositionValid(v)) return;
    rr.havePos = true;
    for (int k = 0; k < 3; k++) { rr.pos[k] = v[k]; rr.fwd[k] = v[3 + k]; }
}

void ReadRacer(const Objects& o, int i, int n, int screen, RacerRaw& rr) {
    rr = RacerRaw{};
    rr.index = i;
    rr.screen = screen;
    const uintptr_t E = o.Cfg + cf::Entries + cf::EntryStride * (uintptr_t)i;
    rr.haveSetup = Rd<int32_t>(E + ef::Driver, rr.driverId) && Rd<uint16_t>(E + ef::Variant, rr.variantRaw) && Rd<int32_t>(E + ef::Kind, rr.kind);
    const uintptr_t recs = Ptr(o.L + lf::Records);
    const uintptr_t rec = recs ? recs + lf::RecStride * (uintptr_t)i : 0;
    rr.haveRec = rec && Rd<int8_t>(rec + lf::RecLap, rr.lapRaw) && Rd<uint8_t>(rec + lf::RecRank, rr.rankByte);
    const uintptr_t arr = o.CH;
    const uintptr_t Ck = arr ? Ptr(arr + 8 * (uintptr_t)i) : 0;
    rr.haveCk = Ck && Rd<uint32_t>(Ck + hf::Flags, rr.ckFlags) && Rd<int32_t>(Ck + hf::Rank, rr.ckRank) && Rd<uint32_t>(Ck + hf::Coins, rr.coins);
    ReadPosition(o, i, rr);
    ReadItems(o, i, n, rr);
}

}  // namespace

void ReadPass(Pass& p) {
    mem::NewFrame();
    p = Pass{};
    WalkObjects(p.o, p.race);
    if (!p.race.haveScene || SceneFromKind(true, p.race.flags, p.race.kind) != Scene::Race) return;
    ReadCfgWords(p.o, p.race);   /* course, cc and mirror are known during loading too */
    if (!SceneStateActive(p.race.sceneState)) return;   /* Ready is true from state 1 with placeholders; nothing but `loading` before state 3 */
    int n = 0;
    WalkRace(p.o, p.race, &n);
    if (!p.race.ready) return;
    ReadRaceWords(p.o, p.race);
    int screenOf[kMaxRacers];
    ReadLocals(p.o, n, screenOf);
    p.racersOk = true;
    for (int i = 0; i < n; i++) {
        ReadRacer(p.o, i, n, screenOf[i], p.racers[i]);
        if (!p.racers[i].haveRec) p.racersOk = false;   /* the lap/rank records are part of the array: without them it is [] */
    }
    p.n = n;
}

bool BuildIdMatches() {
    uint8_t got[kBuildIdSize];
    return ReadBuildBytes(got) && mk8dxcmp::BuildIdMatches(got);
}
bool WordsAt(uintptr_t offset, uint32_t* w0, uint32_t* w1) {
    return Rd<uint32_t>(mem::Base() + offset, *w0) && Rd<uint32_t>(mem::Base() + offset + 4, *w1);
}

}  // namespace mk8dxcmp::game
