#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <limits>
#include <map>
#include <memory>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

#include <embree3/rtcore.h>

#include "core/interval.h"
#include "core/ray.h"
#include "core/vec3.h"
#include "geometry/aabb.h"
#include "geometry/hit_record.h"
#include "geometry/hittable.h"
#include "geometry/mesh.h"
#include "geometry/mesh_instance.h"
#include "geometry/quad.h"
#include "materials/material.h"
#include "materials/tinted_material.h"

// Intel embree-backed acceleration for the scene hierarchy. embree
// provides the SIMD-optimized ray/triangle traversal; every other
// part of the renderer (materials, media, MIS, the denoiser) is
// untouched.
//
// Geometry mapping:
//   TriangleMesh        one RTC triangle geometry (float vertices,
//                       three vertices per face -- no reindexing).
//   MeshInstance        one RTC instance embedding the shared mesh's
//                       sub-scene, with a scale+translate transform.
//   Quad                one RTC quad geometry (four vertices per
//                       quad, in the quad's bilinear order).
//   everything else     Sphere, constant media and any future
//                       primitive stay in a small "residual" list
//                       that is intersected with the project's own
//                       code and merged with the embree hit.
//
// Hit records are reconstructed with the primitives' own
// fill_hit_record() routines, so shading normal interpolation, UV
// parameterization, ray differentials and medium-boundary flags are
// bit-compatible with the previous BVH path.
class EmbreeScene final : public Hittable {
public:
    explicit EmbreeScene(
        const std::vector<std::shared_ptr<const Hittable>>& objects
    ) {
        device_ = rtcNewDevice(nullptr);

        if (device_ == nullptr) {
            throw std::runtime_error(
                "Failed to create an embree device."
            );
        }

        scene_ = rtcNewScene(device_);

        if (scene_ == nullptr) {
            rtcReleaseDevice(device_);
            device_ = nullptr;
            throw std::runtime_error(
                "Failed to create an embree scene."
            );
        }

        for (const std::shared_ptr<const Hittable>& object : objects) {
            add_object(*object, object);
        }

        // Quads share ONE geometry, created only after every quad
        // has been accumulated: rtcSetSharedGeometryBuffer
        // references the memory without copying, so the buffers
        // must not grow (and reallocate) once attached.
        if (!quads_.empty()) {
            attach_quads();
        }

        rtcCommitScene(scene_);
    }

    ~EmbreeScene() override {
        if (scene_ != nullptr) {
            rtcReleaseScene(scene_);
        }

        if (device_ != nullptr) {
            rtcReleaseDevice(device_);
        }
    }

    EmbreeScene(const EmbreeScene&) = delete;
    EmbreeScene& operator=(const EmbreeScene&) = delete;

    bool hit(
        const Ray& ray,
        const Interval& ray_t,
        HitRecord& record
    ) const override {
        RTCRayHit rayhit = empty_ray_hit(ray, ray_t);

        RTCIntersectContext context;
        rtcInitIntersectContext(&context);

        rtcIntersect1(scene_, &context, &rayhit);

        bool found = false;
        double best_t = ray_t.max;

        if (rayhit.hit.geomID != RTC_INVALID_GEOMETRY_ID) {
            fill_from_embree(rayhit, ray, record);
            best_t = record.t;
            found = true;
        }

        for (const std::shared_ptr<const Hittable>& object : residual_) {
            HitRecord residual_record;

            if (object->hit(ray, ray_t, residual_record)
                    && residual_record.t < best_t) {
                record = residual_record;
                best_t = residual_record.t;
                found = true;
            }
        }

        return found;
    }

    // Collect every intersection along the ray, sorted by distance.
    // Medium probing and dielectric shadow transmittance depend on
    // the complete, ordered boundary list.
    void all_intersections(
        const Ray& ray,
        const Interval& ray_t,
        std::vector<HitRecord>& intersections
    ) const override {
        RTCRayHit rayhit = empty_ray_hit(ray, ray_t);

        RTCIntersectContext context;
        rtcInitIntersectContext(&context);

        for (;;) {
            reset_ray_ids(rayhit);

            rtcIntersect1(scene_, &context, &rayhit);

            if (rayhit.hit.geomID == RTC_INVALID_GEOMETRY_ID) {
                break;
            }

            const double t =
                static_cast<double>(rayhit.ray.tfar);

            HitRecord record;

            fill_from_embree(rayhit, ray, record);

            intersections.push_back(record);

            // Step past the hit. The embree distance is float
            // precision, so a relative step guarantees progress.
            const double step =
                std::max(1e-6, std::abs(t) * 1e-6);

            rayhit.ray.tnear =
                static_cast<float>(t + step);

            if (rayhit.ray.tnear >= ray_t.max) {
                break;
            }

            // rtcIntersect1 narrows tfar to the hit distance.
            rayhit.ray.tfar = static_cast<float>(ray_t.max);
        }

        for (const std::shared_ptr<const Hittable>& object : residual_) {
            object->all_intersections(ray, ray_t, intersections);
        }

        std::sort(
            intersections.begin(),
            intersections.end(),
            [](const HitRecord& a, const HitRecord& b) {
                return a.t < b.t;
            }
        );
    }

    AABB bounding_box() const override {
        return bounds_;
    }

    // Incremental shadow evaluation: one merged walk over embree and
    // residual boundaries, applying segment absorption, dielectric
    // passage and opaque blockers in distance order with early
    // exits. The base-class implementation instead collects every
    // intersection into vectors, sorts them and walks the list,
    // which paid two full collections per shadow ray.
    Vec3 transmittance(const Ray& ray, const Interval& ray_t) const override {
        MediumState active_media;

        if (!initialize_medium_state(ray.origin, active_media)) {
            return Vec3(0.0, 0.0, 0.0);
        }

        Vec3 result(1.0, 1.0, 1.0);

        // Participating media in the residual list march their own
        // extinction over the segment (the base walk skips volume
        // records and defers to volume_transmittance).
        for (const auto& object : residual_) {
            result = result
                * object->volume_transmittance(ray, ray_t);

            if (result.near_zero()) {
                return result;
            }
        }

        const double direction_length =
            ray.direction.length();

        // Residual boundaries (spheres, media), sorted once.
        std::vector<HitRecord> residual_boundaries;

        for (const auto& object : residual_) {
            object->all_intersections(
                ray,
                ray_t,
                residual_boundaries
            );
        }

        std::sort(
            residual_boundaries.begin(),
            residual_boundaries.end(),
            [](const HitRecord& a, const HitRecord& b) {
                return a.t < b.t;
            }
        );

        std::size_t residual_index = 0;

        RTCRayHit rayhit = empty_ray_hit(ray, ray_t);

        RTCIntersectContext context;
        rtcInitIntersectContext(&context);

        double previous_t = ray_t.min;

        for (;;) {
            reset_ray_ids(rayhit);

            rtcIntersect1(scene_, &context, &rayhit);

            const bool has_embree_hit =
                rayhit.hit.geomID != RTC_INVALID_GEOMETRY_ID;

            const double embree_t = has_embree_hit
                ? static_cast<double>(rayhit.ray.tfar)
                : std::numeric_limits<double>::infinity();

            const bool use_residual =
                residual_index < residual_boundaries.size()
                && residual_boundaries[residual_index].t < embree_t;

            double t = 0.0;
            HitRecord boundary;

            if (use_residual) {
                boundary = residual_boundaries[residual_index++];
                t = boundary.t;
            } else if (has_embree_hit) {
                fill_from_embree(rayhit, ray, boundary);
                t = embree_t;

                // Advance past the consumed boundary. Residual
                // boundaries were collected up front against the
                // full interval, so only the embree cursor moves.
                const double step =
                    std::max(1e-6, std::abs(t) * 1e-6);

                rayhit.ray.tnear = static_cast<float>(t + step);
            } else {
                // No further boundaries: trailing absorption through
                // the active medium finishes the ray.
                if (!active_media.empty()) {
                    const double remaining =
                        std::max(
                            0.0,
                            ray_t.max - previous_t
                        ) * direction_length;

                    const Vec3 absorption =
                        active_media.current_absorption();

                    result = result * Vec3(
                        std::exp(-absorption.x * remaining),
                        std::exp(-absorption.y * remaining),
                        std::exp(-absorption.z * remaining)
                    );
                }

                break;
            }

            const double segment_distance =
                std::max(0.0, t - previous_t)
                * direction_length;

            previous_t = t;

            if (!active_media.empty()) {
                const Vec3 absorption =
                    active_media.current_absorption();

                result = result * Vec3(
                    std::exp(-absorption.x * segment_distance),
                    std::exp(-absorption.y * segment_distance),
                    std::exp(-absorption.z * segment_distance)
                );

                if (result.near_zero()) {
                    return result;
                }
            }

            if (boundary.is_volume || !boundary.material) {
                continue;
            }

            const Material* material = boundary.material.get();

            if (material->is_medium_boundary()) {
                MediumState::Transition transition;

                if (!active_media.prepare_transition(
                        boundary,
                        transition)) {
                    return Vec3(0.0, 0.0, 0.0);
                }

                result = result
                    * material->shadow_transmittance(
                        boundary,
                        ray.direction,
                        transition.incident_ior,
                        transition.transmitted_ior
                    );

                if (result.near_zero()) {
                    return result;
                }

                if (!active_media.commit_transition(
                        boundary,
                        transition)) {
                    return Vec3(0.0, 0.0, 0.0);
                }

                continue;
            }

            if (material->blocks_shadow(boundary)) {
                // An opaque boundary ends the walk immediately; no
                // further boundaries can brighten the result.
                return Vec3(0.0, 0.0, 0.0);
            }

            result = result
                * material->shadow_transmittance(
                    boundary,
                    ray.direction,
                    1.0,
                    1.0
                );

            if (result.near_zero()) {
                return result;
            }
        }

        return result;
    }

private:
    // Per-mesh embree upload. Buffers are owned here because
    // rtcSetSharedGeometryBuffer only references them.
    struct MeshUpload {
        std::shared_ptr<const TriangleMesh> mesh;

        std::vector<float> vertices;
        std::vector<std::uint32_t> indices;

        std::vector<const Triangle*> triangles;

        bool closed = false;
        bool triangles_uploaded = false;
        RTCScene subscene = nullptr;   // for instanced use only
    };

    struct InstanceBinding {
        MeshUpload* upload = nullptr;
        double scale = 1.0;
        Vec3 translation;
        std::unordered_map<const Material*, std::shared_ptr<Material>>
            tinted;
    };

    enum class TopKind { TriangleMesh, Quad, Instance };

    struct TopEntry {
        TopKind kind = TopKind::TriangleMesh;
        MeshUpload* mesh = nullptr;
        const Quad* quad = nullptr;
        InstanceBinding* instance = nullptr;
    };

    MeshUpload& upload_mesh(
        const std::shared_ptr<const TriangleMesh>& mesh
    ) {
        const auto it = uploads_.find(mesh.get());

        if (it != uploads_.end()) {
            return it->second;
        }

        MeshUpload upload;
        upload.mesh = mesh;
        upload.closed = mesh->is_closed_volume();

        const std::size_t count = mesh->triangle_count();

        upload.triangles.reserve(count);
        upload.vertices.reserve(count * 9);
        upload.indices.reserve(count * 3);

        for (std::size_t i = 0; i < count; ++i) {
            const Triangle& triangle = mesh->triangle(i);

            upload.triangles.push_back(&triangle);

            for (const Vec3& vertex :
                     {triangle.a(), triangle.b(), triangle.c()}) {
                upload.vertices.push_back(
                    static_cast<float>(vertex.x));
                upload.vertices.push_back(
                    static_cast<float>(vertex.y));
                upload.vertices.push_back(
                    static_cast<float>(vertex.z));
            }
        }

        for (std::uint32_t i = 0;
                i < static_cast<std::uint32_t>(count); ++i) {
            upload.indices.push_back(i * 3 + 0);
            upload.indices.push_back(i * 3 + 1);
            upload.indices.push_back(i * 3 + 2);
        }

        return uploads_.emplace(mesh.get(), std::move(upload))
            .first->second;
    }

    unsigned int attach_triangles(
        MeshUpload& upload,
        RTCScene target_scene
    ) {
        RTCGeometry geometry = rtcNewGeometry(
            device_,
            RTC_GEOMETRY_TYPE_TRIANGLE
        );

        rtcSetSharedGeometryBuffer(
            geometry,
            RTC_BUFFER_TYPE_VERTEX,
            0,
            RTC_FORMAT_FLOAT3,
            upload.vertices.data(),
            0,
            3 * sizeof(float),
            upload.vertices.size() / 3
        );

        rtcSetSharedGeometryBuffer(
            geometry,
            RTC_BUFFER_TYPE_INDEX,
            0,
            RTC_FORMAT_UINT3,
            upload.indices.data(),
            0,
            3 * sizeof(std::uint32_t),
            upload.indices.size() / 3
        );

        rtcCommitGeometry(geometry);

        const unsigned int geometry_id =
            rtcAttachGeometry(target_scene, geometry);

        rtcReleaseGeometry(geometry);

        upload.triangles_uploaded = true;

        // NOTE: geometry_id lives in the target scene's own ID
        // space. Only the caller decides whether that space is the
        // top-level scene (and registers a binding here) or an
        // instance sub-scene (whose hits resolve through the
        // instance binding instead).

        return geometry_id;
    }

    RTCScene mesh_subscene(MeshUpload& upload) {
        if (upload.subscene != nullptr) {
            return upload.subscene;
        }

        upload.subscene = rtcNewScene(device_);

        attach_triangles(upload, upload.subscene);

        rtcCommitScene(upload.subscene);

        return upload.subscene;
    }

    void add_object(
        const Hittable& object,
        const std::shared_ptr<const Hittable>& shared_object
    ) {
        bounds_ = surrounding_box(
            bounds_,
            object.bounding_box()
        );

        if (const auto mesh =
                dynamic_cast<const TriangleMesh*>(&object)) {
            MeshUpload& upload = upload_mesh(
                std::static_pointer_cast<const TriangleMesh>(
                    shared_object
                )
            );

            const unsigned int geometry_id =
                attach_triangles(upload, scene_);

            top_.resize(
                std::max(top_.size(),
                    static_cast<std::size_t>(geometry_id + 1))
            );

            top_[geometry_id].kind = TopKind::TriangleMesh;
            top_[geometry_id].mesh = &upload;
            return;
        }

        if (const auto quad = dynamic_cast<const Quad*>(&object)) {
            add_quad(*quad);
            return;
        }

        if (const auto instance =
                dynamic_cast<const MeshInstance*>(&object)) {
            add_instance(*instance);
            return;
        }

        // Sphere, participating media and future primitives keep
        // the project's own intersection code.
        residual_.push_back(shared_object);
    }

    void add_quad(const Quad& quad) {
        // Embree quad order: v0..v3 with u along v0->v1 and v along
        // v0->v3, matching the quad's (alpha, beta) coordinates.
        const Vec3 corners[4] = {
            quad.q(),
            quad.q() + quad.u(),
            quad.q() + quad.u() + quad.v(),
            quad.q() + quad.v()
        };

        for (int i = 0; i < 4; ++i) {
            quad_vertices_.push_back(
                static_cast<float>(corners[i].x));
            quad_vertices_.push_back(
                static_cast<float>(corners[i].y));
            quad_vertices_.push_back(
                static_cast<float>(corners[i].z));
        }

        for (std::uint32_t k = 0; k < 4; ++k) {
            quad_indices_.push_back(
                static_cast<std::uint32_t>(quad_quads_) * 4 + k);
        }

        ++quad_quads_;
        quads_.push_back(&quad);
    }

    // Build the single quad geometry from the accumulated buffers.
    void attach_quads() {
        RTCGeometry geometry = rtcNewGeometry(
            device_,
            RTC_GEOMETRY_TYPE_QUAD
        );

        rtcSetSharedGeometryBuffer(
            geometry,
            RTC_BUFFER_TYPE_VERTEX,
            0,
            RTC_FORMAT_FLOAT3,
            quad_vertices_.data(),
            0,
            3 * sizeof(float),
            quad_vertices_.size() / 3
        );

        rtcSetSharedGeometryBuffer(
            geometry,
            RTC_BUFFER_TYPE_INDEX,
            0,
            RTC_FORMAT_UINT4,
            quad_indices_.data(),
            0,
            4 * sizeof(std::uint32_t),
            quad_indices_.size() / 4
        );

        rtcCommitGeometry(geometry);

        const unsigned int geometry_id =
            rtcAttachGeometry(scene_, geometry);

        rtcReleaseGeometry(geometry);

        top_.resize(
            std::max(top_.size(),
                static_cast<std::size_t>(geometry_id + 1))
        );

        top_[geometry_id].kind = TopKind::Quad;
        top_[geometry_id].quad = nullptr;
    }

    void add_instance(const MeshInstance& instance) {
        MeshUpload& upload = upload_mesh(instance.shared_mesh());

        RTCScene subscene = mesh_subscene(upload);

        RTCGeometry geometry = rtcNewGeometry(
            device_,
            RTC_GEOMETRY_TYPE_INSTANCE
        );

        rtcSetGeometryInstancedScene(geometry, subscene);

        // World = Translation * Scale * local. Column-major float4x4.
        const double scale = instance.scale();
        const Vec3& t = instance.translation();

        const alignas(16) float transform[16] = {
            static_cast<float>(scale), 0.0f, 0.0f, 0.0f,
            0.0f, static_cast<float>(scale), 0.0f, 0.0f,
            0.0f, 0.0f, static_cast<float>(scale), 0.0f,
            static_cast<float>(t.x),
            static_cast<float>(t.y),
            static_cast<float>(t.z),
            1.0f
        };

        rtcSetGeometryTransform(
            geometry,
            0,
            RTC_FORMAT_FLOAT4X4_COLUMN_MAJOR,
            transform
        );

        rtcCommitGeometry(geometry);

        const unsigned int geometry_id =
            rtcAttachGeometry(scene_, geometry);

        rtcReleaseGeometry(geometry);

        instances_.emplace_back();
        InstanceBinding& binding = instances_.back();

        binding.upload = &upload;
        binding.scale = scale;
        binding.translation = t;

        for (const auto& material : upload.mesh->collect_materials()) {
            binding.tinted.emplace(
                material.get(),
                std::make_shared<TintedMaterial>(material, instance.tint())
            );
        }

        top_.resize(
            std::max(top_.size(),
                static_cast<std::size_t>(geometry_id + 1))
        );

        top_[geometry_id].kind = TopKind::Instance;
        top_[geometry_id].instance = &binding;
    }

    static RTCRayHit empty_ray_hit(
        const Ray& ray,
        const Interval& ray_t
    ) {
        RTCRayHit rayhit{};

        rayhit.ray.org_x = static_cast<float>(ray.origin.x);
        rayhit.ray.org_y = static_cast<float>(ray.origin.y);
        rayhit.ray.org_z = static_cast<float>(ray.origin.z);

        rayhit.ray.dir_x = static_cast<float>(ray.direction.x);
        rayhit.ray.dir_y = static_cast<float>(ray.direction.y);
        rayhit.ray.dir_z = static_cast<float>(ray.direction.z);

        rayhit.ray.tnear = static_cast<float>(ray_t.min);
        rayhit.ray.tfar = static_cast<float>(ray_t.max);

        rayhit.ray.mask = 0xFFFFFFFFu;
        rayhit.ray.id = 0;
        rayhit.ray.flags = 0;

        reset_ray_ids(rayhit);

        rayhit.hit.Ng_x = 0.0f;
        rayhit.hit.Ng_y = 0.0f;
        rayhit.hit.Ng_z = 0.0f;

        return rayhit;
    }

    static void reset_ray_ids(RTCRayHit& rayhit) {
        rayhit.hit.instID[0] = RTC_INVALID_GEOMETRY_ID;
        rayhit.hit.geomID = RTC_INVALID_GEOMETRY_ID;
        rayhit.hit.primID = RTC_INVALID_GEOMETRY_ID;
    }

    void fill_from_embree(
        const RTCRayHit& rayhit,
        const Ray& ray,
        HitRecord& record
    ) const {
        const double t =
            static_cast<double>(rayhit.ray.tfar);

        if (rayhit.hit.instID[0] != RTC_INVALID_GEOMETRY_ID) {
            const InstanceBinding& binding =
                *top_[rayhit.hit.instID[0]].instance;

            const Triangle& triangle =
                *binding.upload->triangles[rayhit.hit.primID];

            triangle.fill_hit_record(
                ray,
                t,
                static_cast<double>(rayhit.hit.u),
                static_cast<double>(rayhit.hit.v),
                record
            );

            // Tangent-frame magnitudes live in the mesh's local
            // scale; the hit point is already world-space because
            // embree applies the instance transform itself.
            record.dpdu = record.dpdu * binding.scale;
            record.dpdv = record.dpdv * binding.scale;

            if (binding.upload->closed) {
                record.medium_boundary =
                    binding.upload->mesh.get();
            }

            if (record.material) {
                const auto it = binding.tinted.find(
                    record.material.get()
                );

                if (it != binding.tinted.end()) {
                    record.material = it->second;
                }
            }

            return;
        }

        const TopEntry& top = top_[rayhit.hit.geomID];

        if (top.kind == TopKind::Quad) {
            const Quad& quad = *quads_[rayhit.hit.primID];

            quad.fill_hit_record(
                ray,
                t,
                ray.at(t),
                static_cast<double>(rayhit.hit.u),
                static_cast<double>(rayhit.hit.v),
                record
            );

            return;
        }

        const Triangle& triangle =
            *top.mesh->triangles[rayhit.hit.primID];

        triangle.fill_hit_record(
            ray,
            t,
            static_cast<double>(rayhit.hit.u),
            static_cast<double>(rayhit.hit.v),
            record
        );

        if (top.mesh->closed) {
            record.medium_boundary = top.mesh->mesh.get();
        }
    }

    RTCDevice device_ = nullptr;
    RTCScene scene_ = nullptr;

    std::map<const TriangleMesh*, MeshUpload> uploads_;
    // Node-ordered container: TopEntry stores raw pointers into
    // this, and instances are added one by one, so the binding
    // addresses must never move.
    std::deque<InstanceBinding> instances_;
    std::vector<TopEntry> top_;

    std::vector<float> quad_vertices_;
    std::vector<std::uint32_t> quad_indices_;
    std::size_t quad_quads_ = 0;
    std::vector<const Quad*> quads_;

    std::vector<std::shared_ptr<const Hittable>> residual_;

    AABB bounds_ = AABB(Vec3(), Vec3());
};
