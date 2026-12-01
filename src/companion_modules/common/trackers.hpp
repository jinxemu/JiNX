// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Companion modules, game-neutral: stale trackers (what the client could have seen when it chose an action), the
   state rate limits and the frame-based load tracker. Pure code, host-tested. */
#pragma once

#include <cstddef>
#include <cstdint>

#include "util.hpp"

namespace cmpcommon {

/* ------------------------------------------------------------------ stale tracking (app PROTOCOL.md, "command") */
/* Per item key: last pushed count / equipped / held and the seq in which one of them last changed. Fixed size, no heap. */
class ItemTracker {
public:
    static constexpr int kMax = 1024;
    struct Entry {
        uint64_t keyHash;
        int32_t count;
        int32_t held;
        bool equipped;
        bool seen;       /* present in the current build */
        uint64_t lastChange;
    };
    void Clear();
    /* Call BeginBuild, then Observe for every item of a state that is being pushed with `seq`, then EndBuild. */
    void BeginBuild();
    void Observe(uint64_t keyHash, int32_t count, bool equipped, int32_t held, uint64_t seq);
    void EndBuild();   /* drops keys not observed */
    const Entry* Find(uint64_t keyHash) const;
    int Size() const { return m_n; }

private:
    Entry m_e[kMax];
    int m_n = 0;
};
/* Per travel point (keyed by a hash of its id): last pushed `unlocked` and the seq in which it last changed. */
class PointTracker {
public:
    static constexpr int kMax = 640;
    void Clear() { m_n = 0; }
    void Observe(uint64_t keyHash, bool unlocked, uint64_t seq);
    bool Known(uint64_t keyHash) const { return Find(keyHash) != nullptr; }
    bool Unlocked(uint64_t keyHash) const { const Entry* e = Find(keyHash); return e && e->unlocked; }
    uint64_t LastChange(uint64_t keyHash) const { const Entry* e = Find(keyHash); return e ? e->lastChange : 0; }

private:
    struct Entry { uint64_t keyHash; bool unlocked; uint64_t lastChange; };
    const Entry* Find(uint64_t keyHash) const;
    Entry m_e[kMax];
    int m_n = 0;
};

/* A fresh read of an item, for the stale decision. */
struct ItemNow {
    bool exists;
    int32_t count;
    bool equipped;
    int32_t held;
};
/* Tracker-only part (before any game read): the key was in the last pushed state, its count > 0, nothing changed after `basedOn`. */
bool ItemStaleTracked(int64_t basedOn, uint64_t currentSeq, const ItemTracker::Entry* tracked);
/* Plus a fresh read: also stale when the item changed since the last push (not yet sent). */
bool ItemStale(int64_t basedOn, uint64_t currentSeq, const ItemTracker::Entry* tracked, const ItemNow& now);
bool PointStale(int64_t basedOn, uint64_t currentSeq, const PointTracker& t, uint64_t keyHash, Tri unlockedNow);

/* ------------------------------------------------------------------ item key ordinals ("item:<name>|<identity>|n:<k>") */
/* 1-based ordinal for a new key prefix (length plen) among earlier full keys (list order). */
int KeyOrdinal(const char* const* earlierKeys, int n, const char* prefix, size_t plen);
/* True when `key` (a full key) has exactly this prefix followed by "|n:". */
bool KeyHasPrefix(const char* key, const char* prefix, size_t plen);
/* Appends "|n:<k>" to a prefix held in key[0..len). Returns the new length, 0 on overflow. */
size_t ItemKeyFinish(char* key, size_t len, size_t cap, int ordinal);

/* ------------------------------------------------------------------ state rates */
struct PlayerSample {
    float x, y, z;
    int facing;
    bool valid;
};
class PlayerRate {
public:
    /* ticksPer100ms: counter ticks in 100 ms. True if the player section should be pushed now:
       moved more than 0.5 units or turned 2 degrees or more, at most every 100 ms; the first sample always. */
    bool ShouldPush(const PlayerSample& s, uint64_t now, uint64_t ticksPer100ms) const;
    void Pushed(const PlayerSample& s, uint64_t now) { m_last = s; m_lastT = now; m_have = true; }
    void Reset() { m_have = false; }

private:
    PlayerSample m_last{};
    uint64_t m_lastT = 0;
    bool m_have = false;
};
/* Every-N-frames gate: true on frames where frame % n == 0. */
inline bool EveryN(uint64_t frame, uint32_t n) { return n != 0 && frame % n == 0; }

/* ------------------------------------------------------------------ load tracking */
/* Squared-distance test for the jump signal (walking is well below 1 unit per frame). NaN compares false. */
bool PositionJumped(float x0, float y0, float z0, float x1, float y1, float z1, float thresholdUnits);

/* Frame-based load tracker (BotW lesson 12): a position jump over the threshold between two frames, or the player
   actor vanishing / changing (including the first appearance), marks "loading" until the player has been present and
   stable for `stableFrames` frames. Call Update once per frame, before anything else, also while an action runs. */
class FrameLoadTracker {
public:
    constexpr explicit FrameLoadTracker(uint32_t stableFrames = 30) : m_stableFrames(stableFrames) {}
    struct In {
        bool playerPresent;   /* actor and position readable */
        bool playerChanged;   /* actor pointer differs from the last frame (including first appearance) */
        bool jumped;          /* position moved over the threshold since the last frame */
    };
    void Update(const In& in);
    bool Active() const { return m_active; }
    void Reset() { m_active = false; m_stable = 0; m_hadPlayer = false; }

private:
    uint32_t m_stableFrames;
    bool m_active = false, m_hadPlayer = false;
    uint32_t m_stable = 0;
};

}  // namespace cmpcommon
