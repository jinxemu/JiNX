// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "steam_shortcuts/json.h"

namespace Jinx::SteamShortcuts::Json {

namespace {

constexpr int MaxDepth = 64;

class Parser {
public:
    explicit Parser(std::string_view text_) : text{text_} {}

    std::optional<Value> Document() {
        auto v = ParseValue(0);
        SkipSpace();
        if (!v || pos != text.size()) {
            return std::nullopt;
        }
        return v;
    }

private:
    void SkipSpace() {
        while (pos < text.size() &&
               (text[pos] == ' ' || text[pos] == '\t' || text[pos] == '\n' || text[pos] == '\r')) {
            ++pos;
        }
    }

    bool Literal(std::string_view word) {
        if (text.substr(pos, word.size()) != word) {
            return false;
        }
        pos += word.size();
        return true;
    }

    std::optional<Value> ParseValue(int depth) {
        if (depth > MaxDepth) {
            return std::nullopt;
        }
        SkipSpace();
        if (pos >= text.size()) {
            return std::nullopt;
        }
        const char c = text[pos];
        if (c == '{') {
            return ParseObject(depth);
        }
        if (c == '[') {
            return ParseArray(depth);
        }
        if (c == '"') {
            auto s = ParseString();
            if (!s) {
                return std::nullopt;
            }
            return Value::MakeString(std::move(*s));
        }
        if (Literal("true")) {
            return Value::MakeBool(true);
        }
        if (Literal("false")) {
            return Value::MakeBool(false);
        }
        if (Literal("null")) {
            return Value{};
        }
        return ParseNumber();
    }

    std::optional<Value> ParseObject(int depth) {
        ++pos; // {
        Value out = Value::MakeObject();
        SkipSpace();
        if (pos < text.size() && text[pos] == '}') {
            ++pos;
            return out;
        }
        for (;;) {
            SkipSpace();
            if (pos >= text.size() || text[pos] != '"') {
                return std::nullopt;
            }
            auto key = ParseString();
            if (!key) {
                return std::nullopt;
            }
            SkipSpace();
            if (pos >= text.size() || text[pos] != ':') {
                return std::nullopt;
            }
            ++pos;
            auto v = ParseValue(depth + 1);
            if (!v) {
                return std::nullopt;
            }
            out.object.insert_or_assign(std::move(*key), std::move(*v));
            SkipSpace();
            if (pos < text.size() && text[pos] == ',') {
                ++pos;
                continue;
            }
            if (pos < text.size() && text[pos] == '}') {
                ++pos;
                return out;
            }
            return std::nullopt;
        }
    }

    std::optional<Value> ParseArray(int depth) {
        ++pos; // [
        Value out = Value::MakeArray();
        SkipSpace();
        if (pos < text.size() && text[pos] == ']') {
            ++pos;
            return out;
        }
        for (;;) {
            auto v = ParseValue(depth + 1);
            if (!v) {
                return std::nullopt;
            }
            out.array.push_back(std::move(*v));
            SkipSpace();
            if (pos < text.size() && text[pos] == ',') {
                ++pos;
                continue;
            }
            if (pos < text.size() && text[pos] == ']') {
                ++pos;
                return out;
            }
            return std::nullopt;
        }
    }

    std::optional<uint32_t> Hex4() {
        if (pos + 4 > text.size()) {
            return std::nullopt;
        }
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            const char h = text[pos++];
            v <<= 4;
            if (h >= '0' && h <= '9') {
                v |= static_cast<uint32_t>(h - '0');
            } else if (h >= 'a' && h <= 'f') {
                v |= static_cast<uint32_t>(h - 'a' + 10);
            } else if (h >= 'A' && h <= 'F') {
                v |= static_cast<uint32_t>(h - 'A' + 10);
            } else {
                return std::nullopt;
            }
        }
        return v;
    }

    static void AppendUtf8(std::string& out, uint32_t cp) {
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    std::optional<std::string> ParseString() {
        ++pos; // opening quote
        std::string out;
        while (pos < text.size()) {
            const char c = text[pos++];
            if (c == '"') {
                return out;
            }
            if (static_cast<unsigned char>(c) < 0x20) {
                return std::nullopt;
            }
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (pos >= text.size()) {
                return std::nullopt;
            }
            const char e = text[pos++];
            switch (e) {
            case '"':
            case '\\':
            case '/':
                out.push_back(e);
                break;
            case 'b':
                out.push_back('\b');
                break;
            case 'f':
                out.push_back('\f');
                break;
            case 'n':
                out.push_back('\n');
                break;
            case 'r':
                out.push_back('\r');
                break;
            case 't':
                out.push_back('\t');
                break;
            case 'u': {
                auto cp = Hex4();
                if (!cp) {
                    return std::nullopt;
                }
                if (*cp >= 0xD800 && *cp <= 0xDBFF) {
                    if (pos + 2 > text.size() || text[pos] != '\\' || text[pos + 1] != 'u') {
                        return std::nullopt;
                    }
                    pos += 2;
                    const auto lo = Hex4();
                    if (!lo || *lo < 0xDC00 || *lo > 0xDFFF) {
                        return std::nullopt;
                    }
                    *cp = 0x10000 + ((*cp - 0xD800) << 10) + (*lo - 0xDC00);
                } else if (*cp >= 0xDC00 && *cp <= 0xDFFF) {
                    return std::nullopt;
                }
                AppendUtf8(out, *cp);
                break;
            }
            default:
                return std::nullopt;
            }
        }
        return std::nullopt;
    }

    std::optional<Value> ParseNumber() {
        const std::size_t start = pos;
        if (pos < text.size() && text[pos] == '-') {
            ++pos;
        }
        const auto digits = [&] {
            const std::size_t d = pos;
            while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') {
                ++pos;
            }
            return pos > d;
        };
        const std::size_t int_start = pos;
        if (!digits() || (text[int_start] == '0' && pos - int_start > 1)) {
            return std::nullopt; // no leading zeros
        }
        if (pos < text.size() && text[pos] == '.') {
            ++pos;
            if (!digits()) {
                return std::nullopt;
            }
        }
        if (pos < text.size() && (text[pos] == 'e' || text[pos] == 'E')) {
            ++pos;
            if (pos < text.size() && (text[pos] == '+' || text[pos] == '-')) {
                ++pos;
            }
            if (!digits()) {
                return std::nullopt;
            }
        }
        const std::string num{text.substr(start, pos - start)};
        return Value::MakeNumber(std::strtod(num.c_str(), nullptr));
    }

    std::string_view text;
    std::size_t pos{};
};

void Indent(std::string& out, int depth) {
    out.append(static_cast<std::size_t>(depth) * 2, ' ');
}

void DumpString(std::string& out, const std::string& s) {
    out.push_back('"');
    for (const char c : s) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                out += buf;
            } else {
                out.push_back(c);
            }
        }
    }
    out.push_back('"');
}

void DumpValue(std::string& out, const Value& v, int depth) {
    switch (v.type) {
    case Value::Type::Null:
        out += "null";
        break;
    case Value::Type::Bool:
        out += v.boolean ? "true" : "false";
        break;
    case Value::Type::Number: {
        // Integers (appids, sizes) print exactly; anything else with enough digits to round-trip.
        char buf[32];
        if (std::isfinite(v.number) && v.number == std::floor(v.number) &&
            std::fabs(v.number) < 9007199254740992.0) {
            std::snprintf(buf, sizeof(buf), "%.0f", v.number);
        } else {
            std::snprintf(buf, sizeof(buf), "%.17g", std::isfinite(v.number) ? v.number : 0.0);
        }
        out += buf;
        break;
    }
    case Value::Type::String:
        DumpString(out, v.string);
        break;
    case Value::Type::Array:
        if (v.array.empty()) {
            out += "[]";
            break;
        }
        out += "[\n";
        for (std::size_t i = 0; i < v.array.size(); ++i) {
            Indent(out, depth + 1);
            DumpValue(out, v.array[i], depth + 1);
            out += i + 1 < v.array.size() ? ",\n" : "\n";
        }
        Indent(out, depth);
        out.push_back(']');
        break;
    case Value::Type::Object: {
        if (v.object.empty()) {
            out += "{}";
            break;
        }
        out += "{\n";
        std::size_t i = 0;
        for (const auto& [key, member] : v.object) {
            Indent(out, depth + 1);
            DumpString(out, key);
            out += ": ";
            DumpValue(out, member, depth + 1);
            out += ++i < v.object.size() ? ",\n" : "\n";
        }
        Indent(out, depth);
        out.push_back('}');
        break;
    }
    }
}

} // namespace

const Value* Value::Find(std::string_view key) const {
    if (type != Type::Object) {
        return nullptr;
    }
    const auto it = object.find(std::string{key});
    return it == object.end() ? nullptr : &it->second;
}

std::string Value::StringOr(std::string_view key, std::string fallback) const {
    const Value* v = Find(key);
    return v != nullptr && v->type == Type::String ? v->string : fallback;
}

double Value::NumberOr(std::string_view key, double fallback) const {
    const Value* v = Find(key);
    return v != nullptr && v->type == Type::Number ? v->number : fallback;
}

bool Value::BoolOr(std::string_view key, bool fallback) const {
    const Value* v = Find(key);
    return v != nullptr && v->type == Type::Bool ? v->boolean : fallback;
}

Value Value::MakeString(std::string s) {
    Value v;
    v.type = Type::String;
    v.string = std::move(s);
    return v;
}

Value Value::MakeNumber(double n) {
    Value v;
    v.type = Type::Number;
    v.number = n;
    return v;
}

Value Value::MakeBool(bool b) {
    Value v;
    v.type = Type::Bool;
    v.boolean = b;
    return v;
}

Value Value::MakeObject() {
    Value v;
    v.type = Type::Object;
    return v;
}

Value Value::MakeArray() {
    Value v;
    v.type = Type::Array;
    return v;
}

std::optional<Value> Parse(std::string_view text) {
    // A UTF-8 byte order mark is tolerated.
    if (text.substr(0, 3) == "\xEF\xBB\xBF") {
        text.remove_prefix(3);
    }
    return Parser{text}.Document();
}

std::string Dump(const Value& value) {
    std::string out;
    DumpValue(out, value, 0);
    out.push_back('\n');
    return out;
}

} // namespace Jinx::SteamShortcuts::Json
