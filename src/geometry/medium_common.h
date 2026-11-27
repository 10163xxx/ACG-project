#pragma once

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <vector>

#include "core/vec3.h"
#include "geometry/hittable.h"

// Validation and interval bookkeeping shared by the participating
// media (ConstantMedium, InhomogeneousMedium).

// Throws for a medium constructed with a missing or non-closed
// boundary, a non-positive density, or an out-of-range albedo.
inline void validate_medium_construction(
    const std::shared_ptr<const Hittable>& boundary,
    double density,
    const Vec3& albedo
) {
    if (!boundary) {
        throw std::invalid_argument(
            "Medium requires a boundary."
        );
    }

    if (!boundary->is_closed_volume()) {
        throw std::invalid_argument(
            "Medium requires a closed volume boundary."
        );
    }

    if (!std::isfinite(density) || density <= 0.0) {
        throw std::invalid_argument(
            "Medium density must be finite and positive."
        );
    }

    if (!std::isfinite(albedo.x)
        || !std::isfinite(albedo.y)
        || !std::isfinite(albedo.z)
        || albedo.x < 0.0 || albedo.x > 1.0
        || albedo.y < 0.0 || albedo.y > 1.0
        || albedo.z < 0.0 || albedo.z > 1.0) {
        throw std::invalid_argument(
            "Medium albedo must be in [0, 1]."
        );
    }
}

// Enter/exit intervals of the closed boundary volume along the
// ray, clipped to ray_t. The boundary must report an even number
// of intersections in sorted order.
inline std::vector<Interval> medium_intervals(
    const std::shared_ptr<const Hittable>& boundary,
    const Ray& ray,
    const Interval& ray_t
) {
    const double infinity =
        std::numeric_limits<double>::infinity();

    std::vector<HitRecord> intersections;

    boundary->all_intersections(
        ray,
        Interval(-infinity, infinity),
        intersections
    );

    std::sort(
        intersections.begin(),
        intersections.end(),
        [](const HitRecord& a, const HitRecord& b) {
            return a.t < b.t;
        }
    );

    std::vector<Interval> intervals;
    intervals.reserve(intersections.size() / 2);

    for (std::size_t i = 0;
         i + 1 < intersections.size();
         i += 2) {
        const double t_enter =
            std::max(intersections[i].t, ray_t.min);

        const double t_exit =
            std::min(intersections[i + 1].t, ray_t.max);

        if (t_enter < t_exit) {
            intervals.emplace_back(t_enter, t_exit);
        }
    }

    return intervals;
}
