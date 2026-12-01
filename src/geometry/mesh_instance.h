#pragma once

#include <cmath>
#include <memory>
#include <stdexcept>
#include <unordered_map>

#include "core/interval.h"
#include "core/ray.h"
#include "core/vec3.h"
#include "geometry/aabb.h"
#include "geometry/hit_record.h"
#include "geometry/hittable.h"
#include "geometry/mesh.h"
#include "geometry/medium_state.h"
#include "materials/material.h"
#include "materials/tinted_material.h"

// A positioned, uniformly scaled view of a shared TriangleMesh.
// Dense scenes place the same imported plant or rock dozens of
// times; instancing shares one triangle list and one BVH among all
// placements instead of duplicating them per instance.
//
// The transform is translation + uniform positive scale only, which
// keeps normals, tangents and the hit parameter unchanged while the
// hit point and tangent-frame magnitudes map back by scale.
//
// An optional tint wraps every material of the shared mesh with a
// per-instance TintedMaterial, so repeated plants keep the house
// per-placement tone variation without re-uploading geometry. The
// wrapper map is built once in the constructor and read-only while
// rendering, so concurrent worker threads need no locking.
class MeshInstance final : public Hittable {
public:
    MeshInstance(
        std::shared_ptr<const TriangleMesh> mesh,
        const Vec3& translation,
        double scale,
        const Vec3& tint = Vec3(1.0, 1.0, 1.0)
    )
        : mesh_(std::move(mesh)),
          translation_(translation),
          scale_(scale) {
        if (!mesh_) {
            throw std::invalid_argument(
                "MeshInstance requires a mesh."
            );
        }

        if (!std::isfinite(scale_) || scale_ <= 0.0) {
            throw std::invalid_argument(
                "MeshInstance scale must be positive and finite."
            );
        }

        tint_ = tint;

        const bool has_tint =
            tint.x != 1.0 || tint.y != 1.0 || tint.z != 1.0;

        if (has_tint) {
            for (const auto& material : mesh_->collect_materials()) {
                tinted_materials_.emplace(
                    material.get(),
                    std::make_shared<TintedMaterial>(material, tint)
                );
            }
        }
    }

    bool hit(
        const Ray& ray,
        const Interval& ray_t,
        HitRecord& record
    ) const override {
        // Local ray: same parameter t as the world ray, distances
        // shortened by the scale factor.
        Ray local_ray(
            (ray.origin - translation_) / scale_,
            ray.direction / scale_
        );

        // The ray-cone footprint scales with space; the spread
        // (growth per unit distance) is invariant.
        if (std::isfinite(ray.cone_width) &&
            ray.cone_width >= 0.0) {
            local_ray.cone_width = ray.cone_width / scale_;
            local_ray.cone_spread = ray.cone_spread;
        }

        HitRecord local_record;

        if (!mesh_->hit(local_ray, ray_t, local_record)) {
            return false;
        }

        // Map the hit back into world space. Normals and tangent
        // directions survive a uniform scale; tangent-frame
        // magnitudes (dpdu/dpdv) and the hit point scale.
        local_record.point =
            local_record.point * scale_ + translation_;

        local_record.dpdu = local_record.dpdu * scale_;
        local_record.dpdv = local_record.dpdv * scale_;

        if (!tinted_materials_.empty() && local_record.material) {
            const auto it = tinted_materials_.find(
                local_record.material.get()
            );

            if (it != tinted_materials_.end()) {
                local_record.material = it->second;
            }
        }

        record = local_record;
        return true;
    }

    const std::shared_ptr<const TriangleMesh>& shared_mesh() const {
        return mesh_;
    }

    double scale() const {
        return scale_;
    }

    const Vec3& translation() const {
        return translation_;
    }

    const Vec3& tint() const {
        return tint_;
    }

    AABB bounding_box() const override {
        const AABB natural = mesh_->bounding_box();

        return AABB(
            natural.minimum * scale_ + translation_,
            natural.maximum * scale_ + translation_
        );
    }

private:
    std::shared_ptr<const TriangleMesh> mesh_;
    Vec3 translation_;
    double scale_;
    Vec3 tint_;

    std::unordered_map<const Material*, std::shared_ptr<Material>>
        tinted_materials_;
};
