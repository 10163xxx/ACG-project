#pragma once

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>
#include <memory>

#include "core/ray.h"
#include "core/interval.h"
#include "core/vec3.h"
#include "core/random.h"
#include "geometry/hittable.h"
#include "geometry/hittable_list.h"
#include "geometry/medium_state.h"
#include "materials/point_light.h"
#include "materials/material.h"
#include "materials/environment_map.h"
#include "integrator/mis.h"
#include "integrator/direct_lighting.h"

// Auxiliary buffers for denoising, recorded by trace() per sample.
// They describe the first diffuse surface a camera path reaches, so
// glass and water in front are looked through.
struct PathAux {
    bool has_diffuse = false;
    Vec3 normal;        // world-space shading normal
    Vec3 albedo;        // diffuse reflectance of that surface
    double depth = 0.0; // distance from the camera
};

class PathTracer {
public:
    explicit PathTracer(
        int max_depth = 20,
        int russian_roulette_start_depth = 5,
        double firefly_clamp = 0.0,
        bool next_event_estimation = true
    )
        : max_depth_(max_depth),
          russian_roulette_start_depth_(
              russian_roulette_start_depth
          ),
          firefly_clamp_(firefly_clamp),
          next_event_estimation_(next_event_estimation) {
        if (max_depth_ <= 0) {
            throw std::invalid_argument(
                "PathTracer max_depth must be positive."
            );
        }

        if (russian_roulette_start_depth_ <= 0) {
            throw std::invalid_argument(
                "Russian Roulette start depth must be positive."
            );
        }
    }

    Vec3 trace(
        const Ray& initial_ray,
        const Hittable& world,
        const HittableList& scene_objects,
        const std::vector<PointLight>* point_lights = nullptr,
        const EnvironmentMap* environment = nullptr,
        const std::vector<std::size_t>* precomputed_light_indices = nullptr,
        PathAux* aux = nullptr
    ) const {
        Ray ray = initial_ray;

        if (aux != nullptr) {
            *aux = PathAux();
        }

        Vec3 throughput(1.0, 1.0, 1.0);
        Vec3 radiance(0.0, 0.0, 0.0);
        MediumState active_media;

        if (!world.initialize_medium_state(
                initial_ray.origin,
                active_media)) {
            throw std::runtime_error(
                "Failed to initialize the camera ray medium state."
            );
        }

        const Interval ray_interval(
            0.001,
            std::numeric_limits<double>::infinity()
        );

        bool previous_scatter_used_nee = false;
        double previous_bsdf_pdf = 0.0;
        int previous_area_light_samples =
            DirectLighting::AREA_LIGHT_SAMPLES;
        Vec3 previous_scatter_point;

        const std::vector<std::size_t> owned_light_indices =
            precomputed_light_indices == nullptr
                ? DirectLighting::collect_light_indices(scene_objects)
                : std::vector<std::size_t>{};

        const std::vector<std::size_t>& light_indices =
            precomputed_light_indices != nullptr
                ? *precomputed_light_indices
                : owned_light_indices;

        for (int depth = 0; depth < max_depth_; ++depth) {
            HitRecord hit;

            if (!world.hit(ray, ray_interval, hit)) {
                const Vec3 environment_radiance =
                    environment != nullptr
                        ? environment->evaluate(ray.direction)
                        : background(ray);

                double environment_weight = 1.0;

                if (environment != nullptr
                    && previous_scatter_used_nee) {
                    const double environment_pdf =
                        environment->pdf(ray.direction);

                        environment_weight =
                            mis::power_heuristic(
                                previous_bsdf_pdf,
                                DirectLighting::BSDF_SAMPLES,
                                environment_pdf,
                                DirectLighting::ENVIRONMENT_LIGHT_SAMPLES
                            );
                }

                Vec3 environment_contribution =
                    throughput
                    * environment_radiance
                    * environment_weight;

                // Camera-visible sky stays exact; indirect rays that
                // glance off a glossy lobe into a very bright sky are
                // the classic firefly source, so cap them.
                if (depth > 0) {
                    environment_contribution =
                        clamp_firefly(environment_contribution);
                }

                radiance = radiance
                    + environment_contribution;

                break;
            }

            // Only the innermost active medium attenuates this segment.
            if (!active_media.empty()) {
                const double segment_distance =
                    hit.t * ray.direction.length();

                if (std::isfinite(segment_distance) &&
                    segment_distance >= 0.0) {
                    const Vec3 absorption =
                        active_media.current_absorption();

                    throughput = throughput * Vec3(
                        std::exp(-absorption.x * segment_distance),
                        std::exp(-absorption.y * segment_distance),
                        std::exp(-absorption.z * segment_distance)
                    );
                }

                if (throughput.near_zero()) {
                    break;
                }
            }

            // Advance the ray-cone radius to the hit point.
            // Ray directions are not guaranteed to be normalized,
            // so convert the hit parameter to world-space distance.
            const double ray_length =
                ray.direction.length();

            const double hit_distance =
                hit.t * ray_length;

            if (std::isfinite(hit_distance) &&
                hit_distance >= 0.0 &&
                std::isfinite(ray.cone_width) &&
                std::isfinite(ray.cone_spread) &&
                ray.cone_width >= 0.0 &&
                ray.cone_spread >= 0.0) {
                hit.ray_cone_width =
                    ray.cone_width
                    + hit_distance * ray.cone_spread;

                hit.has_ray_cone =
                    std::isfinite(hit.ray_cone_width);
            }

            if (!hit.material) {
                break;
            }

            const Vec3 emitted = hit.material->emitted(hit);

            double emission_weight = 1.0;

            if (previous_scatter_used_nee
                && !emitted.near_zero()) {
                const double light_pdf =
                    DirectLighting::light_solid_angle_pdf_for_hit(
                        ray,
                        hit,
                        previous_scatter_point,
                        world,
                        scene_objects,
                        light_indices
                    );

                emission_weight =
                    mis::power_heuristic(
                        previous_bsdf_pdf,
                        DirectLighting::BSDF_SAMPLES,
                        light_pdf,
                        previous_area_light_samples
                    );
            }

            // Denoiser guides: capture the first diffuse surface, or
            // a specular surface that carries visible detail (the
            // rippled pond), so the filter preserves that detail
            // instead of smoothing it through to what lies behind.
            if (aux != nullptr && !aux->has_diffuse
                    && !hit.is_volume && hit.material != nullptr
                    && (hit.material->supports_direct_lighting()
                        || hit.material->wants_denoiser_guide())) {
                aux->has_diffuse = true;
                aux->normal = hit.get_shading_normal();
                aux->albedo = hit.material->diffuse_albedo(hit);
                aux->depth = hit.t;
            }

            Vec3 emission_contribution =
                throughput * emitted * emission_weight;

            if (depth > 0) {
                emission_contribution =
                    clamp_firefly(emission_contribution);
            }

            radiance = radiance + emission_contribution;

            // Volumetric emission: analytic accumulation of the
            // emitting medium's radiance along the in-medium length
            // that ends at this scattering event.
            if (hit.is_volume && hit.medium_distance > 0.0) {
                const Vec3 medium_emission =
                    hit.material->volumetric_emission();

                if (!medium_emission.near_zero()) {
                    radiance = radiance
                        + throughput
                        * medium_emission
                        * hit.medium_distance;
                }
            }

            // Without next-event estimation every emitter is reached
            // by BSDF sampling alone: no shadow rays are cast, and
            // the emission and environment hits below keep their full
            // weight because no light-sampled strategy shares them.
            Vec3 direct_lighting(0.0, 0.0, 0.0);

            if (next_event_estimation_) {
                direct_lighting = hit.is_volume
                    ? DirectLighting::estimate_volume_lighting(
                        hit,
                        *hit.material,
                        ray,
                        world,
                        &scene_objects,
                        light_indices,
                        point_lights,
                        environment
                    )
                    : DirectLighting::estimate_surface_lighting(
                        hit,
                        *hit.material,
                        ray,
                        world,
                        &scene_objects,
                        light_indices,
                        point_lights,
                        environment
                    );
            }

            Vec3 direct_contribution =
                throughput * direct_lighting;

            // Point-light NEE on glossy lobes has no MIS counterpart
            // to balance its variance, so its rare near-peak samples
            // are the main firefly source on foliage; cap them at
            // every depth.
            direct_contribution = clamp_firefly(direct_contribution);

            radiance = radiance + direct_contribution;

            Vec3 attenuation;
            Ray scattered;
            ScatterSampleInfo scatter_info;

            MediumState::Transition medium_transition;

            // Opaque geometry may intersect a dielectric boundary
            // (foliage drooping into water, stones half-buried in a
            // medium, ...). When the tracked medium then disagrees
            // with the geometric side of a hit, scatter without a
            // medium change instead of aborting the render.
            bool medium_transition_valid = false;

            if (hit.material->is_medium_boundary()) {
                medium_transition_valid =
                    active_media.prepare_transition(
                        hit,
                        medium_transition);

                if (medium_transition_valid) {
                    scatter_info.incident_ior =
                        medium_transition.incident_ior;

                    scatter_info.transmitted_ior =
                        medium_transition.transmitted_ior;

                    scatter_info.incident_dispersion_channel =
                        medium_transition.incident_channel;
                } else {
                    const double same_ior =
                        active_media.empty()
                            ? 1.0
                            : active_media.current_ior();

                    scatter_info.incident_ior = same_ior;
                    scatter_info.transmitted_ior = same_ior;
                }
            }

            if (!hit.material->scatter(
                    ray,
                    hit,
                    attenuation,
                    scattered,
                    scatter_info)) {
                break;
            }

            // Update the medium state only after actual transmission.
            // Reflection and total internal reflection leave it unchanged.
            if (scatter_info.is_transmission &&
                hit.material->is_medium_boundary() &&
                medium_transition_valid) {
                medium_transition.transmitted_channel =
                    scatter_info.dispersion_channel;

                if (!active_media.commit_transition(
                        hit,
                        medium_transition)) {
                    throw std::runtime_error(
                        "Failed to commit dielectric medium transition."
                    );
                }
            }

            // Carry the cone footprint from the hit point
            // to the next ray's origin.
            if (hit.has_ray_cone) {
                scattered.cone_width =
                    hit.ray_cone_width;

                const double spread_scale =
                    scatter_info.ray_cone_spread_scale;

                const double spread_add =
                    scatter_info.ray_cone_spread_add;

                if (!std::isfinite(spread_scale) ||
                    !std::isfinite(spread_add) ||
                    spread_scale < 0.0 ||
                    spread_add < 0.0) {
                    throw std::runtime_error(
                        "Invalid ray-cone scattering parameters."
                    );
                }

                scattered.cone_spread =
                    ray.cone_spread * spread_scale
                    + spread_add;
            }

            // A straight-through event is a null event, not a
            // new BSDF scattering vertex. Preserve the previous
            // real scattering vertex and its MIS state.
            //
            // Opacity transmittance is evaluated deterministically
            // by shadow rays. The null-event probability is common
            // to the BSDF and NEE path densities and cancels in
            // their MIS ratio.
            if (!scatter_info.is_straight_through) {
                previous_scatter_used_nee = next_event_estimation_
                    && (hit.is_volume
                        || hit.material->supports_direct_lighting());

                previous_scatter_point = hit.point;

                // Surface direct lighting uses multiple area-light
                // samples. Volume lighting currently uses one.
                previous_area_light_samples =
                    hit.is_volume
                        ? DirectLighting::VOLUME_LIGHT_SAMPLES
                        : DirectLighting::AREA_LIGHT_SAMPLES;

                if (previous_scatter_used_nee) {
                    const Vec3 wo =
                        normalize(-ray.direction);

                    const Vec3 wi =
                        normalize(scattered.direction);

                    previous_bsdf_pdf =
                        hit.material->scattering_pdf(
                            hit,
                            wo,
                            wi
                        );
                } else {
                    previous_bsdf_pdf = 0.0;
                }
            }

            throughput = throughput * attenuation;
            ray = scattered;

            if (throughput.near_zero()) {
                break;
            }

            const int bounce_count = depth + 1;

            if (bounce_count >= russian_roulette_start_depth_
                && bounce_count < max_depth_) {
                const double survival_probability =
                    russian_roulette_probability(throughput);

                if (Random::random_double()
                    >= survival_probability) {
                    break;
                }

                throughput =
                    throughput / survival_probability;
            }
        }

        return radiance;
    }

private:
    int max_depth_;
    int russian_roulette_start_depth_;
    double firefly_clamp_;
    bool next_event_estimation_;

    // Scales a sample contribution down to the luminance cap while
    // preserving its color. Rare high-radiance paths would otherwise
    // surface as bright speckle in the average of many samples.
    Vec3 clamp_firefly(const Vec3& contribution) const {
        if (firefly_clamp_ <= 0.0) {
            return contribution;
        }

        const double luminance =
            0.2126 * contribution.x
            + 0.7152 * contribution.y
            + 0.0722 * contribution.z;

        if (!std::isfinite(luminance) ||
            luminance <= firefly_clamp_ ||
            luminance <= 0.0) {
            return contribution;
        }

        return contribution * (firefly_clamp_ / luminance);
    }

    static double russian_roulette_probability(
        const Vec3& throughput
    ) {
        const double max_component = std::max({
            throughput.x,
            throughput.y,
            throughput.z
        });

        constexpr double min_survival_probability = 0.05;
        constexpr double max_survival_probability = 0.95;

        return std::clamp(
            max_component,
            min_survival_probability,
            max_survival_probability
        );
    }

    static Vec3 background(const Ray& ray) {
        const Vec3 unit_direction =
            normalize(ray.direction);

        const double t =
            0.5 * (unit_direction.y + 1.0);

        const Vec3 white(1.0, 1.0, 1.0);
        const Vec3 sky(0.5, 0.7, 1.0);

        return (1.0 - t) * white + t * sky;
    }
};
