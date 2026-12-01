// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Mario Kart 8 Deluxe 4.0.1 companion module.
   Pushes the race state to the JiNX companion service "edx:cmp" (schema mk8dx/1). READ ONLY: it never writes game memory
   and never calls a game function. Inert on any other build, on a real Switch and without the service.
   It logs failures only (and the boot lines). */
#include "lib.hpp"
#include "lib/hook/inline.hpp"

#include "companion-client/companion_client.hpp"
#include "companion_glue.hpp"
#include "game.hpp"
#include "game_memory.hpp"
#include "hook_helpers.hpp"
#include "logic.hpp"
#include "util.hpp"

#include <cstdint>

using namespace mk8dxcmp;
namespace G = mk8dxcmp::game;
namespace mem = cmpcommon::mem;
using cmpcommon::Command;
using cmpcommon::StrEq;
using cmpcommon::hook::Cnt;
using cmpcommon::hook::Frq;

namespace {

constexpr const char* kTag = "MK8DXCMP";
constexpr uint64_t kProgramId = 0x0100152000022000ull;
constexpr char kHello[] = R"({"schema":"mk8dx/1","module":{"name":"mk8dx-companion","version":"0.1.0","gameVersion":"4.0.1"}})";
constexpr size_t kStateBufSize = 32 * 1024;
constexpr size_t kSmallBufSize = 1024;

char g_stateBuf[kStateBufSize];
char g_cmdBuf[edinx_companion::CommandBufferSize];
char g_smallBuf[kSmallBufSize];
cmpcommon::JsonWriter g_sw(g_stateBuf, sizeof g_stateBuf);
cmpcommon::JsonWriter g_rw(g_smallBuf, sizeof g_smallBuf);

bool g_active = false;
bool g_inHook = false;
uint64_t g_frame = 0;
uint64_t g_freq = 19200000, g_t0 = 0;
uint32_t g_clients = 0;
bool g_hadClients = false;
[[maybe_unused]] uint64_t g_seq = 0;
bool g_fullPending = true;

/* what the app holds (dedup): the hashes of the sections last pushed */
[[maybe_unused]] bool g_haveRace = false, g_haveRacers = false;
[[maybe_unused]] uint64_t g_lastRaceHash = 0, g_lastRacersHash = 0;
bool g_timeSentHas = false;
[[maybe_unused]] int64_t g_timeSent = 0;
TimeFilter g_timeFilter;
FinishLatch g_latch;   /* finished + final rank per racer, for the rest of the race scene */

/* the racers rate: N = 4 at 60 calls per second, 2 at 30; the call rate is measured over one second */
uint32_t g_interval = kDefaultFrameInterval;
uint64_t g_rateStart = 0;
uint32_t g_rateCalls = 0;

uint32_t g_failures = 0;
bool g_overflowLogged = false;

G::Pass g_pass;
RacerOut g_out[kMaxRacers];

void LogFailure(const char* what) {
    g_failures++;
    if (g_failures == 1 || g_failures % 1000 == 0) Logging.Log("%s %s (failure %u)", kTag, what, (unsigned)g_failures);
}

void MeasureRate(uint64_t now) {
    if (!g_rateStart) g_rateStart = now;
    g_rateCalls++;
    if (now - g_rateStart >= g_freq) {
        g_interval = FrameIntervalForRate(g_rateCalls);
        g_rateStart = now;
        g_rateCalls = 0;
    }
}

void HandleMessage(size_t size) {
    Command c;
    if (!cmpcommon::ParseCommand(g_cmdBuf, size, &c)) return;
    if (StrEq(c.type, "hello")) { g_fullPending = true; return; }
    if (!StrEq(c.type, "command")) return;
    WriteUnsupportedAck(g_rw, c);
    cmpcommon::glue::PushSmall(g_rw);
}

/* Pushes what changed (or everything after a hello). Sections: `race` and `racers`. */
void Push(const RaceInfo& info, const RacerOut* out, int nOut, bool racersPresent) {
    const bool full = g_fullPending;
    const uint64_t raceHash = RaceHash(info);
    const uint64_t racersHash = RacersHash(out, nOut);
    const bool raceChanged = !g_haveRace || raceHash != g_lastRaceHash;
    const bool racersChanged = !g_haveRacers || racersHash != g_lastRacersHash;
    const bool periodic = racersPresent && PeriodicPhase(info.phase);
    const bool doRacers = full || RacersPushNow(periodic, g_frame, g_interval, racersChanged);
    const bool doRace = full || raceChanged || TimeNeedsPush(info.hasTime, info.timeMs, g_timeSentHas, g_timeSent);
    if (!doRace && !doRacers) return;

    BeginState(g_sw, g_seq + 1, full);
    if (doRace) WriteRaceSection(g_sw, info);
    if (doRacers) WriteRacersSection(g_sw, out, nOut);
    EndState(g_sw);
    if (g_sw.Overflow()) {
        if (!g_overflowLogged) { Logging.Log("%s state too large (over %u bytes), not sent", kTag, (unsigned)kStateBufSize); g_overflowLogged = true; }
        return;
    }
    if (!cmpcommon::glue::PushState(g_sw)) { LogFailure("push failed (queue full or service error), dropped"); return; }
    g_seq++;
    if (full) g_fullPending = false;
    if (doRace) {
        g_haveRace = true;
        g_lastRaceHash = raceHash;
        g_timeSentHas = info.hasTime;
        g_timeSent = info.timeMs;
    }
    if (doRacers) {
        g_haveRacers = true;
        g_lastRacersHash = racersHash;
    }
}

HOOK_DEFINE_INLINE(FrameStart) {
    static void Callback(exl::hook::InlineFloatCtx* ctx);
};

void FrameStart::Callback(exl::hook::InlineFloatCtx*) {
    if (!g_active || g_inHook) return;
    g_inHook = true;
    g_frame++;
    const uint64_t now = Cnt();
    MeasureRate(now);

    /* one PopCommand per frame (also the client count) */
    uint32_t clients = g_clients;
    const size_t size = cmpcommon::glue::PopCommand(kTag, g_cmdBuf, sizeof g_cmdBuf, &clients);
    g_clients = clients;
    if (size > 0) HandleMessage(size);

    if (g_clients == 0) { g_hadClients = false; g_inHook = false; return; }
    if (g_clients != 0 && !g_hadClients) { g_hadClients = true; g_fullPending = true; }

    /* the pass: a complete fresh walk from the static root, nothing kept from the last one */
    G::Pass& p = g_pass;
    G::ReadPass(p);
    /* the latch: updated only while the race is running (scene state 3 or 4, ready); cleared when the scene ends or `ready` drops */
    if (!p.race.ready || SceneFromKind(p.race.haveScene, p.race.flags, p.race.kind) != Scene::Race) {
        g_latch.Reset();
    } else if (SceneStateActive(p.race.sceneState) && p.racersOk) {
        g_latch.Update(p.racers, p.n, p.race.haveLaps && p.race.haveCfg ? LapsFromRaw(p.race.lapsRaw, p.race.mode) : 0);
    }
    p.race.allLocalFinished = p.race.ready && AllLocalFinished(p.racers, g_latch, p.n);
    RaceInfo info = BuildRace(p.race);
    ApplyTime(info, p.race, g_timeFilter);
    int nOut = 0;
    const bool racersPresent = info.scene == Scene::Race && info.details && p.racersOk && p.n >= 1;
    if (racersPresent) {
        for (int i = 0; i < p.n; i++) g_out[i] = BuildRacer(p.racers[i], p.n, info.laps, g_latch.latched[i], g_latch.rank[i]);
        nOut = p.n;
    } else if (info.scene != Scene::Race || !p.race.ready) {
        g_timeSentHas = false;   /* the per-race values are forgotten */
    }
    if (g_clients != 0) Push(info, g_out, nOut, racersPresent);
    g_inHook = false;
}


}  // namespace

extern "C" void exl_main(void* x0, void* x1) {
    (void)x0; (void)x1;
    const auto& m = exl::util::GetMainModuleInfo();
    mem::SetBase(m.m_Total.m_Start);
    /* the build gate comes before anything else: the build ID, then the entry words of the hook site */
    const bool buildOk = G::BuildIdMatches();
    uint32_t w0 = 0, w1 = 0;
    const bool wordsOk = buildOk && G::WordsAt(kFrameHookOffset, &w0, &w1) && FrameHookWordsMatch(w0, w1) && cmpcommon::hook::FirstInsnRelocatable(kFrameHookOffset);
    if (!buildOk || !wordsOk) {
        Logging.Log("%s refused: build mismatch", kTag);
        return;
    }
    uint32_t version = 0;
    const bool serviceOk = cmpcommon::glue::Start(kTag, kProgramId, kHello, sizeof kHello - 1, &version);
    Logging.Log("%s boot base=%llx build=ok hookwords=ok service=%s", kTag, (unsigned long long)m.m_Total.m_Start, serviceOk ? "ok" : "off");
    if (!serviceOk) return;
    g_freq = Frq();
    g_t0 = Cnt();
    exl::hook::Initialize();   /* only now: nothing at all is set up on a wrong build or without the service */
    FrameStart::InstallAtOffset(kFrameHookOffset);
    cmpcommon::hook::g_hooksInstalled++;
    g_active = true;
}

extern "C" NORETURN void exl_exception_entry() {
    EXL_ABORT("Default exception handler called!");
}
