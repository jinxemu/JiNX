// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cctype>

#include "steam_shortcuts/launch_options.h"

namespace Jinx::SteamShortcuts {

namespace {

bool IsBlank(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

bool IsSafe(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '@' || c == '%' ||
           c == '+' || c == '=' || c == ':' || c == ',' || c == '.' || c == '/' || c == '-';
}

std::string_view TrimView(std::string_view s) {
    while (!s.empty() && IsBlank(s.front())) {
        s.remove_prefix(1);
    }
    while (!s.empty() && IsBlank(s.back())) {
        s.remove_suffix(1);
    }
    return s;
}

std::string JoinParts(std::initializer_list<std::string_view> parts) {
    std::string out;
    for (auto p : parts) {
        p = TrimView(p);
        if (p.empty()) {
            continue;
        }
        if (!out.empty()) {
            out.push_back(' ');
        }
        out.append(p);
    }
    return out;
}

// [first, last) token indices of JiNX's run of arguments, starting the search at `from`.
bool FindJinxRun(const std::vector<LaunchToken>& t, std::size_t from, std::size_t& first,
                  std::size_t& last) {
    for (std::size_t i = from; i < t.size(); ++i) {
        const auto& w = t[i].text;
        if (w != "--program-id" && w != "-f" && w != "-g") {
            continue;
        }
        first = i;
        std::size_t j = i;
        while (j < t.size()) {
            if (t[j].text == "--program-id" || t[j].text == "-g") {
                j = std::min(j + 2, t.size());
            } else if (t[j].text == "-f") {
                ++j;
            } else {
                break;
            }
        }
        last = j;
        return true;
    }
    return false;
}

std::size_t CommandIndex(const std::vector<LaunchToken>& t) {
    for (std::size_t i = 0; i < t.size(); ++i) {
        if (t[i].text == "%command%") {
            return i;
        }
    }
    return t.size();
}

} // namespace

std::vector<LaunchToken> TokenizeLaunchOptions(std::string_view s) {
    std::vector<LaunchToken> out;
    std::size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && IsBlank(s[i])) {
            ++i;
        }
        if (i >= s.size()) {
            break;
        }
        LaunchToken tok;
        tok.begin = i;
        while (i < s.size() && !IsBlank(s[i])) {
            const char c = s[i];
            if (c == '\'') {
                ++i;
                while (i < s.size() && s[i] != '\'') {
                    tok.text.push_back(s[i++]);
                }
                ++i;
            } else if (c == '"') {
                ++i;
                while (i < s.size() && s[i] != '"') {
                    if (s[i] == '\\' && i + 1 < s.size() &&
                        (s[i + 1] == '"' || s[i + 1] == '\\' || s[i + 1] == '$' ||
                         s[i + 1] == '`')) {
                        ++i;
                    }
                    tok.text.push_back(s[i++]);
                }
                ++i;
            } else if (c == '\\' && i + 1 < s.size()) {
                tok.text.push_back(s[i + 1]);
                i += 2;
            } else {
                tok.text.push_back(c);
                ++i;
            }
        }
        tok.end = std::min(i, s.size());
        out.push_back(std::move(tok));
    }
    return out;
}

std::string QuoteArg(std::string_view arg) {
    bool safe = !arg.empty();
    for (const char c : arg) {
        safe = safe && IsSafe(c);
    }
    if (safe) {
        return std::string{arg};
    }
    std::string out = "\"";
    for (const char c : arg) {
        if (c == '"' || c == '\\' || c == '$' || c == '`') {
            out.push_back('\\');
        }
        out.push_back(c);
    }
    out.push_back('"');
    return out;
}

std::string JoinArgs(const std::vector<std::string>& args) {
    std::string out;
    for (const auto& a : args) {
        if (!out.empty()) {
            out.push_back(' ');
        }
        out += QuoteArg(a);
    }
    return out;
}

JinxArgs ParseJinxArgs(std::string_view opts) {
    JinxArgs out;
    const auto t = TokenizeLaunchOptions(opts);
    for (std::size_t i = 0; i < t.size(); ++i) {
        if (t[i].text == "--program-id") {
            out.has_any = true;
            if (i + 1 < t.size()) {
                out.program_id = t[i + 1].text;
            }
        } else if (t[i].text == "-g") {
            out.has_any = true;
            if (i + 1 < t.size()) {
                out.file = t[i + 1].text;
            }
        } else if (t[i].text == "-f") {
            out.has_any = true;
        }
    }
    return out;
}

std::string ComposeLaunchOptions(std::string_view current, std::string_view ours) {
    const auto t = TokenizeLaunchOptions(current);
    const std::size_t cmd = CommandIndex(t);
    // JiNX's arguments follow %command% when a wrapper is in front.
    const std::size_t from = cmd < t.size() ? cmd + 1 : 0;
    std::size_t first = 0;
    std::size_t last = 0;
    if (FindJinxRun(t, from, first, last)) {
        const std::size_t cut_begin = t[first].begin;
        const std::size_t cut_end = t[last - 1].end;
        return JoinParts({current.substr(0, cut_begin), ours, current.substr(cut_end)});
    }
    if (cmd < t.size()) {
        const std::size_t at = t[cmd].end;
        return JoinParts({current.substr(0, at), ours, current.substr(at)});
    }
    return JoinParts({current, ours});
}

} // namespace Jinx::SteamShortcuts
