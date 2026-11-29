// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// The regions of the map (mapdata.analyze): UI/Map/MainFieldOpenMask/G_OpenMask_NN holds, per
// region NN (one per Skyview Tower), the alpha mask of where it lies, 135 px per cell and a whole
// number of cells wide and high; its place in the grid is not stored, so it is found by laying
// the mask where the "region NN revealed" pictures differ from the unrevealed ones (LOD 4, 27 px)
// and keeping the best fit. The same arithmetic as the Python, so the same places and letters.

#include <algorithm>
#include <cmath>

#include "companion_assets/bntx.h"
#include "companion_assets/pyjson.h"
#include "companion_assets/totk/totk.h"

namespace CompanionAssets::Totk {

namespace {

constexpr int FootThreshold = 40; // summed channel difference that counts as "differs"
constexpr int MinTouch = 3;       // mask pixels (of 18225) that make a region touch a cell
constexpr int Cols = 12, Rows = 10;

std::string MaskPath(int nn) {
    char name[64];
    std::snprintf(name, sizeof(name), "UI/Map/MainFieldOpenMask/G_OpenMask_%02d.bntx", nn);
    return name;
}

Image LoadPicture(GameFiles& files, const std::string& rel) {
    auto data = std::make_shared<const std::vector<u8>>(files.Read(rel));
    const auto textures = Bntx::Find(data);
    return Bntx::Decode(Bntx::RawMip(textures.at(0)));
}

// The (h / f) x (w / f) box downsample: set when more than half of the box is alpha > 128
std::vector<std::vector<bool>> Down(const std::vector<u8>& alpha, int w, int h, int f) {
    std::vector<std::vector<bool>> out;
    const int half = f * f / 2;
    for (int y = 0; y < h / f; ++y) {
        std::vector<bool> row;
        for (int x = 0; x < w / f; ++x) {
            int n = 0;
            for (int yy = 0; yy < f; ++yy) {
                const std::size_t base = static_cast<std::size_t>(y * f + yy) * w + x * f;
                for (int k = 0; k < f; ++k) {
                    n += alpha[base + k] > 128 ? 1 : 0;
                }
            }
            row.push_back(n > half);
        }
        out.push_back(std::move(row));
    }
    return out;
}

// The 27 x 27 block (cx, cy) of a grid as a bit mask
Foot CropBits(const std::vector<std::vector<bool>>& grid, int cx, int cy) {
    Foot bits;
    for (int y = 0; y < FootPx; ++y) {
        const auto& row = grid.at(static_cast<std::size_t>(cy * FootPx + y));
        for (int x = 0; x < FootPx; ++x) {
            if (row.at(static_cast<std::size_t>(cx * FootPx + x))) {
                bits.set(static_cast<std::size_t>(y * FootPx + x));
            }
        }
    }
    return bits;
}

double Ratio(std::size_t a, std::size_t b) {
    return static_cast<double>(a) / static_cast<double>(b);
}

} // Anonymous namespace

int Analysis::Touch(int c, int r, int nn) const {
    const auto it = touch.find({c, r});
    if (it == touch.end()) {
        return 0;
    }
    for (const auto& [region, n] : it->second) {
        if (region == nn) {
            return n;
        }
    }
    return 0;
}

std::vector<std::string> AnalysisFiles(const Catalog& cat) {
    std::vector<std::string> out;
    for (int nn = 1; nn <= Regions; ++nn) {
        out.push_back(MaskPath(nn));
    }
    for (const auto& [cell, lods] : cat.Of('G')) {
        const auto it = lods.find(4);
        if (it == lods.end()) {
            continue;
        }
        const auto& v = it->second;
        const std::size_t n = MaxLetters(v);
        const auto state = PickState(v, n);
        if (n == 0 || !state) {
            continue;
        }
        // The all-revealed picture decides the state; then the ones compared
        out.push_back(v.at({std::string(n, 'T'), *state}));
        const auto add = [&](const std::string& letters) {
            if (const auto f = v.find({letters, *state}); f != v.end()) {
                out.push_back(f->second);
            }
        };
        add(std::string(n, 'F'));
        for (std::size_t i = 0; i < n; ++i) {
            add(std::string(i, 'F') + "T" + std::string(n - i - 1, 'F'));
        }
    }
    return out;
}

Analysis Analyze(GameFiles& files, const Catalog& cat,
                 const std::function<void(const std::string&)>& log) {
    Analysis an;
    // load_masks
    for (int nn = 1; nn <= Regions; ++nn) {
        const Image img = LoadPicture(files, MaskPath(nn));
        Analysis::Mask m;
        m.w = img.w;
        m.h = img.h;
        m.alpha.resize(static_cast<std::size_t>(img.w) * img.h);
        for (std::size_t i = 0; i < m.alpha.size(); ++i) {
            m.alpha[i] = img.data[4 * i + 3];
        }
        an.masks.push_back(std::move(m));
    }
    // _footprints: per cell, the pixels where letter i alone revealed differs from none revealed
    std::map<std::pair<int, int>, std::vector<Foot>> foot;
    for (const auto& [cell, lods] : cat.Of('G')) {
        const auto it = lods.find(4);
        if (it == lods.end()) {
            continue;
        }
        const auto& v = it->second;
        const std::size_t n = MaxLetters(v);
        const auto state = PickState(v, n);
        if (n == 0 || !state) {
            continue;
        }
        const auto load = [&](const std::string& letters) {
            const auto f = v.find({letters, *state});
            if (f == v.end()) {
                throw FormatError("('" + letters + "', '" + *state + "')");
            }
            Image img = LoadPicture(files, f->second);
            if (img.w != FootPx) {
                throw FormatError("map cell " + std::to_string(cell.first) + "-" +
                                  std::to_string(cell.second) + " LOD 4 is " +
                                  std::to_string(img.w) + " px");
            }
            if (img.h < FootPx) {
                throw FormatError("list index out of range");
            }
            return img;
        };
        const Image base = load(std::string(n, 'F'));
        std::vector<Foot> fs;
        for (std::size_t i = 0; i < n; ++i) {
            const Image px = load(std::string(i, 'F') + "T" + std::string(n - i - 1, 'F'));
            Foot bits;
            for (int j = 0; j < FootPx * FootPx; ++j) {
                const std::size_t o = 4 * static_cast<std::size_t>(j);
                if (std::abs(px.data[o] - base.data[o]) + std::abs(px.data[o + 1] - base.data[o + 1]) +
                        std::abs(px.data[o + 2] - base.data[o + 2]) >
                    FootThreshold) {
                    bits.set(static_cast<std::size_t>(j));
                }
            }
            fs.push_back(bits);
        }
        foot[cell] = std::move(fs);
    }
    log("regions: " + std::to_string(foot.size()) + " cells compared");

    // The placement of each mask: the best of the places it fits in the grid
    for (int nn = 1; nn <= Regions; ++nn) {
        const auto& m = an.masks[static_cast<std::size_t>(nn - 1)];
        const int cw = m.w / MaskPx, ch = m.h / MaskPx;
        const auto small = Down(m.alpha, m.w, m.h, MaskPx / FootPx);
        std::vector<std::pair<std::pair<int, int>, Foot>> crops;
        for (int i = 0; i < cw; ++i) {
            for (int j = 0; j < ch; ++j) {
                crops.push_back({{i, j}, CropBits(small, i, j)});
            }
        }
        bool have = false;
        double best = 0;
        int bx = 0, by = 0;
        for (int ox = 0; ox <= Cols - cw; ++ox) {
            for (int oy = 0; oy <= Rows - ch; ++oy) {
                double score = 0.0;
                for (const auto& [ij, crop] : crops) {
                    const auto fs = foot.find({ox + ij.first, oy + ij.second});
                    const std::size_t n = crop.count();
                    if (fs == foot.end()) {
                        if (n > 8) {
                            score -= 2;
                        }
                        continue;
                    }
                    if (n < 2) {
                        continue;
                    }
                    double top = 0.0;
                    for (const auto& f : fs->second) {
                        const std::size_t u = (crop | f).count();
                        const double v = u ? Ratio((crop & f).count(), u) : 0.0;
                        top = std::max(top, v);
                    }
                    score += top;
                }
                if (!have || score > best) {
                    have = true;
                    best = score;
                    bx = ox;
                    by = oy;
                }
            }
        }
        if (!have) {
            throw FormatError("'NoneType' object is not subscriptable");
        }
        an.placement.emplace_back(bx, by);
        const auto counted = std::count_if(crops.begin(), crops.end(),
                                           [](const auto& c) { return c.second.count() >= 2; });
        an.fit.push_back(PyRound(best / static_cast<double>(std::max<long>(1, counted)), 2));
    }
    // Which regions touch which cell (full resolution masks), by how many pixels
    for (int nn = 1; nn <= Regions; ++nn) {
        const auto& m = an.masks[static_cast<std::size_t>(nn - 1)];
        const auto [ox, oy] = an.placement[static_cast<std::size_t>(nn - 1)];
        for (int j = 0; j < m.h / MaskPx; ++j) {
            for (int i = 0; i < m.w / MaskPx; ++i) {
                int n = 0;
                for (int y = 0; y < MaskPx; ++y) {
                    const std::size_t base = static_cast<std::size_t>(j * MaskPx + y) * m.w + i * MaskPx;
                    for (int x = 0; x < MaskPx; ++x) {
                        n += m.alpha[base + x] > 128 ? 1 : 0;
                    }
                }
                if (n >= MinTouch) {
                    an.touch[{ox + i, oy + j}].emplace_back(nn, n);
                }
            }
        }
    }
    // The letters of each cell
    for (const auto& [key, fs] : foot) {
        const std::size_t n = fs.size();
        std::vector<std::pair<int, int>> t;
        if (const auto it = an.touch.find(key); it != an.touch.end()) {
            t = it->second;
        }
        std::stable_sort(t.begin(), t.end(),
                         [](const auto& a, const auto& b) { return a.second > b.second; });
        std::vector<int> regs;
        for (std::size_t i = 0; i < t.size() && i < n; ++i) {
            regs.push_back(t[i].first);
        }
        std::sort(regs.begin(), regs.end());
        if (regs.size() == n) {
            an.letters[key] = regs;
            continue;
        }
        an.unresolved.push_back(key);
        // Fewer regions than letters: each region on the letter whose footprint it matches best
        std::vector<int> seq(n, 0);
        std::map<int, Foot> crops;
        for (const int nn : regs) {
            const auto& m = an.masks[static_cast<std::size_t>(nn - 1)];
            const auto [ox, oy] = an.placement[static_cast<std::size_t>(nn - 1)];
            const auto small = Down(m.alpha, m.w, m.h, MaskPx / FootPx);
            crops[nn] = CropBits(small, key.first - ox, key.second - oy);
        }
        std::vector<bool> used(n, false);
        for (const int nn : regs) {
            std::vector<std::pair<double, int>> scored;
            for (std::size_t i = 0; i < n; ++i) {
                const auto& f = fs[i];
                scored.emplace_back(Ratio((crops[nn] & f).count(),
                                          std::max<std::size_t>(1, (crops[nn] | f).count())),
                                    static_cast<int>(i));
            }
            std::sort(scored.begin(), scored.end(), std::greater<>{});
            for (const auto& [s, i] : scored) {
                if (!used[static_cast<std::size_t>(i)]) {
                    used[static_cast<std::size_t>(i)] = true;
                    seq[static_cast<std::size_t>(i)] = nn;
                    break;
                }
            }
        }
        an.letters[key] = seq;
    }
    std::sort(an.unresolved.begin(), an.unresolved.end());
    log("regions: placed " + std::to_string(an.placement.size()) + " masks, " +
        std::to_string(an.letters.size()) + " cells with letters, " +
        std::to_string(an.unresolved.size()) + " with an unresolved letter");
    return an;
}

} // namespace CompanionAssets::Totk
