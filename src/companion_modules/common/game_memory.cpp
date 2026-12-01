// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Companion modules, game-neutral, DEVICE ONLY: checked game memory access. See game_memory.hpp. */
#include "lib.hpp"
#include "game_memory.hpp"

namespace cmpcommon::mem {

namespace {
uintptr_t g_base = 0;

struct Region {
    uintptr_t start, end;
    uint32_t perm;
};
Region g_cache[8];
int g_cacheN = 0, g_cacheNext = 0;

bool Lookup(uintptr_t addr, size_t len, uint32_t need) {
    if (addr < 0x10000 || addr >= (1ull << 39) || addr + len < addr) return false;
    for (int i = 0; i < g_cacheN; i++) {
        const Region& r = g_cache[i];
        if (addr >= r.start && addr + len <= r.end) return (r.perm & need) == need;
    }
    MemoryInfo mi{};
    u32 pi = 0;
    if (R_FAILED(svcQueryMemory(&mi, &pi, addr))) return false;
    if (mi.type == MemType_Unmapped) return false;
    Region r{mi.addr, mi.addr + mi.size, mi.perm};
    g_cache[g_cacheNext] = r;
    g_cacheNext = (g_cacheNext + 1) % 8;
    if (g_cacheN < 8) g_cacheN++;
    return addr + len <= r.end && (r.perm & need) == need;
}
}  // namespace

void SetBase(uintptr_t b) { g_base = b; }
uintptr_t Base() { return g_base; }
void NewFrame() { g_cacheN = 0; g_cacheNext = 0; }
bool Readable(uintptr_t a, size_t n) { return Lookup(a, n, Perm_R); }
bool Writable(uintptr_t a, size_t n) { return Lookup(a, n, Perm_R | Perm_W); }
bool Executable(uintptr_t a) { return Lookup(a, 4, Perm_X); }
uintptr_t Ptr(uintptr_t a) { return RdOr<uint64_t>(a, 0); }
uintptr_t Global(uintptr_t o) { return Ptr(g_base + o); }

bool ReadCStr(uintptr_t a, char* out, size_t cap) {
    if (!cap) return false;
    out[0] = 0;
    if (!a) return false;
    size_t n = 0;
    while (n + 1 < cap) {
        if (!Readable(a + n, 1)) { out[n] = 0; return false; }
        const char c = *reinterpret_cast<const volatile char*>(a + n);
        if (!c) break;
        out[n++] = c;
    }
    out[n] = 0;
    return true;
}

bool BytesMatch(uintptr_t offset, const uint8_t* expected, size_t n) {
    const uintptr_t a = g_base + offset;
    if (!Readable(a, n)) return false;
    const volatile uint8_t* p = reinterpret_cast<const volatile uint8_t*>(a);
    for (size_t i = 0; i < n; i++)
        if (p[i] != expected[i]) return false;
    return true;
}
bool BlTargets(uintptr_t callOff, uintptr_t targetOff) {
    uint32_t insn = 0;
    if (!Rd<uint32_t>(g_base + callOff, insn)) return false;
    if ((insn & 0xFC000000u) != 0x94000000u) return false;
    int64_t imm = (int64_t)(insn & 0x03FFFFFFu);
    if (imm & 0x02000000) imm -= 0x04000000;
    return (uintptr_t)((int64_t)callOff + imm * 4) == targetOff;
}

}  // namespace cmpcommon::mem
