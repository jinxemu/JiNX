// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Companion modules, game-neutral: JSON writer. See json_writer.hpp. */
#include "json_writer.hpp"

#include "util.hpp"

namespace cmpcommon {

void JsonWriter::Reset() {
    m_len = 0;
    m_overflow = false;
    m_depth = 0;
    m_needComma = 0;
    m_afterKey = false;
    if (m_cap) m_buf[0] = 0;
}

void JsonWriter::Put(char c) {
    if (m_len + 1 >= m_cap) { m_overflow = true; return; }
    m_buf[m_len++] = c;
    m_buf[m_len] = 0;
}

void JsonWriter::PutRaw(const char* s, size_t n) {
    for (size_t i = 0; i < n; i++) Put(s[i]);
}

void JsonWriter::Sep() {
    if (m_afterKey) { m_afterKey = false; return; }
    if (m_depth > 0 && (m_needComma & (1u << m_depth))) Put(',');
    if (m_depth > 0) m_needComma |= (1u << m_depth);
}

void JsonWriter::BeginObject() {
    Sep();
    Put('{');
    if (m_depth < 31) m_depth++; else m_overflow = true;
    m_needComma &= ~(1u << m_depth);
}
void JsonWriter::EndObject() {
    Put('}');
    if (m_depth > 0) m_depth--;
}
void JsonWriter::BeginArray() {
    Sep();
    Put('[');
    if (m_depth < 31) m_depth++; else m_overflow = true;
    m_needComma &= ~(1u << m_depth);
}
void JsonWriter::EndArray() {
    Put(']');
    if (m_depth > 0) m_depth--;
}
void JsonWriter::Key(const char* k) {
    Str(k);
    Put(':');
    m_afterKey = true;
}
void JsonWriter::Str(const char* s) { StrN(s, s ? StrLen(s) : 0); }
void JsonWriter::StrN(const char* s, size_t n) {
    Sep();
    Put('"');
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        const unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') { Put('\\'); Put((char)c); }
        else if (c == '\n') { Put('\\'); Put('n'); }
        else if (c == '\r') { Put('\\'); Put('r'); }
        else if (c == '\t') { Put('\\'); Put('t'); }
        else if (c < 0x20) { PutRaw("\\u00", 4); Put(hex[c >> 4]); Put(hex[c & 15]); }
        else Put((char)c);
    }
    Put('"');
}
void JsonWriter::UInt(uint64_t v) {
    Sep();
    char t[24];
    int n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) Put(t[--n]);
}
void JsonWriter::Int(int64_t v) {
    if (v < 0) {
        Sep();
        Put('-');
        m_afterKey = true;   /* the digits follow without a separator */
        UInt((uint64_t)0 - (uint64_t)v);
    } else {
        UInt((uint64_t)v);
    }
}
void JsonWriter::Bool(bool v) { Sep(); PutRaw(v ? "true" : "false", v ? 4 : 5); }
void JsonWriter::Null() { Sep(); PutRaw("null", 4); }
void JsonWriter::Fixed(int64_t scaled, int decimals) {
    if (decimals <= 0) { Int(scaled); return; }
    Sep();
    uint64_t mag = scaled < 0 ? (uint64_t)0 - (uint64_t)scaled : (uint64_t)scaled;
    uint64_t p = 1;
    for (int i = 0; i < decimals; i++) p *= 10;
    if (scaled < 0) Put('-');
    uint64_t ip = mag / p, fp = mag % p;
    char t[24];
    int n = 0;
    do { t[n++] = (char)('0' + ip % 10); ip /= 10; } while (ip);
    while (n) Put(t[--n]);
    Put('.');
    char f[20];
    for (int i = decimals - 1; i >= 0; i--) { f[i] = (char)('0' + fp % 10); fp /= 10; }
    PutRaw(f, (size_t)decimals);
}
void JsonWriter::Float(float v, int decimals) {
    if (!Finite(v) || v > 1.0e12f || v < -1.0e12f) { Null(); return; }
    float s = v;
    for (int i = 0; i < decimals; i++) s *= 10.0f;
    Fixed(RoundF(s), decimals);
}

}  // namespace cmpcommon
