// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "steam_shortcuts/types.h"

// Valve KeyValues: the binary form of shortcuts.vdf and the text form of loginusers.vdf and
// registry.vdf.
namespace Jinx::SteamShortcuts::Vdf {

/// Value types of binary KeyValues.
enum class Type : uint8_t {
    Map = 0x00,
    String = 0x01,
    Int32 = 0x02,
    Float32 = 0x03,
    Pointer = 0x04,
    WideString = 0x05,
    Color = 0x06,
    UInt64 = 0x07,
    Int64 = 0x0A,
};

/// One binary KeyValues entry. Scalars keep their raw bytes so unknown fields survive a
/// read-write round trip byte for byte.
struct Node {
    std::string key;
    Type type = Type::Map;
    std::string value; ///< String: the text; numbers: little-endian raw bytes
    std::vector<Node> children;

    /// First child whose key matches `key` without regard to case (Steam writes some keys back
    /// in lower case), nullptr when none.
    Node* Find(std::string_view key);
    const Node* Find(std::string_view key) const;

    std::optional<uint32_t> AsUInt32() const; ///< Int32 nodes
    std::string AsString() const;             ///< String nodes; empty otherwise

    static Node MakeString(std::string key, std::string text);
    static Node MakeInt32(std::string key, uint32_t v);
    static Node MakeMap(std::string key);
};

/// Parses a binary KeyValues document: the entries up to the closing 0x08. nullopt on a
/// truncated or unknown entry.
std::optional<std::vector<Node>> ParseBinary(std::string_view data);

/// Writes entries in binary KeyValues form, with the closing 0x08.
std::string WriteBinary(const std::vector<Node>& nodes);

/// Shortcuts of a parsed shortcuts.vdf (the "shortcuts" map). An entry without an appid gets
/// the one Steam would compute.
std::vector<Shortcut> ShortcutsFromNodes(const std::vector<Node>& doc);

/// A shortcuts.vdf entry for `s` with the fields Steam itself writes, keyed `index`.
Node NodeFromShortcut(const Shortcut& s, std::size_t index);

/// The "shortcuts" map of a document, created when missing.
Node& ShortcutsMap(std::vector<Node>& doc);

/// Puts Steam's double quotes around a path ("" stays "").
std::string Quote(std::string_view path);
/// Takes Steam's double quotes off a path, if it has them.
std::string Unquote(std::string_view value);

// ---- text KeyValues ----

/// One entry of a text KeyValues document: a string value or a block of children.
struct TextNode {
    std::string key;
    std::string value;
    bool is_block = false;
    std::vector<TextNode> children;

    /// Child by key, without regard to case.
    const TextNode* Find(std::string_view key) const;
    /// Walks a path of keys ("Registry", "HKCU", ...), without regard to case.
    const TextNode* FindPath(std::initializer_list<std::string_view> keys) const;
};

/// Parses text KeyValues (quoted or bare tokens, braces, // comments, \" \\ \n \t escapes).
/// Malformed input yields what was read before the error.
TextNode ParseText(std::string_view text);

// ---- files ----

/// Reads a whole file; nullopt when it cannot be read.
std::optional<std::string> ReadFile(const std::filesystem::path& path);

/// Writes a file atomically (temporary file in the same folder, then rename). With
/// `backup`, an existing file is first copied to "<name>.JiNX-backup" once (an older backup is
/// kept, so the first state survives).
bool WriteFileAtomic(const std::filesystem::path& path, std::string_view data, bool backup);

} // namespace Jinx::SteamShortcuts::Vdf
