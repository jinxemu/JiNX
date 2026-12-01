// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/hle/service/companion/companion_bridge.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <system_error>

#include <fmt/format.h>

#include "common/logging.h"

#ifndef _WIN32
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace Service::Companion {

namespace {

constexpr std::string_view ServerName = "JiNX-companion";
constexpr std::string_view ServerVersion = "1.0.0";
constexpr std::size_t MaxPendingIds = 256;

std::string Line(const nlohmann::json& message) {
    // Compact dump: JSON strings escape control characters, so this has no newline.
    return message.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

nlohmann::json Error(std::string_view code, std::string_view message) {
    return {{"v", ProtocolVersion}, {"type", "error"}, {"code", code}, {"message", message}};
}

nlohmann::json CommandResult(const nlohmann::json& id, std::string_view status,
                             std::string_view reason, std::string_view message) {
    return {{"v", ProtocolVersion}, {"type", "result"}, {"id", id},     {"status", status},
            {"reason", reason},     {"message", message}};
}

std::string TypeOf(const nlohmann::json& message) {
    const auto it = message.find("type");
    return it != message.end() && it->is_string() ? it->get<std::string>() : std::string{};
}

nlohmann::json IdOf(const nlohmann::json& message) {
    const auto it = message.find("id");
    return it != message.end() ? *it : nlohmann::json{};
}

// A JSON object as one line. Raw CR/LF in valid JSON can only be whitespace, so they become spaces.
std::optional<std::string> ValidObjectLine(std::string_view message) {
    const auto first = message.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos || message[first] != '{' ||
        !nlohmann::json::accept(message)) {
        return std::nullopt;
    }
    std::string line{message};
    std::replace_if(line.begin(), line.end(), [](char c) { return c == '\n' || c == '\r'; }, ' ');
    return line;
}

} // Anonymous namespace

std::string DefaultSocketPath() {
    std::filesystem::path dir;
    if (const char* run = std::getenv("XDG_RUNTIME_DIR"); run != nullptr && run[0] != '\0') {
        dir = run;
    } else {
        const char* tmp = std::getenv("TMPDIR");
#ifdef _WIN32
        dir = std::filesystem::path(tmp != nullptr && tmp[0] != '\0' ? tmp : ".") / "run";
#else
        dir = std::filesystem::path(tmp != nullptr && tmp[0] != '\0' ? tmp : "/tmp") /
              fmt::format("run-{}", getuid());
#endif
    }
    return (dir / "JiNX" / "companion.sock").string();
}

Bridge::Bridge(std::string socket_path_, TitleProvider title_provider_)
    : socket_path{std::move(socket_path_)}, title_provider{std::move(title_provider_)} {}

Bridge::~Bridge() {
    Stop();
}

bool Bridge::HasModule() const {
    std::scoped_lock lk{mutex};
    return has_module;
}

u32 Bridge::ClientCount() const {
    return client_count.load(std::memory_order_relaxed);
}

nlohmann::json Bridge::BuildHello() {
    nlohmann::json title = title_provider ? title_provider() : nlohmann::json{};
    std::scoped_lock lk{mutex};
    return {{"v", ProtocolVersion},
            {"type", "hello"},
            {"server", ServerName},
            {"serverVersion", ServerVersion},
            {"title", std::move(title)},
            {"schema", has_module ? module_schema : nlohmann::json{}},
            {"module", has_module ? module_info : nlohmann::json{}}};
}

void Bridge::QueueLocked(Client& client, std::string_view line) {
    if (client.closing) {
        return;
    }
    if (client.out.size() + line.size() + 1 > MaxClientBacklog) {
        // Too slow: drop it rather than grow without bound. The socket thread closes it.
        LOG_WARNING(Service_Companion, "Client {} fell behind, dropping it", client.serial);
        client.out.clear();
        client.closing = true;
        return;
    }
    client.out.append(line);
    client.out.push_back('\n');
}

void Bridge::BroadcastLocked(std::string_view line) {
    for (auto& client : clients) {
        if (!client.closing) {
            QueueLocked(client, line);
        }
    }
}

void Bridge::SetAssetsHandler(AssetsHandler handler) {
    std::scoped_lock lk{mutex};
    assets_handler = std::move(handler);
}

void Bridge::Broadcast(const nlohmann::json& message) {
    const auto line = Line(message);
    {
        std::scoped_lock lk{mutex};
        BroadcastLocked(line);
    }
    Wake();
}

void Bridge::ModuleConnected(nlohmann::json schema, nlohmann::json module) {
    {
        std::scoped_lock lk{mutex};
        has_module = true;
        module_schema = std::move(schema);
        module_info = std::move(module);
        commands.clear();
        pending.clear();
        pending_order.clear();
    }
    const auto hello = Line(BuildHello());
    {
        std::scoped_lock lk{mutex};
        BroadcastLocked(hello);
        BroadcastLocked(Line({{"v", ProtocolVersion},
                              {"type", "event"},
                              {"kind", "module"},
                              {"connected", true}}));
    }
    Wake();
}

void Bridge::ModuleDisconnected() {
    {
        std::scoped_lock lk{mutex};
        if (!has_module) {
            return;
        }
        has_module = false;
        module_schema = nullptr;
        module_info = nullptr;
        commands.clear();
        // Every command still in flight gets its one result.
        for (const auto& [id, cmd] : pending) {
            for (auto& client : clients) {
                if (client.serial == cmd.client_serial && !client.closing) {
                    QueueLocked(client, Line(CommandResult(cmd.original_id, "error", "no_module",
                                                           "The game module stopped.")));
                }
            }
        }
        pending.clear();
        pending_order.clear();
    }
    const auto hello = Line(BuildHello());
    {
        std::scoped_lock lk{mutex};
        BroadcastLocked(hello);
        BroadcastLocked(Line({{"v", ProtocolVersion},
                              {"type", "event"},
                              {"kind", "module"},
                              {"connected", false}}));
    }
    Wake();
}

PushStatus Bridge::PushState(std::string_view message) {
    if (message.size() > MaxMessageSize) {
        return PushStatus::TooLarge;
    }
    if (client_count.load(std::memory_order_relaxed) == 0) {
        return PushStatus::Ok; // nobody listens: not even worth the validation
    }
    const auto line = ValidObjectLine(message);
    if (!line) {
        return PushStatus::BadJson;
    }
    {
        std::scoped_lock lk{mutex};
        BroadcastLocked(*line);
    }
    Wake();
    return PushStatus::Ok;
}

PushStatus Bridge::PushMessage(std::string_view message) {
    if (message.size() > MaxMessageSize) {
        return PushStatus::TooLarge;
    }
    auto msg = nlohmann::json::parse(message, nullptr, false);
    if (msg.is_discarded() || !msg.is_object()) {
        return PushStatus::BadJson;
    }
    {
        std::scoped_lock lk{mutex};
        const auto id = IdOf(msg);
        const auto type = TypeOf(msg);
        const auto it = id.is_string() ? pending.find(id.get<std::string>()) : pending.end();
        if (it == pending.end()) {
            BroadcastLocked(Line(msg));
        } else {
            msg["id"] = it->second.original_id;
            const auto line = Line(msg);
            for (auto& client : clients) {
                if (client.serial == it->second.client_serial && !client.closing) {
                    QueueLocked(client, line);
                }
            }
            if (type == "result") {
                std::erase(pending_order, it->first);
                pending.erase(it);
            }
        }
    }
    Wake();
    return PushStatus::Ok;
}

bool Bridge::SendToModule(std::string message) {
    std::scoped_lock lk{mutex};
    if (!has_module || message.size() > MaxCommandSize) {
        return false;
    }
    commands.push_front(std::move(message));
    return true;
}

std::optional<std::string> Bridge::PopCommand(std::size_t max_size, std::size_t& needed) {
    std::scoped_lock lk{mutex};
    needed = 0;
    if (commands.empty()) {
        return std::nullopt;
    }
    if (commands.front().size() > max_size) {
        needed = commands.front().size();
        return std::nullopt;
    }
    auto command = std::move(commands.front());
    commands.pop_front();
    return command;
}

void Bridge::HandleLine(Client& client, std::string_view line) {
    auto msg = nlohmann::json::parse(line, nullptr, false);
    if (msg.is_discarded() || !msg.is_object()) {
        QueueLocked(client, Line(Error("bad_json", "not a JSON object")));
        return;
    }
    if (const auto v = msg.find("v");
        v != msg.end() && v->is_number() && v->get<double>() >= ProtocolVersion + 1) {
        QueueLocked(client, Line(Error("bad_version", "this server speaks version 1")));
        client.closing = true;
        return;
    }
    const auto type = TypeOf(msg);
    if (type == "ping") {
        QueueLocked(client, Line({{"v", ProtocolVersion}, {"type", "pong"}, {"t", msg.value("t", nlohmann::json{})}}));
        return;
    }
    if (type == "pong") {
        return;
    }
    if (type == "points.table") {
        // Only JiNX sends the module its points table (SendToModule)
        QueueLocked(client, Line(Error("reserved", "points.table is sent by JiNX only")));
        return;
    }
    if (type == "assets.build") {
        // JiNX builds the companion's assets itself; works with or without a module
        const auto original = IdOf(msg);
        if (!assets_handler) {
            QueueLocked(client, Line(CommandResult(original, "error", "unsupported",
                                                   "This JiNX cannot build assets.")));
            return;
        }
        auto reply = assets_handler(msg, title_provider ? title_provider() : nlohmann::json{});
        reply["id"] = original;
        QueueLocked(client, Line(reply));
        return;
    }
    const bool is_command = type == "command";
    const auto original_id = IdOf(msg);
    if (!has_module) {
        if (is_command) {
            QueueLocked(client, Line(CommandResult(original_id, "error", "no_module",
                                                   "This game has no companion module.")));
        }
        return;
    }
    std::string forwarded_id;
    if (is_command) {
        // Ids are unique per connection only: give the module one that is unique for all clients.
        forwarded_id = fmt::format("k{}-{}", client.serial, next_command_serial++);
        msg["id"] = forwarded_id;
    }
    auto out = Line(msg);
    if (out.size() > MaxCommandSize) {
        if (is_command) {
            QueueLocked(client, Line(CommandResult(original_id, "error", "too_large",
                                                   "The command is too large.")));
        } else {
            QueueLocked(client, Line(Error("too_large", "message too large for the module")));
        }
        return;
    }
    if (commands.size() >= MaxPendingCommands) {
        if (is_command) {
            QueueLocked(client, Line(CommandResult(original_id, "busy", "queue_full",
                                                   "Too many commands are waiting.")));
        }
        return;
    }
    if (is_command) {
        pending.emplace(forwarded_id, PendingCommand{client.serial, original_id});
        pending_order.push_back(forwarded_id);
        while (pending_order.size() > MaxPendingIds) {
            pending.erase(pending_order.front());
            pending_order.pop_front();
        }
    }
    commands.push_back(std::move(out));
}

#ifdef _WIN32

bool Bridge::Start() {
    LOG_WARNING(Service_Companion, "The companion socket is not available on this platform");
    return false;
}

void Bridge::Stop() {}
void Bridge::Wake() {}
void Bridge::Run() {}
void Bridge::AcceptClients() {}
bool Bridge::ReadClient(Client&) {
    return false;
}
bool Bridge::WriteClient(Client&) {
    return false;
}
void Bridge::CloseClient(std::size_t, const char*) {}

#else

namespace {

void SetFlags(int fd) {
    fcntl(fd, F_SETFD, fcntl(fd, F_GETFD) | FD_CLOEXEC);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
#ifdef SO_NOSIGPIPE
    const int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
}

#ifdef MSG_NOSIGNAL
constexpr int SendFlags = MSG_NOSIGNAL;
#else
constexpr int SendFlags = 0;
#endif

bool PrepareDirectory(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::create_directories(dir.parent_path(), ec);
    if (mkdir(dir.c_str(), 0700) != 0 && errno != EEXIST) {
        LOG_ERROR(Service_Companion, "Cannot create {}: {}", dir.string(), strerror(errno));
        return false;
    }
    struct stat st {};
    if (lstat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid()) {
        LOG_ERROR(Service_Companion, "{} is not a directory owned by this user", dir.string());
        return false;
    }
    if ((st.st_mode & 0777) != 0700) {
        chmod(dir.c_str(), 0700);
    }
    return true;
}

} // Anonymous namespace

bool Bridge::Start() {
    if (thread.joinable()) {
        return true;
    }
    const std::filesystem::path path{socket_path};
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (socket_path.size() >= sizeof(addr.sun_path)) {
        LOG_ERROR(Service_Companion, "Socket path is too long: {}", socket_path);
        return false;
    }
    std::copy(socket_path.begin(), socket_path.end(), addr.sun_path);
    if (!PrepareDirectory(path.parent_path())) {
        return false;
    }

    struct stat st {};
    if (lstat(socket_path.c_str(), &st) == 0) {
        if (!S_ISSOCK(st.st_mode)) {
            LOG_ERROR(Service_Companion, "{} exists and is not a socket", socket_path);
            return false;
        }
        const int probe = socket(AF_UNIX, SOCK_STREAM, 0);
        const bool live =
            probe >= 0 && connect(probe, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0;
        if (probe >= 0) {
            close(probe);
        }
        if (live) {
            LOG_WARNING(Service_Companion, "{} is served by another instance", socket_path);
            return false;
        }
        unlink(socket_path.c_str()); // stale, from a run that did not stop cleanly
    }

    listen_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (listen_fd < 0) {
        LOG_ERROR(Service_Companion, "socket: {}", strerror(errno));
        return false;
    }
    SetFlags(listen_fd);
    if (bind(listen_fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
        chmod(socket_path.c_str(), 0600) != 0 || listen(listen_fd, 8) != 0) {
        LOG_ERROR(Service_Companion, "Cannot serve {}: {}", socket_path, strerror(errno));
        close(listen_fd);
        listen_fd = -1;
        unlink(socket_path.c_str());
        return false;
    }
    int pipe_fds[2];
    if (pipe(pipe_fds) != 0) {
        LOG_ERROR(Service_Companion, "pipe: {}", strerror(errno));
        close(listen_fd);
        listen_fd = -1;
        unlink(socket_path.c_str());
        return false;
    }
    wake_read = pipe_fds[0];
    wake_write = pipe_fds[1];
    SetFlags(wake_read);
    SetFlags(wake_write);

    stop_requested = false;
    thread = std::thread([this] { Run(); });
    LOG_INFO(Service_Companion, "Companion channel on {}", socket_path);
    return true;
}

void Bridge::Stop() {
    if (!thread.joinable()) {
        return;
    }
    stop_requested = true;
    Wake();
    thread.join();
    {
        std::scoped_lock lk{mutex};
        for (auto& client : clients) {
            close(client.fd);
        }
        clients.clear();
        client_count = 0;
    }
    close(listen_fd);
    close(wake_read);
    close(wake_write);
    listen_fd = wake_read = wake_write = -1;
    unlink(socket_path.c_str());
}

void Bridge::Wake() {
    if (wake_write >= 0) {
        const char byte = 0;
        [[maybe_unused]] const auto n = write(wake_write, &byte, 1); // full pipe: already woken
    }
}

void Bridge::CloseClient(std::size_t index, const char* reason) {
    LOG_INFO(Service_Companion, "Client {} disconnected ({})", clients[index].serial, reason);
    close(clients[index].fd);
    clients.erase(clients.begin() + static_cast<std::ptrdiff_t>(index));
    client_count = static_cast<u32>(clients.size());
}

void Bridge::AcceptClients() {
    for (;;) {
        const int fd = accept(listen_fd, nullptr, nullptr);
        if (fd < 0) {
            return;
        }
        SetFlags(fd);
        const auto hello = Line(BuildHello());
        std::scoped_lock lk{mutex};
        if (clients.size() >= MaxClients) {
            const auto line = Line(Error("busy", "too many clients")) + "\n";
            [[maybe_unused]] const auto n = send(fd, line.data(), line.size(), SendFlags);
            close(fd);
            LOG_WARNING(Service_Companion, "Refused a client: {} already connected", MaxClients);
            continue;
        }
        Client client{};
        client.fd = fd;
        client.serial = next_client_serial++;
        QueueLocked(client, hello);
        LOG_INFO(Service_Companion, "Client {} connected", client.serial);
        clients.push_back(std::move(client));
        client_count = static_cast<u32>(clients.size());
    }
}

bool Bridge::ReadClient(Client& client) {
    char buf[16384];
    for (;;) {
        const auto n = recv(client.fd, buf, sizeof(buf), 0);
        if (n == 0) {
            return false;
        }
        if (n < 0) {
            return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
        }
        client.in.append(buf, static_cast<std::size_t>(n));
        std::size_t start = 0;
        for (std::size_t nl; (nl = client.in.find('\n', start)) != std::string::npos;
             start = nl + 1) {
            std::string_view line{client.in.data() + start, nl - start};
            if (!line.empty() && line.back() == '\r') {
                line.remove_suffix(1);
            }
            if (!line.empty() && !client.closing) {
                HandleLine(client, line);
            }
        }
        client.in.erase(0, start);
        if (client.in.size() > MaxMessageSize) {
            QueueLocked(client, Line(Error("too_large", "messages are limited to 1 MiB")));
            client.in.clear();
            client.closing = true;
        }
        if (client.closing) {
            return true;
        }
    }
}

bool Bridge::WriteClient(Client& client) {
    while (!client.out.empty()) {
        const auto n = send(client.fd, client.out.data(), client.out.size(), SendFlags);
        if (n < 0) {
            return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
        }
        client.out.erase(0, static_cast<std::size_t>(n));
    }
    return true;
}

void Bridge::Run() {
    std::vector<pollfd> fds;
    std::vector<u64> serials;
    while (!stop_requested) {
        fds.clear();
        serials.clear();
        fds.push_back({wake_read, POLLIN, 0});
        fds.push_back({listen_fd, POLLIN, 0});
        {
            std::scoped_lock lk{mutex};
            // Drop clients that are done: an error was sent or they fell too far behind.
            for (std::size_t i = clients.size(); i-- > 0;) {
                if (clients[i].closing && clients[i].out.empty()) {
                    CloseClient(i, "closed by server");
                }
            }
            for (const auto& client : clients) {
                short events = client.closing ? 0 : POLLIN;
                if (!client.out.empty()) {
                    events |= POLLOUT;
                }
                fds.push_back({client.fd, events, 0});
                serials.push_back(client.serial);
            }
        }
        if (poll(fds.data(), static_cast<nfds_t>(fds.size()), -1) < 0) {
            if (errno == EINTR) {
                continue;
            }
            LOG_ERROR(Service_Companion, "poll: {}", strerror(errno));
            return;
        }
        if (fds[0].revents != 0) {
            char drain[64];
            while (read(wake_read, drain, sizeof(drain)) > 0) {
            }
        }
        if (stop_requested) {
            break;
        }
        if (fds[1].revents & POLLIN) {
            AcceptClients();
        }
        std::scoped_lock lk{mutex};
        for (std::size_t p = 2; p < fds.size(); ++p) {
            const auto revents = fds[p].revents;
            if (revents == 0) {
                continue;
            }
            const auto it = std::find_if(clients.begin(), clients.end(), [&](const Client& c) {
                return c.serial == serials[p - 2];
            });
            if (it == clients.end()) {
                continue;
            }
            const auto index = static_cast<std::size_t>(it - clients.begin());
            bool ok = true;
            if (revents & POLLIN) {
                ok = ReadClient(*it);
            } else if (revents & (POLLHUP | POLLERR | POLLNVAL)) {
                ok = false;
            }
            if (ok && (revents & POLLOUT)) {
                ok = WriteClient(*it);
            }
            if (!ok) {
                CloseClient(index, "connection closed");
            }
        }
    }
}

#endif

} // namespace Service::Companion
