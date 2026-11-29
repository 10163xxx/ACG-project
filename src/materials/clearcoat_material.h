#pragma once

#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <utility>

#include "core/math_utils.h"
#include "materials/material_decorator.h"
#include "core/random.h"

// Two-layer material: a clearcoat specular layer over an arbitrary
// base material. The coat is a GGX microfacet dielectric with its
// own IOR and roughness; light reaching the base is attenuated by
// the Fresnel of the coat interfaces. Both lobes are evaluated and
// sampled with a balanced two-stream MIS estimator, so the result
// is unbiased against the mixture sampling density.
class ClearcoatMaterial final : public MaterialDecorator {
public:
    ClearcoatMaterial(
        std::shared_ptr<const Material> base_material,
        double coat_ior = 1.5,
        double coat_roughness = 0.10
    )
        : MaterialDecorator(std::move(base_material)),
          ior_(coat_ior),
          roughness_(std::clamp(coat_roughness, 0.02, 1.0)),
          alpha_(roughness_ * roughness_),
          f0_((coat_ior - 1.0) / (coat_ior + 1.0)) {
        if (!base_material_) {
            throw std::invalid_argument(
                "ClearcoatMaterial requires a base material."
            );
        }

        if (!std::isfinite(ior_) || ior_ <= 1.0) {
            throw std::invalid_argument(
                "Clearcoat IOR must be finite and above one."
            );
        }

        f0_ = f0_ * f0_;
    }

    bool supports_direct_lighting() const override {
        return true;
    }

    Vec3 diffuse_albedo(const HitRecord& hit) const override {
        return base_material_->diffuse_albedo(hit);
    }

    Vec3 evaluate_bsdf(
        const HitRecord& hit,
        const Vec3& outgoing_direction,
        const Vec3& incoming_direction
    ) const override {
        const Vec3 n = normalize(hit.get_shading_normal());
        const Vec3 wo = normalize(outgoing_direction);
        const Vec3 wi = normalize(incoming_direction);

        const double cos_o = dot(n, wo);
        const double cos_i = dot(n, wi);

        if (cos_o <= 0.0 || cos_i <= 0.0) {
            return Vec3(0.0, 0.0, 0.0);
        }

        const Vec3 h = normalize(wo + wi);
        const double cos_h = std::max(dot(n, h), 0.0);

        const double d = ggx_d(cos_h);
        const double g = smith_g1(cos_o) * smith_g1(cos_i);
        const double f_h = schlick(dot(wo, h));

        const double coat_scalar =
            d * f_h * g / (4.0 * cos_o * cos_i);

        const Vec3 coat(coat_scalar, coat_scalar, coat_scalar);

        const double f_o = schlick(cos_o);
        const double f_i = schlick(cos_i);

        // The base is seen through the coat: Fresnel attenuation at
        // entry and exit interfaces (no inter-reflection).
        Vec3 base =
            base_material_->evaluate_bsdf(
                hit,
                outgoing_direction,
                incoming_direction
            ) * ((1.0 - f_o) * (1.0 - f_i));

        return coat + base;
    }

    double scattering_pdf(
        const HitRecord& hit,
        const Vec3& outgoing_direction,
        const Vec3& incoming_direction
    ) const override {
        const Vec3 n = normalize(hit.get_shading_normal());
        const Vec3 wo = normalize(outgoing_direction);
        const Vec3 wi = normalize(incoming_direction);

        if (dot(n, wo) <= 0.0 || dot(n, wi) <= 0.0) {
            return 0.0;
        }

        const Vec3 h = normalize(wo + wi);
        const double cos_h = dot(n, h);

        if (cos_h <= 0.0) {
            return 0.5
                * base_material_->scattering_pdf(
                    hit, outgoing_direction, incoming_direction);
        }

        const double d = ggx_d(cos_h);

        const double coat_pdf =
            d * cos_h / (4.0 * std::abs(dot(wo, h)));

        const double base_pdf =
            base_material_->scattering_pdf(
                hit, outgoing_direction, incoming_direction
            );

        return 0.5 * coat_pdf + 0.5 * base_pdf;
    }

    bool scatter(
        const Ray& incoming,
        const HitRecord& hit,
        Vec3& attenuation,
        Ray& scattered,
        ScatterSampleInfo& info
    ) const override {
        const Vec3 n = normalize(hit.get_shading_normal());

        const Vec3 wo =
            -normalize(incoming.direction);

        double cos_o = dot(wo, n);

        if (cos_o <= 0.0) {
            cos_o = 1e-4;
        }

        bool coat_lobe =
            Random::random_double() < 0.5;

        Vec3 wi(0.0, 0.0, 0.0);
        bool valid = false;

        for (int attempt = 0; attempt < 4; ++attempt) {
            if (coat_lobe) {
                const double u1 = Random::random_double();
                const double u2 = Random::random_double();

                const double a2 = alpha_ * alpha_;

                const double cos_m = std::sqrt(
                    (1.0 - u1) / (1.0 + (a2 - 1.0) * u1)
                );

                const double sin_m = std::sqrt(
                    std::max(0.0, 1.0 - cos_m * cos_m)
                );

                const double phi =
                    2.0 * PI * u2;

                const Vec3 tangent =
                    math_utils::normalize_or(
                        cross(n, Vec3(0.0, 1.0, 0.0)),
                        Vec3(1.0, 0.0, 0.0)
                    );

                const Vec3 bitangent =
                    cross(n, tangent);

                const Vec3 h =
                    normalize(
                        n * cos_m
                        + tangent * (sin_m * std::cos(phi))
                        + bitangent * (sin_m * std::sin(phi))
                    );

                const Vec3 candidate =
                    normalize(
                        2.0 * dot(wo, h) * h - wo
                    );

                if (dot(candidate, n) > 0.0) {
                    wi = candidate;
                    valid = true;
                }
            } else {
                Ray base_ray;

                Vec3 base_attenuation;

                ScatterSampleInfo base_info;

                if (base_material_->scatter(
                        incoming,
                        hit,
                        base_attenuation,
                        base_ray,
                        base_info)) {
                    const Vec3 candidate =
                        normalize(base_ray.direction);

                    if (dot(candidate, n) > 0.0) {
                        wi = candidate;
                        valid = true;
                    }
                }
            }

            if (valid) {
                break;
            }

            coat_lobe = !coat_lobe;
        }

        if (!valid) {
            return false;
        }

        const Vec3 full_bsdf =
            evaluate_bsdf(hit, wo, wi);

        const double pdf =
            scattering_pdf(hit, wo, wi);

        if (pdf <= 1e-12) {
            return false;
        }

        const double cos_i =
            std::max(dot(n, wi), 0.0);

        attenuation =
            full_bsdf * (cos_i / pdf);

        scattered = Ray(hit.point, wi);

        info.is_straight_through = false;
        info.is_transmission = false;

        info.ray_cone_spread_scale = 1.0;
        info.ray_cone_spread_add = 0.0;

        (void)coat_lobe;

        return true;
    }

private:
    double ior_;
    double roughness_;
    double alpha_;
    double f0_;

    static constexpr double PI = math_utils::PI;

    double schlick(double cosine) const {
        return math_utils::fresnel_schlick(cosine, f0_);
    }

    // GGX normal distribution for the half vector elevation.
    double ggx_d(double cos_m) const {
        const double a2 = alpha_ * alpha_;

        const double denom =
            cos_m * cos_m * (a2 - 1.0) + 1.0;

        return a2 / (PI * denom * denom + 1e-12);
    }

    // Smith shadowing (separable G1 terms).
    double smith_g1(double cos_theta) const {
        const double a2 = alpha_ * alpha_;

        const double tan2 =
            std::max(0.0, 1.0 - cos_theta * cos_theta)
            / std::max(cos_theta * cos_theta, 1e-12);

        return 2.0 / (1.0 + std::sqrt(1.0 + a2 * tan2));
    }

};
