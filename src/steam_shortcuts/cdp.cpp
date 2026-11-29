// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "steam_shortcuts/cdp.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <chrono>
#include <random>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0 // macOS: SO_NOSIGPIPE on the socket instead
#endif

namespace Jinx::SteamShortcuts::Cdp {

namespace {

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

int LeftMs(int64_t deadline) {
    const int64_t left = deadline - NowMs();
    return left <= 0 ? 0 : static_cast<int>(left);
}

thread_local const std::atomic_bool* cancel_flag = nullptr;

// poll() on one descriptor until `deadline`, in short slices so that a cancel (CancelScope)
// ends the wait within ~100 ms; a cancel counts as a timeout.
int PollOne(pollfd& p, int64_t deadline) {
    while (true) {
        if (Cancelled()) {
            return 0;
        }
        const int r = poll(&p, 1, std::min(LeftMs(deadline), 100));
        if (r != 0 || LeftMs(deadline) == 0) {
            return r;
        }
    }
}

void RandomBytes(uint8_t* out, size_t n) {
    static thread_local std::random_device rd;
    for (size_t i = 0; i < n; ++i) {
        out[i] = static_cast<uint8_t>(rd() & 0xff);
    }
}

// A non-blocking TCP connection to 127.0.0.1:port, or -1 with `error`.
int ConnectLoopback(int port, int64_t deadline, std::string& error) {
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        error = "no socket";
        return -1;
    }
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
#ifdef SO_NOSIGPIPE
    const int one_nosig = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one_nosig, sizeof one_nosig);
#endif
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0 && errno != EINPROGRESS) {
        error = errno == ECONNREFUSED ? "connection refused" : "connect failed";
        close(fd);
        return -1;
    }
    pollfd p{fd, POLLOUT, 0};
    int err = 0;
    socklen_t len = sizeof err;
    if (PollOne(p, deadline) <= 0) {
        error = "connect timed out";
        close(fd);
        return -1;
    }
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0) {
        error = err == ECONNREFUSED ? "connection refused" : "connect failed";
        close(fd);
        return -1;
    }
    const int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    return fd;
}

bool SendAll(int fd, std::string_view data, int64_t deadline) {
    size_t done = 0;
    while (done < data.size()) {
        const ssize_t n = send(fd, data.data() + done, data.size() - done, MSG_NOSIGNAL);
        if (n > 0) {
            done += static_cast<size_t>(n);
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
            pollfd p{fd, POLLOUT, 0};
            if (PollOne(p, deadline) <= 0) {
                return false;
            }
            continue;
        }
        return false;
    }
    return true;
}

// Appends what the socket has to `buf`; false on timeout or a closed socket.
bool RecvSome(int fd, std::string& buf, int64_t deadline, bool& closed) {
    closed = false;
    while (true) {
        pollfd p{fd, POLLIN, 0};
        const int r = PollOne(p, deadline);
        if (r < 0 && errno == EINTR) {
            continue;
        }
        if (r <= 0) {
            return false;
        }
        char chunk[65536];
        const ssize_t n = recv(fd, chunk, sizeof chunk, 0);
        if (n > 0) {
            buf.append(chunk, static_cast<size_t>(n));
            return true;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
            continue;
        }
        closed = true;
        return false;
    }
}

// Length of the UTF-8 sequence at s[i], 0 when it is not valid UTF-8.
size_t Utf8Length(std::string_view s, size_t i) {
    const auto c = static_cast<uint8_t>(s[i]);
    size_t len = 0;
    uint32_t cp = 0;
    if (c < 0x80) {
        return 1;
    } else if ((c & 0xe0) == 0xc0) {
        len = 2;
        cp = c & 0x1f;
    } else if ((c & 0xf0) == 0xe0) {
        len = 3;
        cp = c & 0x0f;
    } else if ((c & 0xf8) == 0xf0) {
        len = 4;
        cp = c & 0x07;
    } else {
        return 0;
    }
    if (i + len > s.size()) {
        return 0;
    }
    for (size_t k = 1; k < len; ++k) {
        const auto cc = static_cast<uint8_t>(s[i + k]);
        if ((cc & 0xc0) != 0x80) {
            return 0;
        }
        cp = (cp << 6) | (cc & 0x3f);
    }
    const bool overlong = (len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) ||
                          (len == 4 && cp < 0x10000);
    if (overlong || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) {
        return 0;
    }
    return len;
}

} // namespace

CancelScope::CancelScope(const std::atomic_bool* flag) : previous{cancel_flag} {
    cancel_flag = flag;
}

CancelScope::~CancelScope() {
    cancel_flag = previous;
}

bool Cancelled() {
    return cancel_flag != nullptr && cancel_flag->load(std::memory_order_relaxed);
}

std::string Quote(std::string_view text) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(text.size() + 2);
    out += '"';
    for (size_t i = 0; i < text.size();) {
        const auto c = static_cast<uint8_t>(text[i]);
        if (c == '"' || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
            ++i;
        } else if (c == '\n') {
            out += "\\n";
            ++i;
        } else if (c == '\r') {
            out += "\\r";
            ++i;
        } else if (c == '\t') {
            out += "\\t";
            ++i;
        } else if (c < 0x20 || c == 0x7f) {
            out += "\\u00";
            out += kHex[c >> 4];
            out += kHex[c & 0xf];
            ++i;
        } else if (c < 0x80) {
            out += static_cast<char>(c);
            ++i;
        } else {
            const size_t len = Utf8Length(text, i);
            if (len == 0) {
                out += "\\ufffd";
                ++i;
            } else if (len == 3 && c == 0xe2 && static_cast<uint8_t>(text[i + 1]) == 0x80 &&
                       (static_cast<uint8_t>(text[i + 2]) & 0xfe) == 0xa8) {
                // U+2028 / U+2029: line terminators in older JavaScript string literals
                out += static_cast<uint8_t>(text[i + 2]) == 0xa8 ? "\\u2028" : "\\u2029";
                i += 3;
            } else {
                out.append(text.substr(i, len));
                i += len;
            }
        }
    }
    out += '"';
    return out;
}

std::string Base64(std::string_view data) {
    static constexpr char kTable[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 3 <= data.size(); i += 3) {
        const uint32_t v = (uint32_t{static_cast<uint8_t>(data[i])} << 16) |
                           (uint32_t{static_cast<uint8_t>(data[i + 1])} << 8) |
                           uint32_t{static_cast<uint8_t>(data[i + 2])};
        out += kTable[(v >> 18) & 63];
        out += kTable[(v >> 12) & 63];
        out += kTable[(v >> 6) & 63];
        out += kTable[v & 63];
    }
    const size_t rest = data.size() - i;
    if (rest > 0) {
        uint32_t v = uint32_t{static_cast<uint8_t>(data[i])} << 16;
        if (rest == 2) {
            v |= uint32_t{static_cast<uint8_t>(data[i + 1])} << 8;
        }
        out += kTable[(v >> 18) & 63];
        out += kTable[(v >> 12) & 63];
        out += rest == 2 ? kTable[(v >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

std::string EncodeFrame(uint8_t opcode, std::string_view payload, std::array<uint8_t, 4> mask) {
    std::string frame;
    frame.reserve(payload.size() + 14);
    frame += static_cast<char>(0x80 | (opcode & 0x0f));
    const uint64_t n = payload.size();
    if (n < 126) {
        frame += static_cast<char>(0x80 | n);
    } else if (n < 65536) {
        frame += static_cast<char>(0x80 | 126);
        frame += static_cast<char>((n >> 8) & 0xff);
        frame += static_cast<char>(n & 0xff);
    } else {
        frame += static_cast<char>(0x80 | 127);
        for (int i = 7; i >= 0; --i) {
            frame += static_cast<char>((n >> (8 * i)) & 0xff);
        }
    }
    frame.append(reinterpret_cast<const char*>(mask.data()), mask.size());
    for (size_t i = 0; i < payload.size(); ++i) {
        frame += static_cast<char>(static_cast<uint8_t>(payload[i]) ^ mask[i & 3]);
    }
    return frame;
}

std::optional<Frame> DecodeFrame(std::string& buffer, bool& bad) {
    bad = false;
    if (buffer.size() < 2) {
        return std::nullopt;
    }
    const auto b0 = static_cast<uint8_t>(buffer[0]);
    const auto b1 = static_cast<uint8_t>(buffer[1]);
    if (b0 & 0x70) { // no extensions were negotiated
        bad = true;
        return std::nullopt;
    }
    const bool masked = b1 & 0x80;
    uint64_t len = b1 & 0x7f;
    size_t at = 2;
    if (len == 126) {
        if (buffer.size() < 4) {
            return std::nullopt;
        }
        len = (uint64_t{static_cast<uint8_t>(buffer[2])} << 8) | static_cast<uint8_t>(buffer[3]);
        at = 4;
    } else if (len == 127) {
        if (buffer.size() < 10) {
            return std::nullopt;
        }
        len = 0;
        for (int i = 0; i < 8; ++i) {
            len = (len << 8) | static_cast<uint8_t>(buffer[static_cast<size_t>(2 + i)]);
        }
        if (len >> 62) {
            bad = true;
            return std::nullopt;
        }
        at = 10;
    }
    const size_t mask_at = at;
    if (masked) {
        at += 4;
    }
    if (buffer.size() < at || buffer.size() - at < len) {
        return std::nullopt;
    }
    Frame frame;
    frame.fin = b0 & 0x80;
    frame.opcode = b0 & 0x0f;
    frame.payload = buffer.substr(at, static_cast<size_t>(len));
    if (masked) {
        for (size_t i = 0; i < frame.payload.size(); ++i) {
            frame.payload[i] = static_cast<char>(static_cast<uint8_t>(frame.payload[i]) ^
                                                 static_cast<uint8_t>(buffer[mask_at + (i & 3)]));
        }
    }
    buffer.erase(0, at + static_cast<size_t>(len));
    return frame;
}

std::vector<Target> ParseTargets(std::string_view json) {
    std::vector<Target> out;
    const auto doc = Json::Parse(json);
    if (!doc || !doc->IsArray()) {
        return out;
    }
    for (const auto& t : doc->array) {
        Target target;
        target.id = t.StringOr("id");
        target.type = t.StringOr("type");
        target.title = t.StringOr("title");
        target.url = t.StringOr("url");
        // ws://127.0.0.1:8080/devtools/page/<id> -> /devtools/page/<id>
        const std::string ws = t.StringOr("webSocketDebuggerUrl");
        const size_t scheme = ws.find("://");
        const size_t slash = ws.find('/', scheme == std::string::npos ? 0 : scheme + 3);
        if (slash != std::string::npos) {
            target.ws_path = ws.substr(slash);
        }
        out.push_back(std::move(target));
    }
    return out;
}

std::optional<Target> PickSharedContext(const std::vector<Target>& targets) {
    // The titles Steam's shared page has had (Decky Loader's SHARED_CTX_NAMES).
    static constexpr std::string_view kTitles[] = {
        "SharedJSContext", "Steam Shared Context presented by Valve™", "Steam", "SP"};
    for (const auto& t : targets) {
        if (t.ws_path.empty()) {
            continue;
        }
        const bool steam_page =
            t.url.find("https://steamloopback.host/routes/") != std::string::npos ||
            t.url.find("https://steamloopback.host/index.html") != std::string::npos;
        bool shared = false;
        for (const auto title : kTitles) {
            shared = shared || t.title == title;
        }
        if (steam_page && shared) {
            return t;
        }
    }
    return std::nullopt;
}

std::optional<std::string> HttpGet(int port, std::string_view path, int timeout_ms,
                                   std::string& error) {
    const int64_t deadline = NowMs() + timeout_ms;
    const int fd = ConnectLoopback(port, deadline, error);
    if (fd < 0) {
        return std::nullopt;
    }
    std::string req = "GET ";
    req.append(path);
    req += " HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port) +
           "\r\nConnection: close\r\nAccept: application/json\r\n\r\n";
    if (!SendAll(fd, req, deadline)) {
        close(fd);
        error = "request not sent";
        return std::nullopt;
    }
    std::string reply;
    size_t body_at = std::string::npos;
    std::optional<size_t> length;
    while (true) {
        if (body_at == std::string::npos) {
            const size_t end = reply.find("\r\n\r\n");
            if (end != std::string::npos) {
                body_at = end + 4;
                std::string head = reply.substr(0, end);
                for (auto& ch : head) {
                    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                }
                const size_t cl = head.find("\r\ncontent-length:");
                if (cl != std::string::npos) {
                    length = std::strtoull(head.c_str() + cl + 17, nullptr, 10);
                }
                if (head.find("\r\ntransfer-encoding: chunked") != std::string::npos) {
                    close(fd);
                    error = "chunked reply not supported";
                    return std::nullopt;
                }
            }
        }
        if (body_at != std::string::npos && length && reply.size() - body_at >= *length) {
            break;
        }
        bool closed = false;
        if (!RecvSome(fd, reply, deadline, closed)) {
            if (closed && body_at != std::string::npos && !length) {
                break; // body up to the end of the connection
            }
            close(fd);
            error = closed ? "connection closed early" : "reply timed out";
            return std::nullopt;
        }
    }
    close(fd);
    if (reply.compare(0, 9, "HTTP/1.1 ") != 0 && reply.compare(0, 9, "HTTP/1.0 ") != 0) {
        error = "not an HTTP reply";
        return std::nullopt;
    }
    const int status = std::atoi(reply.c_str() + 9);
    if (status != 200) {
        error = "HTTP status " + std::to_string(status);
        return std::nullopt;
    }
    std::string body = reply.substr(body_at);
    if (length && body.size() > *length) {
        body.resize(*length);
    }
    return body;
}

Client::~Client() {
    Close();
}

void Client::Close() {
    if (fd >= 0) {
        close(fd);
    }
    fd = -1;
    in.clear();
    partial.clear();
}

bool Client::Connect(int port, std::string_view ws_path, int timeout_ms) {
    Close();
    const int64_t deadline = NowMs() + timeout_ms;
    std::string error;
    const int sock = ConnectLoopback(port, deadline, error);
    if (sock < 0) {
        return false;
    }
    uint8_t key[16];
    RandomBytes(key, sizeof key);
    std::string req = "GET ";
    req.append(ws_path);
    req += " HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port) +
           "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " +
           Base64(std::string_view(reinterpret_cast<const char*>(key), sizeof key)) +
           "\r\nSec-WebSocket-Version: 13\r\n\r\n";
    if (!SendAll(sock, req, deadline)) {
        close(sock);
        return false;
    }
    std::string head;
    size_t end = std::string::npos;
    while ((end = head.find("\r\n\r\n")) == std::string::npos) {
        bool closed = false;
        if (!RecvSome(sock, head, deadline, closed) || head.size() > 65536) {
            close(sock);
            return false;
        }
    }
    if (head.compare(0, 12, "HTTP/1.1 101") != 0) {
        close(sock);
        return false;
    }
    fd = sock;
    in = head.substr(end + 4);
    partial.clear();
    return true;
}

bool Client::SendFrame(uint8_t opcode, std::string_view payload, int timeout_ms) {
    if (fd < 0) {
        return false;
    }
    std::array<uint8_t, 4> mask;
    RandomBytes(mask.data(), mask.size());
    if (!SendAll(fd, EncodeFrame(opcode, payload, mask), NowMs() + timeout_ms)) {
        Close();
        return false;
    }
    return true;
}

std::optional<std::string> Client::ReadMessage(int64_t deadline_ms, std::string& error) {
    while (fd >= 0) {
        bool bad = false;
        while (auto frame = DecodeFrame(in, bad)) {
            switch (frame->opcode) {
            case 0x8: // close
                Close();
                error = "Steam closed the DevTools connection";
                return std::nullopt;
            case 0x9: // ping
                SendFrame(0xA, frame->payload, 1000);
                break;
            case 0xA: // pong
                break;
            case 0x0:
            case 0x1:
            case 0x2:
                partial += frame->payload;
                if (frame->fin) {
                    std::string msg;
                    msg.swap(partial);
                    return msg;
                }
                break;
            default:
                break;
            }
        }
        if (bad) {
            Close();
            error = "bad WebSocket frame";
            return std::nullopt;
        }
        bool closed = false;
        if (!RecvSome(fd, in, deadline_ms, closed)) {
            if (closed) {
                Close();
                error = "Steam closed the DevTools connection";
            } else {
                error = "timed out waiting for Steam";
            }
            return std::nullopt;
        }
    }
    error = "not connected";
    return std::nullopt;
}

Client::Result Client::Evaluate(std::string_view expression, int timeout_ms) {
    Result result;
    const int64_t deadline = NowMs() + timeout_ms;
    if (fd < 0) {
        result.error = "not connected";
        return result;
    }
    const int64_t id = next_id++;
    std::string request = "{\"id\":" + std::to_string(id) +
                          ",\"method\":\"Runtime.evaluate\",\"params\":{\"expression\":";
    request += Quote(expression);
    request += ",\"awaitPromise\":true,\"returnByValue\":true,\"userGesture\":false}}";
    if (!SendFrame(0x1, request, timeout_ms)) {
        result.error = "could not send to Steam";
        return result;
    }
    result.sent = true;
    while (true) {
        auto msg = ReadMessage(deadline, result.error);
        if (!msg) {
            return result;
        }
        auto doc = Json::Parse(*msg);
        if (!doc || !doc->IsObject()) {
            continue;
        }
        const Json::Value* reply_id = doc->Find("id");
        if (!reply_id || reply_id->type != Json::Value::Type::Number ||
            static_cast<int64_t>(reply_id->number) != id) {
            continue; // an event, or a late reply to an earlier call
        }
        if (const Json::Value* err = doc->Find("error")) {
            result.error = "DevTools error: " + err->StringOr("message", "unknown");
            return result;
        }
        const Json::Value* outer = doc->Find("result");
        if (!outer) {
            result.error = "DevTools reply without a result";
            return result;
        }
        if (const Json::Value* exc = outer->Find("exceptionDetails")) {
            std::string text;
            if (const Json::Value* e = exc->Find("exception")) {
                text = e->StringOr("description", e->Find("value") && e->Find("value")->IsString()
                                                      ? e->Find("value")->string
                                                      : std::string{});
            }
            if (text.empty()) {
                text = exc->StringOr("text", "JavaScript error");
            }
            // "Error: message\n    at ..." -> the first line
            if (const size_t nl = text.find('\n'); nl != std::string::npos) {
                text.resize(nl);
            }
            result.error = text;
            return result;
        }
        const Json::Value* inner = outer->Find("result");
        if (!inner) {
            result.error = "DevTools reply without a value";
            return result;
        }
        const Json::Value* value = inner->Find("value");
        result.value = value ? *value : Json::Value{};
        return result;
    }
}

} // namespace Jinx::SteamShortcuts::Cdp
