// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* Companion modules, game-neutral: command parser and envelopes. See command.hpp. */
#include "command.hpp"

#include "util.hpp"

namespace cmpcommon {

namespace {
struct Parser {
    const char* p;
    const char* e;
    int depth = 0;
    void Ws() { while (p < e && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++; }
    bool Lit(const char* s) {
        const char* q = p;
        while (*s) { if (q >= e || *q != *s) return false; q++; s++; }
        p = q;
        return true;
    }
    static int Hex(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }
    /* Decodes a string into out (cap incl. NUL). *fits=false when it did not fit (still consumed). */
    bool String(char* out, size_t cap, bool* fits) {
        if (p >= e || *p != '"') return false;
        p++;
        size_t n = 0;
        bool ok = true;
        auto put = [&](char c) { if (out && n + 1 < cap) out[n++] = c; else ok = false; };
        while (p < e && *p != '"') {
            unsigned char c = (unsigned char)*p++;
            if (c < 0x20) return false;
            if (c != '\\') { put((char)c); continue; }
            if (p >= e) return false;
            const char x = *p++;
            switch (x) {
            case '"': put('"'); break;
            case '\\': put('\\'); break;
            case '/': put('/'); break;
            case 'b': put('\b'); break;
            case 'f': put('\f'); break;
            case 'n': put('\n'); break;
            case 'r': put('\r'); break;
            case 't': put('\t'); break;
            case 'u': {
                if (e - p < 4) return false;
                uint32_t cp = 0;
                for (int i = 0; i < 4; i++) { int h = Hex(p[i]); if (h < 0) return false; cp = cp * 16 + (uint32_t)h; }
                p += 4;
                if (cp >= 0xD800 && cp <= 0xDBFF) {   /* surrogate pair */
                    if (e - p < 6 || p[0] != '\\' || p[1] != 'u') return false;
                    uint32_t lo = 0;
                    for (int i = 0; i < 4; i++) { int h = Hex(p[2 + i]); if (h < 0) return false; lo = lo * 16 + (uint32_t)h; }
                    if (lo < 0xDC00 || lo > 0xDFFF) return false;
                    p += 6;
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                    return false;
                }
                if (cp == 0) { ok = false; break; }   /* NUL never fits a C string */
                if (cp < 0x80) put((char)cp);
                else if (cp < 0x800) { put((char)(0xC0 | (cp >> 6))); put((char)(0x80 | (cp & 0x3F))); }
                else if (cp < 0x10000) { put((char)(0xE0 | (cp >> 12))); put((char)(0x80 | ((cp >> 6) & 0x3F))); put((char)(0x80 | (cp & 0x3F))); }
                else { put((char)(0xF0 | (cp >> 18))); put((char)(0x80 | ((cp >> 12) & 0x3F))); put((char)(0x80 | ((cp >> 6) & 0x3F))); put((char)(0x80 | (cp & 0x3F))); }
                break;
            }
            default: return false;
            }
        }
        if (p >= e) return false;
        p++;
        if (out && cap) out[n < cap ? n : cap - 1] = 0;
        if (fits) *fits = ok;
        return true;
    }
    /* Number: integer flag + value (only integers within +-2^53 are "integral"). */
    bool Number(int64_t* iv, bool* integral) {
        const char* s = p;
        bool neg = false;
        if (p < e && *p == '-') { neg = true; p++; }
        if (p >= e || *p < '0' || *p > '9') return false;
        if (*p == '0') { p++; }
        else { while (p < e && *p >= '0' && *p <= '9') p++; }
        bool isInt = true;
        if (p < e && *p == '.') {
            p++;
            if (p >= e || *p < '0' || *p > '9') return false;
            while (p < e && *p >= '0' && *p <= '9') p++;
            isInt = false;
        }
        if (p < e && (*p == 'e' || *p == 'E')) {
            p++;
            if (p < e && (*p == '+' || *p == '-')) p++;
            if (p >= e || *p < '0' || *p > '9') return false;
            while (p < e && *p >= '0' && *p <= '9') p++;
            isInt = false;
        }
        if (isInt) {
            const char* q = s + (neg ? 1 : 0);
            uint64_t v = 0;
            for (; q < p; q++) {
                v = v * 10 + (uint64_t)(*q - '0');
                if (v > (1ull << 53)) { isInt = false; break; }
            }
            if (isInt) *iv = neg ? -(int64_t)v : (int64_t)v;
        }
        *integral = isInt;
        return true;
    }
    /* A JSON number as a double (validated as Number does). */
    bool NumberD(double* out) {
        const char* s0 = p;
        int64_t iv = 0;
        bool in = false;
        if (!Number(&iv, &in)) return false;
        const char* q = s0;
        bool neg = false;
        if (*q == '-') { neg = true; q++; }
        double v = 0;
        while (q < p && *q >= '0' && *q <= '9') v = v * 10 + (*q++ - '0');
        if (q < p && *q == '.') {
            q++;
            double f = 0.1;
            while (q < p && *q >= '0' && *q <= '9') { v += (*q++ - '0') * f; f *= 0.1; }
        }
        if (q < p && (*q == 'e' || *q == 'E')) {
            q++;
            bool eneg = false;
            if (*q == '+' || *q == '-') eneg = *q++ == '-';
            int e = 0;
            while (q < p && *q >= '0' && *q <= '9') { e = e * 10 + (*q++ - '0'); if (e > 400) e = 400; }
            for (int i = 0; i < e; i++) v = eneg ? v / 10 : v * 10;
        }
        *out = neg ? -v : v;
        return true;
    }
    bool Skip() {
        Ws();
        if (p >= e) return false;
        if (*p == '"') return String(nullptr, 0, nullptr);
        if (*p == '{' || *p == '[') {
            const char close = *p == '{' ? '}' : ']';
            const bool obj = *p == '{';
            if (++depth > 32) return false;
            p++;
            Ws();
            if (p < e && *p == close) { p++; depth--; return true; }
            for (;;) {
                Ws();
                if (obj) {
                    if (!String(nullptr, 0, nullptr)) return false;
                    Ws();
                    if (p >= e || *p++ != ':') return false;
                }
                if (!Skip()) return false;
                Ws();
                if (p < e && *p == ',') { p++; continue; }
                if (p < e && *p == close) { p++; depth--; return true; }
                return false;
            }
        }
        if (*p == 't') return Lit("true");
        if (*p == 'f') return Lit("false");
        if (*p == 'n') return Lit("null");
        int64_t iv;
        bool in;
        return Number(&iv, &in);
    }
};

template <size_t N>
bool ReadStrField(Parser& ps, char (&dst)[N], bool* has) {
    bool fits = false;
    ps.Ws();
    if (ps.p < ps.e && *ps.p == '"') {
        if (!ps.String(dst, N, &fits)) return false;
        *has = fits;
        if (!fits) dst[0] = 0;
        return true;
    }
    *has = false;
    return ps.Skip();
}
}  // namespace

bool ParseCommand(const char* json, size_t n, Command* c) {
    *c = Command{};
    Parser ps{json, json + n};
    ps.Ws();
    if (ps.p >= ps.e || *ps.p != '{') return false;
    ps.p++;
    ps.Ws();
    bool empty = ps.p < ps.e && *ps.p == '}';
    if (empty) ps.p++;
    while (!empty) {
        ps.Ws();
        char key[24];
        bool fits = false;
        if (!ps.String(key, sizeof key, &fits)) { c->type[0] = 0; return false; }
        if (!fits) key[0] = 0;
        ps.Ws();
        if (ps.p >= ps.e || *ps.p++ != ':') { c->type[0] = 0; return false; }
        ps.Ws();
        bool ok = true;
        if (StrEq(key, "type")) {
            bool has = false;
            ok = ReadStrField(ps, c->type, &has);
            if (!has) c->type[0] = 0;
        } else if (StrEq(key, "id")) {
            c->idIsString = ps.p < ps.e && *ps.p == '"';
            ok = ReadStrField(ps, c->id, &c->hasId);
        } else if (StrEq(key, "action")) {
            ok = ReadStrField(ps, c->action, &c->hasAction);
        } else if (StrEq(key, "basedOn")) {
            bool integral = false;
            int64_t v = 0;
            if (ps.p < ps.e && (*ps.p == '-' || (*ps.p >= '0' && *ps.p <= '9'))) {
                ok = ps.Number(&v, &integral);
                if (ok && integral) { c->basedOn = v; c->hasBasedOn = true; }
            } else {
                ok = ps.Skip();
            }
        } else if (StrEq(key, "args")) {
            if (ps.p < ps.e && *ps.p == '{') {
                ps.p++;
                ps.Ws();
                bool aempty = ps.p < ps.e && *ps.p == '}';
                if (aempty) ps.p++;
                while (ok && !aempty) {
                    ps.Ws();
                    char ak[16];
                    bool afits = false;
                    if (!ps.String(ak, sizeof ak, &afits)) { ok = false; break; }
                    if (!afits) ak[0] = 0;
                    ps.Ws();
                    if (ps.p >= ps.e || *ps.p++ != ':') { ok = false; break; }
                    ps.Ws();
                    if (StrEq(ak, "item")) ok = ReadStrField(ps, c->item, &c->hasItem);
                    else if (StrEq(ak, "icon")) ok = ReadStrField(ps, c->icon, &c->hasIcon);
                    else if (StrEq(ak, "layer")) ok = ReadStrField(ps, c->layer, &c->hasLayer);
                    else if (StrEq(ak, "pin")) ok = ReadStrField(ps, c->pin, &c->hasPin);
                    else if (StrEq(ak, "confirmed")) {
                        if (ps.p < ps.e && *ps.p == 't') { ok = ps.Lit("true"); c->confirmed = ok; }
                        else ok = ps.Skip();
                    } else if (StrEq(ak, "x") || StrEq(ak, "z")) {
                        const bool isX = ak[0] == 'x';
                        if (ps.p < ps.e && (*ps.p == '-' || (*ps.p >= '0' && *ps.p <= '9'))) {
                            double v = 0;
                            ok = ps.NumberD(&v);
                            if (ok) { if (isX) { c->x = v; c->hasX = true; } else { c->z = v; c->hasZ = true; } }
                        } else {
                            ok = ps.Skip();
                        }
                    }
                    else if (StrEq(ak, "point")) ok = ReadStrField(ps, c->point, &c->hasPoint);
                    else if (StrEq(ak, "count")) {
                        if (ps.p < ps.e && (*ps.p == '-' || (*ps.p >= '0' && *ps.p <= '9'))) {
                            bool integral = false;
                            int64_t v = 0;
                            ok = ps.Number(&v, &integral);
                            c->hasCount = ok;
                            c->countValid = ok && integral;
                            c->count = integral ? v : 0;
                        } else {
                            c->hasCount = true;
                            c->countValid = false;
                            ok = ps.Skip();
                        }
                    } else ok = ps.Skip();
                    if (!ok) break;
                    ps.Ws();
                    if (ps.p < ps.e && *ps.p == ',') { ps.p++; continue; }
                    if (ps.p < ps.e && *ps.p == '}') { ps.p++; break; }
                    ok = false;
                }
            } else {
                ok = ps.Skip();
            }
        } else {
            ok = ps.Skip();
        }
        if (!ok) { c->type[0] = 0; return false; }
        ps.Ws();
        if (ps.p < ps.e && *ps.p == ',') { ps.p++; continue; }
        if (ps.p < ps.e && *ps.p == '}') { ps.p++; break; }
        c->type[0] = 0;
        return false;
    }
    ps.Ws();
    if (ps.p != ps.e) { c->type[0] = 0; return false; }
    return true;
}

static void WriteId(JsonWriter& w, const Command& c) {
    if (c.hasId) w.KStr("id", c.id);
}
void WriteResult(JsonWriter& w, const Command& c, const char* status, const char* reason, const char* message) {
    w.Reset();
    w.BeginObject();
    w.KInt("v", 1);
    w.KStr("type", "result");
    WriteId(w, c);
    w.KStr("status", status);
    if (reason) w.KStr("reason", reason);
    if (message) w.KStr("message", message);
    w.EndObject();
}
void WriteAck(JsonWriter& w, const Command& c) {
    w.Reset();
    w.BeginObject();
    w.KInt("v", 1);
    w.KStr("type", "ack");
    WriteId(w, c);
    w.EndObject();
}
void WriteLoadingEvent(JsonWriter& w, bool active) {
    w.Reset();
    w.BeginObject();
    w.KInt("v", 1);
    w.KStr("type", "event");
    w.KStr("kind", "loading");
    w.KBool("active", active);
    w.EndObject();
}

}  // namespace cmpcommon
