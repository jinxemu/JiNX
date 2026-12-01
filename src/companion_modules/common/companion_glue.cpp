// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Companion modules, game-neutral, DEVICE ONLY: glue to edx:cmp. See companion_glue.hpp. */
#include "lib.hpp"

#include "companion-client/companion_client.hpp"
#include "companion_glue.hpp"

#include <new>

namespace cmpcommon::glue {

namespace {
alignas(edinx_companion::Client) uint8_t g_clientStorage[sizeof(edinx_companion::Client)];
edinx_companion::Client* g_client = nullptr;
bool g_popErrLogged = false;
}  // namespace

bool Start(const char* tag, uint64_t programId, const char* helloJson, size_t helloSize, uint32_t* serviceVersion) {
    g_client = new (g_clientStorage) edinx_companion::Client();
    if (!g_client->Open()) {
        Logging.Log("%s no edx:cmp service, staying off", tag);
        return false;
    }
    uint32_t version = 0;
    const auto rv = g_client->GetVersion(&version);
    if (rv != 0 || version < 1) {
        Logging.Log("%s edx:cmp version check failed (rc=0x%x version=%u), staying off", tag, rv, version);
        g_client->Close();
        return false;
    }
    const auto rh = g_client->Hello(programId, helloJson, helloSize);
    if (rh != 0) {
        Logging.Log("%s edx:cmp Hello failed 0x%x, staying off", tag, rh);
        g_client->Close();
        return false;
    }
    if (serviceVersion) *serviceVersion = version;
    return true;
}

bool IsOpen() { return g_client && g_client->IsOpen(); }

bool PushState(const cmpcommon::JsonWriter& w) {
    if (!g_client || !w.Ok()) return false;
    uint32_t clients = 0;
    return g_client->PushState(w.Data(), w.Size(), &clients) == 0;
}
void PushSmall(const cmpcommon::JsonWriter& w) {
    if (!g_client || !w.Ok()) return;
    uint32_t clients = 0;
    g_client->PushResult(w.Data(), w.Size(), &clients);
}

size_t PopCommand(const char* tag, char* buf, size_t capacity, uint32_t* clients) {
    if (!g_client) return 0;
    size_t size = 0;
    uint32_t c = 0;
    const auto rc = g_client->PopCommand(buf, capacity, &size, &c);
    if (rc != 0) {
        if (!g_popErrLogged) { Logging.Log("%s PopCommand failed 0x%x", tag, rc); g_popErrLogged = true; }
        return 0;
    }
    *clients = c;
    if (size > capacity) {   /* never parse past the buffer, whatever the service reports */
        if (!g_popErrLogged) { Logging.Log("%s PopCommand size %u over the buffer, dropped", tag, (unsigned)size); g_popErrLogged = true; }
        return 0;
    }
    return size;
}

}  // namespace cmpcommon::glue
