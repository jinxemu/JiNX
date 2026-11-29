// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

/// True when the command line asks for `--companion-assets` or `--companion-assets-extract`.
bool IsCompanionAssetsRequested(int argc, char* argv[]);

/**
 * Builds the companion (Wayfarer) assets of a game without a window, and exits:
 *   JiNX --companion-assets --game <file> --out <dir> [--priority H-4,G-4] [--jobs N]
 *   JiNX --companion-assets --romfs-dir <extracted RomFS> --out <dir> ...
 *   JiNX --companion-assets-extract <dir> --game <file>     (copies the files the builder reads)
 * The game is opened through JiNX's loader with the installed update and the user's keys.
 * Returns the process exit code.
 */
int RunCompanionAssets(int argc, char* argv[]);
