// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Guest client for the JiNX companion service "edx:cmp". See companion_client.hpp. */
#include "companion_client.hpp"

extern "C" {
edinx_companion::Result edinx_cmp_ConnectToNamedPort(uint32_t* out_session, const char* name);
edinx_companion::Result edinx_cmp_SendSyncRequest(uint32_t session);
edinx_companion::Result edinx_cmp_CloseHandle(uint32_t handle);
}

/* Own svc stubs (same register use as libnx), so the client builds with or without libnx/exlaunch. */
asm(R"(
    .section .text.edinx_cmp_svc, "ax", %progbits
    .align 2

    .global edinx_cmp_ConnectToNamedPort
    .hidden edinx_cmp_ConnectToNamedPort
    .type edinx_cmp_ConnectToNamedPort, %function
edinx_cmp_ConnectToNamedPort:
    str x0, [sp, #-16]!
    svc 0x1F
    ldr x2, [sp], #16
    str w1, [x2]
    ret
    .size edinx_cmp_ConnectToNamedPort, . - edinx_cmp_ConnectToNamedPort

    .global edinx_cmp_SendSyncRequest
    .hidden edinx_cmp_SendSyncRequest
    .type edinx_cmp_SendSyncRequest, %function
edinx_cmp_SendSyncRequest:
    svc 0x21
    ret
    .size edinx_cmp_SendSyncRequest, . - edinx_cmp_SendSyncRequest

    .global edinx_cmp_CloseHandle
    .hidden edinx_cmp_CloseHandle
    .type edinx_cmp_CloseHandle, %function
edinx_cmp_CloseHandle:
    svc 0x16
    ret
    .size edinx_cmp_CloseHandle, . - edinx_cmp_CloseHandle

    .text
)");

namespace edinx_companion {

namespace {

constexpr Result ResultBadResponse = MakeResult(510, 101);

constexpr uint32_t CmifInMagic = 0x49434653;   /* "SFCI" */
constexpr uint32_t CmifOutMagic = 0x4F434653;  /* "SFCO" */
constexpr uint32_t CmifTypeRequest = 4;
constexpr uint32_t TipcTypeBase = 16;

constexpr uint32_t SmInitialize = 0;
constexpr uint32_t SmGetServiceHandle = 1;
constexpr uint32_t SmAtmosphereHasService = 65100;

constexpr uint32_t CmdGetVersion = 0;
constexpr uint32_t CmdHello = 1;
constexpr uint32_t CmdPushState = 2;
constexpr uint32_t CmdPopCommand = 3;
constexpr uint32_t CmdPushResult = 4;

constexpr uint64_t ServiceName() {
    const char name[] = "edx:cmp";
    uint64_t v = 0;
    for (int i = 0; i < 7; ++i) v |= uint64_t(uint8_t(name[i])) << (8 * i);
    return v;
}

/* The thread's IPC message buffer (first 0x100 bytes of TLS). */
inline volatile uint32_t* Ipc() {
    void* p;
    asm volatile("mrs %0, tpidrro_el0" : "=r"(p));
    return static_cast<volatile uint32_t*>(p);
}

uint8_t* AlignedData(volatile uint32_t* base, volatile uint32_t* words) {
    const uintptr_t b = reinterpret_cast<uintptr_t>(base);
    const uintptr_t off = (reinterpret_cast<uintptr_t>(words) - b + 15) & ~uintptr_t(15);
    return reinterpret_cast<uint8_t*>(b + off);
}

/* HIPC buffer descriptor, mode 0 (normal). */
volatile uint32_t* PutBuffer(volatile uint32_t* w, const void* addr, size_t size) {
    const uint64_t a = reinterpret_cast<uintptr_t>(addr);
    const uint64_t s = size;
    w[0] = uint32_t(s);
    w[1] = uint32_t(a);
    w[2] = uint32_t(((a >> 36) & 0x3FFFFF) << 2) | uint32_t(((s >> 32) & 0xF) << 24) |
           uint32_t(((a >> 32) & 0xF) << 28);
    return w + 3;
}

/* Skips the response header, special header, handles and descriptors. out_move: first moved handle. */
volatile uint32_t* ResponseData(volatile uint32_t* msg, uint32_t* out_move) {
    const uint32_t h0 = msg[0], h1 = msg[1];
    volatile uint32_t* w = msg + 2;
    if (out_move) *out_move = 0;
    if (h1 >> 31) {
        const uint32_t special = *w++;
        if (special & 1) w += 2;                    /* pid */
        w += (special >> 1) & 0xF;                  /* copy handles */
        const uint32_t moves = (special >> 5) & 0xF;
        if (moves && out_move) *out_move = w[0];
        w += moves;
    }
    w += ((h0 >> 16) & 0xF) * 2;                                         /* statics */
    w += (((h0 >> 20) & 0xF) + ((h0 >> 24) & 0xF) + ((h0 >> 28) & 0xF)) * 3;  /* buffers */
    return w;
}

/* TIPC request to sm. Returns the result word; out_data points after it. */
Result SmCall(uint32_t sm, uint32_t command, const uint32_t* data, uint32_t data_words, bool send_pid,
              volatile uint32_t** out_data, uint32_t* out_move) {
    volatile uint32_t* msg = Ipc();
    msg[0] = command + TipcTypeBase;
    msg[1] = data_words | (send_pid ? (1u << 31) : 0u);
    volatile uint32_t* w = msg + 2;
    if (send_pid) {
        *w++ = 1;   /* special header: send pid */
        *w++ = 0;   /* pid, filled in by the kernel */
        *w++ = 0;
    }
    for (uint32_t i = 0; i < data_words; ++i) *w++ = data[i];
    if (const Result rc = edinx_cmp_SendSyncRequest(sm); rc != 0) return rc;
    volatile uint32_t* r = ResponseData(msg, out_move);
    if (out_data) *out_data = r + 1;
    return r[0];
}

/* CMIF request with at most one send (A) and one receive (B) buffer. */
uint8_t* CmifRequest(uint32_t command, const void* send, size_t send_size, void* recv, size_t recv_size,
                     size_t data_size) {
    volatile uint32_t* msg = Ipc();
    const uint32_t n_send = send ? 1 : 0, n_recv = recv ? 1 : 0;
    const size_t bytes = (16 + 16 + data_size + 1) & ~size_t(1);
    msg[0] = CmifTypeRequest | (n_send << 20) | (n_recv << 24);
    msg[1] = uint32_t((bytes + 3) / 4);
    volatile uint32_t* w = msg + 2;
    if (send) w = PutBuffer(w, send, send_size);
    if (recv) w = PutBuffer(w, recv, recv_size);
    volatile uint32_t* hdr = reinterpret_cast<volatile uint32_t*>(AlignedData(msg, w));
    hdr[0] = CmifInMagic;
    hdr[1] = 0;
    hdr[2] = command;
    hdr[3] = 0;
    return const_cast<uint8_t*>(reinterpret_cast<volatile uint8_t*>(hdr + 4));
}

Result CmifCall(uint32_t session, const volatile uint8_t** out_payload) {
    if (const Result rc = edinx_cmp_SendSyncRequest(session); rc != 0) return rc;
    volatile uint32_t* msg = Ipc();
    volatile uint32_t* hdr = reinterpret_cast<volatile uint32_t*>(AlignedData(msg, ResponseData(msg, nullptr)));
    if (hdr[0] != CmifOutMagic) return ResultBadResponse;
    *out_payload = reinterpret_cast<volatile uint8_t*>(hdr + 4);
    return hdr[2];
}

uint32_t ReadU32(const volatile uint8_t* p) {
    return *reinterpret_cast<const volatile uint32_t*>(p);
}

} // namespace

bool Client::Open() {
    if (m_session != 0) return true;
    uint32_t sm = 0;
    if (edinx_cmp_ConnectToNamedPort(&sm, "sm:") != 0) return false;

    const uint64_t name = ServiceName();
    const uint32_t name_words[2] = {uint32_t(name), uint32_t(name >> 32)};
    volatile uint32_t* data = nullptr;
    uint32_t session = 0;
    bool ok = SmCall(sm, SmInitialize, nullptr, 0, true, nullptr, nullptr) == 0;
    /* Ask first: a plain GetServiceHandle for a service that is not registered waits forever on a
       real Switch. Stock sm does not know this command and fails it; Atmosphere answers false. */
    ok = ok && SmCall(sm, SmAtmosphereHasService, name_words, 2, false, &data, nullptr) == 0 &&
         (data[0] & 0xFF) != 0;
    ok = ok && SmCall(sm, SmGetServiceHandle, name_words, 2, false, nullptr, &session) == 0 && session != 0;
    edinx_cmp_CloseHandle(sm);
    if (!ok) return false;

    m_session = session;
    uint32_t version = 0;
    if (GetVersion(&version) != 0 || version < ServiceVersion) {
        Close();
        return false;
    }
    return true;
}

void Client::Close() {
    if (m_session != 0) {
        edinx_cmp_CloseHandle(m_session);
        m_session = 0;
    }
}

Result Client::GetVersion(uint32_t* out_version) {
    if (m_session == 0) return ResultNotOpen;
    CmifRequest(CmdGetVersion, nullptr, 0, nullptr, 0, 0);
    const volatile uint8_t* out = nullptr;
    const Result rc = CmifCall(m_session, &out);
    if (rc == 0 && out_version) *out_version = ReadU32(out);
    return rc;
}

Result Client::Hello(uint64_t program_id, const char* hello_json, size_t size) {
    if (m_session == 0) return ResultNotOpen;
    if (size > MaxHelloSize) return ResultTooLarge;
    volatile uint8_t* in = CmifRequest(CmdHello, hello_json, size, nullptr, 0, sizeof(program_id));
    *reinterpret_cast<volatile uint64_t*>(in) = program_id;
    const volatile uint8_t* out = nullptr;
    return CmifCall(m_session, &out);
}

Result Client::PushBuffer(uint32_t command, const char* data, size_t size, uint32_t* out_clients) {
    if (m_session == 0) return ResultNotOpen;
    if (size > MaxMessageSize) return ResultTooLarge;
    CmifRequest(command, data, size, nullptr, 0, 0);
    const volatile uint8_t* out = nullptr;
    const Result rc = CmifCall(m_session, &out);
    if (rc == 0 && out_clients) *out_clients = ReadU32(out);
    return rc;
}

Result Client::PushState(const char* json, size_t size, uint32_t* out_clients) {
    return PushBuffer(CmdPushState, json, size, out_clients);
}

Result Client::PushResult(const char* json, size_t size, uint32_t* out_clients) {
    return PushBuffer(CmdPushResult, json, size, out_clients);
}

Result Client::PopCommand(char* buf, size_t capacity, size_t* out_size, uint32_t* out_clients) {
    if (out_size) *out_size = 0;
    if (m_session == 0) return ResultNotOpen;
    CmifRequest(CmdPopCommand, nullptr, 0, buf, capacity, 0);
    const volatile uint8_t* out = nullptr;
    const Result rc = CmifCall(m_session, &out);
    if (rc == 0) {
        if (out_size) *out_size = ReadU32(out);
        if (out_clients) *out_clients = ReadU32(out + 4);
    }
    return rc;
}

} // namespace edinx_companion
