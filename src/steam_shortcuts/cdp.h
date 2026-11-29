// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "steam_shortcuts/json.h"

// A small client for Steam's DevTools port (CEF remote debugging): the target list at
// http://127.0.0.1:<port>/json and one WebSocket (RFC 6455, no TLS) to Steam's shared page,
// where Runtime.evaluate runs JavaScript next to SteamClient. POSIX sockets only.
namespace Jinx::SteamShortcuts::Cdp {

constexpr int kDefaultPort = 8080;

/// While it lives, every socket wait of this thread (HttpGet, Client) ends within ~100 ms once
/// `*flag` turns true, as a timeout would. For a sync that must stop when JiNX quits.
class CancelScope {
public:
    explicit CancelScope(const std::atomic_bool* flag);
    ~CancelScope();
    CancelScope(const CancelScope&) = delete;
    CancelScope& operator=(const CancelScope&) = delete;

private:
    const std::atomic_bool* previous;
};

/// True when the CancelScope of this thread has been cancelled.
bool Cancelled();

/// JSON string literal of `text`, quotes included. Safe as a JavaScript string literal too:
/// control characters, U+2028 and U+2029 are escaped and invalid UTF-8 becomes U+FFFD.
std::string Quote(std::string_view text);

/// Standard base64 with padding.
std::string Base64(std::string_view data);

/// One WebSocket frame as a client sends it (always masked with `mask`).
std::string EncodeFrame(uint8_t opcode, std::string_view payload, std::array<uint8_t, 4> mask);

struct Frame {
    bool fin{};
    uint8_t opcode{};
    std::string payload; ///< unmasked
};

/// Takes one whole frame from the front of `buffer`. nullopt when the frame is not complete yet,
/// or when it is malformed, then `bad` is set.
std::optional<Frame> DecodeFrame(std::string& buffer, bool& bad);

/// One DevTools target from /json.
struct Target {
    std::string id, type, title, url, ws_path;
};

/// The targets in the /json reply; empty when it is not a JSON array.
std::vector<Target> ParseTargets(std::string_view json);

/// Steam's shared page (SharedJSContext, where SteamClient lives), found as Decky Loader finds
/// it: a steamloopback.host page with one of the titles that page has had.
std::optional<Target> PickSharedContext(const std::vector<Target>& targets);

/// GET http://127.0.0.1:<port><path>; the body when the status is 200, else nullopt + `error`.
std::optional<std::string> HttpGet(int port, std::string_view path, int timeout_ms,
                                   std::string& error);

/// One WebSocket to a DevTools page.
class Client {
public:
    Client() = default;
    ~Client();
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    bool Connect(int port, std::string_view ws_path, int timeout_ms);
    void Close();
    bool IsOpen() const {
        return fd >= 0;
    }

    struct Result {
        std::optional<Json::Value> value; ///< the expression's value (by value)
        bool sent{};       ///< the request reached the socket (so it may have run)
        std::string error; ///< why `value` is empty
    };
    /// Runtime.evaluate with awaitPromise and returnByValue; waits up to `timeout_ms` for the
    /// reply. A thrown JavaScript error comes back as `error`.
    Result Evaluate(std::string_view expression, int timeout_ms);

private:
    bool SendFrame(uint8_t opcode, std::string_view payload, int timeout_ms);
    /// Next whole message; nullopt on timeout or a closed socket (then `error` says which).
    std::optional<std::string> ReadMessage(int64_t deadline_ms, std::string& error);

    int fd = -1;
    std::string in;      ///< received bytes not framed yet
    std::string partial; ///< a fragmented message so far
    int64_t next_id = 1;
};

} // namespace Jinx::SteamShortcuts::Cdp
