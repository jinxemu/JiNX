// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Mario Kart 8 Deluxe 4.0.1 companion module: game memory reads. Device only, READ ONLY: nothing here writes game
   memory or calls a game function. Offsets are from main's load base; every link is read with the
   checked mem::Rd (alignment + memory map) and tested for zero. Nothing is kept between passes. */
#pragma once

#include <cstddef>
#include <cstdint>

#include "logic.hpp"

namespace mk8dxcmp::game {

namespace off {
constexpr uintptr_t RootObject = 0x1358c70;   /* F: u64 variable in .bss */
}
/* offsets inside the objects */
namespace rf {   /* R: the current game scene */
constexpr uintptr_t State = 0x17c, Flags = 0x180, Kind = 0x184, Core = 0x1b0, Paused = 0x234;
}
namespace ff {   /* F: the root object */
constexpr uintptr_t SceneSlot = 0x20, RootScene = 0x28;   /* SS = [F+0x20], RS = [F+0x28] */
}
namespace rs {   /* RS: the root scene */
constexpr uintptr_t SettingsHolder = 0x240, PendingHolder = 0x248, Systems = 0x190;
}
namespace cf {   /* Cfg: the race settings record */
constexpr uintptr_t Net = 0x00, Lock = 0x04, Mode = 0x08, SubMode = 0x0c, Class = 0x10, Flags = 0x24, Mirror = 0x26;
constexpr uintptr_t Entries = 0x30, EntryStride = 0x1c, Count = 0x180, Course = 0x1a0;
constexpr size_t Size = 0x1e4;
}
namespace ef {   /* E: a racer setup entry */
constexpr uintptr_t Body = 0x00, Tires = 0x04, Glider = 0x08, Driver = 0x0c, Variant = 0x10, Kind = 0x14, Team = 0x18;
}
namespace cc {   /* C: the race core */
constexpr uintptr_t Manager = 0x218, KartDirector = 0x238, ItemDirector = 0x240;
}
namespace mf {   /* M: the race manager */
constexpr uintptr_t Sequence = 0x50, LapManager = 0x58, Count = 0x60, Checkers = 0x68, Timer = 0xe0;
}
namespace sf {   /* S: the race sequence */
constexpr uintptr_t State = 0x38, Next = 0x3c, Frames = 0x44;
}
namespace tf {   /* T: the race timer */
constexpr uintptr_t Source = 0x38, Shown = 0x40, Time = 0x48, Limit = 0x50, Frozen = 0x58;
constexpr uintptr_t Min = 4, Sec = 5, Ms = 6;   /* inside a time record */
}
namespace lf {   /* L: the lap and rank manager */
constexpr uintptr_t RecCount = 0x40, Records = 0x48, Order = 0x58, Count = 0x60, Laps = 0x64;
constexpr uintptr_t RecStride = 0x78, RecProgress = 0x20, RecLap = 0x28, RecMaxLap = 0x29, RecRank = 0x2a, RecPos = 0x38;
}
namespace hf {   /* CH[i]: a result record */
constexpr uintptr_t Flags = 0x3c, Rank = 0x40, Lap = 0x44, Coins = 0x50;
}
namespace kf {   /* KD: the kart director; K: a kart; V: its physics block */
constexpr uintptr_t Karts = 0x50, Count = 0xc0, Entries = 0xc8;
constexpr uintptr_t Vehicle = 0x50;
constexpr uintptr_t Forward = 0x20, Position = 0x2c;
}
namespace idf {   /* ID: the item director; O: an owner; slot objects */
constexpr uintptr_t OwnerCount = 0xe0, OwnerArray = 0xe8;
constexpr uintptr_t OwnerRacer = 0x40, OwnerCurrent = 0x58, Slot0 = 0x60, Slot1 = 0x68, OwnerEqCur = 0xc0, OwnerEqSlot = 0xc8;
constexpr uintptr_t SlotState = 0x41, SlotPrev = 0x42, SlotType = 0x9c, SlotUses = 0xa0, SlotShown = 0xc4;
}
namespace sy {   /* RSys: the system object; LT: the local player table; PS: the player set */
constexpr uintptr_t LocalTable = 0x7f8, PlayerSet = 0x800;
constexpr uintptr_t EntryKind = 0x40, EntryRacer = 0x4c, EntryStride = 0x18, ScreenMap = 0xb0;
constexpr uintptr_t PsLocalCount = 0x178, PsLocalSlots = 0x17c, PsPlayers = 0x58, PlayerRacer = 0x22c;
}

/* The objects of one pass (all zero when not reached). Valid for this pass only. */
struct Objects {
    uintptr_t F = 0, SS = 0, R = 0, RS = 0, RSys = 0, LT = 0;
    uintptr_t C = 0, M = 0, KD = 0, ID = 0, S = 0, T = 0, L = 0, CH = 0;
    uintptr_t A = 0, Cfg = 0, B = 0, CfgB = 0;
};

struct Pass {
    Objects o;
    RaceRaw race;
    int n = 0;                   /* racer count, 0 when not ready */
    bool racersOk = false;       /* every record the racers array needs was read */
    RacerRaw racers[kMaxRacers];
};

/* One complete fresh walk from the static root. Calls mem::NewFrame() itself. */
void ReadPass(Pass& p);

/* Build identity: the 16 bytes at the build-id offset, and the first two words of a hook site. */
bool BuildIdMatches();
bool WordsAt(uintptr_t offset, uint32_t* w0, uint32_t* w1);

}  // namespace mk8dxcmp::game
