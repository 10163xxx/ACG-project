#pragma once

#include "core/ray.h"
#include "core/vec3.h"
#include "geometry/hit_record.h"

struct ScatterSampleInfo {
    // True when the ray passes straight through a surface
    // without sampling the underlying BSDF.
    bool is_straight_through = false;

    // True only when a dielectric ray actually refracts
    // across the surface instead of reflecting.
    bool is_transmission = false;

    // The refractive indices on the two sides of the boundary.
    // PathTracer sets these before calling scatter().
    double incident_ior = 1.0;
    double transmitted_ior = 0.0;

    // Ray-cone propagation across the scattering event:
    // next_spread = incoming_spread * scale + add.
    double ray_cone_spread_scale = 1.0;
    double ray_cone_spread_add = 0.0;

    // Chromatic dispersion channel (0=R, 1=G, 2=B) chosen for this
    // event by a dispersive dielectric; -1 when not dispersive.
    // PathTracer feeds incident_dispersion_channel in from the
    // medium state and carries dispersion_channel into the medium
    // state on commit, so a traversal keeps one wavelength.
    int incident_dispersion_channel = -1;
    int dispersion_channel = -1;
};

class Material {
public:
    virtual ~Material() = default;

    // Emitted radiance from the surface.
    // Non-emissive materials return black by default.
    virtual Vec3 emitted(const HitRecord&) const {
        return Vec3(0.0, 0.0, 0.0);
    }

    virtual bool is_emissive() const {
        return false;
    }

    // Whether this surface blocks a shadow ray completely.
    // Ordinary materials are opaque by default.
    virtual bool blocks_shadow(const HitRecord& hit) const {
        (void)hit;
        return true;
    }

    // RGB absorption coefficient per world-space distance unit.
    // Zero means the material has no volumetric absorption.
    virtual Vec3 shadow_absorption_coefficient() const {
        return Vec3(0.0, 0.0, 0.0);
    }

    virtual double index_of_refraction() const {
        return 1.0;
    }

    // True only for materials that define a closed dielectric boundary.
    // Material wrappers must forward this capability.
    virtual bool is_medium_boundary() const {
        return false;
    }
    
    // Fraction of shadow-ray energy transmitted through this surface.
    // Opaque materials return 1 here because blocking is handled
    // separately by blocks_shadow().
    // Dielectric materials use the actual refractive indices on
    // both sides of the interface to evaluate Fresnel transmission.
    virtual Vec3 shadow_transmittance(
        const HitRecord& hit,
        const Vec3& ray_direction,
        double incident_ior,
        double transmitted_ior
    ) const {
        (void)hit;
        (void)ray_direction;
        (void)incident_ior;
        (void)transmitted_ior;

        return Vec3(1.0, 1.0, 1.0);
    }

    // Evaluate the BSDF for directions pointing away from the surface.
    // Non-BSDF materials return black by default.
    virtual Vec3 evaluate_bsdf(
        const HitRecord&,
        const Vec3&,
        const Vec3&
    ) const {
        return Vec3(0.0, 0.0, 0.0);
    }

    // Probability density of sampling incoming_direction
    // given outgoing_direction at the surface.
    // Both directions point away from the surface.
    // The PDF is measured per unit solid angle (sr^-1).
    virtual double scattering_pdf(
        const HitRecord&,
        const Vec3&,
        const Vec3&
    ) const {
        return 0.0;
    }
    
    // Returns the shading normal used for light transport.
    // By default, materials use the shading normal stored in HitRecord,
    // which falls back to the geometric normal when none is provided.
    virtual Vec3 shading_normal(
        const Ray& incoming,
        const HitRecord& hit
    ) const {
        (void)incoming;
        return hit.get_shading_normal();
    }

    virtual bool supports_direct_lighting() const {
        return false;
    }

    // True for surfaces that carry visible shading detail even though
    // they are not diffuse (rippled water is the motivating case).
    // The denoiser records such surfaces as guide pixels so the
    // a-trous filter stops at their detail boundaries instead of
    // smoothing them through to whatever lies behind.
    virtual bool wants_denoiser_guide() const {
        return false;
    }

    // Emitted radiance per unit length from within a participating
    // medium governed by this material (volumetric emission).
    virtual Vec3 volumetric_emission() const {
        return Vec3(0.0, 0.0, 0.0);
    }

    // Representative diffuse reflectance at a surface point, used
    // by the denoiser as an albedo guide.
    virtual Vec3 diffuse_albedo(const HitRecord&) const {
        return Vec3(0.5, 0.5, 0.5);
    }

    // Samples the next ray and reports whether it passes
    // straight through without sampling the underlying BSDF.
    virtual bool scatter(
        const Ray& incoming,
        const HitRecord& hit,
        Vec3& attenuation,
        Ray& scattered,
        ScatterSampleInfo& info
    ) const = 0;
};
