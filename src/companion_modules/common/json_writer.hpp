// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Companion modules, game-neutral: a small JSON writer over a caller-owned buffer (no heap, no exceptions).
   Pure code, host-tested. */
#pragma once

#include <cstddef>
#include <cstdint>

namespace cmpcommon {

class JsonWriter {
public:
    JsonWriter(char* buf, size_t cap) : m_buf(buf), m_cap(cap) { Reset(); }
    void Reset();
    void BeginObject();
    void EndObject();
    void BeginArray();
    void EndArray();
    void Key(const char* k);
    void Str(const char* s);
    void StrN(const char* s, size_t n);
    void Int(int64_t v);
    void UInt(uint64_t v);
    void Bool(bool v);
    void Null();
    /* scaled / 10^decimals, e.g. Fixed(-10335, 1) -> -1033.5 */
    void Fixed(int64_t scaled, int decimals);
    /* A float rounded to `decimals` places; NaN/inf or out of range writes null. */
    void Float(float v, int decimals);
    /* Key + value helpers */
    void KStr(const char* k, const char* s) { Key(k); Str(s); }
    void KInt(const char* k, int64_t v) { Key(k); Int(v); }
    void KBool(const char* k, bool v) { Key(k); Bool(v); }
    void KFloat(const char* k, float v, int d) { Key(k); Float(v, d); }

    const char* Data() const { return m_buf; }
    size_t Size() const { return m_len; }
    bool Ok() const { return !m_overflow && m_depth == 0; }
    bool Overflow() const { return m_overflow; }

private:
    void Put(char c);
    void PutRaw(const char* s, size_t n);
    void Sep();
    char* m_buf;
    size_t m_cap;
    size_t m_len = 0;
    bool m_overflow = false;
    int m_depth = 0;
    uint32_t m_needComma = 0;   /* bit per depth: an element was written at that depth */
    bool m_afterKey = false;
};

}  // namespace cmpcommon
