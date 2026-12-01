// Smoke test for the embree acceleration adapter at greenhouse
// scale: the multi-object rock set placed as ~24 instances with
// varied transforms, a quad floor, a sphere and a closed dielectric
// volume. Hits, full intersection lists and shadow transmittance
// are compared against the project's own BVH over the same objects.

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <memory>
#include <vector>

#include "acceleration/bvh.h"
#ifdef ACG_WITH_EMBREE
#include "acceleration/embree_scene.h"
#endif
#include "core/ray.h"
#include "geometry/hittable_list.h"
#include "geometry/mesh_instance.h"
#include "geometry/obj_loader.h"
#include "geometry/quad.h"
#include "geometry/sphere.h"
#include "materials/dielectric.h"
#include "materials/lambertian.h"
#include "materials/material.h"

namespace {

bool records_match(
    const HitRecord& a,
    const HitRecord& b
) {
    // embree computes in float32; allow relative tolerance.
    const double scale = std::max(1.0, std::max(a.t, b.t));

    if (std::abs(a.t - b.t) > 1e-4 * scale) {
        return false;
    }

    const Vec3 point_delta = a.point - b.point;

    if (point_delta.length() > 1e-3 * scale) {
        return false;
    }

    if (a.is_volume != b.is_volume) {
        return false;
    }

    return true;
}

Vec3 hash_direction(int seed) {
    const double value_a =
        std::sin(seed * 12.9898) * 43758.5453;
    const double value_b =
        std::sin(seed * 78.233) * 43758.5453;
    const double value_c =
        std::sin(seed * 39.719) * 43758.5453;

    return Vec3(
        2.0 * (value_a - std::floor(value_a)) - 1.0,
        2.0 * (value_b - std::floor(value_b)) - 1.0,
        2.0 * (value_c - std::floor(value_c)) - 1.0
    );
}

} // namespace

int run();

int main() {
    try {
        return run();
    } catch (const std::exception& error) {
        std::cout << "EXCEPTION: " << error.what() << std::endl;
        return 2;
    }
}

int run() {
#ifdef ACG_WITH_EMBREE
    auto material =
        std::make_shared<Lambertian>(Vec3(0.5, 0.5, 0.5));

    auto glass = std::make_shared<Dielectric>(
        1.5,
        Vec3(0.95, 0.95, 0.95),
        Vec3(0.0, 0.0, 0.0)
    );

    HittableList objects;

    // A quad floor.
    objects.add(std::make_shared<Quad>(
        Vec3(-4.0, 0.0, -4.0),
        Vec3(8.0, 0.0, 0.0),
        Vec3(0.0, 0.0, 8.0),
        material
    ));

    // A dielectric slab: exercises the closed-volume medium
    // bookkeeping through both accelerators. The 8 corners are
    // shared by index -- the closed-topology check pairs edges by
    // vertex index, so coincident-but-distinct vertices would read
    // as an open shell.
    std::vector<Vec3> slab_vertices = {
        Vec3(-0.8, 1.0, -0.8),   // 0 bottom
        Vec3( 0.8, 1.0, -0.8),   // 1
        Vec3( 0.8, 1.0,  0.8),   // 2
        Vec3(-0.8, 1.0,  0.8),   // 3
        Vec3(-0.8, 1.4, -0.8),   // 4 top
        Vec3( 0.8, 1.4, -0.8),   // 5
        Vec3( 0.8, 1.4,  0.8),   // 6
        Vec3(-0.8, 1.4,  0.8)    // 7
    };

    std::vector<TriangleMesh::Face> slab_faces = {
        {0, 1, 2}, {0, 2, 3},    // bottom
        {7, 6, 5}, {7, 5, 4},    // top
        {1, 5, 6}, {1, 6, 2},    // x = +0.8
        {0, 4, 5}, {0, 5, 1},    // z = -0.8
        {3, 7, 4}, {3, 4, 0},    // x = -0.8
        {2, 6, 7}, {2, 7, 3}     // z = +0.8
    };

    objects.add(std::make_shared<TriangleMesh>(
        slab_vertices,
        slab_faces,
        glass
    ));

    // A sphere.
    objects.add(std::make_shared<Sphere>(
        Vec3(2.5, 0.5, 2.5),
        0.5,
        material
    ));

    // The real multi-object rock set, instanced 24 times with
    // varied positions, scales and tints -- greenhouse scale.
    const char* rock_names[6] = {
        "rock_moss_set_01_rock01",
        "rock_moss_set_01_rock02",
        "rock_moss_set_01_rock03",
        "rock_moss_set_01_rock04",
        "rock_moss_set_01_rock05",
        "rock_moss_set_01_rock06"
    };

    const auto rock_mesh = ObjLoader::load_shared(
        "assets/rock_moss_set_01_2k.blend/"
        "rock_moss_set_01_2k.obj",
        material,
        { rock_names[0] }
    );

    for (int i = 0; i < 24; ++i) {
        const Vec3 tint = Vec3(
            0.85 + 0.3 * (i % 3) / 2.0,
            1.0,
            0.9 + 0.2 * (i % 5) / 4.0
        );

        objects.add(std::make_shared<MeshInstance>(
            rock_mesh.mesh,
            Vec3(
                -3.5 + 0.5 * (i % 8),
                0.0,
                -3.5 + 0.45 * (i / 8)
            ),
            0.30 + 0.02 * (i % 7),
            tint
        ));
    }

    BVHNode reference(objects.objects());

    EmbreeScene accelerated(objects.objects());

    long tested = 0;
    long mismatches = 0;

    for (int i = 0; i < 60; ++i) {
        for (int j = 0; j < 60; ++j) {
            const Vec3 origin(
                -5.0 + 10.0 * i / 59.0,
                5.0,
                -5.0 + 10.0 * j / 59.0
            );

            const Vec3 direction =
                hash_direction(i * 61 + j);

            const Ray ray(origin, direction);

            const Interval interval(
                0.001,
                std::numeric_limits<double>::infinity()
            );

            HitRecord reference_record;
            HitRecord embree_record;

            const bool reference_hit =
                reference.hit(ray, interval, reference_record);

            const bool embree_hit =
                accelerated.hit(ray, interval, embree_record);

            if (reference_hit != embree_hit
                    || (reference_hit
                        && !records_match(
                            reference_record,
                            embree_record))) {
                if (mismatches < 8) {
                    std::cout << "HIT-DIFF ray o=(" << origin.x
                              << "," << origin.y << "," << origin.z
                              << ") d=(" << direction.x
                              << "," << direction.y << ","
                              << direction.z << ")"
                              << " ref="
                              << (reference_hit
                                      ? reference_record.t
                                      : -1.0)
                              << " embree="
                              << (embree_hit
                                      ? embree_record.t
                                      : -1.0)
                              << std::endl;
                }
                ++mismatches;
                continue;
            }

            ++tested;

            // Full intersection lists (medium probing / shadow
            // transmittance path).
            std::vector<HitRecord> reference_all;
            std::vector<HitRecord> embree_all;

            reference.all_intersections(
                ray,
                interval,
                reference_all
            );

            accelerated.all_intersections(
                ray,
                interval,
                embree_all
            );

            // The legacy BVH path does not globally sort its lists;
            // the embree adapter does. Compare as ordered lists by
            // sorting both sides by distance.
            std::sort(
                reference_all.begin(),
                reference_all.end(),
                [](const HitRecord& a, const HitRecord& b) {
                    return a.t < b.t;
                }
            );

            if (reference_all.size() != embree_all.size()) {
                if (mismatches < 8) {
                    std::cout << "LIST-SIZE-DIFF o=(" << origin.x
                              << "," << origin.y << "," << origin.z
                              << ") ref=" << reference_all.size()
                              << " embree=" << embree_all.size()
                              << std::endl;
                }
                ++mismatches;
                continue;
            }

            bool list_ok = true;

            for (std::size_t k = 0;
                    k < reference_all.size(); ++k) {
                if (!records_match(
                        reference_all[k],
                        embree_all[k])) {
                    if (mismatches < 8) {
                        std::cout << "LIST-REC-DIFF k=" << k
                                  << " of " << reference_all.size()
                                  << " ref.t=" << reference_all[k].t
                                  << " emb.t=" << embree_all[k].t
                                  << " refP.y=" << reference_all[k].point.y
                                  << " embP.y=" << embree_all[k].point.y
                                  << std::endl;
                    }
                    list_ok = false;
                    break;
                }
            }

            if (!list_ok) {
                ++mismatches;
                continue;
            }

            ++tested;

            // Shadow transmittance through glass and media.
            const Vec3 reference_transmittance =
                reference.transmittance(ray, interval);

            const Vec3 embree_transmittance =
                accelerated.transmittance(ray, interval);

            const Vec3 transmittance_delta =
                reference_transmittance - embree_transmittance;

            if (transmittance_delta.length() > 1e-3) {
                if (mismatches < 8) {
                    std::cout << "TRANSMITTANCE-DIFF o=(" << origin.x
                              << "," << origin.y << "," << origin.z
                              << ") ref=(" << reference_transmittance.x
                              << "," << reference_transmittance.y
                              << "," << reference_transmittance.z
                              << ") embree=(" << embree_transmittance.x
                              << "," << embree_transmittance.y
                              << "," << embree_transmittance.z << ")"
                              << std::endl;
                }
                ++mismatches;
                continue;
            }

            ++tested;
        }
    }

    std::cout << "checks compared: " << tested
              << ", mismatches: " << mismatches << std::endl;

    return mismatches == 0 ? 0 : 1;
#else
    std::cout << "embree not available" << std::endl;
    return 0;
#endif
}
