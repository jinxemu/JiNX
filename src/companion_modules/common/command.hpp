// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Companion modules, game-neutral: the companion protocol's command parser and the result/ack/event envelopes
   (app PROTOCOL.md, "Messages"). Pure code, host-tested. */
#pragma once

#include <cstddef>
#include <cstdint>

#include "json_writer.hpp"

namespace cmpcommon {

/* The fields a module reads from a client message: `type`, `id`, `basedOn`, `action`, `args.item`, `args.point`,
   `args.count`, `args.confirmed`, `args.x`, `args.z`, `args.icon`, `args.layer`, `args.pin`. Everything else is skipped. */
struct Command {
    char type[16];
    char id[96];        /* the decoded id string */
    bool hasId;
    bool idIsString;
    int64_t basedOn;
    bool hasBasedOn;
    char action[24];
    bool hasAction;
    char item[256];     /* an item key; TotK keys carry names and fuse data */
    bool hasItem;
    char point[64];     /* a place name */
    bool hasPoint;
    int64_t count;
    bool hasCount;
    bool countValid;    /* count is an integer */
    bool confirmed;     /* args.confirmed === true (the app asked the player first) */
    double x, z;        /* args.x / args.z (pin_place), any JSON number */
    bool hasX, hasZ;
    char icon[24];      /* args.icon (pin_place) */
    bool hasIcon;
    char layer[16];     /* args.layer (pin_place) */
    bool hasLayer;
    char pin[96];       /* args.pin (pin_remove): a map.pins id */
    bool hasPin;
};
/* Parses one JSON object. Returns false for malformed JSON (out->type empty). Unknown fields are skipped;
   strings longer than a field are marked absent (not truncated). */
bool ParseCommand(const char* json, size_t n, Command* out);

/* Writes {"v":1,"type":"result","id":<id>,"status":..,"reason":..,"message":..}; reason/message omitted when null. */
void WriteResult(JsonWriter& w, const Command& c, const char* status, const char* reason, const char* message);
void WriteAck(JsonWriter& w, const Command& c);
void WriteLoadingEvent(JsonWriter& w, bool active);

}  // namespace cmpcommon
