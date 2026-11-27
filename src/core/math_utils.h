#pragma once

#include <cmath>

#include "core/vec3.h"

// Small shared math helpers used across shading code.

namespace math_utils {

inline constexpr double PI = 3.14159265358979323846;

// Normalizes a vector, returning the fallback when the vector is
// degenerate or non-finite.
inline Vec3 normalize_or(
    const Vec3& value,
    const Vec3& fallback
) {
    const double length_squared = value.length_squared();

    if (!std::isfinite(length_squared) ||
        length_squared < 1e-20) {
        return fallback;
    }

    return value / std::sqrt(length_squared);
}

// Schlick approximation of the Fresnel reflectance for a surface
// with normal-incidence reflectance f0.
inline double fresnel_schlick(double cosine, double f0) {
    return f0
        + (1.0 - f0)
        * std::pow(1.0 - cosine, 5.0);
}

}
