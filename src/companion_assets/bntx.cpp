// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

#include <bc_decoder.h>

#include "companion_assets/astc.h"
#include "companion_assets/bntx.h"
#include "companion_assets/formats.h"

namespace CompanionAssets::Bntx {

namespace {

// BNTX format codes: high byte = layout, low byte = component type (1 unorm, 2 snorm, 5 float,
// 6 srgb).
const char* LayoutName(u32 kind) {
    switch (kind) {
    case 0x02:
        return "R8";
    case 0x07:
        return "R5G6B5";
    case 0x09:
        return "R8G8";
    case 0x0B:
        return "R8G8B8A8";
    case 0x0C:
        return "B8G8R8A8";
    case 0x0E:
        return "R10G10B10A2";
    case 0x1A:
        return "BC1";
    case 0x1B:
        return "BC2";
    case 0x1C:
        return "BC3";
    case 0x1D:
        return "BC4";
    case 0x1E:
        return "BC5";
    case 0x1F:
        return "BC6H";
    case 0x20:
        return "BC7";
    default:
        return nullptr;
    }
}

// ASTC: format code -> block size (16 bytes per block)
bool AstcDims(u32 kind, int& bw, int& bh) {
    static constexpr std::array<std::array<int, 3>, 14> dims{{{0x2D, 4, 4},
                                                              {0x2E, 5, 4},
                                                              {0x2F, 5, 5},
                                                              {0x30, 6, 5},
                                                              {0x31, 6, 6},
                                                              {0x32, 8, 5},
                                                              {0x33, 8, 6},
                                                              {0x34, 8, 8},
                                                              {0x35, 10, 5},
                                                              {0x36, 10, 6},
                                                              {0x37, 10, 8},
                                                              {0x38, 10, 10},
                                                              {0x39, 12, 10},
                                                              {0x3A, 12, 12}}};
    for (const auto& d : dims) {
        if (static_cast<u32>(d[0]) == kind) {
            bw = d[1];
            bh = d[2];
            return true;
        }
    }
    return false;
}

int BlockBytes(u32 kind) {
    switch (kind) {
    case 0x1A:
    case 0x1D:
        return 8;
    case 0x1B:
    case 0x1C:
    case 0x1E:
    case 0x1F:
    case 0x20:
        return 16;
    default:
        return 0;
    }
}

int PlainBpp(u32 kind) {
    switch (kind) {
    case 0x02:
        return 1;
    case 0x07:
    case 0x09:
        return 2;
    case 0x0B:
    case 0x0C:
    case 0x0E:
        return 4;
    default:
        return 0;
    }
}

int DivUp(int a, int b) {
    return (a + b - 1) / b;
}

std::string ReadName(const Bytes& b, std::size_t off) {
    const std::size_t n = b.U16(off);
    return Utf8Replace({b.Ptr(off + 2, n), n});
}

// The snorm BC4/BC5 channel of bcn.py (_snorm_alpha_block), for one 8-byte block.
void SnormChannel(const u8* block, std::array<u8, 16>& out) {
    const int raw0 = block[0] > 127 ? block[0] - 256 : block[0];
    const int raw1 = block[1] > 127 ? block[1] - 256 : block[1];
    const int a0 = std::max(raw0, -127), a1 = std::max(raw1, -127);
    std::array<double, 8> pal{};
    pal[0] = a0;
    pal[1] = a1;
    if (a0 > a1) {
        for (int i = 1; i <= 6; ++i) {
            pal[i + 1] = static_cast<double>((7 - i) * a0 + i * a1) / 7.0;
        }
    } else {
        for (int i = 1; i <= 4; ++i) {
            pal[i + 1] = static_cast<double>((5 - i) * a0 + i * a1) / 5.0;
        }
        pal[6] = -127;
        pal[7] = 127;
    }
    std::array<u8, 8> v{};
    for (int i = 0; i < 8; ++i) {
        // Python's round(): half to even
        v[i] = static_cast<u8>(std::nearbyint((pal[i] + 127) * 255 / 254));
    }
    u64 bits = 0;
    for (int i = 0; i < 6; ++i) {
        bits |= static_cast<u64>(block[2 + i]) << (8 * i);
    }
    for (int i = 0; i < 16; ++i) {
        out[i] = v[(bits >> (3 * i)) & 7];
    }
}

// One 4x4 block of a BCn mip to 64 bytes of RGBA (row-major).
void DecodeBlock(u32 kind, bool snorm, const u8* block, u8* px) {
    switch (kind) {
    case 0x1A:
        bcn::DecodeBc1(block, px, 0, 0, 4, 4);
        return;
    case 0x1B:
        bcn::DecodeBc2(block, px, 0, 0, 4, 4);
        return;
    case 0x1C:
        bcn::DecodeBc3(block, px, 0, 0, 4, 4);
        return;
    case 0x20:
        bcn::DecodeBc7(block, px, 0, 0, 4, 4);
        return;
    case 0x1D: {
        std::array<u8, 16> v{};
        if (snorm) {
            SnormChannel(block, v);
        } else {
            bcn::DecodeBc4(block, v.data(), 0, 0, 4, 4, false);
        }
        for (int i = 0; i < 16; ++i) {
            px[4 * i] = px[4 * i + 1] = px[4 * i + 2] = v[i];
            px[4 * i + 3] = 255;
        }
        return;
    }
    case 0x1E: {
        std::array<u8, 16> r{}, g{};
        if (snorm) {
            SnormChannel(block, r);
            SnormChannel(block + 8, g);
        } else {
            std::array<u8, 32> rg{};
            bcn::DecodeBc5(block, rg.data(), 0, 0, 4, 4, false);
            for (int i = 0; i < 16; ++i) {
                r[i] = rg[2 * i];
                g[i] = rg[2 * i + 1];
            }
        }
        for (int i = 0; i < 16; ++i) {
            px[4 * i] = r[i];
            px[4 * i + 1] = g[i];
            px[4 * i + 2] = 0;
            px[4 * i + 3] = 255;
        }
        return;
    }
    default:
        break;
    }
}

void PlainPixel(u32 kind, const u8* p, u8* o) {
    switch (kind) {
    case 0x0B:
        std::memcpy(o, p, 4);
        return;
    case 0x0C:
        o[0] = p[2];
        o[1] = p[1];
        o[2] = p[0];
        o[3] = p[3];
        return;
    case 0x02:
        o[0] = p[0];
        o[1] = 0;
        o[2] = 0;
        o[3] = 255;
        return;
    case 0x09:
        o[0] = p[0];
        o[1] = p[1];
        o[2] = 0;
        o[3] = 255;
        return;
    case 0x07: {
        const unsigned v = p[0] | p[1] << 8;
        const unsigned r = v >> 11, g = (v >> 5) & 63, b = v & 31;
        o[0] = static_cast<u8>((r << 3) | (r >> 2));
        o[1] = static_cast<u8>((g << 2) | (g >> 4));
        o[2] = static_cast<u8>((b << 3) | (b >> 2));
        o[3] = 255;
        return;
    }
    default:
        return;
    }
}

// Channel sources in comp_sel: 0 zero, 1 one, 2 R, 3 G, 4 B, 5 A; the low byte is the source of
// R, then G, B, A (identity 0x05040302).
void ApplyCompSel(Image& img, u32 comp_sel) {
    std::array<u32, 4> sel{};
    for (int i = 0; i < 4; ++i) {
        sel[i] = (comp_sel >> (8 * i)) & 0xFF;
    }
    if (comp_sel == 0 || (sel[0] == 2 && sel[1] == 3 && sel[2] == 4 && sel[3] == 5)) {
        return;
    }
    for (std::size_t i = 0; i < img.data.size(); i += 4) {
        const std::array<u8, 4> src{img.data[i], img.data[i + 1], img.data[i + 2],
                                    img.data[i + 3]};
        for (int ch = 0; ch < 4; ++ch) {
            const u32 s = sel[ch];
            img.data[i + ch] = s == 0   ? u8{0}
                               : s == 1 ? u8{255}
                               : s <= 5 ? src[s - 2]
                                        : src[ch];
        }
    }
}

} // Anonymous namespace

std::string Texture::FormatName() const {
    const u32 kind = fmt >> 8;
    std::string out;
    if (const char* n = LayoutName(kind)) {
        out = n;
    } else if (int bw, bh; AstcDims(kind, bw, bh)) {
        out = "ASTC" + std::to_string(bw) + "x" + std::to_string(bh);
    } else {
        char hex[16];
        std::snprintf(hex, sizeof(hex), "0x%04x", fmt);
        out = hex;
    }
    switch (fmt & 0xFF) {
    case 1:
        return out;
    case 2:
        return out + "_SNORM";
    case 5:
        return out + "_FLOAT";
    case 6:
        return out + "_SRGB";
    default:
        return out + "_" + std::to_string(fmt & 0xFF);
    }
}

std::vector<Texture> Parse(std::shared_ptr<const std::vector<u8>> file, std::size_t base) {
    const std::span<const u8> all{*file};
    if (base > all.size()) {
        throw FormatError("not BNTX");
    }
    const auto data = all.subspan(base);
    if (data.size() < 0x30 || std::memcmp(data.data(), "BNTX", 4) != 0) {
        throw FormatError("not BNTX");
    }
    const bool little = data[0xC] == 0xFF && data[0xD] == 0xFE;
    const Bytes b{data, little};
    if (!b.Magic(0x20, "NX  ")) {
        throw FormatError("BNTX without NX header");
    }
    const std::size_t count = b.U32(0x24);
    const std::size_t info_arr = b.U64(0x28);
    std::vector<Texture> out;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t p = b.U64(info_arr + 8 * i);
        if (!b.Magic(p, "BRTI")) {
            throw FormatError("BRTI expected");
        }
        const std::size_t f = p + 0x10;
        Texture t;
        t.dim = b.U8(f + 1);
        t.tile_mode = b.U16(f + 2);
        const std::size_t mip_count = b.U16(f + 6);
        t.fmt = b.U32(f + 12);
        t.width = b.S32(f + 20);
        t.height = b.S32(f + 24);
        t.depth = b.S32(f + 28);
        t.array_length = b.U32(f + 32);
        t.block_height_log2 = static_cast<int>(b.U32(f + 36) & 7);
        const std::size_t q = p + 0x10 + 0x2C + 20;
        t.image_size = b.U32(q);
        t.comp_sel = b.U32(q + 8);
        const std::size_t name_addr = b.U64(q + 16);
        const std::size_t ptrs_addr = b.U64(q + 32);
        t.name = ReadName(b, name_addr);
        for (std::size_t m = 0; m < mip_count; ++m) {
            t.mips.push_back(b.U64(ptrs_addr + 8 * m));
        }
        t.file = file;
        t.base = base;
        out.push_back(std::move(t));
    }
    return out;
}

std::vector<Texture> Find(std::shared_ptr<const std::vector<u8>> file) {
    const auto& d = *file;
    for (std::size_t i = 0; i + 4 <= d.size(); ++i) {
        if (d[i] == 'B' && std::memcmp(d.data() + i, "BNTX", 4) == 0 && i + 0x24 <= d.size() &&
            std::memcmp(d.data() + i + 0x20, "NX  ", 4) == 0) {
            return Parse(file, i);
        }
    }
    throw FormatError("no BNTX inside");
}

std::vector<u8> Deswizzle(int width_units, int height_units, int bpu, int block_height,
                          const u8* src, std::size_t src_size) {
    const std::size_t pitch = static_cast<std::size_t>(width_units) * bpu;
    const std::size_t gobs_x = (pitch + 63) / 64;
    const std::size_t bh = static_cast<std::size_t>(block_height);
    std::vector<u8> out(pitch * height_units);
    const std::size_t gob_rows = 8 * bh;
    // The in-GOB offset of each (row % 8, x byte / 16) piece; each 16-byte piece of a row is
    // contiguous in both layouts.
    std::array<std::array<std::size_t, 4>, 8> piece{};
    for (std::size_t r = 0; r < 8; ++r) {
        for (std::size_t xb = 0; xb < 64; xb += 16) {
            piece[r][xb / 16] =
                ((xb % 64) / 32) * 256 + (r / 2) * 64 + ((xb % 32) / 16) * 32 + (r % 2) * 16;
        }
    }
    const std::size_t full16 = pitch / 16 * 16;
    for (std::size_t y = 0; y < static_cast<std::size_t>(height_units); ++y) {
        const std::size_t row_base =
            (y / gob_rows) * 512 * bh * gobs_x + ((y % gob_rows) / 8) * 512;
        const auto& prow = piece[y % 8];
        u8* o = out.data() + y * pitch;
        for (std::size_t xb = 0; xb < full16; xb += 16) {
            const std::size_t s = row_base + (xb / 64) * 512 * bh + prow[(xb % 64) / 16];
            if (s + 16 <= src_size) {
                std::memcpy(o + xb, src + s, 16);
            } else {
                for (std::size_t k = 0; k < 16; ++k) {
                    o[xb + k] = s + k < src_size ? src[s + k] : 0;
                }
            }
        }
        for (std::size_t xb = full16; xb < pitch; ++xb) {
            const std::size_t s =
                row_base + (xb / 64) * 512 * bh + prow[(xb % 64) / 16] + (xb % 16);
            o[xb] = s < src_size ? src[s] : 0;
        }
    }
    return out;
}

LinearMip RawMip(const Texture& tex, int mip, int layer) {
    const u32 kind = tex.fmt >> 8;
    LinearMip m;
    m.fmt = tex.fmt;
    m.comp_sel = tex.comp_sel;
    m.w = std::max(1, tex.width >> mip);
    m.h = std::max(1, tex.height >> mip);
    int astc_w = 0, astc_h = 0;
    if (const int block = BlockBytes(kind); block != 0) {
        if (kind == 0x1F) {
            throw FormatError("texture format " + tex.FormatName() + " not supported");
        }
        m.uw = DivUp(m.w, 4);
        m.uh = DivUp(m.h, 4);
        m.bpu = block;
        m.block = true;
    } else if (AstcDims(kind, astc_w, astc_h)) {
        m.uw = DivUp(m.w, astc_w);
        m.uh = DivUp(m.h, astc_h);
        m.bpu = 16;
        m.block = true;
        m.astc = true;
        m.bw = astc_w;
        m.bh = astc_h;
    } else if (const int bpp = PlainBpp(kind); bpp != 0) {
        if (kind == 0x0E) {
            char msg[48];
            std::snprintf(msg, sizeof(msg), "plain format 0x%02x not supported", kind);
            throw FormatError(msg);
        }
        m.uw = m.w;
        m.uh = m.h;
        m.bpu = bpp;
    } else {
        throw FormatError("texture format " + tex.FormatName() + " not supported");
    }
    if (static_cast<std::size_t>(mip) >= tex.mips.size()) {
        throw FormatError("texture has no mip " + std::to_string(mip));
    }
    const auto& file = *tex.file;
    const std::size_t row_bytes = static_cast<std::size_t>(m.uw) * m.bpu;
    const std::size_t layer_size = tex.image_size / std::max<u32>(1, tex.array_length);
    if (tex.tile_mode == 1) { // linear (pitch)
        const std::size_t start = tex.base + tex.mips[mip] + layer * layer_size;
        const std::size_t pitch = (row_bytes + 31) / 32 * 32;
        m.lin.assign(row_bytes * m.uh, 0);
        for (int y = 0; y < m.uh; ++y) {
            const std::size_t from = start + y * pitch;
            for (std::size_t k = 0; k < row_bytes; ++k) {
                if (from + k < file.size()) {
                    m.lin[y * row_bytes + k] = file[from + k];
                }
            }
        }
        return m;
    }
    int bh = 1 << tex.block_height_log2;
    if (mip != 0) { // the block height shrinks for small mips, as the GPU does
        while (bh > 1 && m.uh <= (bh / 2) * 8) {
            bh /= 2;
        }
    }
    std::size_t start = tex.mips[mip];
    if (layer) {
        start = tex.mips[0] + layer * layer_size + (tex.mips[mip] - tex.mips[0]);
    }
    start += tex.base;
    const u8* src = start < file.size() ? file.data() + start : file.data() + file.size();
    const std::size_t src_size = start < file.size() ? file.size() - start : 0;
    m.lin = Deswizzle(m.uw, m.uh, m.bpu, bh, src, src_size);
    return m;
}

Image DecodeRegion(const LinearMip& m, int x0, int y0, int w, int h) {
    Image out(w, h);
    const u32 kind = m.fmt >> 8;
    const std::size_t row_bytes = static_cast<std::size_t>(m.uw) * m.bpu;
    if (m.block) {
        const bool snorm = (m.fmt & 0xFF) == 2;
        const bool srgb = (m.fmt & 0xFF) == 6;
        const int bw = m.bw, bh = m.bh;
        const int bx0 = x0 / bw, by0 = y0 / bh;
        const int bx1 = std::min(m.uw, DivUp(x0 + w, bw));
        const int by1 = std::min(m.uh, DivUp(y0 + h, bh));
        std::array<u8, 12 * 12 * 4> px{};
        for (int by = by0; by < by1; ++by) {
            for (int bx = bx0; bx < bx1; ++bx) {
                const u8* block = m.lin.data() + by * row_bytes + static_cast<std::size_t>(bx) * m.bpu;
                if (m.astc) {
                    Astc::DecodeBlock(block, bw, bh, srgb, px.data());
                } else {
                    px.fill(0);
                    DecodeBlock(kind, snorm, block, px.data());
                }
                // Copy the part of the block inside the region
                for (int j = 0; j < bh; ++j) {
                    const int y = by * bh + j - y0;
                    if (y < 0 || y >= h) {
                        continue;
                    }
                    const int xs = std::max(bx * bw, x0), xe = std::min(bx * bw + bw, x0 + w);
                    if (xs >= xe) {
                        continue;
                    }
                    std::memcpy(out.Row(y) + static_cast<std::size_t>(xs - x0) * 4,
                                px.data() + static_cast<std::size_t>(j * bw + (xs - bx * bw)) * 4,
                                static_cast<std::size_t>(xe - xs) * 4);
                }
            }
        }
    } else {
        for (int y = 0; y < h && y0 + y < m.uh; ++y) {
            const u8* row = m.lin.data() + (y0 + y) * row_bytes;
            u8* o = out.Row(y);
            for (int x = 0; x < w && x0 + x < m.uw; ++x) {
                PlainPixel(kind, row + static_cast<std::size_t>(x0 + x) * m.bpu, o + 4 * x);
            }
        }
    }
    ApplyCompSel(out, m.comp_sel);
    return out;
}

Image Decode(const LinearMip& m) {
    return DecodeRegion(m, 0, 0, m.w, m.h);
}

} // namespace CompanionAssets::Bntx
