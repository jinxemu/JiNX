// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Mario Kart 8 Deluxe 4.0.1 companion module: the pure logic. See logic.hpp. */
#include "logic.hpp"

#include "util.hpp"

namespace mk8dxcmp {

using namespace cmpcommon;

const uint8_t kBuildId[kBuildIdSize] = {0x15, 0x8C, 0x0C, 0x73, 0x99, 0xAA, 0xBD, 0x7B,
                                        0xF8, 0x37, 0x95, 0xC2, 0xEF, 0x34, 0x84, 0xC7};

bool BuildIdMatches(const uint8_t* b) {
    if (!b) return false;
    for (size_t i = 0; i < kBuildIdSize; i++)
        if (b[i] != kBuildId[i]) return false;
    return true;
}
bool FrameHookWordsMatch(uint32_t w0, uint32_t w1) {
    const uint32_t w[2] = {w0, w1};
    return cmpcommon::CodeHash(w, 2) == kFrameHookHash;
}
bool KartCalcWordsMatch(uint32_t w0, uint32_t w1) {
    const uint32_t w[2] = {w0, w1};
    return cmpcommon::CodeHash(w, 2) == kKartCalcHash;
}

/* ================================================================== names */
const char* SceneName(Scene s) {
    switch (s) {
    case Scene::Menu: return "menu";
    case Scene::Race: return "race";
    default: return "other";
    }
}
const char* PhaseName(Phase p) {
    switch (p) {
    case Phase::Intro: return "intro";
    case Phase::Countdown: return "countdown";
    case Phase::Racing: return "racing";
    case Phase::Finished: return "finished";
    default: return "loading";
    }
}
const char* ModeName(Mode m) {
    switch (m) {
    case Mode::GrandPrix: return "grand_prix";
    case Mode::Vs: return "vs";
    case Mode::TimeTrial: return "time_trial";
    case Mode::Battle: return "battle";
    case Mode::Online: return "online";
    case Mode::Wireless: return "wireless";
    default: return "other";
    }
}

/* ================================================================== scene, phase, settings */
bool SceneStateActive(int32_t state) { return state == 3 || state == 4; }

Scene SceneFromKind(bool haveScene, uint32_t flags, int32_t kind) {
    if (!haveScene || (flags & 4u) == 0) return Scene::Other;
    if (kind == kSceneKindMenu) return Scene::Menu;
    if (kind == kSceneKindRace) return Scene::Race;
    return Scene::Other;
}

bool IsIntroState(int32_t state) {
    for (int i = 0; i < kIntroStateCount; i++)
        if (kIntroStates[i] == state) return true;
    return false;
}
Phase PhaseFromSeqState(int32_t state, bool allLocalFinished) {
    switch (state) {
    case 3:
    case 4:
    case 5: return IsIntroState(state) ? Phase::Intro : Phase::Countdown;   /* 5 is the lights: never in kIntroStates */
    case 6: return allLocalFinished ? Phase::Finished : Phase::Racing;
    case 7:
    case 8: return Phase::Finished;
    default: return Phase::Loading;   /* 0, 1, 2 and everything else */
    }
}

Mode ModeFromWords(int32_t mode, int32_t net) {
    if (net != 0) return Mode::Online;
    switch (mode) {
    case 0: return Mode::GrandPrix;
    case 1: return Mode::Vs;
    case 2: return Mode::TimeTrial;
    case 3: return Mode::Battle;
    case 4: return Mode::Online;
    default: return Mode::Other;
    }
}
int CcFromClass(int32_t cls, int32_t mode) {
    if (mode == 3) return 0;
    switch (cls) {
    case 0: return 50;
    case 1: return 100;
    case 2: return 150;
    case 3: return 200;
    default: return 0;
    }
}
int LapsFromRaw(uint8_t raw, int32_t mode) {
    if (mode == 3) return 0;
    return (raw >= 1 && raw <= 9) ? raw : 0;
}
bool MirrorFromByte(uint8_t b) { return b != 0; }

bool TimeMsFromRecord(uint8_t minutes, uint8_t seconds, uint16_t millis, int64_t* out) {
    if (minutes > 9 || seconds > 59 || millis > 999) return false;
    *out = (int64_t)minutes * 60000 + (int64_t)seconds * 1000 + millis;
    return true;
}
bool TimeFilter::Filter(Phase phase, bool valid, int64_t ms, int64_t* out) {
    if (phase != Phase::Racing && phase != Phase::Finished) { m_have = false; return false; }
    if (!valid) return false;
    const bool back = phase == Phase::Racing && m_have && ms < m_last - 1000;
    m_have = true;
    m_last = ms;
    if (back) return false;
    *out = ms;
    return true;
}

RaceInfo BuildRace(const RaceRaw& r) {
    RaceInfo info;
    info.scene = SceneFromKind(r.haveScene, r.flags, r.kind);
    info.phase = Phase::Loading;
    if (info.scene != Scene::Race) return info;
    if (r.haveCfg) {   /* course, cc and mirror may be sent during loading */
        info.hasSettings = true;
        info.cc = CcFromClass(r.cls, r.mode);
        info.mirror = MirrorFromByte(r.mirror);
        info.course = CourseKey(r.course);
    }
    if (!SceneStateActive(r.sceneState) || !r.ready || !r.haveSeq) return info;
    info.phase = PhaseFromSeqState(r.seqState, r.allLocalFinished);
    if (info.phase == Phase::Loading) return info;
    info.hasSettings = false;
    info.cc = 0; info.mirror = false; info.course = nullptr;
    info.details = true;
    /* Cfg unreadable -> mode other, cc 0, laps 0, mirror false, course omitted */
    if (r.haveCfg) {
        info.mode = ModeFromWords(r.mode, r.net);
        info.cc = CcFromClass(r.cls, r.mode);
        info.mirror = MirrorFromByte(r.mirror);
        info.course = CourseKey(r.course);
    }
    info.laps = r.haveLaps && r.haveCfg ? LapsFromRaw(r.lapsRaw, r.mode) : 0;
    return info;
}
void ApplyTime(RaceInfo& info, const RaceRaw& r, TimeFilter& filter) {
    int64_t ms = 0;
    const bool valid = info.details && r.haveTimer && TimeMsFromRecord(r.timeMin, r.timeSec, r.timeMs, &ms);
    int64_t out = 0;
    const bool ok = filter.Filter(info.details ? info.phase : Phase::Loading, valid, ms, &out);
    info.hasTime = ok;
    info.timeMs = ok ? out : 0;
}
uint64_t RaceHash(const RaceInfo& r) {
    uint64_t h = kFnvOffset;
    h = FnvU64((uint64_t)r.scene | ((uint64_t)r.details << 8), h);
    if (r.scene != Scene::Race) return h;
    h = FnvU64((uint64_t)r.phase | ((uint64_t)r.details << 8) | ((uint64_t)r.hasTime << 9) | ((uint64_t)r.hasSettings << 10), h);
    if (r.hasSettings) {
        h = FnvU64((uint64_t)r.cc | ((uint64_t)(r.mirror ? 1 : 0) << 16), h);
        h = FnvStr(r.course, h);
    }
    if (!r.details) return h;
    h = FnvU64((uint64_t)r.mode | ((uint64_t)(r.mirror ? 1 : 0) << 8) | ((uint64_t)r.cc << 16) | ((uint64_t)r.laps << 32), h);
    h = FnvStr(r.course, h);
    return h;
}
bool TimeNeedsPush(bool hasTime, int64_t timeMs, bool lastSentHas, int64_t lastSent) {
    if (!hasTime) return false;
    if (!lastSentHas) return true;
    return timeMs < lastSent || timeMs - lastSent >= 1000;
}

/* ================================================================== tables */
const char* const kCourseKeys[kCourseIdMax - kCourseIdMin + 1] = {
    "gu_mariocircuit",   /* 16 */
    "gu_dossuniseki",   /* 17 */
    "gu_city",   /* 18 */
    "gu_cake",   /* 19 */
    "gu_horrorhouse",   /* 20 */
    "gu_expert",   /* 21 */
    "gu_desert",   /* 22 */
    "gu_cloud",   /* 23 */
    "gu_snowmountain",   /* 24 */
    "gu_techno",   /* 25 */
    "gu_airport",   /* 26 */
    "gu_firstcircuit",   /* 27 */
    "gu_waterpark",   /* 28 */
    "gu_ocean",   /* 29 */
    "gu_bowsercastle",   /* 30 */
    "gu_rainbowroad",   /* 31 */
    "g3ds_dkjungle",   /* 32 */
    "gwii_moomoomeadows",   /* 33 */
    "g64_peachcircuit",   /* 34 */
    "g64_kinopiohighway",   /* 35 */
    "gds_pukupukubeach",   /* 36 */
    "ggc_sherbetland",   /* 37 */
    "gagb_mariocircuit",   /* 38 */
    "g3ds_musicpark",   /* 39 */
    "gwii_grumblevolcano",   /* 40 */
    "gsfc_donutsplain3",   /* 41 */
    "ggc_drydrydesert",   /* 42 */
    "g3ds_packunslider",   /* 43 */
    "gds_ticktockclock",   /* 44 */
    "g64_yoshivalley",   /* 45 */
    "gds_wariostadium",   /* 46 */
    "g64_rainbowroad",   /* 47 */
    "du_metro",   /* 48 */
    "du_mutecity",   /* 49 */
    "du_dragonroad",   /* 50 */
    "du_hyrule",   /* 51 */
    "du_animal_summer",   /* 52 */
    "du_excitebike",   /* 53 */
    "du_woods",   /* 54 */
    "du_icepark",   /* 55 */
    "dgc_yoshicircuit",   /* 56 */
    "dwii_wariosmine",   /* 57 */
    "dsfc_rainbowroad",   /* 58 */
    "dagb_ribbonroad",   /* 59 */
    "d3ds_neobowsercity",   /* 60 */
    "dgc_babypark",   /* 61 */
    "dagb_cheeseland",   /* 62 */
    "du_bigblue",   /* 63 */
    "du_animal_spring",   /* 64 */
    "du_animal_autumn",   /* 65 */
    "du_animal_winter",   /* 66 */
    "b3ds_wuhutown",   /* 67 */
    "bgc_luigimansion",   /* 68 */
    "bsfc_battle1",   /* 69 */
    "bu_dekaline",   /* 70 */
    "bu_moon",   /* 71 */
    "bu_battlestadium",   /* 72 */
    "bu_dojo",   /* 73 */
    "bu_sweets",   /* 74 */
    "cnsw_11",   /* 75 */
    "cnsw_12",   /* 76 */
    "cnsw_13",   /* 77 */
    "cnsw_14",   /* 78 */
    "cnsw_15",   /* 79 */
    "cnsw_16",   /* 80 */
    "cnsw_17",   /* 81 */
    "cnsw_18",   /* 82 */
    "cnsw_21",   /* 83 */
    "cnsw_22",   /* 84 */
    "cnsw_23",   /* 85 */
    "cnsw_24",   /* 86 */
    "cnsw_25",   /* 87 */
    "cnsw_26",   /* 88 */
    "cnsw_27",   /* 89 */
    "cnsw_28",   /* 90 */
    "cnsw_31",   /* 91 */
    "cnsw_33",   /* 92 */
    "cnsw_34",   /* 93 */
    "cnsw_62",   /* 94 */
    "cnsw_35",   /* 95 */
    "cnsw_32",   /* 96 */
    "cnsw_37",   /* 97 */
    "cnsw_38",   /* 98 */
    "cnsw_41",   /* 99 */
    "cnsw_47",   /* 100 */
    "cnsw_42",   /* 101 */
    "cnsw_44",   /* 102 */
    "cnsw_55",   /* 103 */
    "cnsw_43",   /* 104 */
    "cnsw_36",   /* 105 */
    "cnsw_45",   /* 106 */
    "cnsw_65",   /* 107 */
    "cnsw_46",   /* 108 */
    "cnsw_63",   /* 109 */
    "cnsw_58",   /* 110 */
    "cnsw_48",   /* 111 */
    "cnsw_53",   /* 112 */
    "cnsw_52",   /* 113 */
    "cnsw_61",   /* 114 */
    "cnsw_54",   /* 115 */
    "cnsw_56",   /* 116 */
    "cnsw_66",   /* 117 */
    "cnsw_64",   /* 118 */
    "cnsw_51",   /* 119 */
    "cnsw_67",   /* 120 */
    "cnsw_57",   /* 121 */
    "cnsw_68",   /* 122 */
};
const DriverRow kDrivers[kDriverCount] = {
    {"mario", 1},   /* 0 */
    {"luigi", 1},   /* 1 */
    {"peach", 1},   /* 2 */
    {"daisy", 1},   /* 3 */
    {"yoshi", 9},   /* 4 */
    {"kinopio", 1},   /* 5 */
    {"kinopico", 1},   /* 6 */
    {"nokonoko", 1},   /* 7 */
    {"koopa", 1},   /* 8 */
    {"dk", 1},   /* 9 */
    {"wario", 1},   /* 10 */
    {"waluigi", 1},   /* 11 */
    {"rosetta", 1},   /* 12 */
    {"metalmario", 1},   /* 13 */
    {"pgoldpeach", 1},   /* 14 */
    {"jugemu", 1},   /* 15 */
    {"heyho", 9},   /* 16 */
    {"bbmario", 1},   /* 17 */
    {"bbluigi", 1},   /* 18 */
    {"bbpeach", 1},   /* 19 */
    {"bbdaisy", 1},   /* 20 */
    {"bbrosetta", 1},   /* 21 */
    {"larry", 1},   /* 22 */
    {"lemmy", 1},   /* 23 */
    {"wendy", 1},   /* 24 */
    {"ludwig", 1},   /* 25 */
    {"iggy", 1},   /* 26 */
    {"roy", 1},   /* 27 */
    {"morton", 1},   /* 28 */
    {"mii", 0},   /* 29 */
    {"tanukimario", 1},   /* 30 */
    {"link", 1},   /* 31 */
    {"animalboya", 1},   /* 32 */
    {"shizue", 1},   /* 33 */
    {"catpeach", 1},   /* 34 */
    {"honekoopa", 1},   /* 35 */
    {"animalgirla", 1},   /* 36 */
    {"goldmario", 1},   /* 37 */
    {"karon", 1},   /* 38 */
    {"koopajr", 1},   /* 39 */
    {"kingteresa", 1},   /* 40 */
    {"splatoongirl", 3},   /* 41 */
    {"splatoonboy", 3},   /* 42 */
    {"linkbotw", 1},   /* 43 */
    {"catherine", 9},   /* 44 */
    {"kameck", 1},   /* 45 */
    {"bosspakkun", 1},   /* 46 */
    {"hanachan", 1},   /* 47 */
    {"diddykong", 1},   /* 48 */
    {"fk", 1},   /* 49 */
    {"kinopeach", 1},   /* 50 */
    {"pauline", 1},   /* 51 */
    {"mii", 0},   /* 52 */
};
const char* const kItemKeys[kItemTypeCount] = {
    "banana",   /* 0 */
    "koura",   /* 1 */
    "redkoura",   /* 2 */
    "mush",   /* 3 */
    "bomb",   /* 4 */
    "gesso",   /* 5 */
    "togezo",   /* 6 */
    "mush3",   /* 7 */
    "star",   /* 8 */
    "killer",   /* 9 */
    "thunder",   /* 10 */
    "pkinoko",   /* 11 */
    "flower",   /* 12 */
    "packunflower",   /* 13 */
    "boomerang",   /* 14 */
    "coin",   /* 15 */
    "superhorn",   /* 16 */
    "banana3",   /* 17 */
    "koura3",   /* 18 */
    "redkoura3",   /* 19 */
    "sp8",   /* 20 */
    "feather",   /* 21 */
    "teresa",   /* 22 */
};

const char* CourseKey(int32_t id) {
    if (id < kCourseIdMin || id > kCourseIdMax) return nullptr;
    return kCourseKeys[id - kCourseIdMin];
}
const char* DriverKey(int32_t id) { return (id >= 0 && id < kDriverCount) ? kDrivers[id].key : "unknown"; }
int DriverVariantCount(int32_t id) {
    if (id < 0 || id >= kDriverCount || id == 29 || id == 52) return 0;
    return kDrivers[id].variants;
}
int VariantOf(int32_t driverId, uint8_t raw) {
    const int count = DriverVariantCount(driverId);
    return (count > 0 && raw < count) ? raw : 0;
}

const char* ItemKey(int32_t type) { return (type >= 0 && type < kItemTypeCount) ? kItemKeys[type] : nullptr; }
bool ItemIsTriple(int32_t type) { return type == 7 || type == 17 || type == 18 || type == 19; }
int ItemCount(int32_t type, int32_t uses) {
    if (uses >= 1 && uses <= 10) return uses;
    return ItemIsTriple(type) ? 3 : 1;
}
ItemOut ItemFromSlot(const ItemSlotRaw& s) {
    ItemOut o;
    if (!s.have) return o;
    switch (s.state) {
    case 1:
    case 2: o.state = ItemState::Roulette; break;
    case 3: {
        const char* key = ItemKey(s.type);
        if (key) {
            o.state = ItemState::Held;
            o.kind = key;
            o.count = ItemCount(s.type, s.uses);
        }
        break;
    }
    default: break;   /* 0 and every unknown state: none */
    }
    return o;
}

/* ================================================================== racers */
static int Clamp(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

int LiveRank(uint8_t rankByte, int n) { return Clamp((int)rankByte + 1, 1, n < 1 ? 1 : n); }
int LatchRank(bool haveCk, int32_t ckRank, uint8_t rankByte, int n) {
    if (haveCk && ckRank >= 0 && ckRank < n) return ckRank + 1;
    return LiveRank(rankByte, n);
}
bool FinishedNow(uint32_t flags, int8_t lapRaw, int laps) {
    return (flags & 4u) != 0 && ((flags & 2u) == 0 || (int)lapRaw >= laps);
}
int LapOf(int8_t lapRaw, int laps) {
    if (laps <= 0) return 1;
    return Clamp((int)lapRaw + 1, 1, laps);
}
bool FinishedFromFlags(uint32_t flags) { return (flags & 4u) != 0; }
int CoinsOf(bool haveCk, uint32_t coins) {
    if (!haveCk) return 0;
    return coins > 10 ? 10 : (int)coins;
}
bool PositionValid(const float* v) {
    for (int i = 0; i < 6; i++) {
        if (!Finite(v[i])) return false;
        if (v[i] >= 1.0e6f || v[i] <= -1.0e6f) return false;
    }
    return true;
}
void FinishLatch::Reset() {
    for (int i = 0; i < kMaxRacers; i++) { latched[i] = false; rank[i] = 0; }
}
void FinishLatch::Update(const RacerRaw* r, int n, int laps) {
    for (int i = 0; i < n && i < kMaxRacers; i++) {
        if (latched[i] || !r[i].haveCk || !r[i].haveRec) continue;
        if (!FinishedNow(r[i].ckFlags, r[i].lapRaw, laps)) continue;
        latched[i] = true;
        rank[i] = LatchRank(true, r[i].ckRank, r[i].rankByte, n);
    }
}
bool AllLocalFinished(const RacerRaw* r, const FinishLatch& latch, int n) {
    int locals = 0;
    for (int i = 0; i < n && i < kMaxRacers; i++) {
        if (r[i].screen < 0) continue;
        locals++;
        if (!latch.latched[i]) return false;
    }
    return locals > 0;
}

RacerOut BuildRacer(const RacerRaw& r, int n, int laps, bool latched, int latchedRank) {
    RacerOut o;
    o.slot = r.index;
    o.ghost = r.haveSetup && r.kind == kDriverKindGhost;
    if (r.haveSetup) {
        o.driver = DriverKey(r.driverId);
        o.variant = VariantOf(r.driverId, (uint8_t)(r.variantRaw & 0xff));
    }
    o.finished = latched;
    o.rank = latched ? Clamp(latchedRank, 1, n < 1 ? 1 : n) : LiveRank(r.rankByte, n);
    o.lap = LapOf(r.lapRaw, laps);
    if (r.havePos) {
        o.hasPos = true;
        o.x = r.pos[0]; o.y = r.pos[1]; o.z = r.pos[2];
        o.fwd[0] = r.fwd[0]; o.fwd[1] = r.fwd[1]; o.fwd[2] = r.fwd[2];
    }
    o.local = r.screen >= 0 && r.screen <= 3;
    o.screen = o.local ? r.screen : -1;
    o.coins = CoinsOf(r.haveCk, r.coins);
    if (r.haveOwner && !o.ghost && r.slots[0].have) {   /* slot 0 unreadable: omitted */
        o.hasItems = true;
        /* the current slot (the one used next) first, even when none; the other one only when not none */
        const int cur = (r.currentSlot == 1 && r.slots[1].have) ? 1 : 0;
        o.items[0] = ItemFromSlot(r.slots[cur]);
        o.nItems = 1;
        const ItemOut second = ItemFromSlot(r.slots[1 - cur]);
        if (second.state != ItemState::None) { o.items[1] = second; o.nItems = 2; }
    }
    return o;
}
uint64_t RacersHash(const RacerOut* r, int n) {
    uint64_t h = FnvU64((uint64_t)n, kFnvOffset);
    for (int i = 0; i < n; i++) {
        const RacerOut& o = r[i];
        h = FnvU64((uint64_t)o.slot | ((uint64_t)o.variant << 8) | ((uint64_t)o.rank << 16) | ((uint64_t)o.lap << 24) |
                       ((uint64_t)o.local << 32) | ((uint64_t)(o.screen + 1) << 33) | ((uint64_t)o.ghost << 40) |
                       ((uint64_t)o.finished << 41) | ((uint64_t)o.coins << 42) | ((uint64_t)o.hasPos << 50) | ((uint64_t)o.hasItems << 51),
                   h);
        h = FnvStr(o.driver, h);
        if (o.hasPos) {
            h = FnvU64((uint64_t)RoundF(o.x * 100.0f), h);
            h = FnvU64((uint64_t)RoundF(o.y * 100.0f), h);
            h = FnvU64((uint64_t)RoundF(o.z * 100.0f), h);
            for (int k = 0; k < 3; k++) h = FnvU64((uint64_t)RoundF(o.fwd[k] * 1000.0f), h);
        }
        for (int k = 0; k < o.nItems; k++) {
            h = FnvU64((uint64_t)o.items[k].state | ((uint64_t)o.items[k].count << 8), h);
            h = FnvStr(o.items[k].kind, h);
        }
    }
    return h;
}

/* ================================================================== rate */
uint32_t FrameIntervalForRate(uint32_t calls) {
    if (calls >= 45) return 4;
    if (calls >= 20) return 2;
    return 1;
}
bool PeriodicPhase(Phase p) { return p == Phase::Countdown || p == Phase::Racing; }
bool RacersPushNow(bool periodic, uint64_t frame, uint32_t interval, bool changed) {
    if (periodic) return interval != 0 && frame % interval == 0;
    return changed;
}

/* ================================================================== JSON */
void BeginState(JsonWriter& w, uint64_t seq, bool full) {
    w.Reset();
    w.BeginObject();
    w.KInt("v", 1);
    w.KStr("type", "state");
    w.KStr("schema", "mk8dx/1");
    w.KInt("seq", (int64_t)seq);
    w.KBool("full", full);
    w.Key("payload");
    w.BeginObject();
}
void EndState(JsonWriter& w) {
    w.EndObject();
    w.EndObject();
}
void WriteRaceSection(JsonWriter& w, const RaceInfo& r) {
    w.Key("race");
    w.BeginObject();
    w.KStr("scene", SceneName(r.scene));
    if (r.scene == Scene::Race) {
        w.KStr("phase", PhaseName(r.phase));
        if (r.hasSettings) {
            if (r.course) w.KStr("course", r.course);
            w.KInt("cc", r.cc);
            w.KBool("mirror", r.mirror);
        }
        if (r.details) {
            w.KStr("mode", ModeName(r.mode));
            if (r.course) w.KStr("course", r.course);
            w.KInt("cc", r.cc);
            w.KBool("mirror", r.mirror);
            w.KInt("laps", r.laps);
            if (r.hasTime) w.KInt("timeMs", r.timeMs);
        }
    }
    w.EndObject();
}
void WriteRacersSection(JsonWriter& w, const RacerOut* r, int n) {
    w.Key("racers");
    w.BeginArray();
    for (int i = 0; i < n; i++) {
        const RacerOut& o = r[i];
        w.BeginObject();
        w.KInt("slot", o.slot);
        w.KStr("driver", o.driver);
        w.KInt("variant", o.variant);
        w.KInt("rank", o.rank);
        w.KInt("lap", o.lap);
        if (o.hasPos) {
            w.KFloat("x", o.x, 2);
            w.KFloat("y", o.y, 2);
            w.KFloat("z", o.z, 2);
            w.Key("fwd");
            w.BeginArray();
            for (int k = 0; k < 3; k++) w.Float(o.fwd[k], 3);
            w.EndArray();
        }
        w.KBool("local", o.local);
        if (o.ghost) w.KBool("ghost", true);
        if (o.local) w.KInt("screen", o.screen);
        w.KBool("finished", o.finished);
        w.KInt("coins", o.coins);
        if (o.hasItems) {
            w.Key("items");
            w.BeginArray();
            for (int k = 0; k < o.nItems; k++) {
                const ItemOut& it = o.items[k];
                w.BeginObject();
                switch (it.state) {
                case ItemState::Roulette: w.KStr("state", "roulette"); break;
                case ItemState::Held:
                    w.KStr("state", "held");
                    w.KStr("kind", it.kind);
                    w.KInt("count", it.count);
                    break;
                default: w.KStr("state", "none"); break;
                }
                w.EndObject();
            }
            w.EndArray();
        }
        w.EndObject();
    }
    w.EndArray();
}
void WriteUnsupportedAck(JsonWriter& w, const Command& c) {
    w.Reset();
    w.BeginObject();
    w.KInt("v", 1);
    w.KStr("type", "ack");
    if (c.hasId) w.KStr("id", c.id);
    w.KBool("ok", false);
    w.KStr("reason", "unsupported");
    w.EndObject();
}

}  // namespace mk8dxcmp
