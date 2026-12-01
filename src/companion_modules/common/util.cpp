// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Companion modules, game-neutral helpers. See util.hpp. */
#include "util.hpp"

namespace cmpcommon {

uint64_t Fnv1a(const void* data, size_t n, uint64_t h) {
    const unsigned char* p = (const unsigned char*)data;
    for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 0x100000001b3ull; }
    return h;
}
uint64_t FnvStr(const char* s, uint64_t h) {
    if (!s) return Fnv1a("\xff", 1, h);
    while (*s) { h ^= (unsigned char)*s++; h *= 0x100000001b3ull; }
    h ^= 0; h *= 0x100000001b3ull;   /* terminator */
    return h;
}
uint64_t FnvU64(uint64_t v, uint64_t h) { return Fnv1a(&v, sizeof v, h); }
uint64_t CodeHash(const uint32_t* words, int n) {
    uint64_t h = kFnvOffset;
    for (int i = 0; i < n; i++) {
        const uint8_t b[4] = {(uint8_t)words[i], (uint8_t)(words[i] >> 8), (uint8_t)(words[i] >> 16), (uint8_t)(words[i] >> 24)};
        h = Fnv1a(b, 4, h);
    }
    return h;
}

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
int AngleDiff(int a, int b) {
    int d = (a - b) % 360;
    if (d < 0) d += 360;
    return d > 180 ? 360 - d : d;
}

void TextBuf::C(char c) {
    if (n + 1 >= cap) { bad = true; return; }
    p[n++] = c;
    p[n] = 0;
}
void TextBuf::S(const char* s) { while (s && *s) C(*s++); }
void TextBuf::U(uint64_t v) {
    char t[24];
    int k = 0;
    do { t[k++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (k) C(t[--k]);
}
void TextBuf::I(int64_t v) {
    if (v < 0) { C('-'); U((uint64_t)0 - (uint64_t)v); }
    else U((uint64_t)v);
}
void TextBuf::H(uint32_t v) {
    static const char hx[] = "0123456789abcdef";
    char t[8];
    int k = 0;
    do { t[k++] = hx[v & 15]; v >>= 4; } while (v);
    while (k) C(t[--k]);
}

}  // namespace cmpcommon
