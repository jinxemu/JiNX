// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Python's arithmetic where it differs from C++'s: floor division, round() to an int (half to
// even), sum() of floats (compensated since Python 3.12), slice bounds.

#pragma once

#include <cmath>
#include <cstddef>
#include <utility>

namespace CompanionAssets {

/// a // b for ints (rounds toward minus infinity).
constexpr long long FloorDiv(long long a, long long b) {
    const long long q = a / b;
    return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
}

/// int(round(x)) for a float: half to even.
inline long long PyRoundInt(double x) {
    return static_cast<long long>(std::nearbyint(x));
}

/// Python's sum() of floats (start 0): the first item as it is, then Neumaier's compensated
/// sum as CPython 3.12+ does it.
template <typename It, typename F>
double PySum(It begin, It end, F value) {
    if (begin == end) {
        return 0.0;
    }
    double f = 0.0 + value(*begin);
    double c = 0.0;
    for (++begin; begin != end; ++begin) {
        const double x = value(*begin);
        const double t = f + x;
        if (std::fabs(f) >= std::fabs(x)) {
            c += (f - t) + x;
        } else {
            c += (x - t) + f;
        }
        f = t;
    }
    if (c != 0.0 && std::isfinite(c)) {
        f += c;
    }
    return f;
}

/// The [start, stop) a Python slice [a:b] of a sequence of length n covers.
inline std::pair<std::size_t, std::size_t> PySlice(long long a, long long b, std::size_t n) {
    const auto len = static_cast<long long>(n);
    const auto fix = [len](long long i) {
        if (i < 0) {
            i += len;
            if (i < 0) {
                i = 0;
            }
        } else if (i > len) {
            i = len;
        }
        return i;
    };
    a = fix(a);
    b = fix(b);
    if (b < a) {
        b = a;
    }
    return {static_cast<std::size_t>(a), static_cast<std::size_t>(b)};
}

} // namespace CompanionAssets
