// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Host tests for the MK8DX companion module's pure logic (logic.cpp) and the shared code it uses (../common).
   Build and run with the host test script (clang, ASan/UBSan).
   `test_logic --dump` prints the three key tables. */
#include "logic.hpp"
#include "util.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>

using namespace mk8dxcmp;
using namespace cmpcommon;

static int g_pass = 0, g_fail = 0;
#define CHECK(cond)                                                                    \
    do {                                                                               \
        if (cond) g_pass++;                                                            \
        else { g_fail++; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)
#define CHECK_STR(a, b)                                                                                            \
    do {                                                                                                           \
        const std::string _a = (a), _b = (b);                                                                      \
        if (_a == _b) g_pass++;                                                                                    \
        else { g_fail++; std::printf("FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, _a.c_str(), _b.c_str()); } \
    } while (0)
#define CHECK_EQ(a, b) CHECK((a) == (b))

/* a strict JSON validator for the output tests */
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
    bool Num() {
        const char* s = p;
        if (p < e && *p == '-') p++;
        while (p < e && ((*p >= '0' && *p <= '9') || *p == '.')) p++;
        return p > s;
    }
    bool Value() {
        Ws();
        if (p >= e) return false;
        if (*p == '"') return Str();
        if (*p == '{') {
            p++; Ws();
            if (p < e && *p == '}') { p++; return true; }
            for (;;) {
                Ws();
                if (!Str()) return false;
                Ws();
                if (p >= e || *p++ != ':') return false;
                if (!Value()) return false;
                Ws();
                if (p < e && *p == ',') { p++; continue; }
                if (p < e && *p == '}') { p++; return true; }
                return false;
            }
        }
        if (*p == '[') {
            p++; Ws();
            if (p < e && *p == ']') { p++; return true; }
            for (;;) {
                if (!Value()) return false;
                Ws();
                if (p < e && *p == ',') { p++; continue; }
                if (p < e && *p == ']') { p++; return true; }
                return false;
            }
        }
        if (e - p >= 4 && !std::strncmp(p, "true", 4)) { p += 4; return true; }
        if (e - p >= 5 && !std::strncmp(p, "false", 5)) { p += 5; return true; }
        if (e - p >= 4 && !std::strncmp(p, "null", 4)) { p += 4; return true; }
        return Num();
    }
};
static bool ValidJson(const JsonWriter& w) {
    JsonCheck c{w.Data(), w.Data() + w.Size()};
    if (!c.Value()) return false;
    c.Ws();
    return c.p == c.e;
}

/* ------------------------------------------------------------------ build gate */
static void TestBuildGate() {
    uint8_t good[16];
    std::memcpy(good, kBuildId, 16);
    CHECK(BuildIdMatches(good));
    const uint8_t expect[16] = {0x15, 0x8C, 0x0C, 0x73, 0x99, 0xAA, 0xBD, 0x7B, 0xF8, 0x37, 0x95, 0xC2, 0xEF, 0x34, 0x84, 0xC7};
    CHECK(std::memcmp(kBuildId, expect, 16) == 0);
    for (int i = 0; i < 16; i++) {   /* any single wrong byte refuses */
        uint8_t bad[16];
        std::memcpy(bad, good, 16);
        bad[i] ^= 1;
        CHECK(!BuildIdMatches(bad));
    }
    CHECK(!BuildIdMatches(nullptr));
    CHECK(kBuildIdOffset == 0x11ac214);
    CHECK(kFrameHookOffset == 0x7e5938);
    /* the hook sites are checked by fingerprint (made-up words here; the real ones are checked against the game's code
       by check_entry_words.py) */
    {
        const uint32_t w[2] = {0x11223344u, 0x55667788u};
        CHECK(cmpcommon::CodeHash(w, 2) == 0x532e4449aed56475ull);
        CHECK(cmpcommon::CodeHash(w, 1) == 0x3c1b247411d7b2b5ull);
        CHECK(cmpcommon::CodeHash(w, 0) == cmpcommon::kFnvOffset);
        const uint32_t flipped[2] = {0x11223344u, 0x55667789u};
        CHECK(cmpcommon::CodeHash(flipped, 2) != cmpcommon::CodeHash(w, 2));
    }
    CHECK(!FrameHookWordsMatch(0x11223344u, 0x55667788u));
    CHECK(!KartCalcWordsMatch(0x11223344u, 0x55667788u));
    CHECK(kFrameHookHash != kKartCalcHash);
    CHECK(kKartCalcOffset == 0x13ee50);
}

/* ------------------------------------------------------------------ scene, phase, settings */
static void TestScenePhase() {
    CHECK(SceneFromKind(true, 4, 3) == Scene::Menu);
    CHECK(SceneFromKind(true, 4, 4) == Scene::Race);
    CHECK(SceneFromKind(true, 5, 4) == Scene::Race);        /* other flag bits do not matter, bit 2 does */
    CHECK(SceneFromKind(true, 3, 4) == Scene::Other);       /* bit 2 clear */
    CHECK(SceneFromKind(true, 2, 4) == Scene::Other);       /* root scene */
    CHECK(SceneFromKind(false, 4, 4) == Scene::Other);      /* walk failed */
    for (int k : {0, 1, 2, 5, 6, 7, 8, 9, -1, 10, 100}) CHECK(SceneFromKind(true, 4, k) == Scene::Other);   /* 7 = replay is other */
    CHECK_STR(SceneName(Scene::Menu), "menu");
    CHECK_STR(SceneName(Scene::Race), "race");
    CHECK_STR(SceneName(Scene::Other), "other");
    CHECK(SceneStateActive(3) && SceneStateActive(4));
    for (int s : {0, 1, 2, 5, -1, 99}) CHECK(!SceneStateActive(s));

    /* sequence state table (default kIntroStates = {3, 4}) */
    CHECK(kIntroStateCount == 2 && kIntroStates[0] == 3 && kIntroStates[1] == 4);
    CHECK(PhaseFromSeqState(0, false) == Phase::Loading);
    CHECK(PhaseFromSeqState(1, false) == Phase::Loading);
    CHECK(PhaseFromSeqState(2, false) == Phase::Loading);
    CHECK(PhaseFromSeqState(3, false) == Phase::Intro);
    CHECK(PhaseFromSeqState(4, false) == Phase::Intro);
    CHECK(PhaseFromSeqState(5, false) == Phase::Countdown);
    CHECK(PhaseFromSeqState(6, false) == Phase::Racing);
    CHECK(PhaseFromSeqState(7, false) == Phase::Finished);
    CHECK(PhaseFromSeqState(8, false) == Phase::Finished);
    for (int s : {-1, 9, 10, 1000}) CHECK(PhaseFromSeqState(s, false) == Phase::Loading);
    /* rule (a) only touches state 6 */
    CHECK(PhaseFromSeqState(6, true) == Phase::Finished);
    CHECK(PhaseFromSeqState(5, true) == Phase::Countdown);
    CHECK(PhaseFromSeqState(0, true) == Phase::Loading);
    CHECK(IsIntroState(3) && IsIntroState(4) && !IsIntroState(5) && !IsIntroState(6));
    CHECK_STR(PhaseName(Phase::Loading), "loading");
    CHECK_STR(PhaseName(Phase::Intro), "intro");
    CHECK_STR(PhaseName(Phase::Countdown), "countdown");
    CHECK_STR(PhaseName(Phase::Racing), "racing");
    CHECK_STR(PhaseName(Phase::Finished), "finished");
    CHECK(PeriodicPhase(Phase::Countdown) && PeriodicPhase(Phase::Racing));
    CHECK(!PeriodicPhase(Phase::Loading) && !PeriodicPhase(Phase::Intro) && !PeriodicPhase(Phase::Finished));
}

static void TestSettings() {
    CHECK(ModeFromWords(0, 0) == Mode::GrandPrix);
    CHECK(ModeFromWords(1, 0) == Mode::Vs);
    CHECK(ModeFromWords(2, 0) == Mode::TimeTrial);
    CHECK(ModeFromWords(3, 0) == Mode::Battle);
    CHECK(ModeFromWords(4, 0) == Mode::Online);
    CHECK(ModeFromWords(5, 0) == Mode::Other);
    CHECK(ModeFromWords(6, 0) == Mode::Other);
    CHECK(ModeFromWords(-1, 0) == Mode::Other);
    CHECK(ModeFromWords(99, 0) == Mode::Other);
    CHECK(ModeFromWords(0, 1) == Mode::Online);   /* the network word overrides */
    CHECK(ModeFromWords(3, 2) == Mode::Online);
    CHECK(ModeFromWords(5, -1) == Mode::Online);
    CHECK_STR(ModeName(Mode::GrandPrix), "grand_prix");
    CHECK_STR(ModeName(Mode::Vs), "vs");
    CHECK_STR(ModeName(Mode::TimeTrial), "time_trial");
    CHECK_STR(ModeName(Mode::Battle), "battle");
    CHECK_STR(ModeName(Mode::Online), "online");
    CHECK_STR(ModeName(Mode::Wireless), "wireless");
    CHECK_STR(ModeName(Mode::Other), "other");

    CHECK_EQ(CcFromClass(0, 0), 50);
    CHECK_EQ(CcFromClass(1, 1), 100);
    CHECK_EQ(CcFromClass(2, 2), 150);
    CHECK_EQ(CcFromClass(3, 0), 200);
    CHECK_EQ(CcFromClass(4, 0), 0);
    CHECK_EQ(CcFromClass(-1, 0), 0);
    for (int c = 0; c < 4; c++) CHECK_EQ(CcFromClass(c, 3), 0);   /* Battle sends 0 */
    CHECK_EQ(CcFromClass(2, 99), 150);

    for (int l = 1; l <= 9; l++) CHECK_EQ(LapsFromRaw((uint8_t)l, 0), l);
    CHECK_EQ(LapsFromRaw(0, 0), 0);
    CHECK_EQ(LapsFromRaw(10, 0), 0);
    CHECK_EQ(LapsFromRaw(255, 1), 0);
    CHECK_EQ(LapsFromRaw(3, 3), 0);    /* Battle: 0 laps */
    CHECK_EQ(LapsFromRaw(7, 3), 0);
    CHECK(MirrorFromByte(1) && MirrorFromByte(0x80) && !MirrorFromByte(0));
}

static void TestCourses() {
    CHECK(CourseKey(15) == nullptr);
    CHECK(CourseKey(0) == nullptr);
    CHECK(CourseKey(-1) == nullptr);
    CHECK(CourseKey(123) == nullptr);
    CHECK(CourseKey(100000) == nullptr);
    CHECK_STR(CourseKey(16), "gu_mariocircuit");
    CHECK_STR(CourseKey(27), "gu_firstcircuit");
    CHECK_STR(CourseKey(31), "gu_rainbowroad");
    CHECK_STR(CourseKey(52), "du_animal_summer");
    CHECK_STR(CourseKey(64), "du_animal_spring");
    CHECK_STR(CourseKey(65), "du_animal_autumn");
    CHECK_STR(CourseKey(66), "du_animal_winter");
    CHECK_STR(CourseKey(61), "dgc_babypark");
    CHECK_STR(CourseKey(67), "b3ds_wuhutown");
    CHECK_STR(CourseKey(68), "bgc_luigimansion");
    CHECK_STR(CourseKey(74), "bu_sweets");
    CHECK_STR(CourseKey(75), "cnsw_11");
    CHECK_STR(CourseKey(94), "cnsw_62");
    CHECK_STR(CourseKey(122), "cnsw_68");
    /* structure of the whole table: 107 keys, lower case [a-z0-9_], all different */
    std::string seen;
    for (int id = kCourseIdMin; id <= kCourseIdMax; id++) {
        const char* k = CourseKey(id);
        CHECK(k != nullptr);
        if (!k) continue;
        CHECK(*k != 0);
        for (const char* c = k; *c; c++) CHECK((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_');
        const std::string pat = std::string("|") + k + "|";
        CHECK(seen.find(pat) == std::string::npos);
        seen += pat;
    }
    CHECK_EQ(kCourseIdMax - kCourseIdMin + 1, 107);
}

static void TestTime() {
    int64_t ms = -1;
    CHECK(TimeMsFromRecord(0, 0, 0, &ms) && ms == 0);
    CHECK(TimeMsFromRecord(1, 1, 1, &ms) && ms == 61001);
    CHECK(TimeMsFromRecord(1, 1, 234, &ms) && ms == 61234);
    CHECK(TimeMsFromRecord(9, 59, 999, &ms) && ms == 599999);
    CHECK(!TimeMsFromRecord(10, 0, 0, &ms));
    CHECK(!TimeMsFromRecord(0, 60, 0, &ms));
    CHECK(!TimeMsFromRecord(0, 0, 1000, &ms));
    CHECK(!TimeMsFromRecord(255, 255, 65535, &ms));

    TimeFilter f;
    int64_t out = 0;
    CHECK(!f.Filter(Phase::Loading, true, 100, &out));
    CHECK(!f.Filter(Phase::Intro, true, 100, &out));
    CHECK(!f.Filter(Phase::Countdown, true, 100, &out));
    CHECK(f.Filter(Phase::Racing, true, 1000, &out) && out == 1000);
    CHECK(f.Filter(Phase::Racing, true, 1016, &out) && out == 1016);
    CHECK(!f.Filter(Phase::Racing, false, 0, &out));                  /* invalid */
    CHECK(f.Filter(Phase::Racing, true, 900, &out) && out == 900);    /* back by 116: fine */
    CHECK(f.Filter(Phase::Racing, true, 5000, &out) && out == 5000);
    CHECK(!f.Filter(Phase::Racing, true, 3999, &out));                /* back by more than 1000: omitted once */
    CHECK(f.Filter(Phase::Racing, true, 4015, &out) && out == 4015);  /* the new value is the baseline */
    CHECK(f.Filter(Phase::Finished, true, 90000, &out) && out == 90000);   /* frozen value after the finish */
    CHECK(f.Filter(Phase::Finished, true, 10, &out) && out == 10);         /* the rule is for racing only */
    CHECK(!f.Filter(Phase::Loading, true, 1, &out));                       /* leaving the race forgets */
    CHECK(f.Filter(Phase::Racing, true, 100, &out) && out == 100);         /* next race starts low without being cut */

    CHECK(!TimeNeedsPush(false, 0, false, 0));
    CHECK(TimeNeedsPush(true, 5, false, 0));
    CHECK(!TimeNeedsPush(true, 1500, true, 1000));
    CHECK(TimeNeedsPush(true, 2000, true, 1000));
    CHECK(TimeNeedsPush(true, 500, true, 1000));
}

/* ------------------------------------------------------------------ BuildRace */
static RaceRaw RacingRaw() {
    RaceRaw r;
    r.haveScene = true; r.flags = 4; r.kind = 4; r.sceneState = 3;
    r.ready = true;
    r.haveCfg = true; r.net = 0; r.mode = 0; r.cls = 2; r.course = 27; r.n = 12; r.mirror = 0;
    r.haveLaps = true; r.lapsRaw = 3;
    r.haveSeq = true; r.seqState = 6;
    r.haveTimer = true; r.timeMin = 1; r.timeSec = 1; r.timeMs = 234;
    return r;
}
static void TestBuildRace() {
    {   /* walk failed / menu / replay: scene only */
        RaceRaw r = RacingRaw();
        r.haveScene = false;
        RaceInfo i = BuildRace(r);
        CHECK(i.scene == Scene::Other && !i.details && i.phase == Phase::Loading);
        r = RacingRaw(); r.kind = 3;
        i = BuildRace(r);
        CHECK(i.scene == Scene::Menu && !i.details);
        r = RacingRaw(); r.kind = 7;
        i = BuildRace(r);
        CHECK(i.scene == Scene::Other && !i.details);
    }
    {   /* kind 4, scene not running, or not ready: loading, no details */
        RaceRaw r = RacingRaw();
        r.sceneState = 2;
        RaceInfo i = BuildRace(r);
        CHECK(i.scene == Scene::Race && i.phase == Phase::Loading && !i.details);
        r = RacingRaw(); r.sceneState = 4;
        CHECK(BuildRace(r).details);
        r = RacingRaw(); r.ready = false;
        i = BuildRace(r);
        CHECK(i.scene == Scene::Race && i.phase == Phase::Loading && !i.details);
        r = RacingRaw(); r.haveSeq = false;
        CHECK(BuildRace(r).phase == Phase::Loading);
        r = RacingRaw(); r.seqState = 1;
        i = BuildRace(r);
        CHECK(i.phase == Phase::Loading && !i.details);
    }
    {   /* loading: course, cc and mirror already known */
        RaceRaw r = RacingRaw(); r.ready = false; r.sceneState = 0; r.mirror = 1;
        RaceInfo i = BuildRace(r);
        CHECK(i.scene == Scene::Race && i.phase == Phase::Loading && !i.details && i.hasSettings);
        CHECK(i.cc == 150 && i.mirror && i.course && !std::strcmp(i.course, "gu_firstcircuit"));
        char b[512]; JsonWriter w(b, sizeof b);
        BeginState(w, 1, false); WriteRaceSection(w, i); EndState(w);
        CHECK_STR(std::string(w.Data(), w.Size()), R"({"v":1,"type":"state","schema":"mk8dx/1","seq":1,"full":false,"payload":{"race":{"scene":"race","phase":"loading","course":"gu_firstcircuit","cc":150,"mirror":true}}})");
        const uint64_t h1 = RaceHash(i);
        r.course = 28;
        CHECK(RaceHash(BuildRace(r)) != h1);
        r.haveCfg = false;                               /* settings unreadable: scene and phase only */
        i = BuildRace(r);
        CHECK(!i.hasSettings && i.course == nullptr);
        r = RacingRaw(); r.seqState = 1;                  /* sequence state 0..2 with ready true: loading with settings */
        i = BuildRace(r);
        CHECK(i.phase == Phase::Loading && i.hasSettings && !i.details);
        r = RacingRaw(); r.kind = 3;                      /* menu: never settings */
        CHECK(!BuildRace(r).hasSettings);
        r = RacingRaw();                                  /* racing: the details replace the loading settings */
        CHECK(BuildRace(r).details && !BuildRace(r).hasSettings);
        r = RacingRaw(); r.ready = false; r.sceneState = 2; r.mode = 3; r.cls = 2;
        CHECK(BuildRace(r).cc == 0);                      /* battle */
    }
    {   /* a Grand Prix, 150cc, Mario Kart Stadium, 3 laps */
        RaceInfo i = BuildRace(RacingRaw());
        CHECK(i.scene == Scene::Race && i.phase == Phase::Racing && i.details);
        CHECK(i.mode == Mode::GrandPrix && i.cc == 150 && !i.mirror && i.laps == 3);
        CHECK(i.course && !std::strcmp(i.course, "gu_firstcircuit"));
        CHECK(!i.hasTime);   /* the time comes from ApplyTime */
        TimeFilter f;
        RaceRaw r = RacingRaw();
        ApplyTime(i, r, f);
        CHECK(i.hasTime && i.timeMs == 61234);
    }
    {   /* time rules */
        TimeFilter f;
        RaceRaw r = RacingRaw();
        r.seqState = 5;   /* countdown */
        RaceInfo i = BuildRace(r);
        ApplyTime(i, r, f);
        CHECK(i.phase == Phase::Countdown && !i.hasTime);
        r.seqState = 4;
        i = BuildRace(r); ApplyTime(i, r, f);
        CHECK(i.phase == Phase::Intro && !i.hasTime);
        r.seqState = 7;
        i = BuildRace(r); ApplyTime(i, r, f);
        CHECK(i.phase == Phase::Finished && i.hasTime && i.timeMs == 61234);
        r.timeSec = 99;
        i = BuildRace(r); ApplyTime(i, r, f);
        CHECK(!i.hasTime);
        r = RacingRaw(); r.haveTimer = false;
        i = BuildRace(r); ApplyTime(i, r, f);
        CHECK(!i.hasTime);
        r = RacingRaw(); r.ready = false;
        i = BuildRace(r); ApplyTime(i, r, f);
        CHECK(!i.hasTime);
    }
    {   /* mirror (class 2 plus the byte): cc stays 150 */
        RaceRaw r = RacingRaw(); r.mirror = 1;
        RaceInfo i = BuildRace(r);
        CHECK(i.mirror && i.cc == 150);
    }
    {   /* battle: cc 0 laps 0 */
        RaceRaw r = RacingRaw(); r.mode = 3; r.cls = 0; r.lapsRaw = 0; r.course = 70;
        RaceInfo i = BuildRace(r);
        CHECK(i.mode == Mode::Battle && i.cc == 0 && i.laps == 0);
        CHECK(i.course && !std::strcmp(i.course, "bu_dekaline"));
        r.lapsRaw = 3;
        CHECK(BuildRace(r).laps == 0);
    }
    {   /* unknown course: omitted; Cfg unreadable: the defaults */
        RaceRaw r = RacingRaw(); r.course = -1;
        CHECK(BuildRace(r).course == nullptr);
        r.course = 5;
        CHECK(BuildRace(r).course == nullptr);
        r.course = 123;
        CHECK(BuildRace(r).course == nullptr);
        r = RacingRaw(); r.haveCfg = false;
        RaceInfo i = BuildRace(r);
        CHECK(i.details && i.mode == Mode::Other && i.cc == 0 && !i.mirror && i.laps == 0 && i.course == nullptr);
        r = RacingRaw(); r.haveLaps = false;
        CHECK(BuildRace(r).laps == 0);
        r = RacingRaw(); r.net = 1;
        CHECK(BuildRace(r).mode == Mode::Online);
        r = RacingRaw(); r.mode = 2; r.lapsRaw = 3;
        CHECK(BuildRace(r).mode == Mode::TimeTrial);
    }
    {   /* rule (a): every local racer finished while the state is 6 */
        RaceRaw r = RacingRaw(); r.allLocalFinished = true;
        CHECK(BuildRace(r).phase == Phase::Finished);
    }
    {   /* the race hash ignores the time and notices everything else */
        TimeFilter f;
        RaceRaw r = RacingRaw();
        RaceInfo a = BuildRace(r); ApplyTime(a, r, f);
        r.timeMs = 500;
        RaceInfo b = BuildRace(r); ApplyTime(b, r, f);
        CHECK(a.timeMs != b.timeMs && RaceHash(a) == RaceHash(b));
        RaceRaw r2 = RacingRaw(); r2.cls = 1;
        CHECK(RaceHash(BuildRace(r2)) != RaceHash(a));
        r2 = RacingRaw(); r2.mirror = 1;
        CHECK(RaceHash(BuildRace(r2)) != RaceHash(a));
        r2 = RacingRaw(); r2.course = 28;
        CHECK(RaceHash(BuildRace(r2)) != RaceHash(a));
        r2 = RacingRaw(); r2.lapsRaw = 2;
        CHECK(RaceHash(BuildRace(r2)) != RaceHash(a));
        r2 = RacingRaw(); r2.mode = 1;
        CHECK(RaceHash(BuildRace(r2)) != RaceHash(a));
        r2 = RacingRaw(); r2.seqState = 5;
        CHECK(RaceHash(BuildRace(r2)) != RaceHash(a));
        r2 = RacingRaw(); r2.kind = 3;
        CHECK(RaceHash(BuildRace(r2)) != RaceHash(a));
        CHECK(RaceHash(BuildRace(RacingRaw())) == RaceHash(BuildRace(RacingRaw())));
        RaceInfo noTime = a; noTime.hasTime = false;
        CHECK(RaceHash(noTime) != RaceHash(a));   /* the time appearing is a change */
    }
}

/* ------------------------------------------------------------------ tables */
static void TestDrivers() {
    CHECK_EQ(kDriverCount, 53);
    CHECK_STR(DriverKey(0), "mario");
    CHECK_STR(DriverKey(4), "yoshi");
    CHECK_STR(DriverKey(5), "kinopio");
    CHECK_STR(DriverKey(16), "heyho");
    CHECK_STR(DriverKey(29), "mii");
    CHECK_STR(DriverKey(41), "splatoongirl");
    CHECK_STR(DriverKey(42), "splatoonboy");
    CHECK_STR(DriverKey(44), "catherine");
    CHECK_STR(DriverKey(49), "fk");
    CHECK_STR(DriverKey(51), "pauline");
    CHECK_STR(DriverKey(52), "mii");
    CHECK_STR(DriverKey(-1), "unknown");
    CHECK_STR(DriverKey(53), "unknown");
    CHECK_STR(DriverKey(100000), "unknown");
    for (int i = 0; i < kDriverCount; i++) {
        const char* k = DriverKey(i);
        CHECK(k && *k);
        for (const char* c = k; *c; c++) CHECK((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9'));
        for (int j = 0; j < i; j++) if (j != 29 && i != 52) CHECK(std::strcmp(DriverKey(j), k) != 0);
    }
    /* variant counts: Yoshi, Shy Guy, Birdo 9; Inkling girl and boy 3; Miis 0; everything else 1 */
    for (int i = 0; i < kDriverCount; i++) {
        int want = 1;
        if (i == 4 || i == 16 || i == 44) want = 9;
        else if (i == 41 || i == 42) want = 3;
        else if (i == 29 || i == 52) want = 0;
        CHECK_EQ(DriverVariantCount(i), want);
    }
    CHECK_EQ(DriverVariantCount(-1), 0);
    CHECK_EQ(DriverVariantCount(53), 0);
    CHECK_EQ(VariantOf(4, 0), 0);
    CHECK_EQ(VariantOf(4, 8), 8);
    CHECK_EQ(VariantOf(4, 9), 0);
    CHECK_EQ(VariantOf(16, 5), 5);
    CHECK_EQ(VariantOf(44, 8), 8);
    CHECK_EQ(VariantOf(44, 200), 0);
    CHECK_EQ(VariantOf(41, 2), 2);
    CHECK_EQ(VariantOf(42, 2), 2);
    CHECK_EQ(VariantOf(41, 3), 0);
    CHECK_EQ(VariantOf(0, 1), 0);      /* the game rejects a variant on every other driver */
    CHECK_EQ(VariantOf(0, 0), 0);
    CHECK_EQ(VariantOf(29, 1), 0);     /* Mii: always 0 */
    CHECK_EQ(VariantOf(52, 2), 0);
    CHECK_EQ(VariantOf(-5, 1), 0);
    CHECK_EQ(VariantOf(99, 1), 0);
}

static void TestItems() {
    const char* const keys[23] = {"banana", "koura", "redkoura", "mush", "bomb", "gesso", "togezo", "mush3", "star", "killer", "thunder", "pkinoko",
                                  "flower", "packunflower", "boomerang", "coin", "superhorn", "banana3", "koura3", "redkoura3", "sp8", "feather", "teresa"};
    for (int t = 0; t < 23; t++) CHECK_STR(ItemKey(t), keys[t]);
    CHECK(ItemKey(-1) == nullptr);
    CHECK(ItemKey(23) == nullptr);
    CHECK(ItemKey(1000) == nullptr);
    for (int t = -2; t < 30; t++) CHECK_EQ(ItemIsTriple(t), t == 7 || t == 17 || t == 18 || t == 19);
    /* count: 1..10 as is, else 1 (single) / 3 (triple) */
    for (int u = 1; u <= 10; u++) CHECK_EQ(ItemCount(0, u), u);
    CHECK_EQ(ItemCount(20, 8), 8);       /* Crazy 8 */
    CHECK_EQ(ItemCount(7, 3), 3);
    CHECK_EQ(ItemCount(7, 2), 2);
    CHECK_EQ(ItemCount(0, 0), 1);
    CHECK_EQ(ItemCount(0, -1), 1);
    CHECK_EQ(ItemCount(0, 11), 1);
    CHECK_EQ(ItemCount(17, 0), 3);
    CHECK_EQ(ItemCount(18, 99), 3);
    CHECK_EQ(ItemCount(19, -4), 3);
    CHECK_EQ(ItemCount(20, 0), 1);       /* not a triple type */

    auto slot = [](uint8_t st, int32_t type, int32_t uses) { ItemSlotRaw s; s.have = true; s.state = st; s.type = type; s.uses = uses; return s; };
    ItemOut o = ItemFromSlot(slot(0, 3, 1));
    CHECK(o.state == ItemState::None);
    o = ItemFromSlot(slot(1, 3, 1));
    CHECK(o.state == ItemState::Roulette && o.kind == nullptr);
    o = ItemFromSlot(slot(2, 3, 1));
    CHECK(o.state == ItemState::Roulette);
    o = ItemFromSlot(slot(1, -1, 0));
    CHECK(o.state == ItemState::Roulette);   /* the type is not needed while spinning */
    o = ItemFromSlot(slot(3, 3, 1));
    CHECK(o.state == ItemState::Held && !std::strcmp(o.kind, "mush") && o.count == 1);
    o = ItemFromSlot(slot(3, 7, 3));
    CHECK(o.state == ItemState::Held && !std::strcmp(o.kind, "mush3") && o.count == 3);
    o = ItemFromSlot(slot(3, 20, 8));
    CHECK(o.state == ItemState::Held && !std::strcmp(o.kind, "sp8") && o.count == 8);
    o = ItemFromSlot(slot(3, 18, 2));
    CHECK(o.state == ItemState::Held && !std::strcmp(o.kind, "koura3") && o.count == 2);
    o = ItemFromSlot(slot(3, 17, 0));
    CHECK(o.state == ItemState::Held && o.count == 3);
    o = ItemFromSlot(slot(3, 4, 77));
    CHECK(o.state == ItemState::Held && o.count == 1);
    o = ItemFromSlot(slot(3, -1, 1));
    CHECK(o.state == ItemState::None);
    o = ItemFromSlot(slot(3, 23, 1));
    CHECK(o.state == ItemState::None);
    for (int st : {4, 5, 255}) CHECK(ItemFromSlot(slot((uint8_t)st, 3, 1)).state == ItemState::None);
    ItemSlotRaw none;
    CHECK(ItemFromSlot(none).state == ItemState::None);
}

/* ------------------------------------------------------------------ racers */
static RacerRaw BaseRacer(int i) {
    RacerRaw r;
    r.index = i;
    r.haveSetup = true; r.driverId = 0; r.variantRaw = 0; r.kind = 0;
    r.haveRec = true; r.lapRaw = 0; r.rankByte = (uint8_t)i;
    r.haveCk = true; r.ckFlags = 0; r.ckRank = i; r.coins = 0;
    r.havePos = true;
    r.pos[0] = -1520.5f; r.pos[1] = 310.0f; r.pos[2] = 842.25f;
    r.fwd[0] = 0; r.fwd[1] = 0; r.fwd[2] = 1;
    return r;
}
/* a racer built the way a single pass of the module does it (one-shot latch from this pass's values) */
static RacerOut BR(const RacerRaw& r, int n, int laps) {
    const bool fin = r.haveCk && r.haveRec && FinishedNow(r.ckFlags, r.lapRaw, laps);
    return BuildRacer(r, n, laps, fin, fin ? LatchRank(true, r.ckRank, r.rankByte, n) : 0);
}

static void TestRacerFields() {
    RacerOut o = BR(BaseRacer(2), 12, 3);
    CHECK(o.slot == 2 && !std::strcmp(o.driver, "mario") && o.variant == 0 && o.rank == 3 && o.lap == 1);
    CHECK(o.hasPos && o.x == -1520.5f && o.y == 310.0f && o.z == 842.25f && o.fwd[2] == 1.0f);
    CHECK(!o.local && o.screen == -1 && !o.ghost && !o.finished && o.coins == 0 && !o.hasItems);

    /* rank: live = byte + 1 clamped; the latched final place = Ck+0x40 + 1 when in 1..n */
    CHECK_EQ(LiveRank(0, 12), 1);
    CHECK_EQ(LiveRank(11, 12), 12);
    CHECK_EQ(LiveRank(11, 8), 8);
    CHECK_EQ(LiveRank(255, 12), 12);
    CHECK_EQ(LiveRank(5, 1), 1);
    CHECK_EQ(LiveRank(0, 0), 1);
    CHECK_EQ(LatchRank(true, 0, 2, 12), 1);
    CHECK_EQ(LatchRank(true, 11, 2, 12), 12);
    CHECK_EQ(LatchRank(true, 12, 2, 12), 3);   /* out of range: the live rank */
    CHECK_EQ(LatchRank(true, -1, 2, 12), 3);
    CHECK_EQ(LatchRank(false, 0, 2, 12), 3);   /* checker missing */
    CHECK_EQ(LatchRank(true, 99, 20, 12), 12);

    /* lap */
    CHECK_EQ(LapOf(-1, 3), 1);      /* before the start */
    CHECK_EQ(LapOf(0, 3), 1);       /* first crossing */
    CHECK_EQ(LapOf(1, 3), 2);
    CHECK_EQ(LapOf(2, 3), 3);
    CHECK_EQ(LapOf(3, 3), 3);       /* after the last crossing: stays at laps */
    CHECK_EQ(LapOf(100, 3), 3);
    CHECK_EQ(LapOf(-100, 3), 1);
    CHECK_EQ(LapOf(5, 0), 1);       /* battle */
    CHECK_EQ(LapOf(0, 0), 1);
    CHECK_EQ(LapOf(6, 7), 7);
    CHECK_EQ(LapOf(1, 1), 1);

    /* finished, coins */
    CHECK(FinishedFromFlags(4) && FinishedFromFlags(7) && FinishedFromFlags(0xffffffffu));
    /* 0x10 racing, 0x15 own finish, 0x17 forced by the game */
    CHECK(!FinishedNow(0x00, -1, 3));
    CHECK(!FinishedNow(0x10, 1, 3));
    CHECK(FinishedNow(0x15, 3, 3));                 /* crossed the last line on its own: bits 0 and 2, no bit 1 */
    CHECK(FinishedNow(0x15, 0, 3));                 /* bit 1 clear: lap does not matter */
    CHECK(!FinishedNow(0x17, 1, 3));                /* forced by the game while on lap 2: not finished */
    CHECK(!FinishedNow(0x17, -1, 3));
    CHECK(FinishedNow(0x17, 3, 3));                 /* forced, but it really reached the laps */
    CHECK(FinishedNow(0x17, 4, 3));
    CHECK(!FinishedNow(0x13, 3, 3));                /* bit 2 clear */
    CHECK(FinishedNow(0x17, 7, 7));
    CHECK(!FinishedNow(0x17, 6, 7));
    CHECK(!FinishedFromFlags(0) && !FinishedFromFlags(1) && !FinishedFromFlags(2) && !FinishedFromFlags(3) && !FinishedFromFlags(0xfb));
    CHECK_EQ(CoinsOf(true, 0), 0);
    CHECK_EQ(CoinsOf(true, 7), 7);
    CHECK_EQ(CoinsOf(true, 10), 10);
    CHECK_EQ(CoinsOf(true, 11), 10);
    CHECK_EQ(CoinsOf(true, 0xffffffffu), 10);
    CHECK_EQ(CoinsOf(false, 7), 0);

    /* positions */
    const float good[6] = {1, 2, 3, 0, 0, 1};
    CHECK(PositionValid(good));
    const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
    for (int i = 0; i < 6; i++) {
        float v[6];
        std::memcpy(v, good, sizeof v);
        v[i] = nan; CHECK(!PositionValid(v));
        v[i] = inf; CHECK(!PositionValid(v));
        v[i] = -inf; CHECK(!PositionValid(v));
        v[i] = 1.0e6f; CHECK(!PositionValid(v));
        v[i] = -1.0e6f; CHECK(!PositionValid(v));
        v[i] = 999999.0f; CHECK(PositionValid(v));
        v[i] = -999999.0f; CHECK(PositionValid(v));
    }

    /* finished racer */
    RacerRaw f = BaseRacer(5);
    f.ckFlags = 4; f.ckRank = 1; f.lapRaw = 3; f.coins = 9;
    o = BR(f, 12, 3);
    CHECK(o.finished && o.rank == 2 && o.lap == 3 && o.coins == 9);
    f.ckFlags = 3;   /* goal triggered and time stored, not yet classified: not finished */
    CHECK(!BR(f, 12, 3).finished);

    /* checker missing: finished false, coins 0, rank from the record */
    RacerRaw m = BaseRacer(4);
    m.haveCk = false; m.ckFlags = 4; m.coins = 5;
    o = BR(m, 12, 3);
    CHECK(!o.finished && o.coins == 0 && o.rank == 5);

    /* position unknown: x y z and fwd together */
    RacerRaw np = BaseRacer(1);
    np.havePos = false;
    o = BR(np, 12, 3);
    CHECK(!o.hasPos);

    /* local / screen */
    RacerRaw lc = BaseRacer(0);
    lc.screen = 0;
    o = BR(lc, 4, 3);
    CHECK(o.local && o.screen == 0);
    lc.screen = 3;
    o = BR(lc, 4, 3);
    CHECK(o.local && o.screen == 3);
    lc.screen = 4;     /* out of range: not local */
    o = BR(lc, 4, 3);
    CHECK(!o.local && o.screen == -1);
    lc.screen = -1;
    CHECK(!BR(lc, 4, 3).local);

    /* no setup: driver unknown */
    RacerRaw ns = BaseRacer(0);
    ns.haveSetup = false;
    o = BR(ns, 12, 3);
    CHECK(!std::strcmp(o.driver, "unknown") && o.variant == 0 && !o.ghost);
}

static void TestRacerDrivers() {
    RacerRaw r = BaseRacer(0);
    r.driverId = 4; r.variantRaw = 8;
    RacerOut o = BR(r, 12, 3);
    CHECK(!std::strcmp(o.driver, "yoshi") && o.variant == 8);
    r.variantRaw = 9;
    CHECK(BR(r, 12, 3).variant == 0);
    r.driverId = 41; r.variantRaw = 2;
    o = BR(r, 12, 3);
    CHECK(!std::strcmp(o.driver, "splatoongirl") && o.variant == 2);
    r.driverId = 29; r.variantRaw = 1;                 /* Mii in street clothes */
    o = BR(r, 12, 3);
    CHECK(!std::strcmp(o.driver, "mii") && o.variant == 0);
    r.driverId = 52; r.variantRaw = 2;                 /* Mii in a racing suit */
    o = BR(r, 12, 3);
    CHECK(!std::strcmp(o.driver, "mii") && o.variant == 0);
    r.driverId = 53; r.variantRaw = 1;                 /* out of range */
    o = BR(r, 12, 3);
    CHECK(!std::strcmp(o.driver, "unknown") && o.variant == 0);
    r.driverId = -1;
    CHECK(!std::strcmp(BR(r, 12, 3).driver, "unknown"));
    r.driverId = 16; r.variantRaw = 0x0105;            /* only the low byte is the variant (u8) */
    o = BR(r, 12, 3);
    CHECK(!std::strcmp(o.driver, "heyho") && o.variant == 5);
    r.driverId = 0; r.variantRaw = 3;                  /* another driver: always 0 */
    CHECK(BR(r, 12, 3).variant == 0);
}

static void TestRacerItemsGhost() {
    auto held = [](int32_t type, int32_t uses) { ItemSlotRaw s; s.have = true; s.state = 3; s.type = type; s.uses = uses; return s; };
    auto empty = []() { ItemSlotRaw s; s.have = true; s.state = 0; s.type = -1; return s; };
    RacerRaw r = BaseRacer(0);
    CHECK(!BR(r, 12, 3).hasItems);             /* owner missing */
    r.haveOwner = true;
    r.slots[0] = empty(); r.slots[1] = empty();
    RacerOut o = BR(r, 12, 3);
    CHECK(o.hasItems && o.nItems == 1 && o.items[0].state == ItemState::None);   /* slot 0 always, slot 1 only when not none */
    r.slots[0] = held(7, 3);
    o = BR(r, 12, 3);
    CHECK(o.hasItems && o.nItems == 1 && o.items[0].state == ItemState::Held && !std::strcmp(o.items[0].kind, "mush3") && o.items[0].count == 3);
    r.slots[1] = held(2, 1);
    o = BR(r, 12, 3);
    CHECK(o.nItems == 2 && !std::strcmp(o.items[1].kind, "redkoura") && o.items[1].count == 1);
    r.slots[0] = empty();                               /* slot 0 none, slot 1 held: both sent */
    o = BR(r, 12, 3);
    CHECK(o.nItems == 2 && o.items[0].state == ItemState::None && o.items[1].state == ItemState::Held);
    r.slots[1].state = 1;                               /* roulette in slot 1 */
    o = BR(r, 12, 3);
    CHECK(o.nItems == 2 && o.items[1].state == ItemState::Roulette);
    r.slots[1] = held(99, 1);                           /* unknown type: slot 1 is none, so left out */
    CHECK(BR(r, 12, 3).nItems == 1);
    r.slots[0].have = false;                            /* slot 0 unreadable: items omitted */
    CHECK(!BR(r, 12, 3).hasItems);
    r.slots[0] = held(20, 8);
    r.slots[1].have = false;
    o = BR(r, 12, 3);
    CHECK(o.nItems == 1 && !std::strcmp(o.items[0].kind, "sp8") && o.items[0].count == 8);

    /* the current slot (O+0x58) first, the other only when not none */
    RacerRaw cs = BaseRacer(0);
    cs.haveOwner = true;
    cs.slots[0] = held(0, 1);                          /* the new pickup rolled in slot 0 ... */
    cs.slots[1] = held(3, 1);                          /* ... behind the old item in slot 1 */
    cs.currentSlot = 1;
    o = BR(cs, 12, 3);
    CHECK(o.nItems == 2 && !std::strcmp(o.items[0].kind, "mush") && !std::strcmp(o.items[1].kind, "banana"));
    cs.currentSlot = 0;                                /* after the use the current slot flips */
    o = BR(cs, 12, 3);
    CHECK(o.nItems == 2 && !std::strcmp(o.items[0].kind, "banana") && !std::strcmp(o.items[1].kind, "mush"));
    cs.slots[0] = empty(); cs.currentSlot = 1;         /* current slot 1 holds, slot 0 empty: only slot 1 */
    o = BR(cs, 12, 3);
    CHECK(o.nItems == 1 && !std::strcmp(o.items[0].kind, "mush"));
    cs.slots[1] = empty(); cs.slots[0] = held(2, 1); cs.currentSlot = 1;   /* current slot is empty, the other holds: [none, held] */
    o = BR(cs, 12, 3);
    CHECK(o.nItems == 2 && o.items[0].state == ItemState::None && !std::strcmp(o.items[1].kind, "redkoura"));
    cs.currentSlot = 1; cs.slots[1].have = false;      /* the current slot unreadable: slot 0 first */
    o = BR(cs, 12, 3);
    CHECK(o.nItems == 1 && !std::strcmp(o.items[0].kind, "redkoura"));
    cs.currentSlot = 7;                                 /* neither slot: slot 0 first */
    cs.slots[1] = held(3, 1);
    o = BR(cs, 12, 3);
    CHECK(!std::strcmp(o.items[0].kind, "redkoura") && !std::strcmp(o.items[1].kind, "mush"));
    cs.currentSlot = 1;
    cs.slots[0] = empty(); cs.slots[1] = empty();
    o = BR(cs, 12, 3);
    CHECK(o.nItems == 1 && o.items[0].state == ItemState::None);

    /* ghost (kind 3): flagged, never local, no items even if an owner were found */
    RacerRaw g = BaseRacer(7);
    g.kind = 3; g.haveOwner = true; g.slots[0] = held(0, 1);
    o = BR(g, 12, 3);
    CHECK(o.ghost && !o.hasItems && !o.local);
    for (int k : {0, 1, 2, 4}) { g.kind = k; CHECK(!BR(g, 12, 3).ghost); }

    /* every local racer latched finished (rule a): no locals -> false */
    RacerRaw rs[3] = {BaseRacer(0), BaseRacer(1), BaseRacer(2)};
    FinishLatch latch;
    latch.Update(rs, 3, 3);
    CHECK(!AllLocalFinished(rs, latch, 3));
    rs[0].screen = 0;
    CHECK(!AllLocalFinished(rs, latch, 3));
    rs[0].ckFlags = 0x15; rs[0].lapRaw = 3;
    latch.Update(rs, 3, 3);
    CHECK(AllLocalFinished(rs, latch, 3));
    rs[1].screen = 1;
    CHECK(!AllLocalFinished(rs, latch, 3));
    rs[1].ckFlags = 0x17; rs[1].lapRaw = 1;           /* forced: still not finished */
    latch.Update(rs, 3, 3);
    CHECK(!AllLocalFinished(rs, latch, 3));
    rs[1].lapRaw = 3;
    latch.Update(rs, 3, 3);
    CHECK(AllLocalFinished(rs, latch, 3));
    CHECK(!AllLocalFinished(rs, latch, 0));
}

static void TestLatch() {
    /* the whole race of three racers: 0 local, 1 and 2 CPU. */
    RacerRaw rs[3] = {BaseRacer(0), BaseRacer(1), BaseRacer(2)};
    rs[0].screen = 0;
    FinishLatch latch;
    for (int i = 0; i < 3; i++) { rs[i].ckFlags = 0x10; rs[i].lapRaw = 1; rs[i].rankByte = (uint8_t)i; rs[i].ckRank = i; }
    latch.Update(rs, 3, 3);
    for (int i = 0; i < 3; i++) CHECK(!latch.latched[i]);
    /* racer 1 crosses the last line on its own (0x15) with place 1 frozen in Ck+0x40 */
    rs[1].ckFlags = 0x15; rs[1].lapRaw = 3; rs[1].ckRank = 0; rs[1].rankByte = 0;
    rs[0].rankByte = 1; rs[2].rankByte = 2;
    latch.Update(rs, 3, 3);
    CHECK(!latch.latched[0] && latch.latched[1] && !latch.latched[2]);
    CHECK_EQ(latch.rank[1], 1);
    RacerOut o = BuildRacer(rs[1], 3, 3, latch.latched[1], latch.rank[1]);
    CHECK(o.finished && o.rank == 1);
    /* the rank byte keeps moving after the finish: the latched rank does not */
    rs[1].rankByte = 2; rs[1].ckRank = 2;
    latch.Update(rs, 3, 3);
    o = BuildRacer(rs[1], 3, 3, latch.latched[1], latch.rank[1]);
    CHECK(o.finished && o.rank == 1);
    /* the local racer finishes: the game forces racer 2 to goal (0x17, lap 2 of 3): not finished */
    rs[0].ckFlags = 0x15; rs[0].lapRaw = 3; rs[0].ckRank = 1;
    rs[2].ckFlags = 0x17; rs[2].lapRaw = 1; rs[2].ckRank = 2;
    latch.Update(rs, 3, 3);
    CHECK(latch.latched[0] && latch.rank[0] == 2);
    CHECK(!latch.latched[2]);
    CHECK(AllLocalFinished(rs, latch, 3));
    o = BuildRacer(rs[2], 3, 3, latch.latched[2], latch.rank[2]);
    CHECK(!o.finished && o.rank == 3);              /* live rank while not finished */
    /* the teardown: every checker is reset to 0x10 and laps and ranks scramble; nobody is un-finished */
    for (int i = 0; i < 3; i++) { rs[i].ckFlags = 0x10; rs[i].lapRaw = -1; rs[i].rankByte = (uint8_t)(2 - i); rs[i].ckRank = 2 - i; }
    latch.Update(rs, 3, 3);
    CHECK(latch.latched[0] && latch.latched[1] && !latch.latched[2]);
    CHECK_EQ(latch.rank[0], 2);
    CHECK_EQ(latch.rank[1], 1);
    o = BuildRacer(rs[0], 3, 3, latch.latched[0], latch.rank[0]);
    CHECK(o.finished && o.rank == 2);
    CHECK(AllLocalFinished(rs, latch, 3));
    /* the scene ends: the latch is cleared; the next race starts clean */
    latch.Reset();
    for (int i = 0; i < 3; i++) CHECK(!latch.latched[i] && latch.rank[i] == 0);
    CHECK(!AllLocalFinished(rs, latch, 3));
    latch.Update(rs, 3, 3);
    for (int i = 0; i < 3; i++) CHECK(!latch.latched[i]);
    /* a checker or record that could not be read this pass never latches; a latched one is kept */
    rs[2].ckFlags = 0x15; rs[2].lapRaw = 3; rs[2].haveCk = false;
    latch.Update(rs, 3, 3);
    CHECK(!latch.latched[2]);
    rs[2].haveCk = true; rs[2].haveRec = false;
    latch.Update(rs, 3, 3);
    CHECK(!latch.latched[2]);
    rs[2].haveRec = true;
    latch.Update(rs, 3, 3);
    CHECK(latch.latched[2]);
    rs[2].haveCk = false;
    latch.Update(rs, 3, 3);
    CHECK(latch.latched[2]);
    o = BuildRacer(rs[2], 3, 3, latch.latched[2], latch.rank[2]);
    CHECK(o.finished);                               /* latched stays even with Ck unknown */
    /* the final rank out of range at the latch moment: the live rank (clamped) is kept */
    FinishLatch l2;
    RacerRaw bad = BaseRacer(0);
    bad.ckFlags = 0x15; bad.lapRaw = 3; bad.ckRank = 40; bad.rankByte = 4;
    l2.Update(&bad, 1, 3);
    CHECK(l2.latched[0] && l2.rank[0] == 1);
    /* Battle (0 laps): a forced racer with lapRaw -1 is not finished, a racer on its own is */
    FinishLatch l3;
    RacerRaw b3[2] = {BaseRacer(0), BaseRacer(1)};
    b3[0].ckFlags = 0x15; b3[0].lapRaw = -1;
    b3[1].ckFlags = 0x17; b3[1].lapRaw = -1;
    l3.Update(b3, 2, 0);
    CHECK(l3.latched[0] && !l3.latched[1]);
}

static void TestHashes() {
    RacerOut a[2];
    a[0] = BR(BaseRacer(0), 2, 3);
    a[1] = BR(BaseRacer(1), 2, 3);
    const uint64_t h = RacersHash(a, 2);
    CHECK(h == RacersHash(a, 2));
    CHECK(h != RacersHash(a, 1));
    CHECK(RacersHash(a, 0) != h);
    RacerOut b[2] = {a[0], a[1]};
    b[1].rank = 5; CHECK(RacersHash(b, 2) != h);
    b[1] = a[1]; b[1].x += 0.5f; CHECK(RacersHash(b, 2) != h);
    b[1] = a[1]; b[1].x += 0.001f; CHECK(RacersHash(b, 2) == h);   /* below what is sent */
    b[1] = a[1]; b[1].fwd[0] = 0.5f; CHECK(RacersHash(b, 2) != h);
    b[1] = a[1]; b[1].lap = 2; CHECK(RacersHash(b, 2) != h);
    b[1] = a[1]; b[1].coins = 3; CHECK(RacersHash(b, 2) != h);
    b[1] = a[1]; b[1].finished = true; CHECK(RacersHash(b, 2) != h);
    b[1] = a[1]; b[1].hasPos = false; CHECK(RacersHash(b, 2) != h);
    b[1] = a[1]; b[1].local = true; b[1].screen = 0; CHECK(RacersHash(b, 2) != h);
    b[1] = a[1]; b[1].driver = "luigi"; CHECK(RacersHash(b, 2) != h);
    b[1] = a[1]; b[1].variant = 1; CHECK(RacersHash(b, 2) != h);
    b[1] = a[1]; b[1].ghost = true; CHECK(RacersHash(b, 2) != h);
    b[1] = a[1]; b[1].hasItems = true; b[1].nItems = 1; b[1].items[0].state = ItemState::Roulette; CHECK(RacersHash(b, 2) != h);
    RacerOut c = b[1];
    c.items[0].state = ItemState::Held; c.items[0].kind = "mush"; c.items[0].count = 1;
    RacerOut d[2] = {a[0], c};
    const uint64_t hd = RacersHash(d, 2);
    d[1].items[0].count = 2; CHECK(RacersHash(d, 2) != hd);
    d[1].items[0].count = 1; d[1].items[0].kind = "star"; CHECK(RacersHash(d, 2) != hd);
}

static void TestRate() {
    CHECK_EQ(kDefaultFrameInterval, 4u);
    CHECK_EQ(FrameIntervalForRate(60), 4u);
    CHECK_EQ(FrameIntervalForRate(59), 4u);
    CHECK_EQ(FrameIntervalForRate(45), 4u);
    CHECK_EQ(FrameIntervalForRate(44), 2u);
    CHECK_EQ(FrameIntervalForRate(30), 2u);
    CHECK_EQ(FrameIntervalForRate(20), 2u);
    CHECK_EQ(FrameIntervalForRate(19), 1u);
    CHECK_EQ(FrameIntervalForRate(1), 1u);
    CHECK_EQ(FrameIntervalForRate(0), 1u);
    CHECK_EQ(FrameIntervalForRate(1000), 4u);
    int sent = 0;
    for (uint64_t f = 1; f <= 60; f++) sent += RacersPushNow(true, f, 4, false) ? 1 : 0;
    CHECK_EQ(sent, 15);    /* 15 Hz at 60 calls per second */
    sent = 0;
    for (uint64_t f = 1; f <= 30; f++) sent += RacersPushNow(true, f, 2, false) ? 1 : 0;
    CHECK_EQ(sent, 15);    /* 15 Hz at 30 */
    CHECK(!RacersPushNow(true, 3, 4, true));       /* periodic: the frame decides, not the change */
    CHECK(RacersPushNow(true, 4, 4, false));
    CHECK(RacersPushNow(false, 3, 4, true));       /* other phases: on change only */
    CHECK(!RacersPushNow(false, 4, 4, false));
    CHECK(!RacersPushNow(true, 4, 0, false));
}

/* ------------------------------------------------------------------ JSON */
static std::string Json(const JsonWriter& w) { return std::string(w.Data(), w.Size()); }

static void TestJson() {
    char buf[8192];
    JsonWriter w(buf, sizeof buf);

    /* race */
    RaceInfo i;
    i.scene = Scene::Race; i.phase = Phase::Racing; i.details = true; i.mode = Mode::GrandPrix; i.course = "gu_firstcircuit";
    i.cc = 150; i.mirror = false; i.laps = 3; i.hasTime = true; i.timeMs = 61234;
    BeginState(w, 7, true);
    WriteRaceSection(w, i);
    EndState(w);
    CHECK(w.Ok() && ValidJson(w));
    CHECK_STR(Json(w), R"({"v":1,"type":"state","schema":"mk8dx/1","seq":7,"full":true,"payload":{"race":{"scene":"race","phase":"racing","mode":"grand_prix","course":"gu_firstcircuit","cc":150,"mirror":false,"laps":3,"timeMs":61234}}})");
    i.hasTime = false; i.course = nullptr; i.mirror = true; i.mode = Mode::Battle; i.cc = 0; i.laps = 0;
    BeginState(w, 8, false);
    WriteRaceSection(w, i);
    EndState(w);
    CHECK(ValidJson(w));
    CHECK_STR(Json(w), R"({"v":1,"type":"state","schema":"mk8dx/1","seq":8,"full":false,"payload":{"race":{"scene":"race","phase":"racing","mode":"battle","cc":0,"mirror":true,"laps":0}}})");
    i = RaceInfo{};
    i.scene = Scene::Race;
    BeginState(w, 1, true); WriteRaceSection(w, i); EndState(w);
    CHECK_STR(Json(w), R"({"v":1,"type":"state","schema":"mk8dx/1","seq":1,"full":true,"payload":{"race":{"scene":"race","phase":"loading"}}})");
    i.scene = Scene::Menu;
    BeginState(w, 1, true); WriteRaceSection(w, i); EndState(w);
    CHECK_STR(Json(w), R"({"v":1,"type":"state","schema":"mk8dx/1","seq":1,"full":true,"payload":{"race":{"scene":"menu"}}})");
    i.scene = Scene::Other;
    BeginState(w, 1, true); WriteRaceSection(w, i); EndState(w);
    CHECK_STR(Json(w), R"({"v":1,"type":"state","schema":"mk8dx/1","seq":1,"full":true,"payload":{"race":{"scene":"other"}}})");

    /* racers: [] */
    BeginState(w, 2, false);
    WriteRacersSection(w, nullptr, 0);
    EndState(w);
    CHECK(ValidJson(w));
    CHECK_STR(Json(w), R"({"v":1,"type":"state","schema":"mk8dx/1","seq":2,"full":false,"payload":{"racers":[]}})");

    /* racers: a local racer with two items, a ghost, a racer without position */
    RacerRaw r0 = BaseRacer(0);
    r0.driverId = 4; r0.variantRaw = 2; r0.screen = 0; r0.lapRaw = 1; r0.coins = 7;
    r0.haveOwner = true;
    r0.slots[0].have = true; r0.slots[0].state = 3; r0.slots[0].type = 7; r0.slots[0].uses = 3;
    r0.slots[1].have = true; r0.slots[1].state = 0;
    RacerRaw r1 = BaseRacer(1);
    r1.kind = 3; r1.driverId = 29; r1.havePos = false; r1.ckFlags = 4; r1.ckRank = 0;
    r1.haveOwner = true;   /* ignored for a ghost */
    r1.slots[0].have = true; r1.slots[0].state = 3; r1.slots[0].type = 0; r1.slots[0].uses = 1;
    RacerRaw r2 = BaseRacer(2);
    r2.driverId = 49;
    r2.haveOwner = true;
    r2.slots[0].have = true; r2.slots[0].state = 1; r2.slots[1].have = true; r2.slots[1].state = 3; r2.slots[1].type = 20; r2.slots[1].uses = 8;
    RacerOut out[3] = {BR(r0, 3, 3), BR(r1, 3, 3), BR(r2, 3, 3)};
    BeginState(w, 3, true);
    WriteRacersSection(w, out, 3);
    EndState(w);
    CHECK(w.Ok() && ValidJson(w));
    CHECK_STR(Json(w),
              R"({"v":1,"type":"state","schema":"mk8dx/1","seq":3,"full":true,"payload":{"racers":[)"
              R"({"slot":0,"driver":"yoshi","variant":2,"rank":1,"lap":2,"x":-1520.50,"y":310.00,"z":842.25,"fwd":[0.000,0.000,1.000],"local":true,"screen":0,"finished":false,"coins":7,"items":[{"state":"held","kind":"mush3","count":3}]},)"
              R"({"slot":1,"driver":"mii","variant":0,"rank":1,"lap":1,"local":false,"ghost":true,"finished":true,"coins":0},)"
              R"({"slot":2,"driver":"fk","variant":0,"rank":3,"lap":1,"x":-1520.50,"y":310.00,"z":842.25,"fwd":[0.000,0.000,1.000],"local":false,"finished":false,"coins":0,"items":[{"state":"roulette"},{"state":"held","kind":"sp8","count":8}]})"
              R"(]}})");

    /* full state: both sections; 12 racers fit the buffer used by the module */
    char big[32 * 1024];
    JsonWriter bw(big, sizeof big);
    RacerOut twelve[12];
    for (int k = 0; k < 12; k++) {
        RacerRaw rr = BaseRacer(k);
        rr.haveOwner = true;
        rr.slots[0].have = true; rr.slots[0].state = 3; rr.slots[0].type = 19; rr.slots[0].uses = 3;
        rr.slots[1].have = true; rr.slots[1].state = 3; rr.slots[1].type = 13; rr.slots[1].uses = 1;
        rr.pos[0] = -123456.78f; rr.pos[1] = 99999.99f; rr.pos[2] = -0.004f;
        rr.screen = k < 4 ? k : -1;
        rr.driverId = k % 53;
        twelve[k] = BR(rr, 12, 3);
    }
    RaceInfo ri = BuildRace(RacingRaw());
    BeginState(bw, 99, true);
    WriteRaceSection(bw, ri);
    WriteRacersSection(bw, twelve, 12);
    EndState(bw);
    CHECK(bw.Ok() && !bw.Overflow() && ValidJson(bw));
    CHECK(bw.Size() < 8192);

    /* numbers: 2 decimals for positions, negative zero and rounding behave */
    RacerOut one = BR(BaseRacer(0), 1, 3);
    one.x = -0.004f; one.y = 0.005f; one.z = 1234567.0f;
    BeginState(w, 1, false);
    WriteRacersSection(w, &one, 1);
    EndState(w);
    CHECK(ValidJson(w));

    /* the ack of every command */
    Command c;
    const char* cmd = R"({"v":1,"type":"command","id":"c-17","basedOn":412,"action":"eat","args":{"item":"x"}})";
    CHECK(ParseCommand(cmd, std::strlen(cmd), &c));
    WriteUnsupportedAck(w, c);
    CHECK(ValidJson(w));
    CHECK_STR(Json(w), R"({"v":1,"type":"ack","id":"c-17","ok":false,"reason":"unsupported"})");
    Command none{};
    WriteUnsupportedAck(w, none);
    CHECK_STR(Json(w), R"({"v":1,"type":"ack","ok":false,"reason":"unsupported"})");
    const char* hello = R"({"v":1,"type":"hello","client":"jinx-companion"})";
    CHECK(ParseCommand(hello, std::strlen(hello), &c));
    CHECK_STR(c.type, "hello");
}

static int Dump() {
    for (int id = kCourseIdMin; id <= kCourseIdMax; id++) std::printf("course %d %s\n", id, CourseKey(id));
    for (int i = 0; i < kDriverCount; i++) std::printf("driver %d %s %d\n", i, DriverKey(i), kDrivers[i].variants);
    for (int t = 0; t < kItemTypeCount; t++) std::printf("item %d %s\n", t, ItemKey(t));
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 1 && !std::strcmp(argv[1], "--dump")) return Dump();
    TestBuildGate();
    TestScenePhase();
    TestSettings();
    TestCourses();
    TestTime();
    TestBuildRace();
    TestDrivers();
    TestItems();
    TestRacerFields();
    TestRacerDrivers();
    TestRacerItemsGhost();
    TestLatch();
    TestHashes();
    TestRate();
    TestJson();
    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
