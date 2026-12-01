#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-3.0-or-later
"""Checks the C++ builder of the BotW companion module's points table (botw/module_points.cpp)
against the Python reference below on made-up RomFS folders written at test time. Nothing here
comes from the game: every marker, name and flag is invented in the game's naming style.

  python3 -I botw_module_points_check.py <companion_assets_tool>

The reference is the generator the module's table was first made with (it wrote C source; here it
writes the module's rows): small SARC, Yaz0 and BYML readers and the selection rules. Cases: the
table in Pack/Bootup.pack (Yaz0), a loose Static.smubin, and broken folders both must refuse.
"""
import os
import re
import struct
import subprocess
import sys
import tempfile

STATIC = "Map/MainField/Static.smubin"
DRAWN_ICONS = {"Dungeon", "Tower", "Hatago", "Village", "RemainsWind", "RemainsWater", "RemainsFire", "RemainsElectric",
               "Labo", "StartPoint", "CheckPoint", "Castle"}


class RefError(Exception):
    pass


# ---------------------------------------------------------------- SARC
def sarc_find(data, name):
    if data[:4] != b"SARC":
        raise ValueError("not a SARC")
    bom = struct.unpack_from(">H", data, 6)[0]
    e = "<" if bom == 0xFFFE else ">"
    hdr_len = struct.unpack_from(e + "H", data, 4)[0]
    data_off = struct.unpack_from(e + "I", data, 0x0C)[0]
    sfat = hdr_len
    if data[sfat:sfat + 4] != b"SFAT":
        raise ValueError("no SFAT")
    sfat_len, count = struct.unpack_from(e + "HH", data, sfat + 4)
    nodes = sfat + sfat_len
    sfnt = nodes + count * 16
    if data[sfnt:sfnt + 4] != b"SFNT":
        raise ValueError("no SFNT")
    names = sfnt + 8
    for i in range(count):
        _h, attr, start, end = struct.unpack_from(e + "IIII", data, nodes + i * 16)
        if attr & 0x01000000:
            off = names + (attr & 0xFFFF) * 4
            n = data[off:data.index(b"\0", off)].decode("utf-8")
            if n == name:
                return data[data_off + start:data_off + end]
    return None


# ---------------------------------------------------------------- Yaz0
def yaz0(data):
    if data[:4] != b"Yaz0":
        return data
    size = struct.unpack_from(">I", data, 4)[0]
    out = bytearray(size)
    src, dst = 16, 0
    while dst < size:
        code = data[src]
        src += 1
        for bit in range(8):
            if dst >= size:
                break
            if code & (0x80 >> bit):
                out[dst] = data[src]
                dst += 1
                src += 1
            else:
                b1, b2 = data[src], data[src + 1]
                src += 2
                dist = ((b1 & 0x0F) << 8 | b2) + 1
                n = b1 >> 4
                if n == 0:
                    n = data[src] + 0x12
                    src += 1
                else:
                    n += 2
                s = dst - dist
                for _ in range(n):
                    out[dst] = out[s]
                    dst += 1
                    s += 1
    return bytes(out)


# ---------------------------------------------------------------- BYML
class Byml:
    def __init__(self, data):
        self.d = data
        if data[:2] == b"YB":
            self.e = "<"
        elif data[:2] == b"BY":
            self.e = ">"
        else:
            raise ValueError("not BYML")
        self.ver = self.u16(2)
        keys_off, strs_off = self.u32(4), self.u32(8)
        root_off = self.u32(12) if self.ver != 1 else self.u32(16)
        self.keys = self.table(keys_off) if keys_off else []
        self.strs = self.table(strs_off) if strs_off else []
        self.root = self.node(self.d[root_off], root_off) if root_off else None

    def u16(self, o):
        return struct.unpack_from(self.e + "H", self.d, o)[0]

    def u32(self, o):
        return struct.unpack_from(self.e + "I", self.d, o)[0]

    def u24(self, o):
        b = self.d[o:o + 3]
        return int.from_bytes(b, "little" if self.e == "<" else "big")

    def table(self, off):
        n = self.u24(off + 1)
        out = []
        for i in range(n):
            s = off + self.u32(off + 4 + 4 * i)
            out.append(self.d[s:self.d.index(b"\0", s)].decode("utf-8"))
        return out

    def node(self, t, off):
        if t == 0xC0:  # array
            n = self.u24(off + 1)
            types = self.d[off + 4:off + 4 + n]
            vals = off + ((4 + n + 3) & ~3)
            return [self.value(types[i], vals + 4 * i) for i in range(n)]
        if t == 0xC1:  # hash
            n = self.u24(off + 1)
            out = {}
            for i in range(n):
                e = off + 4 + 8 * i
                k = self.u24(e)
                out[self.keys[k]] = self.value(self.d[e + 3], e + 4)
            return out
        raise ValueError("node type %x" % t)

    def value(self, t, at):
        if t in (0xC0, 0xC1):
            return self.node(t, self.u32(at))
        if t == 0xA0:
            return self.strs[self.u32(at)]
        if t == 0xD0:
            return bool(self.u32(at))
        if t == 0xD1:
            return struct.unpack_from(self.e + "i", self.d, at)[0]
        if t == 0xD2:
            return struct.unpack_from(self.e + "f", self.d, at)[0]
        if t == 0xD3:
            return self.u32(at)
        if t in (0xD4, 0xD5, 0xD6):  # 64-bit values stored at an offset
            o = self.u32(at)
            f = {0xD4: "q", 0xD5: "Q", 0xD6: "d"}[t]
            return struct.unpack_from(self.e + f, self.d, o)[0]
        if t == 0xFF:
            return None
        raise ValueError("value type %x" % t)


# ---------------------------------------------------------------- reference
def load_static(romfs):
    loose = os.path.join(romfs, STATIC)
    if os.path.isfile(loose):
        with open(loose, "rb") as f:
            return f.read()
    for pack_name in ("Bootup.pack", "TitleBG.pack"):
        pack = os.path.join(romfs, "Pack", pack_name)
        if not os.path.isfile(pack):
            continue
        with open(pack, "rb") as f:
            data = f.read()
        for name in (STATIC, "/" + STATIC):
            blob = sarc_find(data, name)
            if blob is not None:
                return blob
    raise RefError("not found")


def check(s):
    if not re.fullmatch(r"[A-Za-z0-9_\-/.@]*", s):
        raise RefError("unexpected characters in %r" % s)
    return s


def reference_rows(romfs):
    root = Byml(yaz0(load_static(romfs))).root
    markers = root.get("LocationMarker") or []
    found, order, seen = {}, [], {}
    for m in markers:
        mid = m.get("MessageID")
        if m.get("Icon") not in DRAWN_ICONS or not mid:
            continue
        pid = mid
        if pid in seen:
            pid = "%s@%s" % (mid, m.get("WarpDestPosName") or len(seen))
        seen[pid] = True
        order.append(pid)
        save = m.get("SaveFlag")
        if isinstance(save, str) and save.startswith("Location_"):
            found[pid] = save
    points = {}
    for m in markers:
        icon = m.get("Icon")
        if icon not in ("Dungeon", "Tower"):
            continue
        mid = m.get("MessageID")
        if icon == "Dungeon":
            mt = re.fullmatch(r"Dungeon(\d{3})", mid or "")
            if not mt or int(mt.group(1)) > 119:
                continue
            kind, flag = 0, "Open_" + mid
        else:
            mt = re.fullmatch(r"Tower(\d{2})", mid or "")
            if not mt or not (1 <= int(mt.group(1)) <= 15):
                continue
            kind, flag = 1, "MapTower_" + mt.group(1)
        wmap, wpos = m.get("WarpDestMapName"), m.get("WarpDestPosName")
        if not wmap or not wpos:
            raise RefError("%s has no warp destination" % mid)
        if mid in points:
            raise RefError("duplicate id %s" % mid)
        points[mid] = (kind, flag, wmap, wpos)
    shrines = sum(1 for p in points.values() if p[0] == 0)
    towers = sum(1 for p in points.values() if p[0] == 1)
    if shrines != 120 or towers != 15:
        raise RefError("expected 120 shrines + 15 towers")
    for pid, flag in found.items():
        base = pid.split("@")[0]
        want = {"TamurulHatago_02": "Location_TamourHatago2"}.get(base)
        if want is None:
            mt = re.fullmatch(r"Tower(\d\d)", base)
            want = "Location_MapTower" + mt.group(1) if mt else "Location_" + base
        if want != flag:
            raise RefError("name rule")
    rows = []
    for k in sorted(points, key=lambda k: (points[k][0], k)):
        kind, flag, wmap, wpos = points[k]
        clear = "Clear_" + k if kind == 0 else ""
        rows.append(",".join(["P", check(k), str(kind), check(flag), check(clear), check(wmap), check(wpos),
                              check(found.get(k, ""))]))
    for p in order:
        if p not in points and p in found:
            rows.append(",".join(["E", check(p), check(found[p])]))
    return ";".join(rows)


# ---------------------------------------------------------------- made-up RomFS writers
def byml(root):
    """BYML v2, little endian: dicts, lists, strings and ints."""
    keys, strs = set(), set()

    def walk(v):
        if isinstance(v, dict):
            for k, x in v.items():
                keys.add(k)
                walk(x)
        elif isinstance(v, list):
            for x in v:
                walk(x)
        elif isinstance(v, str):
            strs.add(v)
    walk(root)
    keys, strs = sorted(keys), sorted(strs)

    def table(items):
        n = len(items)
        head = 4 + 4 * (n + 1)
        offs, blob = [], b""
        for s in items:
            offs.append(head + len(blob))
            blob += s.encode() + b"\0"
        offs.append(head + len(blob))
        out = bytes([0xC2]) + n.to_bytes(3, "little") + b"".join(struct.pack("<I", o) for o in offs) + blob
        return out + b"\0" * (-len(out) % 4)

    out = bytearray(16)
    key_off = len(out); out += table(keys)
    str_off = len(out); out += table(strs)

    def node(v):
        """Writes a container node, returns its offset."""
        if isinstance(v, dict):
            items = sorted(v.items(), key=lambda kv: keys.index(kv[0]))
            at = len(out)
            out.extend(bytes([0xC1]) + len(items).to_bytes(3, "little") + b"\0" * (8 * len(items)))
            for i, (k, x) in enumerate(items):
                t, val = value(x)
                e = at + 4 + 8 * i
                out[e:e + 8] = keys.index(k).to_bytes(3, "little") + bytes([t]) + struct.pack("<I", val)
            return at
        n = len(v)
        at = len(out)
        pad = (4 + n + 3) & ~3
        out.extend(bytes([0xC0]) + n.to_bytes(3, "little") + b"\0" * (pad - 4) + b"\0" * (4 * n))
        for i, x in enumerate(v):
            t, val = value(x)
            out[at + 4 + i] = t
            out[at + pad + 4 * i:at + pad + 4 * i + 4] = struct.pack("<I", val)
        return at

    def value(x):
        if isinstance(x, (dict, list)):
            return (0xC1 if isinstance(x, dict) else 0xC0), node(x)
        if isinstance(x, str):
            return 0xA0, strs.index(x)
        if isinstance(x, bool):
            return 0xD0, int(x)
        return 0xD1, x & 0xFFFFFFFF

    root_off = node(root)
    out[0:16] = b"YB" + struct.pack("<HIII", 2, key_off, str_off, root_off)
    return bytes(out)


def yaz0_stored(data):
    out = bytearray(b"Yaz0" + struct.pack(">I", len(data)) + b"\0" * 8)
    for i in range(0, len(data), 8):
        chunk = data[i:i + 8]
        out.append((0xFF00 >> len(chunk)) & 0xFF)
        out += chunk
    return bytes(out)


def sarc(files):
    names = sorted(files)
    sfnt = b""
    offs = []
    for n in names:
        offs.append(len(sfnt) // 4)
        sfnt += n.encode() + b"\0"
        sfnt += b"\0" * (-len(sfnt) % 4)
    data, ranges = b"", []
    for n in names:
        data += b"\0" * (-len(data) % 8)
        ranges.append((len(data), len(data) + len(files[n])))
        data += files[n]
    nodes = b"".join(struct.pack("<IIII", 0, 0x01000000 | o, s, e) for o, (s, e) in zip(offs, ranges))
    head_len = 0x14 + 0xC + len(nodes) + 8 + len(sfnt)
    data_off = (head_len + 0x7F) & ~0x7F
    out = (b"SARC" + struct.pack("<HHIIHH", 0x14, 0xFEFF, data_off + len(data), data_off, 0x100, 0) +
           b"SFAT" + struct.pack("<HHI", 0xC, len(names), 0x65) + nodes + b"SFNT" + struct.pack("<HH", 8, 0) + sfnt)
    return out + b"\0" * (data_off - len(out)) + data


def markers(variant):
    cols = "ABCDEFGHIJ"
    m = []
    for i in range(121):   # Dungeon120 is not a base-game shrine: left out
        d = {"Icon": "Dungeon", "MessageID": "Dungeon%03d" % i, "WarpDestMapName": "MainField/%s-%d" % (cols[i % 10], i % 8),
             "WarpDestPosName": "Pos_Shrine%03d" % i, "Translate": {"X": i, "Z": -i}}
        if i % 7:
            d["SaveFlag"] = "Location_Dungeon%03d" % i
        m.append(d)
    for i in range(16):    # Tower00 is left out
        d = {"Icon": "Tower", "MessageID": "Tower%02d" % i, "WarpDestMapName": "MainField/K-%d" % (i % 9),
             "WarpDestPosName": "Pos_Tower%02d" % i}
        if i != 3:
            d["SaveFlag"] = "Location_MapTower%02d" % i
        m.append(d)
    m += [
        {"Icon": "Hatago", "MessageID": "TamurulHatago_02", "SaveFlag": "Location_TamourHatago2"},
        {"Icon": "Village", "MessageID": "Village_A", "SaveFlag": "Location_Village_A"},
        {"Icon": "RemainsFire", "MessageID": "Remains_X", "SaveFlag": "Location_Remains_X", "WarpDestPosName": "Pos_R1"},
        {"Icon": "RemainsFire", "MessageID": "Remains_X", "SaveFlag": "Location_Remains_X", "WarpDestPosName": "Pos_R2"},
        {"Icon": "RemainsFire", "MessageID": "Remains_X", "SaveFlag": "Location_Remains_X"},
        {"Icon": "Labo", "MessageID": "Labo_B"},                                     # no found flag
        {"Icon": "Castle", "MessageID": "Castle_C", "SaveFlag": "Other_Castle_C"},  # not a Location_ flag
        {"Icon": "Shop", "MessageID": "Shop_D", "SaveFlag": "Location_Shop_D"},     # not drawn
        {"Icon": "Village", "SaveFlag": "Location_Nameless"},                       # no MessageID
        {"Icon": "CheckPoint", "MessageID": "Check_E", "SaveFlag": "Location_Check_E"},
    ]
    m = m[::-1] if variant == "reversed" else m
    if variant == "missing_shrine":
        m = [x for x in m if x.get("MessageID") != "Dungeon050"]
    if variant == "bad_flag":
        m.append({"Icon": "Village", "MessageID": "Village_F", "SaveFlag": "Location_Village_G"})
    if variant == "no_warp":
        m[0] = dict(m[0]); del m[0]["WarpDestPosName"]
    return m


def write(root, variant, loose):
    static = yaz0_stored(byml({"LocationMarker": markers(variant), "StartPos": []}))
    if loose:
        path = os.path.join(root, STATIC)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        open(path, "wb").write(static)
    else:
        os.makedirs(os.path.join(root, "Pack"), exist_ok=True)
        open(os.path.join(root, "Pack/Bootup.pack"), "wb").write(sarc({STATIC: static, "Actor/Other.bin": b"x" * 13}))


def main():
    tool = sys.argv[1]
    bad = 0
    cases = [("plain", False, True), ("plain", True, True), ("reversed", False, True),
             ("missing_shrine", False, False), ("bad_flag", False, False), ("no_warp", True, False)]
    for variant, loose, ok in cases:
        with tempfile.TemporaryDirectory() as root:
            write(root, variant, loose)
            try:
                want = reference_rows(root)
            except RefError:
                want = None
            r = subprocess.run([tool, "module-points", root], capture_output=True, text=True)
            got = r.stdout.strip() if r.returncode == 0 else None
            name = "%s (%s)" % (variant, "loose" if loose else "Bootup.pack")
            if (want is not None) != ok:
                print("FAIL %s: the reference %s" % (name, "refused" if want is None else "accepted"))
                bad += 1
            elif got != want:
                print("FAIL %s: C++ %r\n  reference %r" % (name, (got or r.stdout.strip())[:300], (want or "refused")[:300]))
                bad += 1
            else:
                print("ok %s: %s" % (name, "%d rows" % len(want.split(";")) if want else "refused by both"))
    print("module points: %d cases, %d failed" % (len(cases), bad))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
