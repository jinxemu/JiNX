// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// The course camera and the picture's fit: see mk8dx.h.

#include <algorithm>
#include <cmath>

#include "companion_assets/mk8dx/mk8dx.h"
#include "companion_assets/pyjson.h"

namespace CompanionAssets::Mk8dx {

namespace {

using Vec = std::array<double, 3>;

Vec Sub(const Vec& a, const Vec& b) {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

Vec Cross(const Vec& a, const Vec& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

double Dot(const Vec& a, const Vec& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

double Length(const Vec& a) {
    return std::sqrt(Dot(a, a));
}

Vec Scale(const Vec& a, double s) {
    return {a[0] * s, a[1] * s, a[2] * s};
}

// A direction needs a length that survives normalizing (and is not a float error left over from
// a subtraction).
constexpr double MinLength = 1e-6;

Vec Normalized(const Vec& a) {
    const double len = Length(a);
    if (!(len > MinLength)) {
        throw FormatError("course camera has no direction");
    }
    return Scale(a, 1.0 / len);
}

// A matrix entry as it is written: 6 digits, no negative zero.
double Clean(double v) {
    const double r = PyRound(v, 6);
    return r == 0.0 ? 0.0 : r;
}

} // Anonymous namespace

MapCamera ParseMapCamera(std::span<const u8> data) {
    if (data.size() < CameraRecordSize) {
        throw FormatError("course camera: " + std::to_string(data.size()) + " bytes, need " +
                          std::to_string(CameraRecordSize));
    }
    const Bytes b{data, true};
    double v[11];
    for (std::size_t i = 0; i < 11; ++i) {
        v[i] = b.F32(4 * i);
        if (!std::isfinite(v[i])) {
            throw FormatError("course camera: a number is not finite");
        }
    }
    MapCamera cam;
    cam.position = {v[0], v[1], v[2]};
    cam.target = {v[3], v[4], v[5]};
    cam.up = {v[6], v[7], v[8]};
    cam.width = v[9];
    cam.height = v[10];
    if (!(cam.width > 0) || !(cam.height > 0)) {
        throw FormatError("course camera: no picture size");
    }
    // The basis must exist
    ProjectToMap(cam, 1, 1);
    return cam;
}

ToMap ProjectToMap(const MapCamera& cam, int tex_w, int tex_h, double y_scale) {
    const Vec f = Normalized(Sub(cam.target, cam.position));
    const Vec r = Normalized(Cross(f, cam.up));
    const Vec u = Cross(r, f);
    const double sx = tex_w / cam.width;
    const double sy = tex_h / cam.height;
    ToMap m;
    for (int i = 0; i < 3; ++i) {
        const double k = i == 1 ? y_scale : 1.0;
        m[0][static_cast<std::size_t>(i)] = Clean(r[static_cast<std::size_t>(i)] * sx * k);
        m[1][static_cast<std::size_t>(i)] = Clean(-u[static_cast<std::size_t>(i)] * sy * k);
    }
    m[0][3] = Clean(tex_w * 0.5 - Dot(cam.target, r) * sx);
    m[1][3] = Clean(tex_h * 0.5 + Dot(cam.target, u) * sy);
    return m;
}

std::array<double, 2> Apply(const ToMap& m, double x, double y, double z) {
    return {m[0][0] * x + m[0][1] * y + m[0][2] * z + m[0][3],
            m[1][0] * x + m[1][1] * y + m[1][2] * z + m[1][3]};
}

std::optional<Fit> FitOf(const Image& pic) {
    int x0 = pic.w, y0 = pic.h, x1 = -1, y1 = -1;
    for (int y = 0; y < pic.h; ++y) {
        const u8* row = pic.Row(y);
        for (int x = 0; x < pic.w; ++x) {
            if (row[4 * x + 3] > 0) {
                x0 = std::min(x0, x);
                x1 = std::max(x1, x);
                y0 = std::min(y0, y);
                y1 = std::max(y1, y);
            }
        }
    }
    if (x1 < 0) {
        return std::nullopt;
    }
    const double w = x1 + 1 - x0;
    const double h = y1 + 1 - y0;
    const double grow = 0.02 * std::max(w, h);
    const double side = std::min(std::max(w, h) + 2 * grow, static_cast<double>(std::min(pic.w, pic.h)));
    const double cx = x0 + w / 2;
    const double cy = y0 + h / 2;
    const double u0 = std::clamp(cx - side / 2, 0.0, pic.w - side);
    const double v0 = std::clamp(cy - side / 2, 0.0, pic.h - side);
    const double w_max = pic.w;
    const double h_max = pic.h;
    return Fit{PyRound(u0, 2), PyRound(v0, 2), std::min(PyRound(u0 + side, 2), w_max),
               std::min(PyRound(v0 + side, 2), h_max)};
}

} // namespace CompanionAssets::Mk8dx
