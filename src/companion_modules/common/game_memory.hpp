// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Companion modules, game-neutral, DEVICE ONLY: checked reads/writes of game memory and game function pointers.
   Every access is checked against the kernel memory map first (svcQueryMemory, cached per frame), so a stale pointer
   gives "unreadable" instead of a crash. "Base" is the load base of main (the modules' offsets are relative to it). */
#pragma once

#include <cstddef>
#include <cstdint>

namespace cmpcommon::mem {

void SetBase(uintptr_t base);
uintptr_t Base();

/* Drops the memory-map cache. Call once at the start of every frame hook. */
void NewFrame();
bool Readable(uintptr_t addr, size_t len);
bool Writable(uintptr_t addr, size_t len);
bool Executable(uintptr_t addr);   /* at least 4 bytes mapped executable (a function pointer found in memory) */

template <typename T> bool Rd(uintptr_t addr, T& out) {
    if ((addr & (alignof(T) - 1)) != 0 || !Readable(addr, sizeof(T))) return false;
    out = *reinterpret_cast<const volatile T*>(addr);
    return true;
}
template <typename T> T RdOr(uintptr_t addr, T dflt) {
    T v{};
    return Rd<T>(addr, v) ? v : dflt;
}
/* The only game-memory write the modules make (only the fields a module lists); false when the address is not writable. */
template <typename T> bool Wr(uintptr_t addr, T value) {
    if ((addr & (alignof(T) - 1)) != 0 || !Writable(addr, sizeof(T))) return false;
    *reinterpret_cast<volatile T*>(addr) = value;
    return true;
}
uintptr_t Ptr(uintptr_t addr);              /* 64-bit pointer at addr, 0 when unreadable */
uintptr_t Global(uintptr_t offset);         /* pointer variable at base + offset */
/* Copies a NUL-terminated string (max cap-1 chars). False when unreadable. */
bool ReadCStr(uintptr_t addr, char* out, size_t cap);

/* Game function pointer at base + off. */
template <typename F> F Fn(uintptr_t offset) { return reinterpret_cast<F>(Base() + offset); }

/* Build identity: the bytes at base + offset equal `expected` (n bytes). */
bool BytesMatch(uintptr_t offset, const uint8_t* expected, size_t n);
/* A `bl` instruction at base + callOff targets base + targetOff. */
bool BlTargets(uintptr_t callOff, uintptr_t targetOff);

}  // namespace cmpcommon::mem
