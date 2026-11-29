// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>
#include <vector>

// A shortcut's launch options hold JiNX's game arguments, and other tools may wrap them: a
// per-game profile tool, for example, turns `<args>` into
// `/usr/bin/game-launch --appid=<id> %command% <args>` (Steam replaces %command% with the quoted
// exe and passes what follows to it). JiNX only ever rewrites its own run of arguments
// (--program-id <TID>, -f, -g <file>) and keeps everything around it.
namespace Jinx::SteamShortcuts {

/// One shell word of a launch options string, unquoted, with where it sits in the text.
struct LaunchToken {
    std::string text;
    std::size_t begin{};
    std::size_t end{};
};

/// Splits launch options like the shell Steam hands them to: blanks separate words; '...',
/// "..." (with \ escapes) and \x quote.
std::vector<LaunchToken> TokenizeLaunchOptions(std::string_view opts);

/// One argument quoted for the shell: as is when it holds only safe characters, else in double
/// quotes with \ " $ ` escaped.
std::string QuoteArg(std::string_view arg);

/// Arguments joined with spaces, each quoted as needed.
std::string JoinArgs(const std::vector<std::string>& args);

/// What a launch options string says about the game: --program-id and -g values (empty when
/// missing).
struct JinxArgs {
    std::string program_id;
    std::string file;
    bool has_any = false; ///< any of --program-id, -f, -g
};
JinxArgs ParseJinxArgs(std::string_view opts);

/// `current` with JiNX's run of arguments replaced by `ours` (already quoted). A wrapper
/// before %command% and anything else stays as it is. With no JiNX arguments yet, `ours` goes
/// right after %command% when there is one, else after the existing text. Words are joined by
/// one space, so a second call with the result gives the same string.
std::string ComposeLaunchOptions(std::string_view current, std::string_view ours);

} // namespace Jinx::SteamShortcuts
