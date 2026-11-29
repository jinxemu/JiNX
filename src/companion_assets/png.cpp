// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <system_error>

#include <zlib.h>

#include "companion_assets/png.h"

namespace CompanionAssets {

namespace {

void PutU32(std::vector<u8>& out, u32 v) {
    out.push_back(static_cast<u8>(v >> 24));
    out.push_back(static_cast<u8>(v >> 16));
    out.push_back(static_cast<u8>(v >> 8));
    out.push_back(static_cast<u8>(v));
}

u32 GetU32(const u8* p) {
    return static_cast<u32>(p[0]) << 24 | static_cast<u32>(p[1]) << 16 |
           static_cast<u32>(p[2]) << 8 | p[3];
}

void Chunk(std::vector<u8>& out, const char* type, std::span<const u8> body) {
    PutU32(out, static_cast<u32>(body.size()));
    const std::size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), body.begin(), body.end());
    const uLong crc = crc32(0L, out.data() + start, static_cast<uInt>(out.size() - start));
    PutU32(out, static_cast<u32>(crc));
}

int Paeth(int a, int b, int c) {
    const int p = a + b - c;
    const int pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
    return pa <= pb && pa <= pc ? a : (pb <= pc ? b : c);
}

constexpr std::array<u8, 8> Signature{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};

} // Anonymous namespace

std::vector<u8> EncodePng(const Image& img, int level) {
    const bool alpha = !IsOpaque(img);
    const int ch = alpha ? 4 : 3;
    const std::size_t stride = static_cast<std::size_t>(img.w) * ch;
    std::vector<u8> raw((stride + 1) * img.h);
    std::vector<u8> cur(stride), prev(stride, 0);
    std::array<std::vector<u8>, 5> trial;
    for (auto& t : trial) {
        t.resize(stride);
    }
    for (int y = 0; y < img.h; ++y) {
        const u8* src = img.Row(y);
        if (alpha) {
            std::memcpy(cur.data(), src, stride);
        } else {
            for (int x = 0; x < img.w; ++x) {
                cur[3 * x] = src[4 * x];
                cur[3 * x + 1] = src[4 * x + 1];
                cur[3 * x + 2] = src[4 * x + 2];
            }
        }
        // The filter with the smallest sum of absolute (signed) bytes, as libpng picks it
        u64 best_sum = ~u64{0};
        int best = 0;
        for (int f = 0; f < 5; ++f) {
            u64 sum = 0;
            auto& t = trial[f];
            for (std::size_t i = 0; i < stride; ++i) {
                const int a = i >= static_cast<std::size_t>(ch) ? cur[i - ch] : 0;
                const int b = prev[i];
                const int c = i >= static_cast<std::size_t>(ch) ? prev[i - ch] : 0;
                int pred = 0;
                switch (f) {
                case 1:
                    pred = a;
                    break;
                case 2:
                    pred = b;
                    break;
                case 3:
                    pred = (a + b) >> 1;
                    break;
                case 4:
                    pred = Paeth(a, b, c);
                    break;
                default:
                    break;
                }
                const u8 v = static_cast<u8>(cur[i] - pred);
                t[i] = v;
                sum += v < 128 ? v : 256 - v;
            }
            if (sum < best_sum) {
                best_sum = sum;
                best = f;
            }
        }
        u8* o = raw.data() + y * (stride + 1);
        o[0] = static_cast<u8>(best);
        std::memcpy(o + 1, trial[best].data(), stride);
        std::swap(prev, cur);
    }

    uLongf zsize = compressBound(static_cast<uLong>(raw.size()));
    std::vector<u8> z(zsize);
    z_stream zs{};
    deflateInit2(&zs, level, Z_DEFLATED, 15, 8, Z_FILTERED);
    zs.next_in = raw.data();
    zs.avail_in = static_cast<uInt>(raw.size());
    zs.next_out = z.data();
    zs.avail_out = static_cast<uInt>(z.size());
    deflate(&zs, Z_FINISH);
    z.resize(zs.total_out);
    deflateEnd(&zs);

    std::vector<u8> out(Signature.begin(), Signature.end());
    std::vector<u8> ihdr;
    PutU32(ihdr, static_cast<u32>(img.w));
    PutU32(ihdr, static_cast<u32>(img.h));
    ihdr.insert(ihdr.end(), {8, static_cast<u8>(alpha ? 6 : 2), 0, 0, 0});
    Chunk(out, "IHDR", ihdr);
    Chunk(out, "IDAT", z);
    Chunk(out, "IEND", {});
    return out;
}

bool WriteFileAtomic(const std::filesystem::path& path, std::span<const u8> data) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    auto tmp = path;
    tmp += ".tmp";
    std::FILE* file = std::fopen(tmp.string().c_str(), "wb");
    if (file == nullptr) {
        return false;
    }
    const bool written = data.empty() || std::fwrite(data.data(), 1, data.size(), file) == data.size();
    const bool closed = std::fclose(file) == 0;
    if (!written || !closed) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    return true;
}

bool WritePng(const std::filesystem::path& path, const Image& img, int level) {
    return WriteFileAtomic(path, EncodePng(img, level));
}

std::optional<std::pair<int, int>> PngSize(std::span<const u8> d) {
    if (d.size() < 33 || std::memcmp(d.data(), Signature.data(), 8) != 0 ||
        std::memcmp(d.data() + 12, "IHDR", 4) != 0) {
        return std::nullopt;
    }
    const uLong crc = crc32(0L, d.data() + 12, 17);
    if (static_cast<u32>(crc) != GetU32(d.data() + 29)) {
        return std::nullopt;
    }
    return std::pair{static_cast<int>(GetU32(d.data() + 16)), static_cast<int>(GetU32(d.data() + 20))};
}

std::optional<Image> DecodePng(std::span<const u8> d) {
    if (d.size() < 8 || std::memcmp(d.data(), Signature.data(), 8) != 0) {
        return std::nullopt;
    }
    std::size_t p = 8;
    int w = 0, h = 0, ctype = -1;
    std::vector<u8> idat;
    while (p + 12 <= d.size()) {
        const std::size_t n = GetU32(d.data() + p);
        if (p + 12 + n > d.size()) {
            return std::nullopt;
        }
        const u8* type = d.data() + p + 4;
        const u8* body = d.data() + p + 8;
        if (std::memcmp(type, "IHDR", 4) == 0 && n >= 13) {
            w = static_cast<int>(GetU32(body));
            h = static_cast<int>(GetU32(body + 4));
            if (body[8] != 8 || body[12] != 0) {
                return std::nullopt;
            }
            ctype = body[9];
        } else if (std::memcmp(type, "IDAT", 4) == 0) {
            idat.insert(idat.end(), body, body + n);
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            break;
        }
        p += 12 + n;
    }
    const int ch = ctype == 0 ? 1 : ctype == 2 ? 3 : ctype == 4 ? 2 : ctype == 6 ? 4 : 0;
    if (ch == 0 || w <= 0 || h <= 0) {
        return std::nullopt;
    }
    const std::size_t stride = static_cast<std::size_t>(w) * ch;
    std::vector<u8> raw((stride + 1) * h);
    uLongf raw_size = static_cast<uLongf>(raw.size());
    if (uncompress(raw.data(), &raw_size, idat.data(), static_cast<uLong>(idat.size())) != Z_OK ||
        raw_size != raw.size()) {
        return std::nullopt;
    }
    Image img(w, h);
    std::vector<u8> prev(stride, 0), line(stride);
    for (int y = 0; y < h; ++y) {
        const u8 f = raw[y * (stride + 1)];
        const u8* src = raw.data() + y * (stride + 1) + 1;
        for (std::size_t i = 0; i < stride; ++i) {
            const int a = i >= static_cast<std::size_t>(ch) ? line[i - ch] : 0;
            const int b = prev[i];
            const int c = i >= static_cast<std::size_t>(ch) ? prev[i - ch] : 0;
            int pred = 0;
            switch (f) {
            case 1:
                pred = a;
                break;
            case 2:
                pred = b;
                break;
            case 3:
                pred = (a + b) >> 1;
                break;
            case 4:
                pred = Paeth(a, b, c);
                break;
            default:
                break;
            }
            line[i] = static_cast<u8>(src[i] + pred);
        }
        u8* o = img.Row(y);
        for (int x = 0; x < w; ++x) {
            const u8* px = line.data() + static_cast<std::size_t>(x) * ch;
            switch (ch) {
            case 4:
                std::memcpy(o + 4 * x, px, 4);
                break;
            case 3:
                o[4 * x] = px[0];
                o[4 * x + 1] = px[1];
                o[4 * x + 2] = px[2];
                o[4 * x + 3] = 255;
                break;
            case 2:
                o[4 * x] = o[4 * x + 1] = o[4 * x + 2] = px[0];
                o[4 * x + 3] = px[1];
                break;
            default:
                o[4 * x] = o[4 * x + 1] = o[4 * x + 2] = px[0];
                o[4 * x + 3] = 255;
                break;
            }
        }
        std::swap(prev, line);
    }
    return img;
}

} // namespace CompanionAssets
