// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// A small JSON value with a strict parser and a stable writer, so the module needs no JSON
// library: the list-games output and the state file are all it reads.
namespace Jinx::SteamShortcuts::Json {

struct Value {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool boolean{};
    double number{};
    std::string string;
    std::vector<Value> array;
    std::map<std::string, Value> object; ///< sorted keys: the writer's output is stable

    bool IsNull() const { return type == Type::Null; }
    bool IsString() const { return type == Type::String; }
    bool IsObject() const { return type == Type::Object; }
    bool IsArray() const { return type == Type::Array; }

    /// The member `key` of an object, nullptr when absent or not an object.
    const Value* Find(std::string_view key) const;
    /// The member `key` when it is a string, else `fallback`.
    std::string StringOr(std::string_view key, std::string fallback = {}) const;
    /// The member `key` when it is a number, else `fallback`.
    double NumberOr(std::string_view key, double fallback = 0) const;
    /// The member `key` when it is a bool, else `fallback`.
    bool BoolOr(std::string_view key, bool fallback = false) const;

    static Value MakeString(std::string s);
    static Value MakeNumber(double n);
    static Value MakeBool(bool b);
    static Value MakeObject();
    static Value MakeArray();
};

/// Parses one JSON document (RFC 8259); nullopt on any syntax error or trailing garbage.
std::optional<Value> Parse(std::string_view text);

/// Writes `value` with two-space indentation and a final newline. Non-ASCII stays UTF-8.
std::string Dump(const Value& value);

} // namespace Jinx::SteamShortcuts::Json
