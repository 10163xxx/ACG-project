#pragma once

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

#include "geometry/hittable.h"
#include "materials/isotropic.h"
#include "core/random.h"

class InhomogeneousMedium final : public Hittable {
public:
    InhomogeneousMedium(
        std::shared_ptr<const Hittable> boundary,
        double density,
        const Vec3& albedo,
        const Vec3& emission = Vec3(0.0, 0.0, 0.0)
    )
        : boundary_(std::move(boundary)),
          density_(density),
          phase_function_(
              std::make_shared<Isotropic>(albedo, emission)
          ) {
        if (!boundary_) {
            throw std::invalid_argument(
                "InhomogeneousMedium requires a boundary."
            );
        }

        if (!boundary_->is_closed_volume()) {
            throw std::invalid_argument(
                "ConstantMedium requires a closed volume boundary."
            );
        }

        if (!std::isfinite(density_) || density_ <= 0.0) {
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

    bool hit(
        const Ray& ray,
        const Interval& ray_t,
        HitRecord& record
    ) const override {
        const double ray_length = ray.direction.length();

        if (!std::isfinite(ray_length) || ray_length <= 0.0) {
            return false;
        }

        const std::vector<Interval> intervals =
            medium_intervals(ray, ray_t);

        double completed = 0.0;

        for (const Interval& interval : intervals) {
            const double segment_length =
                (interval.max - interval.min) * ray_length;

            double travelled = 0.0;

            while (true) {
                const double xi = std::clamp(
                    Random::random_double(),
                    0.0,
                    std::nextafter(1.0, 0.0)
                );

                // Sample candidate events from the majorant
                // homogeneous Poisson process.
                travelled += -std::log1p(-xi) / density_;

                if (travelled >= segment_length) {
                    break;
                }

                const double t =
                    interval.min + travelled / ray_length;

                const Vec3 point = ray.at(t);
                const double local_density =
                    density_at(point);

                // Delta tracking: accept a candidate according
                // to the local-to-majorant density ratio.
                if (Random::random_double()
                    < local_density / density_) {
                    record.t = t;
                    record.point = point;
                    record.normal = Vec3(1.0, 0.0, 0.0);
                    record.front_face = true;
                    record.u = 0.0;
                    record.v = 0.0;
                    record.is_volume = true;
                    record.material = phase_function_;

                    // Emission accumulates analytically along the
                    // in-medium length up to this event.
                    record.medium_distance =
                        completed + travelled;

                    return true;
                }
            }

            completed += segment_length;
        }

        return false;
    }

    void all_intersections(
        const Ray& ray,
        const Interval& ray_t,
        std::vector<HitRecord>& intersections
    ) const override {
        (void)ray;
        (void)ray_t;
        (void)intersections;
    }

    bool hit_surface(
        const Ray& ray,
        const Interval& ray_t,
        HitRecord& record
    ) const override {
        (void)ray;
        (void)ray_t;
        (void)record;

        return false;
    }

    Vec3 volume_transmittance(
        const Ray& ray,
        const Interval& ray_t
    ) const override {
        const double ray_length = ray.direction.length();

        if (!std::isfinite(ray_length) || ray_length <= 0.0) {
            return Vec3(1.0, 1.0, 1.0);
        }

        const std::vector<Interval> intervals =
            medium_intervals(ray, ray_t);

        // The density field is an analytic sum of three axis sines
        // over a constant base, so its optical depth along a ray has
        // a closed form. Evaluating it exactly removes the
        // ratio-tracking noise that used to speckle every surface
        // lit through the mist, at lower cost than the stochastic
        // estimator.
        double optical_depth = 0.0;

        for (const Interval& interval : intervals) {
            const double t0 = interval.min;
            const double t1 = interval.max;
            const double dt = t1 - t0;

            if (dt <= 0.0) {
                continue;
            }

            const Vec3 p0 = ray.origin + ray.direction * t0;
            const Vec3 p1 = ray.origin + ray.direction * t1;

            optical_depth += density_ * 0.55 * dt;

            optical_depth += (density_ * 0.15) * sine_integral(
                3.7, p0.x, p1.x, ray.direction.x, dt);

            optical_depth += (density_ * 0.15) * sine_integral(
                4.3, p0.y, p1.y, ray.direction.y, dt);

            optical_depth += (density_ * 0.15) * sine_integral(
                3.1, p0.z, p1.z, ray.direction.z, dt);
        }

        const double transmittance =
            std::exp(-std::min(optical_depth, 40.0));

        return Vec3(transmittance, transmittance, transmittance);
    }

    // Integral of sin(k * coord(t)) over the segment from coord0 to
    // coord1, where coord advances by `direction` per unit t.
    static double sine_integral(
        double k,
        double coord0,
        double coord1,
        double direction,
        double dt
    ) {
        if (std::abs(k * direction) < 1e-9) {
            return std::sin(k * coord0) * dt;
        }

        return (std::cos(k * coord0) - std::cos(k * coord1))
            / (k * direction);
    }

    AABB bounding_box() const override {
        return boundary_->bounding_box();
    }

private:
    std::shared_ptr<const Hittable> boundary_;
    double density_;
    std::shared_ptr<const Material> phase_function_;

    // The local density stays in [0.1 * density_, density_],
    // so density_ remains a valid majorant.
    double density_at(const Vec3& point) const {
        const double pattern = (
            std::sin(3.7 * point.x)
            + std::sin(4.3 * point.y)
            + std::sin(3.1 * point.z)
        ) / 3.0;

        const double density_factor =
            0.55 + 0.45 * pattern;

        return density_ * density_factor;
    }

    std::vector<Interval> medium_intervals(
        const Ray& ray,
        const Interval& ray_t
    ) const {
        const double infinity =
            std::numeric_limits<double>::infinity();

        std::vector<HitRecord> intersections;

        boundary_->all_intersections(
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
};
