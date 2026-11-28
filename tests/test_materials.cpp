#include <cassert>
#include <cmath>
#include <iostream>
#include <limits>

#include "core/random.h"
#include "materials/lambertian.h"
#include "materials/metal.h"
#include "materials/dielectric.h"
#include "materials/principled.h"
#include "integrator/mis.h"

void test_dispersion_channel_masking() {
    // Dispersive dielectric: channel IORs 1.53 / 1.55 / 1.57.
    Dielectric prism(
        1.55,
        Vec3(0.96, 0.96, 0.95),
        Vec3(0.0, 0.0, 0.0),
        Vec3(-0.02, 0.0, 0.02)
    );

    const Ray entering(
        Vec3(0.0, 0.0, -2.0), Vec3(0.0, 0.0, 1.0));

    HitRecord surface;
    surface.point = Vec3(0.0, 0.0, 0.0);
    surface.normal = Vec3(0.0, 0.0, -1.0);
    surface.front_face = true;

    Vec3 attenuation;
    Ray scattered;
    ScatterSampleInfo info;
    info.incident_ior = 1.0;
    info.transmitted_ior = 1.55;

    int reds = 0;
    int greens = 0;
    int blues = 0;
    int refractions = 0;
    double mask_sum[3] = {0.0, 0.0, 0.0};

    for (int i = 0; i < 900; ++i) {
        assert(prism.scatter(
            entering, surface, attenuation,
            scattered, info));

        // Reflections at the interface carry no wavelength mask;
        // the channel checks below apply to refractions only.
        if (!info.is_transmission) {
            continue;
        }

        assert(info.dispersion_channel >= 0);

        const int mask_count =
            (attenuation.x > 0.0) + (attenuation.y > 0.0)
            + (attenuation.z > 0.0);

        assert(mask_count == 1);

        ++refractions;

        if (info.dispersion_channel == 0) {
            ++reds;
            mask_sum[0] += attenuation.x + attenuation.y
                + attenuation.z;
        } else if (info.dispersion_channel == 1) {
            ++greens;
            mask_sum[1] += attenuation.x + attenuation.y
                + attenuation.z;
        } else {
            ++blues;
            mask_sum[2] += attenuation.x + attenuation.y
                + attenuation.z;
        }

        // The sampled direction must match the chosen channel's
        // index: check against a mono reference dielectric.
        Dielectric mono(
            info.dispersion_channel == 0 ? 1.53
                : (info.dispersion_channel == 1 ? 1.55 : 1.57));

        Vec3 mono_attenuation;
        Ray mono_ray;
        ScatterSampleInfo mono_info;
        mono_info.incident_ior = 1.0;
        mono_info.transmitted_ior =
            mono.index_of_refraction();

        // Force refraction deterministically is not possible with
        // Fresnel rejection, so compare directions only when the
        // mono dielectric also refracts.
        if (mono.scatter(
                entering, surface, mono_attenuation,
                mono_ray, mono_info)
            && mono_info.is_transmission) {
            // Both refracted: their directions must agree because
            // they used the same channel index. Tolerance covers
            // floating-point drift only.
            assert(dot(
                normalize(scattered.direction),
                normalize(mono_ray.direction)) > 0.99999);
        }
    }

    // All three channels occur across the batch.
    assert(refractions > 700);
    assert(reds > 150 && greens > 150 && blues > 150);

    // Tint (0.96, 0.96, 0.95): each channel's mask sum must equal
    // that channel's tint exactly (the mask selects one tint
    // component, all others 0).
    assert(std::abs(mask_sum[0] / reds - 0.96) < 1e-12);
    assert(std::abs(mask_sum[1] / greens - 0.96) < 1e-12);
    assert(std::abs(mask_sum[2] / blues - 0.95) < 1e-12);
}

int main() {
    Random::seed(12345);
    test_dispersion_channel_masking();

    const Ray incoming(
        Vec3(0.0, 1.0, 0.0),
        Vec3(0.0, -1.0, 0.0)
    );

    HitRecord hit;
    hit.point = Vec3(0.0, 0.0, 0.0);
    hit.normal = Vec3(0.0, 1.0, 0.0);
    hit.front_face = true;

    Vec3 attenuation;
    Ray scattered;
    ScatterSampleInfo scatter_info;

    // 1. Lambertian
    Lambertian diffuse(Vec3(0.8, 0.3, 0.2));

    const bool diffuse_ok =
        diffuse.scatter(incoming, hit, attenuation, scattered, scatter_info);

    assert(diffuse_ok);
    assert(std::abs(attenuation.x - 0.8) < 1e-9);
    assert(std::abs(attenuation.y - 0.3) < 1e-9);
    assert(std::abs(attenuation.z - 0.2) < 1e-9);
    assert(dot(scattered.direction, hit.normal) > 0.0);

    assert(std::abs(
        scatter_info.ray_cone_spread_scale - 1.0
    ) < 1e-12);

    assert(std::abs(
        scatter_info.ray_cone_spread_add - 0.5
    ) < 1e-12);

    // 1b. Lambertian BSDF evaluation
    constexpr double PI = 3.14159265358979323846;

    const Vec3 outgoing_direction(0.0, 1.0, 0.0);
    const Vec3 incoming_direction(0.0, 1.0, 0.0);

    const Vec3 bsdf = diffuse.evaluate_bsdf(
        hit,
        outgoing_direction,
        incoming_direction
    );

    assert(std::abs(bsdf.x - 0.8 / PI) < 1e-9);
    assert(std::abs(bsdf.y - 0.3 / PI) < 1e-9);
    assert(std::abs(bsdf.z - 0.2 / PI) < 1e-9);

    // Directions below the surface must contribute zero.
    const Vec3 below_surface(0.0, -1.0, 0.0);

    const Vec3 invalid_bsdf = diffuse.evaluate_bsdf(
        hit,
        outgoing_direction,
        below_surface
    );

    assert(std::abs(invalid_bsdf.x) < 1e-12);
    assert(std::abs(invalid_bsdf.y) < 1e-12);
    assert(std::abs(invalid_bsdf.z) < 1e-12);

    // 1c. Principled BSDF multiple-scattering compensation.
    const Vec3 metal_color(0.9, 0.8, 0.7);

    PrincipledBSDF rough_metal(
        metal_color,
        1.0,
        1.0
    );

    const Vec3 principled_bsdf = rough_metal.evaluate_bsdf(
        hit,
        outgoing_direction,
        incoming_direction
    );

    // At normal incidence with roughness = 1:
    // GGX D = 1 / PI, Smith G = 1, and cos_o = cos_i = 1.
    // For a fully metallic material, the single-scattering
    // BSDF is F0 / (4 * PI); the diffuse term is zero.
    const Vec3 single_scattering =
        metal_color / (4.0 * PI);

    // Multiple-scattering compensation must add energy
    // beyond the single-scattering GGX result.
    assert(principled_bsdf.x > single_scattering.x);
    assert(principled_bsdf.y > single_scattering.y);
    assert(principled_bsdf.z > single_scattering.z);

    assert(std::isfinite(principled_bsdf.x));
    assert(std::isfinite(principled_bsdf.y));
    assert(std::isfinite(principled_bsdf.z));

    assert(principled_bsdf.x >= 0.0);
    assert(principled_bsdf.y >= 0.0);
    assert(principled_bsdf.z >= 0.0);

    // 2. Perfect metal
    Metal mirror(Vec3(0.9, 0.9, 0.9), 0.0);

    const bool metal_ok =
        mirror.scatter(incoming, hit, attenuation, scattered, scatter_info);

    assert(metal_ok);
    assert(dot(scattered.direction, hit.normal) > 0.0);
    assert(std::abs(scattered.direction.x) < 1e-9);
    assert(std::abs(scattered.direction.y - 1.0) < 1e-9);
    assert(std::abs(scattered.direction.z) < 1e-9);

    assert(std::abs(
        scatter_info.ray_cone_spread_scale - 1.0
    ) < 1e-12);

    assert(std::abs(
        scatter_info.ray_cone_spread_add
    ) < 1e-12);

    // 3. Dielectric
    Dielectric glass(1.5);

    assert(!glass.blocks_shadow(hit));

    const Vec3 glass_shadow_transmittance =
        glass.shadow_transmittance(
            hit,
            Vec3(0.0, -1.0, 0.0),
            1.0,
            1.5
        );

    assert(std::abs(
        glass_shadow_transmittance.x - 0.96
    ) < 1e-9);

    assert(std::abs(
        glass_shadow_transmittance.y - 0.96
    ) < 1e-9);

    assert(std::abs(
        glass_shadow_transmittance.z - 0.96
    ) < 1e-9);

    const bool glass_ok =
        glass.scatter(incoming, hit, attenuation, scattered, scatter_info);

    assert(glass_ok);
    assert(std::abs(attenuation.x - 1.0) < 1e-9);
    assert(std::abs(attenuation.y - 1.0) < 1e-9);
    assert(std::abs(attenuation.z - 1.0) < 1e-9);
    assert(scattered.direction.length_squared() > 0.0);

    if (scatter_info.is_transmission) {
        assert(std::abs(
            scatter_info.ray_cone_spread_scale - (1.0 / 1.5)
        ) < 1e-12);
    } else {
        assert(std::abs(
            scatter_info.ray_cone_spread_scale - 1.0
        ) < 1e-12);
    }

    assert(std::abs(
        scatter_info.ray_cone_spread_add
    ) < 1e-12);

    // 3b. Total internal reflection must preserve ray-cone spread.
    Random::seed(54321);

    HitRecord internal_hit = hit;
    internal_hit.front_face = false;

    const Ray internal_ray(
        Vec3(0.0, 0.0, 0.0),
        Vec3(0.99, -0.1, 0.0)
    );

    ScatterSampleInfo internal_info;
    Ray internal_scattered;

    const bool internal_ok = glass.scatter(
        internal_ray,
        internal_hit,
        attenuation,
        internal_scattered,
        internal_info
    );

    assert(internal_ok);
    assert(!internal_info.is_transmission);

    assert(std::abs(
        internal_info.ray_cone_spread_scale - 1.0
    ) < 1e-12);

    assert(std::abs(
        internal_info.ray_cone_spread_add
    ) < 1e-12);

    // 3d. Dielectric tint must affect transmission only.
    {
        const Vec3 tint(0.2, 0.5, 0.8);
        Dielectric tinted_glass(1.5, tint);

        bool saw_reflection = false;
        bool saw_transmission = false;

        for (unsigned int seed = 0; seed < 100; ++seed) {
            Random::seed(seed);

            ScatterSampleInfo tinted_info;
            Vec3 tinted_attenuation;
            Ray tinted_scattered;

            assert(tinted_glass.scatter(
                incoming,
                hit,
                tinted_attenuation,
                tinted_scattered,
                tinted_info
            ));

            if (tinted_info.is_transmission) {
                saw_transmission = true;

                assert(std::abs(
                    tinted_attenuation.x - tint.x
                ) < 1e-9);

                assert(std::abs(
                    tinted_attenuation.y - tint.y
                ) < 1e-9);

                assert(std::abs(
                    tinted_attenuation.z - tint.z
                ) < 1e-9);
            } else {
                saw_reflection = true;

                assert(std::abs(
                    tinted_attenuation.x - 1.0
                ) < 1e-9);

                assert(std::abs(
                    tinted_attenuation.y - 1.0
                ) < 1e-9);

                assert(std::abs(
                    tinted_attenuation.z - 1.0
                ) < 1e-9);
            }
        }

        assert(saw_reflection);
        assert(saw_transmission);
    }

    // MIS: area PDF to solid-angle PDF conversion.
    assert(std::abs(
        mis::area_to_solid_angle_pdf(0.5, 4.0, 0.5)
        - 4.0
    ) < 1e-12);

    assert(std::abs(
        mis::area_to_solid_angle_pdf(0.25, 9.0, 0.75)
        - 3.0
    ) < 1e-12);

    assert(mis::area_to_solid_angle_pdf(
        0.0, 4.0, 0.5
    ) == 0.0);

    assert(mis::area_to_solid_angle_pdf(
        0.5, 0.0, 0.5
    ) == 0.0);

    assert(mis::area_to_solid_angle_pdf(
        0.5, 4.0, 0.0
    ) == 0.0);

    // MIS: Power Heuristic.
    assert(std::abs(
        mis::power_heuristic(1.0, 1.0) - 0.5
    ) < 1e-12);

    assert(std::abs(
        mis::power_heuristic(2.0, 1.0) - 0.8
    ) < 1e-12);

    assert(std::abs(
        mis::power_heuristic(1.0, 2.0) - 0.2
    ) < 1e-12);

    assert(std::abs(
        mis::power_heuristic(0.0, 1.0)
    ) < 1e-12);

    assert(std::abs(
        mis::power_heuristic(1.0, 0.0) - 1.0
    ) < 1e-12);

    assert(mis::power_heuristic(0.0, 0.0) == 0.0);

    // Invalid PDFs must not produce NaN or infinity.
    assert(std::isfinite(
        mis::power_heuristic(
            std::numeric_limits<double>::infinity(),
            1.0
        )
    ));

    assert(std::isfinite(
        mis::area_to_solid_angle_pdf(
            std::numeric_limits<double>::infinity(),
            1.0,
            1.0
        )
    ));

    std::cout << "All material tests passed.\n";
    return 0;
}
