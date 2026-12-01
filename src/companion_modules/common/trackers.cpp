// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Companion modules, game-neutral: trackers, rates, load tracker. See trackers.hpp. */
#include "trackers.hpp"

namespace cmpcommon {

/* ================================================================== item and point trackers */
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

const PointTracker::Entry* PointTracker::Find(uint64_t h) const {
    for (int i = 0; i < m_n; i++)
        if (m_e[i].keyHash == h) return &m_e[i];
    return nullptr;
}
void PointTracker::Observe(uint64_t h, bool unlocked, uint64_t seq) {
    for (int i = 0; i < m_n; i++) {
        if (m_e[i].keyHash != h) continue;
        if (m_e[i].unlocked != unlocked) { m_e[i].unlocked = unlocked; m_e[i].lastChange = seq; }
        return;
    }
    if (m_n >= kMax) return;
    m_e[m_n++] = Entry{h, unlocked, seq};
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
    if (now.count != t->count || now.equipped != t->equipped || now.held != t->held) return true;
    return false;
}
bool PointStale(int64_t basedOn, uint64_t seq, const PointTracker& t, uint64_t key, Tri unlockedNow) {
    if (basedOn < 0 || (uint64_t)basedOn > seq) return true;
    if (!t.Known(key)) return false;   /* never pushed: nothing the client could have based on; the pre-checks decide */
    if (t.LastChange(key) > (uint64_t)basedOn) return true;
    if (unlockedNow != Tri::Unknown && (unlockedNow == Tri::True) != t.Unlocked(key)) return true;
    return false;
}

/* ================================================================== item key ordinals */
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
    TextBuf b(key, cap, len);
    b.S("|n:");
    b.I(ordinal);
    return b.bad ? 0 : b.n;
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

/* ================================================================== load tracking */
bool PositionJumped(float x0, float y0, float z0, float x1, float y1, float z1, float threshold) {
    const float dx = x1 - x0, dy = y1 - y0, dz = z1 - z0;
    const float d2 = dx * dx + dy * dy + dz * dz;
    return d2 > threshold * threshold;   /* NaN compares false */
}

void FrameLoadTracker::Update(const In& in) {
    const bool vanished = m_hadPlayer && !in.playerPresent;
    if (in.playerPresent) m_hadPlayer = true;
    if (in.jumped || in.playerChanged || vanished) { m_active = true; m_stable = 0; }
    if (!m_active) return;
    if (!in.playerPresent || in.jumped || in.playerChanged) { m_stable = 0; return; }
    if (++m_stable >= m_stableFrames) { m_active = false; m_stable = 0; }
}

}  // namespace cmpcommon
