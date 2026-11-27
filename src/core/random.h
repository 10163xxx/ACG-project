#pragma once

#include <cmath>
#include <cstdint>
#include <random>
#include <limits>

#include "core/vec3.h"

namespace Random {

    inline std::mt19937_64& engine() {
        static thread_local std::mt19937_64 rng{
            std::random_device{}()
        };
        return rng;
    }

    inline void seed(std::uint64_t value) {
        engine().seed(value);
    }

    // One uniform double in [0, 1) from a single 64-bit draw:
    // the top 53 bits become the mantissa. Equivalent quality to
    // generate_canonical for rendering purposes, without the
    // per-call loop and division.
    inline double random_double() {
        return static_cast<double>(engine()() >> 11)
            * (1.0 / 9007199254740992.0);
    }

    inline double random_double(double min, double max) {
        return min + (max - min) * random_double();
    }

    inline Vec3 random_vec(
        double min = 0.0,
        double max = 1.0
    ) {
        return {
            random_double(min, max),
            random_double(min, max),
            random_double(min, max)
        };
    }

    inline Vec3 random_in_unit_sphere() {
        while (true) {
            const Vec3 p = random_vec(-1.0, 1.0);
            if (p.length_squared() < 1.0) {
                return p;
            }
        }
    }

    inline Vec3 random_unit_vector() {
        while (true) {
            const Vec3 p = random_in_unit_sphere();
            const double len_sq = p.length_squared();

            if (len_sq > 1e-24) {
                return p / std::sqrt(len_sq);
            }
        }
    }

    inline Vec3 random_in_hemisphere(const Vec3& normal) {
        const Vec3 p = random_unit_vector();

        if (dot(p, normal) > 0.0) {
            return p;
        }

        return -p;
    }
}
