// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <system_error>

#include "common/steam_account.h"

namespace Common::Steam {

namespace fs = std::filesystem;

namespace {

// Fixed namespace for JiNX profile UUIDs (randomly generated once; never change it, or every
// account gets a new profile).
constexpr std::array<u8, 16> JinxProfileNamespace{0x33, 0xb8, 0x11, 0x29, 0x54, 0x67, 0x43, 0x86,
                                                   0xb3, 0xbb, 0x89, 0x96, 0x58, 0x36, 0x9d, 0xe0};

// Minimal SHA-1 (FIPS 180-4), only for UUIDv5.
class Sha1 {
public:
    void Update(const u8* data, std::size_t len) {
        for (std::size_t i = 0; i < len; ++i) {
            block[block_len++] = data[i];
            if (block_len == 64) {
                Transform();
                block_len = 0;
            }
        }
        total_len += len;
    }

    std::array<u8, 20> Final() {
        const u64 bit_len = total_len * 8;
        const u8 pad = 0x80;
        Update(&pad, 1);
        const u8 zero = 0;
        while (block_len != 56) {
            Update(&zero, 1);
        }
        for (int i = 7; i >= 0; --i) {
            const u8 b = static_cast<u8>(bit_len >> (i * 8));
            Update(&b, 1);
        }
        std::array<u8, 20> out{};
        for (std::size_t i = 0; i < 5; ++i) {
            out[i * 4 + 0] = static_cast<u8>(h[i] >> 24);
            out[i * 4 + 1] = static_cast<u8>(h[i] >> 16);
            out[i * 4 + 2] = static_cast<u8>(h[i] >> 8);
            out[i * 4 + 3] = static_cast<u8>(h[i]);
        }
        return out;
    }

private:
    static u32 Rol(u32 v, int n) {
        return (v << n) | (v >> (32 - n));
    }

    void Transform() {
        u32 w[80];
        for (int i = 0; i < 16; ++i) {
            w[i] = (u32{block[i * 4]} << 24) | (u32{block[i * 4 + 1]} << 16) |
                   (u32{block[i * 4 + 2]} << 8) | u32{block[i * 4 + 3]};
        }
        for (int i = 16; i < 80; ++i) {
            w[i] = Rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        }
        u32 a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i) {
            u32 f, k;
            if (i < 20) {
                f = (b & c) | (~b & d);
                k = 0x5A827999;
            } else if (i < 40) {
                f = b ^ c ^ d;
                k = 0x6ED9EBA1;
            } else if (i < 60) {
                f = (b & c) | (b & d) | (c & d);
                k = 0x8F1BBCDC;
            } else {
                f = b ^ c ^ d;
                k = 0xCA62C1D6;
            }
            const u32 t = Rol(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = Rol(b, 30);
            b = a;
            a = t;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
    }

    u32 h[5]{0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    u8 block[64]{};
    std::size_t block_len{};
    u64 total_len{};
};

// Valve KeyValues text tokenizer: quoted strings (with \" \\ \n \t escapes), bare words,
// braces and // comments.
class VdfLexer {
public:
    enum class Kind { String, Open, Close, End };

    explicit VdfLexer(std::string_view text_) : text{text_} {}

    Kind Next(std::string& out) {
        SkipSpaceAndComments();
        if (pos >= text.size()) {
            return Kind::End;
        }
        const char c = text[pos];
        if (c == '{') {
            ++pos;
            return Kind::Open;
        }
        if (c == '}') {
            ++pos;
            return Kind::Close;
        }
        out.clear();
        if (c == '"') {
            ++pos;
            while (pos < text.size() && text[pos] != '"') {
                char ch = text[pos++];
                if (ch == '\\' && pos < text.size()) {
                    const char esc = text[pos++];
                    ch = esc == 'n' ? '\n' : esc == 't' ? '\t' : esc;
                }
                out.push_back(ch);
            }
            ++pos; // closing quote (or past the end)
            return Kind::String;
        }
        while (pos < text.size() && !std::isspace(static_cast<unsigned char>(text[pos])) &&
               text[pos] != '{' && text[pos] != '}' && text[pos] != '"') {
            out.push_back(text[pos++]);
        }
        return Kind::String;
    }

private:
    void SkipSpaceAndComments() {
        while (pos < text.size()) {
            if (std::isspace(static_cast<unsigned char>(text[pos]))) {
                ++pos;
            } else if (text.compare(pos, 2, "//") == 0) {
                while (pos < text.size() && text[pos] != '\n') {
                    ++pos;
                }
            } else {
                break;
            }
        }
    }

    std::string_view text;
    std::size_t pos{};
};

bool EqualsNoCase(std::string_view a, std::string_view b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) ==
                      std::tolower(static_cast<unsigned char>(y));
           });
}

std::optional<u64> ParseU64(std::string_view s) {
    if (s.empty() || s.size() > 20) {
        return std::nullopt;
    }
    u64 v = 0;
    for (const char c : s) {
        if (c < '0' || c > '9') {
            return std::nullopt;
        }
        v = v * 10 + static_cast<u64>(c - '0');
    }
    return v;
}

std::string ReadFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return {};
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

} // namespace

fs::path LaunchAccount::AvatarPath() const {
    return steam_root / "config" / "avatarcache" / (std::to_string(steam_id) + ".png");
}

std::optional<std::string> ProcessEnv(const char* name) {
    const char* v = std::getenv(name);
    if (v == nullptr) {
        return std::nullopt;
    }
    return std::string{v};
}

std::vector<LoginUser> ParseLoginUsersVdf(std::string_view text) {
    std::vector<LoginUser> users;
    VdfLexer lex{text};
    std::string tok;

    // Root: "users" { "<steamid>" { "Key" "Value" ... } ... }
    if (lex.Next(tok) != VdfLexer::Kind::String || lex.Next(tok) != VdfLexer::Kind::Open) {
        return users;
    }
    for (;;) {
        auto kind = lex.Next(tok);
        if (kind != VdfLexer::Kind::String) {
            break; // closing brace of "users", end or garbage
        }
        const auto id = ParseU64(tok);
        kind = lex.Next(tok);
        if (kind == VdfLexer::Kind::String) {
            continue; // a plain key/value at user level; ignore
        }
        if (kind != VdfLexer::Kind::Open) {
            break;
        }
        LoginUser user{};
        int depth = 1;
        while (depth > 0) {
            std::string key;
            kind = lex.Next(key);
            if (kind == VdfLexer::Kind::End) {
                return users;
            }
            if (kind == VdfLexer::Kind::Close) {
                --depth;
                continue;
            }
            if (kind == VdfLexer::Kind::Open) {
                ++depth;
                continue;
            }
            std::string value;
            kind = lex.Next(value);
            if (kind == VdfLexer::Kind::Open) {
                ++depth; // nested block; its contents are skipped
                continue;
            }
            if (kind != VdfLexer::Kind::String) {
                return users;
            }
            if (depth != 1) {
                continue;
            }
            if (EqualsNoCase(key, "AccountName")) {
                user.account_name = value;
            } else if (EqualsNoCase(key, "PersonaName")) {
                user.persona_name = value;
            } else if (EqualsNoCase(key, "MostRecent")) {
                user.most_recent = value == "1";
            } else if (EqualsNoCase(key, "Timestamp")) {
                user.timestamp = ParseU64(value).value_or(0);
            }
        }
        if (id && *id != 0) {
            user.steam_id = *id;
            users.push_back(std::move(user));
        }
    }
    return users;
}

std::vector<fs::path> SteamRoots(const EnvGetter& env) {
    std::vector<fs::path> candidates;
    if (const auto p = env("STEAM_COMPAT_CLIENT_INSTALL_PATH"); p && !p->empty()) {
        candidates.emplace_back(*p);
    }
    if (const auto home = env("HOME"); home && !home->empty()) {
        candidates.push_back(fs::path{*home} / ".local" / "share" / "Steam");
        candidates.push_back(fs::path{*home} / ".steam" / "steam");
    }

    std::vector<fs::path> roots;
    std::vector<fs::path> seen;
    for (const auto& c : candidates) {
        std::error_code ec;
        if (!fs::is_directory(c, ec)) {
            continue;
        }
        auto canonical = fs::canonical(c, ec);
        if (ec) {
            canonical = c;
        }
        if (std::find(seen.begin(), seen.end(), canonical) != seen.end()) {
            continue;
        }
        seen.push_back(canonical);
        roots.push_back(c);
    }
    return roots;
}

std::optional<LaunchAccount> ResolveLaunchAccount(const EnvGetter& env, std::string* why) {
    const auto set_why = [why](std::string reason) {
        if (why != nullptr) {
            *why = std::move(reason);
        }
    };

    const char* source = nullptr;
    std::string account_name;
    for (const char* var : AccountNameVars) {
        if (const auto v = env(var); v && !v->empty()) {
            source = var;
            account_name = *v;
            break;
        }
    }
    if (source == nullptr) {
        set_why("no account variable set");
        return std::nullopt;
    }

    const auto roots = SteamRoots(env);
    for (const auto& root : roots) {
        const auto text = ReadFile(root / "config" / "loginusers.vdf");
        if (text.empty()) {
            continue;
        }
        for (const auto& user : ParseLoginUsersVdf(text)) {
            // Steam account names are case-insensitive.
            if (EqualsNoCase(user.account_name, account_name)) {
                return LaunchAccount{
                    .source = source,
                    .steam_id = user.steam_id,
                    .persona_name = user.persona_name,
                    .steam_root = root,
                };
            }
        }
    }
    set_why(std::string{source} + " set but not found in loginusers.vdf");
    return std::nullopt;
}

std::array<u8, 16> UuidV5(const std::array<u8, 16>& name_space, std::string_view name) {
    Sha1 sha;
    sha.Update(name_space.data(), name_space.size());
    sha.Update(reinterpret_cast<const u8*>(name.data()), name.size());
    const auto digest = sha.Final();
    std::array<u8, 16> out{};
    std::memcpy(out.data(), digest.data(), out.size());
    out[6] = static_cast<u8>((out[6] & 0x0F) | 0x50); // version 5
    out[8] = static_cast<u8>((out[8] & 0x3F) | 0x80); // RFC 4122 variant
    return out;
}

Common::UUID ProfileUuidForSteamId(u64 steam_id) {
    return Common::UUID{UuidV5(JinxProfileNamespace, std::to_string(steam_id))};
}

std::string TruncateUtf8(std::string_view text, std::size_t max_bytes) {
    if (text.size() <= max_bytes) {
        return std::string{text};
    }
    std::size_t cut = max_bytes;
    // Step back over continuation bytes (10xxxxxx) to the start of the cut code point.
    while (cut > 0 && (static_cast<u8>(text[cut]) & 0xC0) == 0x80) {
        --cut;
    }
    return std::string{text.substr(0, cut)};
}

} // namespace Common::Steam
