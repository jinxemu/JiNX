// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Companion modules, game-neutral, DEVICE ONLY: counter time and exlaunch hook helpers.
   Include after "lib.hpp" and "lib/hook/inline.hpp". */
#pragma once

#include <cstdint>
#include <type_traits>

#include "game_memory.hpp"

namespace cmpcommon::hook {

/* ---- time: the CPU virtual counter, no kernel call ---- */
inline uint64_t Cnt() { uint64_t v; asm volatile("isb; mrs %0, cntvct_el0" : "=r"(v)); return v; }
inline uint64_t Frq() { uint64_t v; asm volatile("mrs %0, cntfrq_el0" : "=r"(v)); return v ? v : 19200000; }

/* ---- X-register reads ----
   Hooks that READ registers use the plain InlineCtx. In this exlaunch the float variant (InlineFloatCtx) hands the
   callback a pointer to the saved Q registers (they sit at the stack pointer, below the 31 saved X registers), so
   ctx->X[n] reads float bits (e.g. x0 = 0x3f800000, x1 = 0). Only a hook that reads no register at all (the
   frame hook) may keep the float variant. Layout checked at build time: 31 X registers (0xf8 bytes in a 0x100 frame). */
using RegCtx = exl::hook::InlineCtx;
static_assert(sizeof(RegCtx) == 31 * 8, "InlineCtx must be exactly the 31 saved X registers (x0..x30, LR at +0xf0)");
static_assert(std::is_same<RegCtx, exl::hook::InlineCtx>::value, "register-reading hooks must take InlineCtx");

/* The return address of a hooked call as an offset from the load base (for log lines). */
inline long long CallerOffset(uintptr_t lr) { return (long long)(lr - mem::Base()); }

/* An inline hook is installed only when the instruction it replaces is not PC-relative (it would break when relocated). */
inline bool FirstInsnRelocatable(uintptr_t off) {
    uint32_t i = 0;
    if (!mem::Rd<uint32_t>(mem::Base() + off, i)) return false;
    if ((i & 0x7C000000u) == 0x14000000u) return false;   /* b / bl */
    if ((i & 0x1F000000u) == 0x10000000u) return false;   /* adr / adrp */
    if ((i & 0x3B000000u) == 0x18000000u) return false;   /* ldr literal */
    if ((i & 0x7E000000u) == 0x34000000u) return false;   /* cbz / cbnz */
    if ((i & 0x7E000000u) == 0x36000000u) return false;   /* tbz / tbnz */
    if ((i & 0xFF000010u) == 0x54000000u) return false;   /* b.cond */
    return true;
}

/* exlaunch's trampoline pool holds 20 hooks (JitSize 0x1000 / 200 bytes); one more aborts the game. The modules count
   their hooks with this and refuse to go over. */
constexpr int kHookPoolLimit = 20;
inline int g_hooksInstalled = 0;

}  // namespace cmpcommon::hook
