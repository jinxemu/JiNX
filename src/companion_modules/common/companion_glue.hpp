// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Companion modules, game-neutral, DEVICE ONLY: the glue to the JiNX companion service "edx:cmp" over
   companion-client. One client, used only from the game's frame hook. */
#pragma once

#include <cstddef>
#include <cstdint>

#include "json_writer.hpp"

namespace cmpcommon::glue {

/* The start sequence of every module: Client::Open() (false on a real Switch, another emulator or
   companion_service=false: log "<tag> no edx:cmp service, staying off", return false, never retry), GetVersion >= 1,
   Hello. Any failure closes the session and logs why. */
bool Start(const char* tag, uint64_t programId, const char* helloJson, size_t helloSize, uint32_t* serviceVersion);
bool IsOpen();

/* Pushes a finished envelope (state / result / ack / event). False when the writer overflowed or the service failed. */
bool PushState(const cmpcommon::JsonWriter& w);
void PushSmall(const cmpcommon::JsonWriter& w);

/* One PopCommand into the module's command buffer. Returns the size (0 = none); *clients = connected clients.
   An error or an oversized answer returns 0 and logs once. */
size_t PopCommand(const char* tag, char* buf, size_t capacity, uint32_t* clients);

}  // namespace cmpcommon::glue
