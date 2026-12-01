// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Guest client for the JiNX companion service "edx:cmp" (contract: JiNX docs/ports/companion-service.md).
   Game-neutral and self-contained: raw HIPC/CMIF/TIPC over its own svc stubs, no libnx or exlaunch headers,
   no heap, no exceptions. Not thread-safe: use one Client from one thread (the game-thread hook).

   On a real Switch, another emulator, or JiNX with companion_service off, Open() returns false at once and
   every other call returns ResultNotOpen: the module then simply stays off. */
#pragma once

#include <cstddef>
#include <cstdint>

namespace edinx_companion {

using Result = uint32_t;

/* Module 510 is JiNX-only (descriptions 1..5 come from the service). */
constexpr Result MakeResult(uint32_t module, uint32_t description) { return (module & 0x1FF) | (description << 9); }
constexpr Result ResultSuccess = 0;
constexpr Result ResultTooLarge = MakeResult(510, 1);        /* message over 1 MiB (Hello: over 4 KiB) */
constexpr Result ResultInvalidJson = MakeResult(510, 2);     /* not one JSON object */
constexpr Result ResultBufferTooSmall = MakeResult(510, 3);  /* PopCommand buffer smaller than the next command */
constexpr Result ResultNoHello = MakeResult(510, 4);         /* Push/Pop before Hello on this session */
constexpr Result ResultOtherModule = MakeResult(510, 5);     /* another session already said Hello */
constexpr Result ResultNotOpen = MakeResult(510, 100);       /* client side: Open() failed or was not called */

constexpr uint32_t ServiceVersion = 1;           /* GetVersion() of the service this client was written for */
constexpr size_t MaxMessageSize = 1024 * 1024;   /* PushState / PushResult */
constexpr size_t MaxHelloSize = 4096;
constexpr size_t CommandBufferSize = 64 * 1024;  /* a PopCommand buffer this large always fits */

class Client {
public:
    Client() = default;
    ~Client() { Close(); }
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    /* sm: Initialize, AtmosphereHasService("edx:cmp"), GetServiceHandle. True only on JiNX with the service. */
    bool Open();
    void Close();
    bool IsOpen() const { return m_session != 0; }

    Result GetVersion(uint32_t* out_version);
    /* hello_json: {"schema": "<game>/<n>", "module": {"name": ..., "version": ..., "gameVersion": ...}} */
    Result Hello(uint64_t program_id, const char* hello_json, size_t size);
    /* A whole envelope: {"v":1,"type":"state","schema":...,"seq":n,"full":bool,"payload":{...}}.
       out_clients (may be null): connected clients; 0 = nobody listens, build no state. */
    Result PushState(const char* json, size_t size, uint32_t* out_clients);
    /* Next client message (a "command" or a client "hello") into buf, not NUL-terminated; *out_size = 0 when none. */
    Result PopCommand(char* buf, size_t capacity, size_t* out_size, uint32_t* out_clients);
    /* A "result", "ack" or "event" envelope; a result/ack carries the command's "id" unchanged. */
    Result PushResult(const char* json, size_t size, uint32_t* out_clients);

private:
    Result PushBuffer(uint32_t command, const char* data, size_t size, uint32_t* out_clients);

    uint32_t m_session = 0;
};

} // namespace edinx_companion
