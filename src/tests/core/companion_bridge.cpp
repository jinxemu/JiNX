// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef _WIN32

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>

#include <fmt/format.h>
#include <nlohmann/json.hpp>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "core/hle/service/companion/companion_bridge.h"

using namespace Service::Companion;
using nlohmann::json;

namespace {

// A companion client as the app's service.py is one: a Unix socket, one JSON object per line.
class TestClient {
public:
    explicit TestClient(const std::string& path) {
        fd = socket(AF_UNIX, SOCK_STREAM, 0);
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        std::copy(path.begin(), path.end(), addr.sun_path);
        connected = connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0;
    }
    ~TestClient() {
        close(fd);
    }

    void Send(const std::string& line) {
        const auto data = line + "\n";
        REQUIRE(send(fd, data.data(), data.size(), 0) == static_cast<ssize_t>(data.size()));
    }

    // Next line as JSON, or null after the timeout.
    json Next(int timeout_ms = 2000) {
        for (;;) {
            if (const auto nl = buffer.find('\n'); nl != std::string::npos) {
                auto line = buffer.substr(0, nl);
                buffer.erase(0, nl + 1);
                return json::parse(line);
            }
            pollfd p{fd, POLLIN, 0};
            if (poll(&p, 1, timeout_ms) <= 0) {
                return nullptr;
            }
            char buf[65536];
            const auto n = recv(fd, buf, sizeof(buf), 0);
            if (n <= 0) {
                return nullptr;
            }
            buffer.append(buf, static_cast<std::size_t>(n));
        }
    }

    bool connected = false;

private:
    int fd = -1;
    std::string buffer;
};

std::string TestSocketPath() {
    return (std::filesystem::temp_directory_path() /
            fmt::format("JiNX-cmp-test-{}", getpid()) / "JiNX" / "companion.sock")
        .string();
}

json TestTitle() {
    return {{"id", "0100000000001000"}, {"version", "1.0.0"}, {"build", "0011223344556677"}};
}

template <typename F>
bool WaitFor(F&& condition) {
    for (int i = 0; i < 200; ++i) {
        if (condition()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

std::string Pop(Bridge& bridge) {
    std::string out;
    WaitFor([&] {
        std::size_t needed = 0;
        auto command = bridge.PopCommand(MaxCommandSize, needed);
        if (command) {
            out = *command;
        }
        return command.has_value();
    });
    return out;
}

} // Anonymous namespace

TEST_CASE("Companion: socket is private and says hello", "[core][companion]") {
    const auto path = TestSocketPath();
    Bridge bridge{path, TestTitle};
    REQUIRE(bridge.Start());

    struct stat st {};
    REQUIRE(stat(std::filesystem::path(path).parent_path().c_str(), &st) == 0);
    REQUIRE((st.st_mode & 0777) == 0700);
    REQUIRE(stat(path.c_str(), &st) == 0);
    REQUIRE((st.st_mode & 0777) == 0600);

    TestClient client{path};
    REQUIRE(client.connected);
    const auto hello = client.Next();
    REQUIRE(hello["type"] == "hello");
    REQUIRE(hello["v"] == 1);
    REQUIRE(hello["title"]["id"] == "0100000000001000");
    REQUIRE(hello["module"].is_null());
    REQUIRE(WaitFor([&] { return bridge.ClientCount() == 1; }));

    // Ping is answered by the bridge itself, with or without a module.
    client.Send(R"({"v":1,"type":"ping","t":42})");
    const auto pong = client.Next();
    REQUIRE(pong["type"] == "pong");
    REQUIRE(pong["t"] == 42);

    // A command without a module gets its result at once.
    client.Send(R"({"v":1,"type":"command","id":"c-1","action":"x"})");
    const auto result = client.Next();
    REQUIRE(result["type"] == "result");
    REQUIRE(result["id"] == "c-1");
    REQUIRE(result["reason"] == "no_module");

    client.Send("not json");
    REQUIRE(client.Next()["code"] == "bad_json");

    bridge.Stop();
    REQUIRE(!std::filesystem::exists(path));
    std::filesystem::remove_all(std::filesystem::path(path).parent_path().parent_path());
}

TEST_CASE("Companion: state out, commands in, results back", "[core][companion]") {
    const auto path = TestSocketPath();
    Bridge bridge{path, TestTitle};
    REQUIRE(bridge.Start());

    // No client: state is dropped and nothing piles up.
    REQUIRE(bridge.PushState(R"({"v":1,"type":"state","seq":0})") == PushStatus::Ok);

    bridge.ModuleConnected("test/1", {{"name", "test-module"}, {"version", "0.1.0"}});
    REQUIRE(bridge.HasModule());

    TestClient client{path};
    REQUIRE(client.connected);
    const auto hello = client.Next();
    REQUIRE(hello["schema"] == "test/1");
    REQUIRE(hello["module"]["name"] == "test-module");
    REQUIRE(WaitFor([&] { return bridge.ClientCount() == 1; }));

    // The client's hello reaches the module (its cue to send a full state).
    client.Send(R"({"v":1,"type":"hello","client":"test","schemas":["test/1"]})");
    REQUIRE(json::parse(Pop(bridge))["type"] == "hello");

    // A fake producer: state passes through unchanged, newlines in whitespace removed.
    REQUIRE(bridge.PushState("{\"v\":1,\"type\":\"state\",\"seq\":1,\n\"full\":true,"
                             "\"payload\":{\"a\":\"x\\ny\"}}") == PushStatus::Ok);
    const auto state = client.Next();
    REQUIRE(state["type"] == "state");
    REQUIRE(state["seq"] == 1);
    REQUIRE(state["payload"]["a"] == "x\ny");

    REQUIRE(bridge.PushState("{\"v\":1,") == PushStatus::BadJson);
    REQUIRE(bridge.PushState("[1,2]") == PushStatus::BadJson);
    REQUIRE(bridge.PushState(std::string(MaxMessageSize + 1, ' ')) == PushStatus::TooLarge);

    // A command gets a module-wide id; the result goes back with the client's own id.
    client.Send(R"({"v":1,"type":"command","id":"c-17","basedOn":1,"action":"go","args":{"k":"v"}})");
    const auto command = json::parse(Pop(bridge));
    REQUIRE(command["type"] == "command");
    REQUIRE(command["action"] == "go");
    REQUIRE(command["args"]["k"] == "v");
    REQUIRE(command["id"] != "c-17");

    REQUIRE(bridge.PushMessage(json{{"v", 1}, {"type", "ack"}, {"id", command["id"]}}.dump()) ==
            PushStatus::Ok);
    REQUIRE(client.Next()["id"] == "c-17");
    REQUIRE(bridge.PushMessage(
                json{{"v", 1}, {"type", "result"}, {"id", command["id"]}, {"status", "done"}}.dump()) ==
            PushStatus::Ok);
    const auto result = client.Next();
    REQUIRE(result["type"] == "result");
    REQUIRE(result["id"] == "c-17");
    REQUIRE(result["status"] == "done");

    // The module going away answers commands still in flight, then says so.
    client.Send(R"({"v":1,"type":"command","id":"c-18","action":"go"})");
    Pop(bridge);
    bridge.ModuleDisconnected();
    const auto gone = client.Next();
    REQUIRE(gone["type"] == "result");
    REQUIRE(gone["id"] == "c-18");
    REQUIRE(gone["reason"] == "no_module");
    const auto hello2 = client.Next();
    REQUIRE(hello2["type"] == "hello");
    REQUIRE(hello2["module"].is_null());
    REQUIRE(client.Next()["connected"] == false);

    // A newer protocol version is refused and the connection closed.
    client.Send(R"({"v":2,"type":"hello"})");
    REQUIRE(client.Next()["code"] == "bad_version");
    REQUIRE(WaitFor([&] { return bridge.ClientCount() == 0; }));

    bridge.Stop();
    std::filesystem::remove_all(std::filesystem::path(path).parent_path().parent_path());
}

TEST_CASE("Companion: client limit and a second instance", "[core][companion]") {
    const auto path = TestSocketPath();
    Bridge bridge{path, TestTitle};
    REQUIRE(bridge.Start());

    Bridge second{path, TestTitle};
    REQUIRE(!second.Start()); // the socket is live: never taken over

    std::vector<std::unique_ptr<TestClient>> clients;
    for (std::size_t i = 0; i < MaxClients; ++i) {
        clients.push_back(std::make_unique<TestClient>(path));
        REQUIRE(clients.back()->Next()["type"] == "hello");
    }
    TestClient extra{path};
    REQUIRE(extra.Next()["code"] == "busy");
    REQUIRE(bridge.ClientCount() == MaxClients);

    clients.clear();
    REQUIRE(WaitFor([&] { return bridge.ClientCount() == 0; }));
    bridge.Stop();
    std::filesystem::remove_all(std::filesystem::path(path).parent_path().parent_path());
}

#endif
