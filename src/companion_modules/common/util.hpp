// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Companion modules, game-neutral helpers: hashing, rounding, small string tools, a fixed-buffer text builder.
   Pure code: no game memory, no exlaunch/libnx headers. Host-tested (totk/tests). */
#pragma once

#include <cstddef>
#include <cstdint>

namespace cmpcommon {

/* Tri-state for a value read from the game: a value that could not be read is Unknown and never enables an action. */
enum class Tri : uint8_t { False = 0, True = 1, Unknown = 2 };
inline Tri TriOf(bool found, bool v) { return !found ? Tri::Unknown : (v ? Tri::True : Tri::False); }

constexpr uint64_t kFnvOffset = 0xcbf29ce484222325ull;
uint64_t Fnv1a(const void* data, size_t n, uint64_t h = kFnvOffset);
uint64_t FnvStr(const char* s, uint64_t h = kFnvOffset);   /* hashes the terminator too: "ab"+"c" != "a"+"bc" */
uint64_t FnvU64(uint64_t v, uint64_t h);
/* The fingerprint the modules compare game code with: FNV-1a 64 over the n 32-bit words as little-endian bytes (the
   order they have in memory). The modules keep only this hash of the code they check, never the code itself. */
uint64_t CodeHash(const uint32_t* words, int n);

int64_t RoundF(float v);   /* half away from zero; 0 for NaN, clamped to +-9e15 */
bool Finite(float v);
bool StrEq(const char* a, const char* b);
bool StartsWith(const char* s, const char* prefix);
size_t StrLen(const char* s);
/* Bounded copy that always terminates; returns the length. */
size_t CopyStr(char* dst, size_t cap, const char* src);

/* atan2 in degrees, result in (-180, 180]. Accuracy better than 0.01 degree. */
float Atan2Deg(float y, float x);
/* Smallest absolute difference between two angles in degrees (0..180). */
int AngleDiff(int a, int b);

/* Appends text to a fixed buffer; `bad` is set (and the text cut) on overflow. */
struct TextBuf {
    char* p;
    size_t cap, n;
    bool bad;
    TextBuf(char* buf, size_t capacity, size_t used = 0) : p(buf), cap(capacity), n(used), bad(false) { if (cap && used == 0) p[0] = 0; }
    void C(char c);
    void S(const char* s);
    void U(uint64_t v);
    void I(int64_t v);
    void H(uint32_t v);   /* lowercase hex, no prefix, no padding ("0" for zero) */
};

}  // namespace cmpcommon
