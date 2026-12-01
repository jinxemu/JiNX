// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Mario Kart 8 Deluxe 4.0.1 companion module: the pure logic. No game memory, no exlaunch/libnx headers:
   conversions, the key tables, change detection, rates and the JSON of schema mk8dx/1. Host-tested (tests/test_logic.cpp). */
#pragma once

#include <cstddef>
#include <cstdint>

#include "command.hpp"
#include "json_writer.hpp"

namespace mk8dxcmp {

constexpr int kMaxRacers = 12;

/* ---- build gate and hook site ---- */
constexpr uintptr_t kBuildIdOffset = 0x11ac214;
constexpr size_t kBuildIdSize = 16;
extern const uint8_t kBuildId[kBuildIdSize];
constexpr uintptr_t kFrameHookOffset = 0x7e5938;     /* H1: root scene frame calc */
/* The hook sites' first two words are checked by their fingerprint (cmpcommon::CodeHash), not stored. */
constexpr uint64_t kFrameHookHash = 0xf896baf7345a2cfaull;
constexpr uintptr_t kKartCalcOffset = 0x13ee50;      /* kart director calc: not hooked; its words are still checked */
constexpr uint64_t kKartCalcHash = 0x6d6a7946bcde0d3full;
bool BuildIdMatches(const uint8_t* bytes16);
bool FrameHookWordsMatch(uint32_t word0, uint32_t word1);
bool KartCalcWordsMatch(uint32_t word0, uint32_t word1);

/* ---- enums ---- */
enum class Scene : uint8_t { Other, Menu, Race };
enum class Phase : uint8_t { Loading, Intro, Countdown, Racing, Finished };
enum class Mode : uint8_t { GrandPrix, Vs, TimeTrial, Battle, Online, Wireless, Other };
const char* SceneName(Scene s);
const char* PhaseName(Phase p);
const char* ModeName(Mode m);

/* Scene kinds the game's scene object reports. */
constexpr int32_t kSceneKindMenu = 3, kSceneKindRace = 4;
/* Scene state: 3 running, 4 running (ending); anything else is not active. */
bool SceneStateActive(int32_t state);
/* walk failed or `flags & 4` clear or kind not 3/4 -> Other; 3 -> Menu; 4 -> Race. */
Scene SceneFromKind(bool haveScene, uint32_t flags, int32_t kind);

/* race sequence states that count as `intro`; with an empty list every pre-race state is sent as `countdown`. */
constexpr int32_t kIntroStates[] = {3, 4};
constexpr int kIntroStateCount = (int)(sizeof kIntroStates / sizeof kIntroStates[0]);
bool IsIntroState(int32_t state);
/* The sequence state table, plus one rule: every local racer has finished while the state is 6 -> Finished. */
Phase PhaseFromSeqState(int32_t state, bool allLocalFinished);

/* `net` is the network kind word at Cfg+0: non-zero overrides the mode (every non-zero word is `online`). */
Mode ModeFromWords(int32_t mode, int32_t net);
int CcFromClass(int32_t cls, int32_t mode);          /* 0 -> 50, 1 -> 100, 2 -> 150, 3 -> 200; Battle and anything else 0 */
int LapsFromRaw(uint8_t raw, int32_t mode);          /* 1..9; Battle, 0 and above 9 -> 0 */
bool MirrorFromByte(uint8_t b);

/* Course id 16..122 -> key; nullptr outside (omit `course`). */
constexpr int32_t kCourseIdMin = 16, kCourseIdMax = 122;
const char* CourseKey(int32_t id);

/* min <= 9, sec <= 59, ms <= 999. */
bool TimeMsFromRecord(uint8_t minutes, uint8_t seconds, uint16_t millis, int64_t* out);
/* "goes backwards by more than 1000 ms during racing: omit it for that pass". */
class TimeFilter {
public:
    void Reset() { m_have = false; m_last = 0; }
    /* True when the time may be sent; *out is the value. */
    bool Filter(Phase phase, bool valid, int64_t ms, int64_t* out);
private:
    bool m_have = false;
    int64_t m_last = 0;
};

/* ---- one pass of raw reads (what game.cpp collects) ---- */
struct RaceRaw {
    bool haveScene = false;      /* F, SS, R and the three scene words were read */
    uint32_t flags = 0;
    int32_t kind = 0, sceneState = 0;
    bool ready = false;          /* `ready`: every race object was found and is consistent */
    bool haveCfg = false;
    int32_t net = 0, mode = 0, cls = 0, course = -1, n = 0;
    uint8_t mirror = 0;
    bool haveLaps = false;
    uint8_t lapsRaw = 0;
    bool haveSeq = false;
    int32_t seqState = 0;
    bool haveTimer = false;
    uint8_t timeMin = 0, timeSec = 0;
    uint16_t timeMs = 0;
    bool allLocalFinished = false;
};

struct RaceInfo {
    Scene scene = Scene::Other;
    Phase phase = Phase::Loading;
    bool details = false;        /* mode, course, cc, mirror, laps (and time) are valid: scene race, phase not loading */
    bool hasSettings = false;    /* loading only: course, cc and mirror are known already and sent */
    Mode mode = Mode::Other;
    const char* course = nullptr;   /* nullptr: omitted */
    int cc = 0;
    bool mirror = false;
    int laps = 0;
    bool hasTime = false;
    int64_t timeMs = 0;
};
/* The race section. The time is the raw record converted; the TimeFilter is applied by the caller (ApplyTime). */
RaceInfo BuildRace(const RaceRaw& r);
void ApplyTime(RaceInfo& info, const RaceRaw& r, TimeFilter& filter);
/* Content hash of the section without `timeMs` (its presence counts). */
uint64_t RaceHash(const RaceInfo& r);
/* Send `race` for the time alone: first value, a jump back, or 1000 ms of game time since the last one sent. */
bool TimeNeedsPush(bool hasTime, int64_t timeMs, bool lastSentHas, int64_t lastSent);

/* ---- racers ---- */
struct ItemSlotRaw {
    bool have = false;           /* the slot object was read */
    uint8_t state = 0;
    int32_t type = -1;
    int32_t uses = 0;
};
struct RacerRaw {
    int index = 0;
    bool haveSetup = false;
    int32_t driverId = -1;
    uint16_t variantRaw = 0;
    int32_t kind = 0;            /* settings entry kind: 3 = recorded ghost */
    bool haveRec = false;
    int8_t lapRaw = -1;
    uint8_t rankByte = 0;
    bool haveCk = false;
    uint32_t ckFlags = 0;
    int32_t ckRank = 0;
    uint32_t coins = 0;
    bool havePos = false;
    float pos[3] = {}, fwd[3] = {};
    int screen = -1;             /* 0..3 when a split-screen view maps to this racer */
    bool haveOwner = false;      /* the item owner was found and its racer index checked */
    int currentSlot = 0;         /* which slot the owner's current-slot pointer (O+0x58) names: the one used next */
    ItemSlotRaw slots[2];
};

enum class ItemState : uint8_t { None, Roulette, Held };
struct ItemOut {
    ItemState state = ItemState::None;
    const char* kind = nullptr;
    int count = 0;
};
struct RacerOut {
    int slot = 0;
    const char* driver = "unknown";
    int variant = 0;
    int rank = 1;
    int lap = 1;
    bool hasPos = false;
    float x = 0, y = 0, z = 0, fwd[3] = {};
    bool local = false;
    int screen = -1;
    bool ghost = false;
    bool finished = false;
    int coins = 0;
    bool hasItems = false;
    int nItems = 0;
    ItemOut items[2];
};

/* Driver keys and variant counts by driver id. */
constexpr int kDriverCount = 53;
struct DriverRow { const char* key; int variants; };
extern const DriverRow kDrivers[kDriverCount];
const char* DriverKey(int32_t id);                     /* "unknown" out of range */
int DriverVariantCount(int32_t id);                    /* 0 out of range and for the Mii ids */
int VariantOf(int32_t driverId, uint8_t raw);          /* raw when below the driver's variant count, else 0 */
constexpr int32_t kDriverKindGhost = 3;

/* Item keys by item type. */
constexpr int kItemTypeCount = 23;
const char* ItemKey(int32_t type);                     /* nullptr: none */
bool ItemIsTriple(int32_t type);                       /* 7, 17, 18, 19 */
int ItemCount(int32_t type, int32_t uses);             /* clamp 1..10; out of range -> 1, triple -> 3 */
ItemOut ItemFromSlot(const ItemSlotRaw& s);            /* the slot state -> none / roulette / held */

int LiveRank(uint8_t rankByte, int n);                 /* rank byte + 1 clamped to 1..n */
int LatchRank(bool haveCk, int32_t ckRank, uint8_t rankByte, int n);   /* Ck+0x40 + 1 when in 1..n, else the live rank */
bool FinishedNow(uint32_t flags, int8_t lapRaw, int laps);   /* bit 2, and a forced racer (bit 1) only once it reached `laps` */
int LapOf(int8_t lapRaw, int laps);
bool FinishedFromFlags(uint32_t flags);                /* bit 2 */
int CoinsOf(bool haveCk, uint32_t coins);              /* clamp 0..10 */
bool PositionValid(const float* sixFloats);            /* finite and |v| < 1e6 */

/* Once a racer is finished it stays finished, with its final rank, for the rest of the race scene. The caller
   Resets it when the scene ends or `ready` drops (the game's teardown reset must not un-finish anyone). */
struct FinishLatch {
    bool latched[kMaxRacers] = {};
    int rank[kMaxRacers] = {};
    void Reset();
    /* One pass: latches every racer that is finished now. */
    void Update(const RacerRaw* r, int n, int laps);
};
bool AllLocalFinished(const RacerRaw* r, const FinishLatch& latch, int n);

RacerOut BuildRacer(const RacerRaw& r, int n, int laps, bool latched, int latchedRank);
uint64_t RacersHash(const RacerOut* r, int n);

/* ---- rate ---- */
constexpr uint32_t kDefaultFrameInterval = 4;          /* 15 Hz at 60 calls per second */
uint32_t FrameIntervalForRate(uint32_t callsPerSecond); /* 4 at 60, 2 at 30, a 15 Hz share otherwise; never 0 */
bool PeriodicPhase(Phase p);                           /* countdown and racing */
bool RacersPushNow(bool periodic, uint64_t frame, uint32_t interval, bool changed);

/* ---- JSON ---- */
void BeginState(cmpcommon::JsonWriter& w, uint64_t seq, bool full);   /* {"v":1,"type":"state","schema":"mk8dx/1","seq":..,"full":..,"payload":{ */
void EndState(cmpcommon::JsonWriter& w);
void WriteRaceSection(cmpcommon::JsonWriter& w, const RaceInfo& r);
void WriteRacersSection(cmpcommon::JsonWriter& w, const RacerOut* r, int n);   /* n = 0 writes [] */
/* The ack of every command: {"v":1,"type":"ack","id":..,"ok":false,"reason":"unsupported"} */
void WriteUnsupportedAck(cmpcommon::JsonWriter& w, const cmpcommon::Command& c);

}  // namespace mk8dxcmp
