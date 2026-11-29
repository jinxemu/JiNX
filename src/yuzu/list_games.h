// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

/// True when the command line asks for `--list-games`.
bool IsListGamesRequested(int argc, char* argv[]);

/**
 * Prints the games found in the configured game directories to stdout and returns the process
 * exit code. Needs no display: it runs before any GUI is created.
 */
int RunListGames(int argc, char* argv[]);
