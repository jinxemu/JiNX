// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <cstddef>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "common/common_types.h"

namespace Service::Companion {

// Envelope version of docs/ports/companion-service.md ("v" in every message).
constexpr u32 ProtocolVersion = 1;
// One message, both ways.
constexpr std::size_t MaxMessageSize = 1024 * 1024;
// One client-to-module message (after the bridge rewrote its id).
constexpr std::size_t MaxCommandSize = 64 * 1024;
constexpr std::size_t MaxPendingCommands = 64;
constexpr std::size_t MaxClients = 4;
// A client that falls this far behind is dropped; it reconnects and gets a full state.
constexpr std::size_t MaxClientBacklog = 8 * 1024 * 1024;

/// $XDG_RUNTIME_DIR/JiNX/companion.sock, or <tmp>/run-<uid>/JiNX/companion.sock without it.
std::string DefaultSocketPath();

enum class PushStatus {
    Ok,
    TooLarge,
    BadJson,
};

/// Game-neutral relay between a guest module and local clients on a Unix socket, one JSON object
/// per line. The bridge reads only the message envelope (v, type, id, t); payloads pass through.
/// Module calls come from HLE service threads, the socket runs on its own thread.
class Bridge {
public:
    /// Returns the running title as {"id", "version", "build"}, or null.
    using TitleProvider = std::function<nlohmann::json()>;
    /// Answers a client's "assets.build" (the bridge handles it, the module never sees it): gets
    /// the request and the running title, returns the reply for that client. Called on the socket
    /// thread with the bridge locked: it must not block or call back into the bridge.
    using AssetsHandler =
        std::function<nlohmann::json(const nlohmann::json& request, const nlohmann::json& title)>;

    Bridge(std::string socket_path, TitleProvider title_provider);
    ~Bridge();

    Bridge(const Bridge&) = delete;
    Bridge& operator=(const Bridge&) = delete;

    /// Serves the socket. Returns false (logged) when it cannot; the module side still works and
    /// drops everything, as with no client.
    bool Start();
    void Stop();

    const std::string& SocketPath() const {
        return socket_path;
    }

    /// Set before Start(). Without it "assets.build" is answered "unsupported".
    void SetAssetsHandler(AssetsHandler handler);
    /// Sends a message of JiNX's own (an event) to every client.
    void Broadcast(const nlohmann::json& message);

    void ModuleConnected(nlohmann::json schema, nlohmann::json module);
    void ModuleDisconnected();
    bool HasModule() const;
    u32 ClientCount() const;

    /// A "state" message. Dropped when no client is connected.
    PushStatus PushState(std::string_view message);
    /// Any other module message (result, ack, event). A result or ack goes to the client that sent
    /// the command; anything else to every client.
    PushStatus PushMessage(std::string_view message);
    /// A message of JiNX's own for the module (the BotW points table), ahead of the clients'
    /// commands. False when no module is connected or the message is too large.
    bool SendToModule(std::string message);
    /// The next client message for the module, or nullopt. A message longer than max_size stays
    /// queued and its size is returned in needed.
    std::optional<std::string> PopCommand(std::size_t max_size, std::size_t& needed);

private:
    struct Client {
        int fd = -1;
        u64 serial = 0;
        std::string in;
        std::string out;
        bool closing = false;
    };
    struct PendingCommand {
        u64 client_serial;
        nlohmann::json original_id;
    };

    void Run();
    void AcceptClients();
    bool ReadClient(Client& client);
    bool WriteClient(Client& client);
    void HandleLine(Client& client, std::string_view line);
    void CloseClient(std::size_t index, const char* reason);

    nlohmann::json BuildHello();
    void QueueLocked(Client& client, std::string_view line);
    void BroadcastLocked(std::string_view line);
    void Wake();

    const std::string socket_path;
    const TitleProvider title_provider;
    AssetsHandler assets_handler;

    mutable std::mutex mutex;
    std::vector<Client> clients;
    std::deque<std::string> commands;
    std::map<std::string, PendingCommand> pending;
    std::deque<std::string> pending_order;
    nlohmann::json module_schema;
    nlohmann::json module_info;
    bool has_module = false;
    u64 next_client_serial = 1;
    u64 next_command_serial = 1;

    std::atomic<u32> client_count{0};
    std::atomic<bool> stop_requested{false};
    int listen_fd = -1;
    int wake_read = -1;
    int wake_write = -1;
    std::thread thread;
};

} // namespace Service::Companion
