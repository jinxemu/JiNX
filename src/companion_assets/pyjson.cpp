// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <charconv>
#include <cmath>
#include <cstdio>

#include "companion_assets/png.h"
#include "companion_assets/pyjson.h"

namespace CompanionAssets {

namespace {

void AppendHex4(std::string& out, u32 v) {
    char buf[8];
    std::snprintf(buf, sizeof(buf), "\\u%04x", v);
    out += buf;
}

// Decodes one UTF-8 sequence at s[i] (the strings here are valid UTF-8).
u32 NextCodePoint(const std::string& s, std::size_t& i) {
    const u8 c = static_cast<u8>(s[i]);
    int extra = 0;
    u32 cp = c;
    if (c >= 0xF0) {
        extra = 3;
        cp = c & 0x07;
    } else if (c >= 0xE0) {
        extra = 2;
        cp = c & 0x0F;
    } else if (c >= 0xC0) {
        extra = 1;
        cp = c & 0x1F;
    }
    ++i;
    for (int k = 0; k < extra && i < s.size(); ++k, ++i) {
        cp = (cp << 6) | (static_cast<u8>(s[i]) & 0x3F);
    }
    return cp;
}

void AppendString(std::string& out, const std::string& s, bool ensure_ascii) {
    out.push_back('"');
    for (std::size_t i = 0; i < s.size();) {
        const u8 c = static_cast<u8>(s[i]);
        switch (c) {
        case '\\':
            out += "\\\\";
            ++i;
            continue;
        case '"':
            out += "\\\"";
            ++i;
            continue;
        case '\b':
            out += "\\b";
            ++i;
            continue;
        case '\f':
            out += "\\f";
            ++i;
            continue;
        case '\n':
            out += "\\n";
            ++i;
            continue;
        case '\r':
            out += "\\r";
            ++i;
            continue;
        case '\t':
            out += "\\t";
            ++i;
            continue;
        default:
            break;
        }
        if (c < 0x20) {
            AppendHex4(out, c);
            ++i;
            continue;
        }
        if (!ensure_ascii || (c >= 0x20 && c <= 0x7E)) {
            out.push_back(static_cast<char>(c));
            ++i;
            continue;
        }
        const u32 cp = NextCodePoint(s, i);
        if (cp > 0xFFFF) {
            const u32 v = cp - 0x10000;
            AppendHex4(out, 0xD800 | (v >> 10));
            AppendHex4(out, 0xDC00 | (v & 0x3FF));
        } else {
            AppendHex4(out, cp);
        }
    }
    out.push_back('"');
}

void Encode(std::string& out, const Json& v, JsonStyle style, bool ensure_ascii, int level) {
    const bool pretty = style != JsonStyle::Compact;
    const std::size_t indent = style == JsonStyle::Indent1 ? 1 : 0;
    const auto newline = [&](int lv) {
        out.push_back('\n');
        out.append(static_cast<std::size_t>(lv) * indent, ' ');
    };
    switch (v.type()) {
    case Json::value_t::null:
        out += "null";
        return;
    case Json::value_t::boolean:
        out += v.get<bool>() ? "true" : "false";
        return;
    case Json::value_t::number_integer:
        out += std::to_string(v.get<s64>());
        return;
    case Json::value_t::number_unsigned:
        out += std::to_string(v.get<u64>());
        return;
    case Json::value_t::number_float:
        out += PyFloatRepr(v.get<double>());
        return;
    case Json::value_t::string:
        AppendString(out, v.get_ref<const std::string&>(), ensure_ascii);
        return;
    case Json::value_t::array: {
        if (v.empty()) {
            out += "[]";
            return;
        }
        out.push_back('[');
        bool first = true;
        for (const auto& item : v) {
            if (!first) {
                out.push_back(',');
            }
            first = false;
            if (pretty) {
                newline(level + 1);
            }
            Encode(out, item, style, ensure_ascii, level + 1);
        }
        if (pretty) {
            newline(level);
        }
        out.push_back(']');
        return;
    }
    case Json::value_t::object: {
        if (v.empty()) {
            out += "{}";
            return;
        }
        out.push_back('{');
        bool first = true;
        for (const auto& [key, item] : v.items()) {
            if (!first) {
                out.push_back(',');
            }
            first = false;
            if (pretty) {
                newline(level + 1);
            }
            AppendString(out, key, ensure_ascii);
            out += pretty ? ": " : ":";
            Encode(out, item, style, ensure_ascii, level + 1);
        }
        if (pretty) {
            newline(level);
        }
        out.push_back('}');
        return;
    }
    default:
        out += "null";
        return;
    }
}

} // Anonymous namespace

std::string PyFloatRepr(double value) {
    if (std::isnan(value)) {
        return "NaN";
    }
    if (std::isinf(value)) {
        return value > 0 ? "Infinity" : "-Infinity";
    }
    // Shortest round-trip digits (the ones Python's repr picks), laid out the way repr does
    char buf[64];
    const auto res = std::to_chars(buf, buf + sizeof(buf), value, std::chars_format::scientific);
    std::string s{buf, res.ptr};
    std::string sign;
    if (!s.empty() && s[0] == '-') {
        sign = "-";
        s.erase(0, 1);
    }
    const auto e = s.find('e');
    const int exp = std::stoi(s.substr(e + 1));
    std::string digits;
    for (std::size_t i = 0; i < e; ++i) {
        if (s[i] != '.') {
            digits.push_back(s[i]);
        }
    }
    const int decpt = exp + 1;
    const int n = static_cast<int>(digits.size());
    std::string out = sign;
    if (decpt > -4 && decpt <= 16) {
        if (decpt <= 0) {
            out += "0." + std::string(static_cast<std::size_t>(-decpt), '0') + digits;
        } else if (decpt >= n) {
            out += digits + std::string(static_cast<std::size_t>(decpt - n), '0') + ".0";
        } else {
            out += digits.substr(0, decpt) + "." + digits.substr(decpt);
        }
        return out;
    }
    out += digits.substr(0, 1);
    if (n > 1) {
        out += "." + digits.substr(1);
    }
    char ebuf[16];
    std::snprintf(ebuf, sizeof(ebuf), "e%c%02d", exp < 0 ? '-' : '+', std::abs(exp));
    return out + ebuf;
}

double PyRound(double value, int digits) {
    if (!std::isfinite(value)) {
        return value;
    }
    // The correctly rounded decimal (half to even on the exact binary value, as Python's dtoa),
    // then the double nearest to it: the integer of its digits over 10^digits, one exact division.
    char buf[400];
    const auto res =
        std::to_chars(buf, buf + sizeof(buf), value, std::chars_format::fixed, digits);
    double n = 0.0;
    bool negative = false;
    for (const char* p = buf; p != res.ptr; ++p) {
        if (*p == '-') {
            negative = true;
        } else if (*p >= '0' && *p <= '9') {
            n = n * 10.0 + (*p - '0');
        }
    }
    double scale = 1.0;
    for (int i = 0; i < digits; ++i) {
        scale *= 10.0;
    }
    const double out = n / scale;
    return negative ? -out : out;
}

std::string PyJsonDump(const Json& value, JsonStyle style, bool ensure_ascii) {
    std::string out;
    Encode(out, value, style, ensure_ascii, 0);
    return out;
}

bool WritePyJson(const std::filesystem::path& path, const Json& value, JsonStyle style,
                 bool ensure_ascii) {
    const auto text = PyJsonDump(value, style, ensure_ascii);
    return WriteFileAtomic(path, {reinterpret_cast<const u8*>(text.data()), text.size()});
}

} // namespace CompanionAssets
