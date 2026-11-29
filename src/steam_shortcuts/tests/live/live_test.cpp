// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Tests of the live writer that need no Steam: WebSocket framing, string quoting, the scripts,
// and a whole call against a fake DevTools server on 127.0.0.1.

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

#include "steam_shortcuts/cdp.h"
#include "steam_shortcuts/live_backend.h"

using namespace Jinx::SteamShortcuts;

namespace {

int failures = 0;

void Check(bool ok, const char* what, int line) {
    if (!ok) {
        std::fprintf(stderr, "FAIL line %d: %s\n", line, what);
        ++failures;
    }
}
#define CHECK(x) Check((x), #x, __LINE__)

void TestQuote() {
    CHECK(Cdp::Quote("abc") == "\"abc\"");
    CHECK(Cdp::Quote("a\"b\\c") == "\"a\\\"b\\\\c\"");
    CHECK(Cdp::Quote("\n\r\t\x01\x7f") == "\"\\n\\r\\t\\u0001\\u007f\"");
    CHECK(Cdp::Quote("\");alert(1);(\"") == "\"\\\");alert(1);(\\\"\"");
    CHECK(Cdp::Quote("</script>") == "\"</script>\"");
    // UTF-8 stays, U+2028/9 are escaped, broken bytes become U+FFFD
    CHECK(Cdp::Quote("Pok\xc3\xa9mon \xe2\x84\xa2") == "\"Pok\xc3\xa9mon \xe2\x84\xa2\"");
    CHECK(Cdp::Quote("a\xe2\x80\xa8" "b\xe2\x80\xa9") == "\"a\\u2028b\\u2029\"");
    CHECK(Cdp::Quote("x\xff" "y") == "\"x\\ufffdy\"");
    CHECK(Cdp::Quote("\xc0\xaf") == "\"\\ufffd\\ufffd\""); // overlong
    CHECK(Cdp::Quote("\xed\xa0\x80").find("\\ufffd") != std::string::npos); // surrogate
    CHECK(Cdp::Quote("\xf0\x9f\x8e\xae") == "\"\xf0\x9f\x8e\xae\"");
    // Round trip through the JSON parser
    const std::string nasty = "Zelda: \"Tears\" \\ \n\t\xe2\x80\xa8 \xc3\xa9 `${x}`";
    const auto parsed = Json::Parse(Cdp::Quote(nasty));
    CHECK(parsed && parsed->IsString() && parsed->string == nasty);
}

void TestBase64() {
    CHECK(Cdp::Base64("") == "");
    CHECK(Cdp::Base64("f") == "Zg==");
    CHECK(Cdp::Base64("fo") == "Zm8=");
    CHECK(Cdp::Base64("foo") == "Zm9v");
    CHECK(Cdp::Base64("foobar") == "Zm9vYmFy");
    CHECK(Cdp::Base64(std::string("\x89PNG\r\n\x1a\n", 8)) == "iVBORw0KGgo=");
}

void TestFrames() {
    const std::array<uint8_t, 4> mask{0x37, 0xfa, 0x21, 0x3d};
    // RFC 6455 5.7: a masked "Hello"
    const std::string hello = Cdp::EncodeFrame(0x1, "Hello", mask);
    CHECK(hello == std::string("\x81\x85\x37\xfa\x21\x3d\x7f\x9f\x4d\x51\x58", 11));
    std::string buf = hello;
    bool bad = false;
    auto f = Cdp::DecodeFrame(buf, bad);
    CHECK(f && f->fin && f->opcode == 1 && f->payload == "Hello" && buf.empty() && !bad);

    // Unmasked server frame, then an incomplete one
    buf = std::string("\x81\x05Hello\x81\x05Hel", 12);
    f = Cdp::DecodeFrame(buf, bad);
    CHECK(f && f->payload == "Hello");
    f = Cdp::DecodeFrame(buf, bad);
    CHECK(!f && !bad && buf.size() == 5);

    // 16-bit and 64-bit lengths
    for (size_t n : {125u, 126u, 65535u, 65536u, 300000u}) {
        std::string payload(n, 'x');
        payload[n / 2] = 'y';
        std::string enc = Cdp::EncodeFrame(0x2, payload, mask);
        const size_t head = n < 126 ? 6 : n < 65536 ? 8 : 14;
        CHECK(enc.size() == n + head);
        std::string partial = enc.substr(0, enc.size() - 1);
        CHECK(!Cdp::DecodeFrame(partial, bad) && !bad);
        f = Cdp::DecodeFrame(enc, bad);
        CHECK(f && f->opcode == 2 && f->payload == payload && enc.empty());
    }

    // Fragments: FIN clear on the first
    buf = std::string("\x01\x03" "abc" "\x80\x02" "de", 9);
    f = Cdp::DecodeFrame(buf, bad);
    CHECK(f && !f->fin && f->opcode == 1 && f->payload == "abc");
    f = Cdp::DecodeFrame(buf, bad);
    CHECK(f && f->fin && f->opcode == 0 && f->payload == "de");

    // Reserved bits set: bad
    buf = std::string("\xc1\x01x", 3);
    f = Cdp::DecodeFrame(buf, bad);
    CHECK(!f && bad);
}

void TestTargets() {
    const char* json = R"([
      {"id":"A","type":"page","title":"Steam Big Picture Mode","url":"https://steamloopback.host/routes/library",
       "webSocketDebuggerUrl":"ws://127.0.0.1:8080/devtools/page/A"},
      {"id":"B","type":"page","title":"SharedJSContext","url":"https://steamloopback.host/routes/",
       "webSocketDebuggerUrl":"ws://127.0.0.1:8080/devtools/page/B"}])";
    const auto targets = Cdp::ParseTargets(json);
    CHECK(targets.size() == 2);
    const auto t = Cdp::PickSharedContext(targets);
    CHECK(t && t->id == "B" && t->ws_path == "/devtools/page/B");
    CHECK(Cdp::ParseTargets("{}").empty());
    CHECK(!Cdp::PickSharedContext(Cdp::ParseTargets(R"([{"title":"SharedJSContext","url":"https://example.com/"}])")));
}

void TestScripts() {
    CHECK(LiveScripts::AssetType(ArtKind::Grid) == 0);
    CHECK(LiveScripts::AssetType(ArtKind::Hero) == 1);
    CHECK(LiveScripts::AssetType(ArtKind::Logo) == 2);
    CHECK(LiveScripts::AssetType(ArtKind::Wide) == 3);
    CHECK(LiveScripts::AssetType(ArtKind::Icon) == -1);

    CHECK(LiveScripts::QuotePath("/a b/x") == "\"/a b/x\"");
    CHECK(LiveScripts::QuotePath("\"/a\"") == "\"/a\"");
    CHECK(LiveScripts::UnquotePath("\"/a b\"") == "/a b");
    CHECK(LiveScripts::UnquotePath("/a") == "/a");

    Shortcut s;
    s.name = "Evil\"); SteamClient.Apps.RemoveShortcut(1); (\"";
    s.exe = "\"/home/u/Applications/JiNX.AppImage\"";
    s.start_dir = "/home/u";
    s.launch_options = "-g \"/games/Zelda's \\ game.nsp\"";
    const std::string add = LiveScripts::Add(s);
    CHECK(add.find("const name = " + Cdp::Quote(s.name) + ";") != std::string::npos);
    CHECK(add.find("const exe = \"/home/u/Applications/JiNX.AppImage\";") != std::string::npos);
    CHECK(add.find("const opts = " + Cdp::Quote(s.launch_options) + ";") != std::string::npos);
    CHECK(add.find("RemoveShortcut(1); (\"") == std::string::npos); // only escaped form inside

    const std::string ren = LiveScripts::Call("SetShortcutName", 2147483649u, "A\nB");
    CHECK(ren.find("await A[\"SetShortcutName\"](2147483649, \"A\\nB\");") != std::string::npos);
    CHECK(LiveScripts::Remove(3000000000u).find("RemoveShortcut(3000000000)") != std::string::npos);
    const std::string apply = LiveScripts::ArtApply("tok", 7, 3);
    CHECK(apply.find("SetCustomArtworkForApp(7, parts.join(\"\"), \"png\", 3)") != std::string::npos);
    CHECK(apply.find("SetCustomLogoPositionForApp") == std::string::npos);
    const std::string logo = LiveScripts::ArtApply("tok", 7, LiveScripts::AssetType(ArtKind::Logo));
    CHECK(logo.find("SetCustomLogoPositionForApp(appid, JSON.stringify({ nVersion: 1, logoPosition:") !=
          std::string::npos);
    CHECK(logo.find("pinnedPosition: \"BottomLeft\", nWidthPct: 50, nHeightPct: 50") != std::string::npos);
    CHECK(LiveScripts::ArtChunk("tok", "QUJD", true).find("s[\"tok\"] = [];") != std::string::npos);
    CHECK(LiveScripts::ArtChunk("tok", "QUJD", false).find("s[\"tok\"] = [];") == std::string::npos);
    CHECK(LiveScripts::List(5000).find("1073741824") != std::string::npos);
    CHECK(LiveScripts::List(5000).find("appStore.m_mapApps") != std::string::npos);
    CHECK(LiveScripts::List(5000).find("Steam gives no complete list of shortcuts") != std::string::npos);

    const auto value = Json::Parse(R"([
      {"appid":2147483649,"name":"Game","exe":"\"/x/JiNX.AppImage\"","start_dir":"\"/x\"",
       "launch_options":"-g a","details":true},
      {"appid":4294967295,"name":"No details","details":false},
      {"appid":0,"name":"skipped"}])");
    size_t missing = 0;
    const auto list = value ? LiveScripts::ParseList(*value, missing) : std::nullopt;
    CHECK(list && list->size() == 2 && missing == 1);
    if (list && list->size() == 2) {
        CHECK((*list)[0].appid == 2147483649u && (*list)[0].exe == "/x/JiNX.AppImage" &&
              (*list)[0].start_dir == "/x" && (*list)[0].launch_options == "-g a");
        CHECK((*list)[0].details_known);
        CHECK((*list)[1].appid == 4294967295u && (*list)[1].exe.empty());
        CHECK(!(*list)[1].details_known);
    }
    CHECK(!LiveScripts::ParseList(Json::Value::MakeObject(), missing));

    CHECK(LiveScripts::CurrentUser().find("m_CurrentUser") != std::string::npos);
    CHECK(LiveScripts::ParseCurrentUser(Json::Value::MakeString("76561197960287930")) == 22202u);
    CHECK(!LiveScripts::ParseCurrentUser(Json::Value::MakeString("22202")));
    CHECK(!LiveScripts::ParseCurrentUser(Json::Value::MakeString("7656119796028793x")));
    CHECK(!LiveScripts::ParseCurrentUser(Json::Value::MakeNumber(76561197960287930.0)));

    // The collection: name quoted, appids as numbers, the static pattern
    const std::string evil = "Nintendo \"Switch\"\n</script>";
    const std::string ens = LiveScripts::EnsureCollection(evil, {2147483649u, 4294967295u}, {2147483650u}, 3000);
    CHECK(ens.find("const name = " + Cdp::Quote(evil) + ";") != std::string::npos);
    CHECK(ens.find("const want = [2147483649, 4294967295];") != std::string::npos);
    CHECK(ens.find("const drop = [2147483650];") != std::string::npos);
    CHECK(ens.find("const wait = 3000;") != std::string::npos);
    CHECK(ens.find("cs.NewUnsavedCollection(name, undefined, ready.map(overview))") != std::string::npos);
    CHECK(ens.find("cs.GetUserCollectionsByName(name)") != std::string::npos);
    CHECK(ens.find("dd.AddApps(") != std::string::npos && ens.find("dd.RemoveApps(") != std::string::npos);
    CHECK(ens.find("await c.Save();") != std::string::npos);
    CHECK(ens.find("Nintendo \"Switch\"\n") == std::string::npos); // only the escaped form
    CHECK(LiveScripts::EnsureCollection("N", {}, {}, -5).find("const want = [];") != std::string::npos);
    CHECK(LiveScripts::EnsureCollection("N", {}, {}, -5).find("const wait = 0;") != std::string::npos);
    const std::string find = LiveScripts::FindCollection("Nintendo Switch");
    CHECK(find.find("const name = \"Nintendo Switch\";") != std::string::npos);
    CHECK(find.find("NewUnsavedCollection(name") == std::string::npos); // read-only
    CHECK(find.find("Save(") == std::string::npos && find.find("AddApps") == std::string::npos);

    std::string reason;
    auto done = Json::Parse(R"({"id":"uc-1","created":true,"added":2,"removed":0,"missing":[]})");
    CHECK(done && LiveScripts::ParseEnsureCollection(*done, reason) && reason.empty());
    auto late = Json::Parse(R"({"id":"uc-1","created":false,"added":0,"removed":0,"missing":[2147483649]})");
    CHECK(late && !LiveScripts::ParseEnsureCollection(*late, reason));
    CHECK(reason == "1 shortcut is not in it yet (Steam had no app overview for it in time); the next sync adds it");
    CHECK(!LiveScripts::ParseEnsureCollection(Json::Value::MakeBool(true), reason));
}

// A fake DevTools server: answers GET /json, then upgrades one WebSocket and answers each
// Runtime.evaluate with `reply(expression)` as the value (a JSON text).
class FakeSteam {
public:
    explicit FakeSteam(std::string (*reply_)(const std::string&)) : reply(reply_) {
        listen_fd = socket(AF_INET, SOCK_STREAM, 0);
        int one = 1;
        setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(listen_fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr);
        socklen_t len = sizeof addr;
        getsockname(listen_fd, reinterpret_cast<sockaddr*>(&addr), &len);
        port = ntohs(addr.sin_port);
        listen(listen_fd, 4);
        thread = std::thread([this] { Serve(); });
    }
    ~FakeSteam() {
        shutdown(listen_fd, SHUT_RDWR);
        close(listen_fd);
        thread.join();
    }
    int port{};
    int calls = 0;

private:
    static std::string ReadHead(int fd) {
        std::string head;
        char c;
        while (head.find("\r\n\r\n") == std::string::npos && recv(fd, &c, 1, 0) == 1) {
            head += c;
        }
        return head;
    }
    void Serve() {
        // 1: /json
        int fd = accept(listen_fd, nullptr, nullptr);
        if (fd < 0) {
            return;
        }
        ReadHead(fd);
        const std::string body =
            "[{\"id\":\"X\",\"type\":\"page\",\"title\":\"SharedJSContext\","
            "\"url\":\"https://steamloopback.host/routes/\",\"webSocketDebuggerUrl\":\"ws://127.0.0.1:" +
            std::to_string(port) + "/devtools/page/X\"}]";
        const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                                 std::to_string(body.size()) + "\r\n\r\n" + body;
        send(fd, resp.data(), resp.size(), 0);
        close(fd);
        // 2: the WebSocket
        fd = accept(listen_fd, nullptr, nullptr);
        if (fd < 0) {
            return;
        }
        const std::string head = ReadHead(fd);
        if (head.find("GET /devtools/page/X ") != 0) {
            close(fd);
            return;
        }
        const std::string up = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                               "Connection: Upgrade\r\nSec-WebSocket-Accept: x\r\n\r\n";
        send(fd, up.data(), up.size(), 0);
        std::string in;
        char buf[65536];
        while (true) {
            bool bad = false;
            auto frame = Cdp::DecodeFrame(in, bad);
            if (!frame) {
                const ssize_t n = recv(fd, buf, sizeof buf, 0);
                if (n <= 0 || bad) {
                    break;
                }
                in.append(buf, static_cast<size_t>(n));
                continue;
            }
            const auto req = Json::Parse(frame->payload);
            if (!req) {
                break;
            }
            ++calls;
            const double id = req->NumberOr("id");
            const std::string expr = req->Find("params")->StringOr("expression");
            // An unrelated event first, then the reply in an unmasked frame (16-bit length)
            const std::string event = "{\"method\":\"Runtime.consoleAPICalled\",\"params\":{}}";
            const std::string value = reply(expr);
            const std::string msg = value.rfind("THROW:", 0) == 0
                                  ? "{\"id\":" + std::to_string(static_cast<long long>(id)) +
                                        ",\"result\":{\"result\":{\"type\":\"object\"},\"exceptionDetails\":"
                                        "{\"text\":\"Uncaught\",\"exception\":{\"description\":" +
                                        Cdp::Quote(value.substr(6) + "\n    at <anonymous>:1:1") + "}}}}"
                                  : "{\"id\":" + std::to_string(static_cast<long long>(id)) +
                                        ",\"result\":{\"result\":{\"type\":\"x\",\"value\":" + value + "}}}";
            for (const std::string* m : {&event, &msg}) {
                std::string out;
                out += '\x81';
                if (m->size() < 126) {
                    out += static_cast<char>(m->size());
                } else {
                    out += static_cast<char>(126);
                    out += static_cast<char>((m->size() >> 8) & 0xff);
                    out += static_cast<char>(m->size() & 0xff);
                }
                out += *m;
                send(fd, out.data(), out.size(), 0);
            }
        }
        close(fd);
    }

    std::string (*reply)(const std::string&);
    int listen_fd = -1;
    std::thread thread;
};

std::string FakeReply(const std::string& expr) {
    if (expr.find("NewUnsavedCollection(name, undefined") != std::string::npos) {
        if (expr.find("const want = [2147483651];") != std::string::npos) {
            return R"({"id":"srm-TmludGVuZG8gU3dpdGNo","created":false,"added":0,"removed":0,"missing":[2147483651]})";
        }
        return expr.find("const want = [2147483649, 2147483650];") != std::string::npos &&
                       expr.find("const drop = [2147483652];") != std::string::npos
                   ? R"({"id":"uc-x","created":true,"added":2,"removed":1,"missing":[]})"
                   : "THROW:Error: unexpected collection call";
    }
    if (expr.find("GetUserCollectionsByName") != std::string::npos) {
        return R"({"id":"srm-TmludGVuZG8gU3dpdGNo","name":"Nintendo Switch","apps":7,"dynamic":false})";
    }
    if (expr.find("AddShortcut(name, exe, dir, opts)") != std::string::npos) {
        return "2147483650";
    }
    if (expr.find("collectionStore") != std::string::npos) {
        std::string list = "[";
        for (int i = 0; i < 40; ++i) { // > 125 bytes: 16-bit length frame
            list += std::string(i ? "," : "") + "{\"appid\":" + std::to_string(2147483648u + i) +
                    ",\"name\":\"Game " + std::to_string(i) +
                    "\",\"exe\":\"\\\"/x/JiNX.AppImage\\\"\",\"details\":true}";
        }
        return list + "]";
    }
    if (expr.find("RemoveShortcut(5)") != std::string::npos) {
        return "THROW:Error: SteamClient.Apps.RemoveShortcut is missing";
    }
    return "true";
}

void TestFakeSteam() {
    FakeSteam steam(FakeReply);
    LiveOptions opt;
    opt.port = steam.port;
    opt.call_timeout_ms = 3000;
    opt.art_chunk = 16;
    LiveBackend live(opt);
    const auto list = live.List();
    CHECK(list && list->size() == 40 && (*list)[3].name == "Game 3" &&
          (*list)[3].exe == "/x/JiNX.AppImage");
    Shortcut s;
    s.name = "Test";
    s.exe = "/bin/true";
    const auto appid = live.Add(s);
    CHECK(appid && *appid == 2147483650u);
    CHECK(live.Rename(2147483650u, "Renamed"));
    CHECK(!live.Remove(5));
    CHECK(live.LastError() == "Error: SteamClient.Apps.RemoveShortcut is missing");
    CHECK(live.Remove(6) && live.LastError().empty());
    // Art in 16-byte chunks: a 40-byte PNG-like file is 56 base64 bytes = 4 chunks + apply
    const char* png_path = "live_test_art.png";
    if (FILE* f = std::fopen(png_path, "wb")) {
        std::fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
        std::fwrite("0123456789abcdef0123456789abcdef", 1, 32, f);
        std::fclose(f);
    }
    const int before = steam.calls;
    CHECK(live.SetArt(2147483650u, ArtKind::Hero, png_path));
    CHECK(steam.calls - before == 5);
    CHECK(!live.SetArt(2147483650u, ArtKind::Hero, "/nonexistent.png"));
    std::remove(png_path);

    std::string reason;
    CHECK(live.EnsureCollection("Nintendo Switch", {2147483649u, 2147483650u}, {2147483652u}, reason));
    CHECK(reason.empty());
    CHECK(!live.EnsureCollection("Nintendo Switch", {2147483651u}, {}, reason));
    CHECK(reason.find("1 shortcut is not in it yet") == 0);
    CHECK(!live.EnsureCollection("Nintendo Switch", {1u}, {}, reason));
    CHECK(reason == "Error: unexpected collection call");
    const auto info = live.FindCollection("Nintendo Switch");
    CHECK(info && info->id == "srm-TmludGVuZG8gU3dpdGNo" && info->apps == 7 && !info->dynamic);
}

void TestNoSteam() {
    // A port nobody listens on: a clean failure with a reason, quickly
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr);
    socklen_t len = sizeof addr;
    getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len);
    const int free_port = ntohs(addr.sin_port);
    close(fd);
    LiveOptions opt;
    opt.port = free_port;
    opt.connect_timeout_ms = 1000;
    LiveBackend live(opt);
    CHECK(!live.List());
    CHECK(!live.LastError().empty());
    std::printf("no Steam: %s\n", live.LastError().c_str());
    CHECK(!live.Add(Shortcut{0, "x", "/bin/true", "", "", "", {}}));
}

void TestCancel() {
    // A port that takes the connection but never answers: a cancel ends the wait at once
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr);
    listen(fd, 4);
    socklen_t len = sizeof addr;
    getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len);
    std::atomic_bool cancel{false};
    LiveOptions opt;
    opt.port = ntohs(addr.sin_port);
    opt.connect_timeout_ms = 20000;
    opt.cancel = &cancel;
    LiveBackend live(opt);
    std::thread stopper([&cancel] {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        cancel = true;
    });
    const auto start = std::chrono::steady_clock::now();
    CHECK(!live.List());
    const auto took = std::chrono::steady_clock::now() - start;
    stopper.join();
    CHECK(took < std::chrono::seconds(2));
    CHECK(live.LastError() == "cancelled");
    CHECK(!live.Rename(2147483649u, "x")); // stays cancelled
    close(fd);
}

} // namespace

int main() {
    TestQuote();
    TestBase64();
    TestFrames();
    TestTargets();
    TestScripts();
    TestFakeSteam();
    TestNoSteam();
    TestCancel();
    if (failures) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("steam_shortcuts live tests: all passed\n");
    return 0;
}
