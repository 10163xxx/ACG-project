#include <cassert>
#include <cmath>
#include <iostream>
#include <memory>

#include "geometry/aabb.h"
#include "geometry/constant_medium.h"
#include "geometry/inhomogeneous_medium.h"
#include "geometry/sphere.h"
#include "core/random.h"
#include "integrator/path_tracer.h"
#include "geometry/hittable_list.h"
#include "geometry/triangle.h"

namespace {
    bool approximately_equal(double a, double b) {
        constexpr double epsilon = 1e-9;
        return std::abs(a - b) < epsilon;
    }

    void test_sphere_bounding_box() {
        Sphere sphere(Vec3(1.0, 2.0, 3.0), 2.0);
        const AABB box = sphere.bounding_box();

        assert(approximately_equal(box.minimum.x, -1.0));
        assert(approximately_equal(box.minimum.y,  0.0));
        assert(approximately_equal(box.minimum.z,  1.0));

        assert(approximately_equal(box.maximum.x, 3.0));
        assert(approximately_equal(box.maximum.y, 4.0));
        assert(approximately_equal(box.maximum.z, 5.0));
    }

    void test_aabb_hit() {
        const AABB box(
            Vec3(-1.0, -1.0, -1.0),
            Vec3( 1.0,  1.0,  1.0)
        );

        const Ray hit_ray(
            Vec3(0.0, 0.0, 3.0),
            Vec3(0.0, 0.0, -1.0)
        );

        const Ray miss_ray(
            Vec3(2.0, 0.0, 3.0),
            Vec3(0.0, 0.0, -1.0)
        );

        assert(box.hit(hit_ray, Interval(0.0, 100.0)));
        assert(!box.hit(miss_ray, Interval(0.0, 100.0)));
    }

    void test_hittable_list_bounding_box() {
        HittableList world;

        world.add(std::make_shared<Sphere>(
            Vec3(-2.0, 0.0, 0.0), 1.0
        ));

        world.add(std::make_shared<Sphere>(
            Vec3(2.0, 0.0, 0.0), 1.0
        ));

        const AABB box = world.bounding_box();

        assert(approximately_equal(box.minimum.x, -3.0));
        assert(approximately_equal(box.maximum.x,  3.0));
        assert(approximately_equal(box.minimum.y, -1.0));
        assert(approximately_equal(box.maximum.y,  1.0));
        assert(approximately_equal(box.minimum.z, -1.0));
        assert(approximately_equal(box.maximum.z,  1.0));
    }
    
    void test_sphere_uv_coordinates() {
        Sphere sphere(Vec3(0.0, 0.0, 0.0), 1.0);

        const Ray ray_z(
            Vec3(0.0, 0.0, 3.0),
            Vec3(0.0, 0.0, -1.0)
        );

        HitRecord hit_z;
        assert(sphere.hit(ray_z, Interval(0.001, 100.0), hit_z));

        assert(approximately_equal(hit_z.point.x, 0.0));
        assert(approximately_equal(hit_z.point.y, 0.0));
        assert(approximately_equal(hit_z.point.z, 1.0));
        assert(approximately_equal(hit_z.u, 0.25));
        assert(approximately_equal(hit_z.v, 0.5));

        const Ray ray_x(
            Vec3(3.0, 0.0, 0.0),
            Vec3(-1.0, 0.0, 0.0)
        );

        HitRecord hit_x;
        assert(sphere.hit(ray_x, Interval(0.001, 100.0), hit_x));

        assert(approximately_equal(hit_x.u, 0.5));
        assert(approximately_equal(hit_x.v, 0.5));
    }

    void test_triangle_uv_parameterization_without_differentials() {
        const Triangle triangle(
            Vec3(0.0, 0.0, 0.0),
            Vec3(1.0, 0.0, 0.0),
            Vec3(0.0, 1.0, 0.0)
        );

        // This ray has no screen-space ray differentials.
        const Ray ray(
            Vec3(0.25, 0.25, 1.0),
            Vec3(0.0, 0.0, -1.0)
        );

        HitRecord record;

        assert(triangle.hit(
            ray,
            Interval(0.001, 10.0),
            record
        ));

        assert(!ray.has_differentials);
        assert(record.has_uv_parameterization);

        assert(approximately_equal(
            record.dpdu.x, 1.0
        ));
        assert(approximately_equal(
            record.dpdu.y, 0.0
        ));
        assert(approximately_equal(
            record.dpdu.z, 0.0
        ));

        assert(approximately_equal(
            record.dpdv.x, 0.0
        ));
        assert(approximately_equal(
            record.dpdv.y, 1.0
        ));
        assert(approximately_equal(
            record.dpdv.z, 0.0
        ));

        assert(!record.has_uv_differentials);
    }
}

void test_inhomogeneous_medium_emission_wiring() {
    auto boundary = std::make_shared<Sphere>(
        Vec3(0.0, 0.0, 0.0), 0.6, nullptr);

    InhomogeneousMedium glow(
        boundary, 0.9, Vec3(0.3, 0.3, 0.3), Vec3(14.0, 6.0, 2.0));

    Ray ray(Vec3(0.0, 0.0, -3.0), Vec3(0.0, 0.0, 1.0));

    int events = 0;
    double distance_sum = 0.0;
    HitRecord rec;

    for (int i = 0; i < 200; ++i) {
        if (glow.hit(ray, Interval(0.001, 1e30), rec)) {
            ++events;
            distance_sum += rec.medium_distance;

            assert(rec.is_volume);
            assert(rec.material != nullptr);
            assert(rec.material->volumetric_emission().x > 10.0);
        }
    }

    assert(events > 60);
    assert(distance_sum / events > 0.4);
    assert(distance_sum / events < 0.95);
}

void test_volumetric_emission_path_tracing() {
    HittableList world;

    auto boundary = std::make_shared<Sphere>(
        Vec3(0.0, 0.0, 0.0), 0.6, nullptr);

    world.add(std::make_shared<InhomogeneousMedium>(
        boundary, 0.9, Vec3(0.3, 0.3, 0.3), Vec3(14.0, 6.0, 2.0)));

    PathTracer tracer(8, 2);

    // Individual rays are stochastic: an unscattered escape or an
    // early escape into the background can dominate a single
    // sample. Averaging over a fixed-seed batch, the accumulated
    // volumetric emission must dominate and stay orange-tinted.
    Random::seed(20261127);

    double mean_x = 0.0;
    double mean_z = 0.0;
    const int rays = 100;

    for (int i = 0; i < rays; ++i) {
        const double ox = -0.05 + 0.1 * (i % 5) / 4.0;

        const Vec3 radiance = tracer.trace(
            Ray(Vec3(ox, 0.0, -3.0), Vec3(0.0, 0.0, 1.0)),
            world,
            world
        );

        mean_x += radiance.x;
        mean_z += radiance.z;
    }

    mean_x /= rays;
    mean_z /= rays;

    assert(mean_x > 0.5);
    assert(mean_x > mean_z);
}

void test_volumetric_alpha_shadow() {
    // A fog volume must attenuate shadow rays partially: strictly
    // between the full occlusion of an opaque surface and the
    // clean transmittance of empty space (volumetric alpha shadow).
    HittableList world;

    auto boundary = std::make_shared<Sphere>(
        Vec3(0.0, 0.0, 0.0), 0.6, nullptr);

    world.add(std::make_shared<ConstantMedium>(
        boundary, 1.5, Vec3(0.8, 0.8, 0.8)));

    const Ray ray(
        Vec3(0.0, 0.0, -3.0), Vec3(0.0, 0.0, 1.0));

    const Vec3 t = world.transmittance(
        ray, Interval(0.001, 1e30));

    // Density 1.5 over the 1.2 m chord: exp(-1.8) ≈ 0.165.
    assert(t.x > 0.05 && t.x < 0.9);
    assert(std::abs(t.x - t.z) < 1e-9);
}

int main() {
    test_sphere_bounding_box();
    test_volumetric_alpha_shadow();
    test_inhomogeneous_medium_emission_wiring();
    test_volumetric_emission_path_tracing();
    test_aabb_hit();
    test_hittable_list_bounding_box();
    test_sphere_uv_coordinates();
    test_triangle_uv_parameterization_without_differentials();
    std::cout << "Geometry tests passed.\n";
    return 0;
}
