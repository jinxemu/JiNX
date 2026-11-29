// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Tracing of raster masks into closed outlines (trace.py). The order of the rings and of their
// corners is the Python's, so the outlines written from them match.

#pragma once

#include <vector>

#include "common/common_types.h"

namespace CompanionAssets::Trace {

struct Point {
    int x;
    int y;
    bool operator==(const Point&) const = default;
};
using Ring = std::vector<Point>;

/// The outlines of the 1 pixels of a w x h raster (one byte per pixel, 0 or 1): closed rings of
/// corner points, the inside on the right-hand side (outer rings one way, holes the other).
std::vector<Ring> Rings(const std::vector<u8>& raster, int w, int h);
/// The signed area of a ring (shoelace / 2).
double Area(const Ring& ring);
/// Douglas-Peucker on a closed ring, split at its two farthest corners.
Ring Simplify(const Ring& ring, double eps);

} // namespace CompanionAssets::Trace
