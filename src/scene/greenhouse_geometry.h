#pragma once

// Generic geometry builders and asset helpers for the greenhouse
// scene: procedural primitives (stone slabs, polygon prisms and
// rings, lily pads, petals, leaves) plus the plant-asset loading
// helpers. The scene assembly itself lives in greenhouse_scene.h.

#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/math_utils.h"
#include "geometry/hittable_list.h"
#include "geometry/mesh.h"
#include "geometry/obj_loader.h"
#include "geometry/quad.h"
#include "geometry/sphere.h"
#include "materials/bump_mapped_material.h"
#include "materials/image_texture.h"
#include "materials/lambertian.h"
#include "materials/principled.h"
#include "materials/procedural_texture.h"
#include "materials/tinted_material.h"

inline const AABB& greenhouse_plant_bounds() {
    static const AABB bounds(
        Vec3(-4.08, 0.0, -11.10),
        Vec3(4.08, 4.0, 3.70)
    );

    return bounds;
}

inline void greenhouse_validate_plant_bounds(
    const AABB& bounds,
    const std::string& plant_name
) {
    constexpr double EPSILON = 1e-6;

    const AABB& allowed = greenhouse_plant_bounds();

    if (bounds.minimum.x < allowed.minimum.x - EPSILON ||
        bounds.minimum.y < allowed.minimum.y - EPSILON ||
        bounds.minimum.z < allowed.minimum.z - EPSILON ||
        bounds.maximum.x > allowed.maximum.x + EPSILON ||
        bounds.maximum.y > allowed.maximum.y + EPSILON ||
        bounds.maximum.z > allowed.maximum.z + EPSILON) {
        throw std::runtime_error(
            "Greenhouse plant is outside the interior bounds: " +
            plant_name
        );
    }

    const double maximum_abs_x = std::max(
        std::abs(bounds.minimum.x),
        std::abs(bounds.maximum.x)
    );

    const double roof_height =
        5.98 - 0.4305 * maximum_abs_x;

    if (bounds.maximum.y > roof_height - 0.12 + EPSILON) {
        throw std::runtime_error(
            "Greenhouse plant intersects the roof clearance: " +
            plant_name
        );
    }
}

inline Vec3 greenhouse_plant_tint(double x, double z, double seed) {
    // Deterministic per-plant color variation: repeated models get
    // slightly different tones so beds do not read as clones.
    const double value_a = std::sin(
        x * 12.9898 + z * 78.233 + seed
    ) * 43758.5453;

    const double value_b = std::sin(
        x * 39.719 + z * 12.131 + seed * 2.0
    ) * 43758.5453;

    const double value_c = std::sin(
        x * 91.311 + z * 47.819 + seed * 3.0
    ) * 43758.5453;

    return Vec3(
        0.88 + 0.22 * (value_a - std::floor(value_a)),
        0.90 + 0.20 * (value_b - std::floor(value_b)),
        0.86 + 0.22 * (value_c - std::floor(value_c))
    );
}

inline TriangleMesh greenhouse_load_plant_obj(
    const std::string& filename,
    std::shared_ptr<const Material> fallback_material,
    double target_height,
    const Vec3& base_position,
    const std::vector<std::string>& object_names = {},
    double target_width = 0.0,
    const Vec3& tint = Vec3(1.0, 1.0, 1.0)
) {
    TriangleMesh mesh = ObjLoader::load_file(
        filename,
        std::move(fallback_material),
        target_height,
        base_position,
        object_names,
        target_width,
        &greenhouse_plant_bounds(),
        tint
    );

    return mesh;
}

inline void greenhouse_box(
    HittableList& world,
    const Vec3& lo,
    const Vec3& hi,
    const std::shared_ptr<const Material>& material
) {
    const double x = hi.x - lo.x;
    const double y = hi.y - lo.y;
    const double z = hi.z - lo.z;

    world.add(std::make_shared<Quad>(
        Vec3(lo.x, lo.y, hi.z), Vec3(x, 0, 0), Vec3(0, y, 0), material));
    world.add(std::make_shared<Quad>(
        Vec3(hi.x, lo.y, lo.z), Vec3(-x, 0, 0), Vec3(0, y, 0), material));
    world.add(std::make_shared<Quad>(
        Vec3(lo.x, lo.y, lo.z), Vec3(0, 0, z), Vec3(0, y, 0), material));
    world.add(std::make_shared<Quad>(
        Vec3(hi.x, lo.y, hi.z), Vec3(0, 0, -z), Vec3(0, y, 0), material));
    world.add(std::make_shared<Quad>(
        Vec3(lo.x, hi.y, hi.z), Vec3(x, 0, 0), Vec3(0, 0, -z), material));
    world.add(std::make_shared<Quad>(
        Vec3(lo.x, lo.y, lo.z), Vec3(x, 0, 0), Vec3(0, 0, z), material));
}

inline void greenhouse_add_stone_slab_path(
    HittableList& world,
    const std::vector<std::shared_ptr<const Material>>& stone_materials,
    const std::shared_ptr<const Material>& joint_material,
    double path_center_x,
    double first_row_z,
    int rows,
    int columns,
    double column_offset,
    double row_spacing,
    double half_width,
    double half_length,
    double top_y,
    int seed
) {
    // Irregular four-sided flagstones: per-corner jitter on both
    // axes plus a random rotation, so the walkway reads as dressed
    // stone slabs rather than stamped tiles.
    constexpr int SIDES = 4;
    constexpr double BOTTOM_Y = 0.008;

    std::vector<Vec3> vertices;
    std::vector<Vec3> texcoords;
    std::vector<TriangleMesh::Face> faces;
    std::vector<TriangleMesh::FaceUV> face_texcoords;
    std::vector<bool> face_has_uv;
    std::vector<std::shared_ptr<const Material>> face_materials;

    const int slab_count = rows * columns;

    vertices.reserve(
        static_cast<std::size_t>(slab_count)
        * (4 * SIDES + 6)
    );

    texcoords.reserve(
        static_cast<std::size_t>(slab_count)
        * (4 * SIDES + 6)
    );

    faces.reserve(
        static_cast<std::size_t>(slab_count)
        * (9 * SIDES)
    );

    face_texcoords.reserve(
        static_cast<std::size_t>(slab_count)
        * (9 * SIDES)
    );

    face_has_uv.reserve(
        static_cast<std::size_t>(slab_count)
        * (9 * SIDES)
    );

    face_materials.reserve(
        static_cast<std::size_t>(slab_count)
        * (9 * SIDES)
    );

    const auto variation = [&](
        int row,
        int column,
        int index
    ) {
        const double value =
            std::sin(
                (seed + row) * 12.9898
                + (seed * 2 + column) * 78.233
                + index * 37.719
            ) * 43758.5453;

        return value - std::floor(value);
    };

    // Dark substrate remains visible through the stone joints.
    const double joint_first_z =
        first_row_z + half_length + 0.06;

    const double joint_last_z =
        first_row_z - (rows - 1) * row_spacing
        - half_length - 0.06;

    const double joint_half_width =
        columns > 1
            ? column_offset + half_width + 0.09
            : half_width + 0.09;

    world.add(std::make_shared<Quad>(
        Vec3(
            path_center_x - joint_half_width,
            0.003,
            joint_first_z
        ),
        Vec3(2.0 * joint_half_width, 0.0, 0.0),
        Vec3(0.0, 0.0, joint_last_z - joint_first_z),
        joint_material
    ));

    // Slab-top UVs span one texture tile per slab so the shared
    // bump map keeps a constant physical scale on every flagstone.
    const double uv_half_width = 2.0 * half_width;
    const double uv_half_length = 2.0 * half_length;

    for (int row = 0; row < rows; ++row) {
        for (int column = 0; column < columns; ++column) {
            const double row_shift =
                (row % 2 == 0)
                    ? 0.0
                    : (variation(row, column, 9) - 0.5) * 0.08;

            const double center_x =
                path_center_x
                + (
                    (columns == 1)
                        ? (variation(row, column, 10) - 0.5) * 0.22
                        : (
                            (column % 2 == 0 ? -1.0 : 1.0)
                            * column_offset
                            * (0.92 + 0.16 * variation(row, column, 11))
                          )
                    )
                + row_shift;

            const double center_z =
                first_row_z
                - static_cast<double>(row) * row_spacing
                + (variation(row, column, 12) - 0.5) * 0.12;

            // Flagstone-like variety: each corner is jittered
            // independently in both axes plus a small rotation, so
            // every silhouette is an irregular quadrilateral while
            // the slabs still pack into believable courses.
            const double rotation =
                (variation(row, column, 2) - 0.5) * 0.32;

            const double cos_rotation = std::cos(rotation);
            const double sin_rotation = std::sin(rotation);

            std::size_t material_index = 0;

            if (!stone_materials.empty()) {
                const double pick = variation(row, column, 20);

                material_index =
                    static_cast<std::size_t>(
                        pick * static_cast<double>(
                            stone_materials.size())
                    );

                material_index %= stone_materials.size();
            }

            const std::shared_ptr<const Material>& slab_material =
                stone_materials.empty()
                    ? nullptr
                    : stone_materials[material_index];

            const std::size_t base =
                vertices.size();

            // Each slab settles to its own height and carries a
            // gentle crown: the centre of the top face sits a few
            // millimetres proud of the rim, so the geometry itself
            // shades unevenly like real dressed stone.
            const double slab_top =
                top_y + 0.016 * (variation(row, column, 21) - 0.5);

            vertices.emplace_back(
                center_x,
                BOTTOM_Y,
                center_z
            );

            vertices.emplace_back(
                center_x,
                slab_top + 0.016,
                center_z
            );

            texcoords.emplace_back(0.5, 0.5, 0.0);
            texcoords.emplace_back(0.5, 0.5, 0.0);

            double corner_local_x[SIDES];
            double corner_local_z[SIDES];
            std::size_t corner_top[SIDES];
            std::size_t corner_bottom[SIDES];

            for (int side = 0; side < SIDES; ++side) {
                // Clockwise corner walk (matching the previous
                // winding): (+,+) → (+,-) → (-,-) → (-,+).
                const double x_sign =
                    (side == 0 || side == 1) ? 1.0 : -1.0;

                const double z_sign =
                    (side == 0 || side == 3) ? 1.0 : -1.0;

                const double corner_x =
                    x_sign
                    * half_width
                    * (0.86 + 0.28 * variation(row, column, side + 24));

                const double corner_z =
                    z_sign
                    * half_length
                    * (0.86 + 0.28 * variation(row, column, side + 28));

                const double edge_variation =
                    0.88 + 0.20 * variation(
                        row,
                        column,
                        side + 4
                    );

                const double local_x =
                    corner_x * edge_variation;

                const double local_z =
                    corner_z * edge_variation;

                const double x =
                    center_x
                    + local_x * cos_rotation
                    - local_z * sin_rotation;

                const double z =
                    center_z
                    + local_x * sin_rotation
                    + local_z * cos_rotation;

                const double top_offset =
                    0.007 * (
                        variation(row, column, side + 12) - 0.5
                    );

                const double corner_u =
                    0.5 + local_x / uv_half_width;

                const double corner_v =
                    0.5 + local_z / uv_half_length;

                vertices.emplace_back(
                    x,
                    BOTTOM_Y,
                    z
                );

                vertices.emplace_back(
                    x,
                    slab_top + top_offset,
                    z
                );

                // Bottom corners sit lower in UV so the side walls
                // keep a non-degenerate parameterization.
                texcoords.emplace_back(corner_u, corner_v - 0.18, 0.0);
                texcoords.emplace_back(corner_u, corner_v, 0.0);

                corner_local_x[side] = local_x;
                corner_local_z[side] = local_z;
                corner_bottom[side] = base + 2
                    + static_cast<std::size_t>(side * 2);
                corner_top[side] = corner_bottom[side] + 1;
            }

            const std::size_t bottom_center = base;
            const std::size_t top_center = base + 1;

            const auto push_face = [&](
                std::size_t a,
                std::size_t b,
                std::size_t c
            ) {
                faces.push_back({a, b, c});
                face_texcoords.push_back({a, b, c});
                face_has_uv.push_back(true);
                face_materials.push_back(slab_material);
            };

            // Subdivision vertices: one midpoint per edge splits the
            // side walls, one spoke midpoint per corner splits the
            // top fan. Each carries its own height offset, so the
            // top breaks into genuinely uneven facets whose shading
            // changes across the slab like real dressed stone.
            std::size_t mid_top[SIDES];
            std::size_t mid_bottom[SIDES];
            std::size_t spoke_top[SIDES];

            for (int side = 0; side < SIDES; ++side) {
                const int next = (side + 1) % SIDES;

                const std::size_t top_a = corner_top[side];
                const std::size_t top_b = corner_top[next];

                // The mid-edge point drifts radially, so joints
                // widen and narrow between neighbouring slabs.
                const double radial =
                    0.90 + 0.20 * variation(row, column, side + 32);

                const double mid_x =
                    center_x
                    + 0.5 * (vertices[top_a].x
                             + vertices[top_b].x
                             - 2.0 * center_x)
                    * radial;

                const double mid_z =
                    center_z
                    + 0.5 * (vertices[top_a].z
                             + vertices[top_b].z
                             - 2.0 * center_z)
                    * radial;

                const double mid_top_y =
                    slab_top
                    + 0.005
                    + 0.005 * (variation(row, column, side + 36) - 0.5);

                const double mid_u =
                    0.5 * (texcoords[top_a].x + texcoords[top_b].x);

                const double mid_v =
                    0.5 * (texcoords[top_a].y + texcoords[top_b].y);

                mid_bottom[side] = vertices.size();
                vertices.emplace_back(mid_x, BOTTOM_Y, mid_z);
                texcoords.emplace_back(mid_u, mid_v - 0.18, 0.0);

                mid_top[side] = vertices.size();
                vertices.emplace_back(mid_x, mid_top_y, mid_z);
                texcoords.emplace_back(mid_u, mid_v, 0.0);

                const double spoke_x =
                    center_x
                    + 0.5 * (vertices[top_a].x - center_x);

                const double spoke_z =
                    center_z
                    + 0.5 * (vertices[top_a].z - center_z);

                const double spoke_y =
                    slab_top
                    + 0.013
                    + 0.005 * (variation(row, column, side + 40) - 0.5);

                spoke_top[side] = vertices.size();
                vertices.emplace_back(spoke_x, spoke_y, spoke_z);

                texcoords.emplace_back(
                    0.5 + 0.5 * corner_local_x[side] / uv_half_width,
                    0.5 + 0.5 * corner_local_z[side] / uv_half_length,
                    0.0
                );
            }

            for (int side = 0; side < SIDES; ++side) {
                const int next = (side + 1) % SIDES;

                const std::size_t bottom_a = corner_bottom[side];
                const std::size_t top_a = corner_top[side];
                const std::size_t bottom_b = corner_bottom[next];
                const std::size_t top_b = corner_top[next];

                // Top surface: two facet rings instead of a flat fan.
                push_face(top_center, spoke_top[side], spoke_top[next]);
                push_face(spoke_top[side], top_a, mid_top[side]);
                push_face(spoke_top[side], mid_top[side], spoke_top[next]);
                push_face(mid_top[side], top_b, spoke_top[next]);

                // Bottom surface.
                push_face(bottom_center, bottom_b, bottom_a);

                // Four triangles close each side wall.
                push_face(mid_top[side], bottom_b, mid_bottom[side]);
                push_face(mid_top[side], mid_bottom[side], bottom_a);
                push_face(top_b, bottom_b, mid_bottom[side]);
                push_face(top_b, mid_bottom[side], mid_top[side]);
            }
        }
    }

    world.add(std::make_shared<TriangleMesh>(
        vertices,
        faces,
        nullptr,
        texcoords,
        face_texcoords,
        face_has_uv,
        face_materials
    ));
}

inline void greenhouse_add_leaf(
    HittableList& world,
    const Vec3& base,
    const Vec3& direction,
    double width,
    double curvature,
    const std::shared_ptr<const Material>& material,
    bool validate_bounds = true
) {
    constexpr int SEGMENTS = 6;

    const double horizontal_length = std::sqrt(
        direction.x * direction.x +
        direction.z * direction.z
    );

    Vec3 side;

    if (horizontal_length > 1e-8) {
        side = Vec3(
            -direction.z / horizontal_length,
            0.0,
            direction.x / horizontal_length
        );
    } else {
        side = Vec3(1.0, 0.0, 0.0);
    }

    std::vector<Vec3> vertices;
    std::vector<TriangleMesh::Face> faces;

    vertices.reserve((SEGMENTS + 1) * 3);
    faces.reserve(SEGMENTS * 4);

    for (int i = 0; i <= SEGMENTS; ++i) {
        const double t =
            static_cast<double>(i) / SEGMENTS;

        const double profile =
            0.04 + 0.96 * std::pow(
                std::sin(3.14159265358979323846 * t),
                0.85
            );

        const double local_width =
            width * profile;

        const Vec3 center =
            base
            + t * direction
            + Vec3(
                0.0,
                curvature * std::sin(3.14159265358979323846 * t),
                0.0
            );

        vertices.push_back(
            center - local_width * side
        );

        vertices.push_back(
            center + Vec3(
                0.0,
                0.045 * profile,
                0.0
            )
        );

        vertices.push_back(
            center + local_width * side
        );
    }

    for (int i = 0; i < SEGMENTS; ++i) {
        const std::size_t a =
            static_cast<std::size_t>(i * 3);

        const std::size_t b = a + 3;

        faces.push_back({a, b, a + 1});
        faces.push_back({a + 1, b, b + 1});
        faces.push_back({a + 1, b + 1, a + 2});
        faces.push_back({a + 2, b + 1, b + 2});
    }

    Vec3 bounds_min = vertices.front();
    Vec3 bounds_max = vertices.front();

    for (const Vec3& vertex : vertices) {
        bounds_min.x = std::min(bounds_min.x, vertex.x);
        bounds_min.y = std::min(bounds_min.y, vertex.y);
        bounds_min.z = std::min(bounds_min.z, vertex.z);

        bounds_max.x = std::max(bounds_max.x, vertex.x);
        bounds_max.y = std::max(bounds_max.y, vertex.y);
        bounds_max.z = std::max(bounds_max.z, vertex.z);
    }

    if (validate_bounds) {
        greenhouse_validate_plant_bounds(
            AABB(bounds_min, bounds_max),
            "procedural leaf"
        );
    }

    world.add(std::make_shared<TriangleMesh>(
        vertices,
        faces,
        material
    ));
}

inline void greenhouse_add_plant(
    HittableList& world,
    double x,
    double z,
    double radius,
    double height,
    int leaf_count,
    const std::shared_ptr<const Material>& leaf_a,
    const std::shared_ptr<const Material>& leaf_b,
    const std::shared_ptr<const Material>& pot_material
) {
    const double pot_width = radius * 1.35;
    const double pot_height = 0.42;

    const double maximum_leaf_radius =
        radius * 1.18 + radius * 0.22;

    const double maximum_leaf_height =
        pot_height + 0.035 + height * 1.08
        + height * 0.10 + height * 0.06;

    greenhouse_validate_plant_bounds(
        AABB(
            Vec3(
                x - maximum_leaf_radius,
                0.0,
                z - maximum_leaf_radius
            ),
            Vec3(
                x + maximum_leaf_radius,
                maximum_leaf_height,
                z + maximum_leaf_radius
            )
        ),
        "procedural plant"
    );

    greenhouse_box(
        world,
        Vec3(x - pot_width, 0.0, z - pot_width),
        Vec3(x + pot_width, pot_height, z + pot_width),
        pot_material
    );

    auto soil = std::make_shared<Lambertian>(
        Vec3(0.095, 0.065, 0.035)
    );

    world.add(std::make_shared<Quad>(
        Vec3(x - pot_width * 0.92, pot_height + 0.005,
            z - pot_width * 0.92),
        Vec3(pot_width * 1.84, 0.0, 0.0),
        Vec3(0.0, 0.0, pot_width * 1.84),
        soil
    ));

    const Vec3 base(
        x,
        pot_height + 0.035,
        z
    );

    for (int i = 0; i < leaf_count; ++i) {
        const double angle =
            6.28318530717958647692
            * static_cast<double>(i)
            / leaf_count;

        const double horizontal =
            radius * (0.65 + 0.18 * (i % 3));

        const double leaf_height =
            height * (0.68 + 0.08 * (i % 4));

        const Vec3 direction(
            horizontal * std::cos(angle),
            leaf_height,
            horizontal * std::sin(angle)
        );

        greenhouse_add_leaf(
            world,
            base,
            direction,
            radius * (0.34 + 0.035 * (i % 3)),
            height * 0.10,
            (i % 3 == 0) ? leaf_b : leaf_a
        );
    }

    // A few upright leaves give the plant a fuller silhouette.
    for (int i = 0; i < 2; ++i) {
        const double angle =
            3.14159265358979323846 * i + 0.6;

        const Vec3 direction(
            radius * 0.22 * std::cos(angle),
            height * (0.92 + 0.08 * i),
            radius * 0.22 * std::sin(angle)
        );

        greenhouse_add_leaf(
            world,
            base,
            direction,
            radius * 0.22,
            height * 0.06,
            leaf_b
        );
    }
}

inline void greenhouse_add_tapered_pot(
    HittableList& world,
    double x,
    double z,
    double bottom_half_width,
    double top_half_width,
    double height,
    const std::shared_ptr<const Material>& material,
    double base_y = 0.0
) {
    const double y0 = base_y;
    const double y1 = base_y + height;

    const Vec3 p0(
        x - bottom_half_width, y0, z - bottom_half_width);
    const Vec3 p1(
        x + bottom_half_width, y0, z - bottom_half_width);
    const Vec3 p2(
        x + bottom_half_width, y0, z + bottom_half_width);
    const Vec3 p3(
        x - bottom_half_width, y0, z + bottom_half_width);

    const Vec3 q0(
        x - top_half_width, y1, z - top_half_width);
    const Vec3 q1(
        x + top_half_width, y1, z - top_half_width);
    const Vec3 q2(
        x + top_half_width, y1, z + top_half_width);
    const Vec3 q3(
        x - top_half_width, y1, z + top_half_width);

    world.add(std::make_shared<Quad>(
        p0, p1 - p0, q0 - p0, material));

    world.add(std::make_shared<Quad>(
        p1, p2 - p1, q1 - p1, material));

    world.add(std::make_shared<Quad>(
        p2, p3 - p2, q2 - p2, material));

    world.add(std::make_shared<Quad>(
        p3, p0 - p3, q3 - p3, material));

    // Four separate rim bars leave the planter opening unobstructed.
    const double rim_height = 0.055;
    const double rim_width = 0.045;
    const double outer = top_half_width + rim_width;
    const double inner = top_half_width;

    greenhouse_validate_plant_bounds(
        AABB(
            Vec3(
                x - outer,
                y0,
                z - outer
            ),
            Vec3(
                x + outer,
                y1,
                z + outer
            )
        ),
        "procedural planter"
    );

    greenhouse_box(
        world,
        Vec3(x - outer, y1 - rim_height, z - outer),
        Vec3(x + outer, y1, z - inner),
        material
    );

    greenhouse_box(
        world,
        Vec3(x - outer, y1 - rim_height, z + inner),
        Vec3(x + outer, y1, z + outer),
        material
    );

    greenhouse_box(
        world,
        Vec3(x - outer, y1 - rim_height, z - inner),
        Vec3(x - inner, y1, z + inner),
        material
    );

    greenhouse_box(
        world,
        Vec3(x + inner, y1 - rim_height, z - inner),
        Vec3(x + outer, y1, z + inner),
        material
    );
}

inline void greenhouse_add_hanging_basket(
    HittableList& world,
    double x,
    double z,
    double chain_top_y,
    const std::shared_ptr<const Material>& basket_material,
    const std::shared_ptr<const Material>& chain_material,
    const std::shared_ptr<const Material>& soil_material,
    const std::shared_ptr<const Material>& vine_a,
    const std::shared_ptr<const Material>& vine_b,
    int seed
) {
    constexpr double PI = 3.14159265358979323846;

    const double top_half = 0.21;
    const double bottom_half = 0.13;
    const double basket_height = 0.20;

    const double rim_y = chain_top_y - 0.34;
    const double bottom_y = rim_y - basket_height;

    greenhouse_validate_plant_bounds(
        AABB(
            Vec3(
                x - top_half - 0.35,
                bottom_y - 0.60,
                z - top_half - 0.35
            ),
            Vec3(
                x + top_half + 0.35,
                chain_top_y,
                z + top_half + 0.35
            )
        ),
        "hanging basket"
    );

    const auto variation = [seed](int index) {
        const double value = std::sin(
            seed * 12.9898 + index * 78.233
        ) * 43758.5453;

        return value - std::floor(value);
    };

    // Three slender chains hang the basket from the tie above.
    // Two crossed narrow quads per chain keep it visible
    // from every direction.
    for (int chain = 0; chain < 3; ++chain) {
        const double angle =
            PI / 2.0
            + 2.0 * PI * static_cast<double>(chain) / 3.0;

        const Vec3 top(x, chain_top_y, z);

        const Vec3 bottom(
            x + std::cos(angle) * top_half * 0.82,
            rim_y,
            z + std::sin(angle) * top_half * 0.82
        );

        const Vec3 span = bottom - top;

        Vec3 side(-span.z, 0.0, span.x);

        const double side_length = side.length();

        if (side_length > 1e-8) {
            side = side * (0.016 / side_length);
        } else {
            side = Vec3(0.016, 0.0, 0.0);
        }

        world.add(std::make_shared<Quad>(
            top - side,
            span,
            side * 2.0,
            chain_material
        ));

        const Vec3 crossed_side(side.z, 0.0, -side.x);

        world.add(std::make_shared<Quad>(
            top - crossed_side,
            span,
            crossed_side * 2.0,
            chain_material
        ));
    }

    // Hexagonal woven bowl, open at the top and closed below.
    constexpr int SIDES = 6;

    std::vector<Vec3> vertices;
    std::vector<TriangleMesh::Face> faces;

    vertices.reserve(2 * SIDES + 1);
    faces.reserve(4 * SIDES);

    for (int side_index = 0; side_index < SIDES; ++side_index) {
        const double angle =
            2.0 * PI * static_cast<double>(side_index) / SIDES;

        vertices.emplace_back(
            x + std::cos(angle) * top_half,
            rim_y,
            z + std::sin(angle) * top_half
        );
    }

    for (int side_index = 0; side_index < SIDES; ++side_index) {
        const double angle =
            2.0 * PI * static_cast<double>(side_index) / SIDES;

        vertices.emplace_back(
            x + std::cos(angle) * bottom_half,
            bottom_y,
            z + std::sin(angle) * bottom_half
        );
    }

    vertices.emplace_back(x, bottom_y, z);

    for (int side_index = 0; side_index < SIDES; ++side_index) {
        const int next = (side_index + 1) % SIDES;

        const std::size_t top_a =
            static_cast<std::size_t>(side_index);

        const std::size_t top_b =
            static_cast<std::size_t>(next);

        const std::size_t bottom_a =
            static_cast<std::size_t>(SIDES + side_index);

        const std::size_t bottom_b =
            static_cast<std::size_t>(SIDES + next);

        faces.push_back({top_a, top_b, bottom_b});
        faces.push_back({top_a, bottom_b, bottom_a});

        faces.push_back({
            static_cast<std::size_t>(2 * SIDES),
            bottom_b,
            bottom_a
        });
    }

    world.add(std::make_shared<TriangleMesh>(
        vertices,
        faces,
        basket_material
    ));

    // Dark soil just below the rim closes the bowl from above.
    world.add(std::make_shared<Quad>(
        Vec3(
            x + top_half * 0.92,
            rim_y - 0.015,
            z + top_half * 0.92
        ),
        Vec3(-top_half * 1.84, 0.0, 0.0),
        Vec3(0.0, 0.0, -top_half * 1.84),
        soil_material
    ));

    // Trailing vines spill over the rim on all sides.
    for (int vine = 0; vine < 10; ++vine) {
        const double angle =
            2.0 * PI * static_cast<double>(vine) / 10.0
            + 0.35 * (variation(vine) - 0.5);

        const double radial =
            top_half * (0.86 + 0.10 * variation(vine + 8));

        const Vec3 base(
            x + std::cos(angle) * radial,
            rim_y + 0.02,
            z + std::sin(angle) * radial
        );

        const double outward =
            0.14 + 0.10 * variation(vine + 24);

        const double droop =
            0.42 + 0.22 * variation(vine + 16);

        const Vec3 direction(
            std::cos(angle) * outward,
            -droop,
            std::sin(angle) * outward
        );

        greenhouse_add_leaf(
            world,
            base,
            direction,
            0.115 + 0.03 * variation(vine + 32),
            0.10,
            (vine % 2 == 0) ? vine_a : vine_b
        );
    }

    // A few young leaves stand upright in the middle.
    for (int upright = 0; upright < 4; ++upright) {
        const double angle =
            2.0 * PI * static_cast<double>(upright) / 4.0
            + 0.5 * variation(upright + 40);

        const Vec3 base(
            x + std::cos(angle) * 0.05,
            rim_y,
            z + std::sin(angle) * 0.05
        );

        const Vec3 direction(
            std::cos(angle) * 0.09,
            0.20 + 0.06 * variation(upright + 48),
            std::sin(angle) * 0.09
        );

        greenhouse_add_leaf(
            world,
            base,
            direction,
            0.09,
            -0.02,
            vine_a
        );
    }
}

inline void greenhouse_add_octagon_disc(
    HittableList& world,
    double center_x,
    double y,
    double center_z,
    double radius,
    const std::shared_ptr<const Material>& material
) {
    std::vector<Vec3> vertices;
    std::vector<TriangleMesh::Face> faces;

    vertices.emplace_back(center_x, y, center_z);

    for (int side = 0; side < 8; ++side) {
        const double angle =
            2.0 * 3.14159265358979323846 * static_cast<double>(side) / 8.0;

        vertices.emplace_back(
            center_x + std::cos(angle) * radius,
            y,
            center_z + std::sin(angle) * radius
        );
    }

    for (int side = 0; side < 8; ++side) {
        const std::size_t next =
            static_cast<std::size_t>((side + 1) % 8) + 1;

        faces.push_back({
            static_cast<std::size_t>(0),
            static_cast<std::size_t>(side) + 1,
            next
        });
    }

    world.add(std::make_shared<TriangleMesh>(
        vertices,
        faces,
        material
    ));
}

// Closed octagonal prism used as the water body: a real volume so
// refraction, Fresnel reflections and absorption behave correctly.
// Closed polygon prism with per-vertex radii: the general water
// body shape used by the pond.
inline void greenhouse_add_polygon_prism(
    HittableList& world,
    double center_x,
    double center_z,
    double bottom_y,
    double top_y,
    const std::vector<double>& radii,
    const std::shared_ptr<const Material>& material
) {
    const int sides = static_cast<int>(radii.size());
    constexpr double PI = 3.14159265358979323846;

    std::vector<Vec3> vertices;
    std::vector<TriangleMesh::Face> faces;

    vertices.reserve(2 * static_cast<std::size_t>(sides) + 2);

    vertices.emplace_back(center_x, top_y, center_z);
    vertices.emplace_back(center_x, bottom_y, center_z);

    for (int side = 0; side < sides; ++side) {
        const double angle =
            2.0 * PI * static_cast<double>(side) / sides;

        vertices.emplace_back(
            center_x + std::cos(angle) * radii[side],
            top_y,
            center_z + std::sin(angle) * radii[side]
        );
    }

    for (int side = 0; side < sides; ++side) {
        const double angle =
            2.0 * PI * static_cast<double>(side) / sides;

        vertices.emplace_back(
            center_x + std::cos(angle) * radii[side],
            bottom_y,
            center_z + std::sin(angle) * radii[side]
        );
    }

    const std::size_t top_center = 0;
    const std::size_t bottom_center = 1;

    for (int side = 0; side < sides; ++side) {
        const int next = (side + 1) % sides;

        const std::size_t top_a =
            2 + static_cast<std::size_t>(side);

        const std::size_t top_b =
            2 + static_cast<std::size_t>(next);

        const std::size_t bottom_a =
            2 + static_cast<std::size_t>(sides + side);

        const std::size_t bottom_b =
            2 + static_cast<std::size_t>(sides + next);

        // Top cap fan (outward up).
        faces.push_back({top_center, top_b, top_a});

        // Bottom cap fan (outward down).
        faces.push_back({bottom_center, bottom_a, bottom_b});

        // Side wall.
        faces.push_back({top_a, top_b, bottom_b});
        faces.push_back({top_a, bottom_b, bottom_a});
    }
}

// Open polygon ring used as the pond's stone kerb.
inline void greenhouse_add_polygon_ring(
    HittableList& world,
    double center_x,
    double center_z,
    double y_bottom,
    double y_top,
    const std::vector<double>& inner_radii,
    const std::vector<double>& outer_radii,
    const std::shared_ptr<const Material>& material
) {
    const int sides = static_cast<int>(inner_radii.size());
    constexpr double PI = 3.14159265358979323846;

    std::vector<Vec3> vertices;
    std::vector<TriangleMesh::Face> faces;

    vertices.reserve(4 * static_cast<std::size_t>(sides));

    for (int ring = 0; ring < 2; ++ring) {
        const bool inner = (ring == 0);

        for (int side = 0; side < sides; ++side) {
            const double angle =
                2.0 * PI * static_cast<double>(side) / sides;

            const double radius =
                inner ? inner_radii[side] : outer_radii[side];

            vertices.emplace_back(
                center_x + std::cos(angle) * radius,
                y_bottom,
                center_z + std::sin(angle) * radius
            );
        }
    }

    for (int ring = 2; ring < 4; ++ring) {
        const bool inner = (ring == 2);

        for (int side = 0; side < sides; ++side) {
            const double angle =
                2.0 * PI * static_cast<double>(side) / sides;

            const double radius =
                inner ? inner_radii[side] : outer_radii[side];

            vertices.emplace_back(
                center_x + std::cos(angle) * radius,
                y_top,
                center_z + std::sin(angle) * radius
            );
        }
    }

    for (int side = 0; side < sides; ++side) {
        const int next = (side + 1) % sides;

        const std::size_t inner_bottom =
            static_cast<std::size_t>(side);

        const std::size_t outer_bottom =
            static_cast<std::size_t>(sides + side);

        const std::size_t inner_top =
            static_cast<std::size_t>(2 * sides + side);

        const std::size_t outer_top =
            static_cast<std::size_t>(3 * sides + side);

        const std::size_t inner_bottom_next =
            static_cast<std::size_t>(next);

        const std::size_t outer_bottom_next =
            static_cast<std::size_t>(sides + next);

        const std::size_t inner_top_next =
            static_cast<std::size_t>(2 * sides + next);

        const std::size_t outer_top_next =
            static_cast<std::size_t>(3 * sides + next);

        faces.push_back({inner_top, inner_top_next, inner_bottom_next});
        faces.push_back({inner_top, inner_bottom_next, inner_bottom});

        faces.push_back({outer_top, outer_bottom_next, outer_top_next});
        faces.push_back({outer_top, outer_bottom, outer_bottom_next});

        faces.push_back({inner_top, outer_top, outer_top_next});
        faces.push_back({inner_top, outer_top_next, inner_top_next});
    }

    world.add(std::make_shared<TriangleMesh>(
        vertices,
        faces,
        material
    ));
}

// Fan disc with per-vertex radii: pond basin and lily pads.
inline void greenhouse_add_polygon_disc(
    HittableList& world,
    double center_x,
    double y,
    double center_z,
    const std::vector<double>& radii,
    const std::shared_ptr<const Material>& material
) {
    const int sides = static_cast<int>(radii.size());
    constexpr double PI = 3.14159265358979323846;

    std::vector<Vec3> vertices;
    std::vector<TriangleMesh::Face> faces;

    vertices.emplace_back(center_x, y, center_z);

    for (int side = 0; side < sides; ++side) {
        const double angle =
            2.0 * PI * static_cast<double>(side) / sides;

        vertices.emplace_back(
            center_x + std::cos(angle) * radii[side],
            y,
            center_z + std::sin(angle) * radii[side]
        );
    }

    for (int side = 0; side < sides; ++side) {
        const int next = (side + 1) % sides;

        faces.push_back({
            static_cast<std::size_t>(0),
            static_cast<std::size_t>(side) + 1,
            static_cast<std::size_t>(next) + 1
        });
    }

    world.add(std::make_shared<TriangleMesh>(
        vertices,
        faces,
        material
    ));
}

// Floating lily pad: a fan disc whose lobes vary strongly in
// length, with a radial cleft, an upturned rim and a slight lean,
// so every pad reads as an individual leaf instead of a regular
// polygon. `seed` varies the silhouette per pad.
inline void greenhouse_add_lily_pad(
    HittableList& world,
    double center_x,
    double y,
    double center_z,
    double radius,
    const std::shared_ptr<const Material>& material,
    int seed
) {
    constexpr int SIDES = 12;
    constexpr double PI = 3.14159265358979323846;

    const auto variation = [&](int index) {
        const double value =
            std::sin(seed * 12.9898 + index * 37.719) * 43758.5453;

        return value - std::floor(value);
    };

    // One lobe collapses to a short radius, cutting the classic
    // lily-pad cleft into the silhouette.
    const int notch_side =
        static_cast<int>(variation(0) * SIDES) % SIDES;

    const double rotation = variation(1) * 2.0 * PI;
    const double lean_direction = variation(2) * 2.0 * PI;
    const double lean_amount = 0.006 + 0.006 * variation(3);

    // One lobe sags into the water: its tip sits just below the
    // surface instead of riding the rim.
    const int droop_side = (notch_side + 3) % SIDES;

    // Regular waves beat random jitter: a continuous rim wave and a
    // scalloped edge read as a living leaf, per-vertex noise reads
    // as crumpled paper.
    const double wave_phase = variation(30) * 2.0 * PI;
    const double scallop_phase = variation(31) * 2.0 * PI;

    const auto side_angle = [&](int side) {
        return rotation
            + 2.0 * PI * static_cast<double>(side) / SIDES;
    };

    const auto lobe_radius = [&](int side) {
        double lobe = 0.70 + 0.52 * variation(4 + side);

        if (side == notch_side) {
            lobe *= 0.18;
        } else if (
            side == (notch_side + 1) % SIDES ||
            side == (notch_side + SIDES - 1) % SIDES) {
            lobe *= 0.78;
        }

        lobe *= 1.0
            + 0.06 * std::cos(5.0 * side_angle(side) + scallop_phase);

        return radius * lobe;
    };

    const auto rim_height = [&](int side) {
        if (side == droop_side) {
            return y - 0.006;
        }

        const double angle = side_angle(side);

        return y + 0.006
            + 0.008 * std::cos(3.0 * angle + wave_phase)
            + lean_amount * std::cos(angle - lean_direction);
    };

    std::vector<Vec3> vertices;
    std::vector<Vec3> texcoords;
    std::vector<TriangleMesh::Face> faces;
    std::vector<TriangleMesh::FaceUV> face_texcoords;
    std::vector<bool> face_has_uv;

    vertices.emplace_back(center_x, y + 0.002, center_z);
    texcoords.emplace_back(0.5, 0.5, 0.0);

    // Mid ring: two-thirds of the way out, rising with the rim, so
    // the top shades as a shallow bowl instead of a flat disc.
    const std::size_t mid_base = 1;
    const std::size_t rim_base = 1 + SIDES;

    for (int side = 0; side < SIDES; ++side) {
        const double angle = side_angle(side);

        const double ring_radius = 0.55 * lobe_radius(side);

        vertices.emplace_back(
            center_x + std::cos(angle) * ring_radius,
            y + 0.004
                + 0.5 * (rim_height(side) - y - 0.002),
            center_z + std::sin(angle) * ring_radius
        );

        texcoords.emplace_back(
            0.5 + std::cos(angle) * ring_radius / (2.6 * radius),
            0.5 + std::sin(angle) * ring_radius / (2.6 * radius),
            0.0
        );
    }

    for (int side = 0; side < SIDES; ++side) {
        const double angle = side_angle(side);

        const double rim_radius = lobe_radius(side);

        vertices.emplace_back(
            center_x + std::cos(angle) * rim_radius,
            rim_height(side),
            center_z + std::sin(angle) * rim_radius
        );

        texcoords.emplace_back(
            0.5 + std::cos(angle) * rim_radius / (2.6 * radius),
            0.5 + std::sin(angle) * rim_radius / (2.6 * radius),
            0.0
        );
    }

    for (int side = 0; side < SIDES; ++side) {
        const int next = (side + 1) % SIDES;

        const TriangleMesh::Face inner = {
            static_cast<std::size_t>(0),
            mid_base + static_cast<std::size_t>(side),
            mid_base + static_cast<std::size_t>(next)
        };

        faces.push_back(inner);
        face_texcoords.push_back(inner);
        face_has_uv.push_back(true);

        const TriangleMesh::Face outer_a = {
            mid_base + static_cast<std::size_t>(side),
            rim_base + static_cast<std::size_t>(side),
            rim_base + static_cast<std::size_t>(next)
        };

        const TriangleMesh::Face outer_b = {
            mid_base + static_cast<std::size_t>(side),
            rim_base + static_cast<std::size_t>(next),
            mid_base + static_cast<std::size_t>(next)
        };

        faces.push_back(outer_a);
        face_texcoords.push_back(outer_a);
        face_has_uv.push_back(true);

        faces.push_back(outer_b);
        face_texcoords.push_back(outer_b);
        face_has_uv.push_back(true);
    }

    world.add(std::make_shared<TriangleMesh>(
        vertices,
        faces,
        material,
        texcoords,
        face_texcoords,
        face_has_uv
    ));
}

// Spoon-curved petal: a small grid swept from base to tip, narrow
// at the base, widest near the middle and drawn to a point, with
// the long edges lifted into a cup and a gentle mid-length arc.
inline void greenhouse_add_petal(
    HittableList& world,
    const Vec3& base,
    const Vec3& tip_offset,
    double width,
    double cup,
    double bend,
    const std::shared_ptr<const Material>& material
) {
    constexpr int SEGMENTS = 3;   // along the length
    constexpr int COLUMNS = 3;    // across the width
    constexpr double PI = 3.14159265358979323846;

    const double length = tip_offset.length();

    if (length < 1e-9) {
        return;
    }

    const Vec3 forward = tip_offset / length;

    Vec3 side = cross(Vec3(0.0, 1.0, 0.0), forward);

    const double side_length = side.length();

    if (side_length < 1e-9) {
        side = Vec3(1.0, 0.0, 0.0);
    } else {
        side = side / side_length;
    }

    std::vector<Vec3> vertices;
    std::vector<TriangleMesh::Face> faces;

    vertices.reserve((SEGMENTS + 1) * COLUMNS);

    for (int l = 0; l <= SEGMENTS; ++l) {
        const double t =
            static_cast<double>(l) / SEGMENTS;

        // Width profile: narrow base, full middle, pointed tip.
        double profile =
            0.28
            + 0.72 * std::sin(PI * std::min(1.0, t * 1.02));

        // A floor on the tip pinch keeps the last row of vertices
        // from collapsing into one point (degenerate triangles).
        profile *= std::pow(std::max(1.0 - t, 0.015), 0.30);

        const double half_width = 0.5 * width * profile;

        const Vec3 center = base + tip_offset * t;

        for (int column = 0; column < COLUMNS; ++column) {
            const double w =
                static_cast<double>(column)
                - 0.5 * (COLUMNS - 1);

            const double lateral = half_width * w;

            // Cup: edges lift above the centre line, relaxing
            // toward the tip.
            const double cup_y =
                cup * lateral * lateral * (1.0 - 0.55 * t);

            // Mid-length arc: the blade bows up and settles back.
            const double arc_y =
                bend * std::sin(PI * t);

            vertices.emplace_back(
                center.x + side.x * lateral,
                center.y + cup_y + arc_y,
                center.z + side.z * lateral
            );
        }
    }

    for (int l = 0; l < SEGMENTS; ++l) {
        for (int c = 0; c < COLUMNS - 1; ++c) {
            const std::size_t a =
                static_cast<std::size_t>(l) * COLUMNS + c;

            const std::size_t b = a + 1;

            const std::size_t d =
                (static_cast<std::size_t>(l) + 1) * COLUMNS + c + 1;

            const std::size_t e =
                (static_cast<std::size_t>(l) + 1) * COLUMNS + c;

            faces.push_back({a, b, d});
            faces.push_back({a, d, e});
        }
    }

    world.add(std::make_shared<TriangleMesh>(
        vertices,
        faces,
        material
    ));
}

inline void greenhouse_add_octagon_prism(
    HittableList& world,
    double center_x,
    double bottom_y,
    double top_y,
    double center_z,
    double radius,
    const std::shared_ptr<const Material>& material
) {
    constexpr int SIDES = 8;
    constexpr double PI = 3.14159265358979323846;

    std::vector<Vec3> vertices;
    std::vector<TriangleMesh::Face> faces;

    vertices.reserve(2 * SIDES + 2);

    vertices.emplace_back(center_x, top_y, center_z);
    vertices.emplace_back(center_x, bottom_y, center_z);

    for (int side = 0; side < SIDES; ++side) {
        const double angle =
            2.0 * PI * static_cast<double>(side) / SIDES;

        vertices.emplace_back(
            center_x + std::cos(angle) * radius,
            top_y,
            center_z + std::sin(angle) * radius
        );
    }

    for (int side = 0; side < SIDES; ++side) {
        const double angle =
            2.0 * PI * static_cast<double>(side) / SIDES;

        vertices.emplace_back(
            center_x + std::cos(angle) * radius,
            bottom_y,
            center_z + std::sin(angle) * radius
        );
    }

    const std::size_t top_center = 0;
    const std::size_t bottom_center = 1;

    for (int side = 0; side < SIDES; ++side) {
        const int next = (side + 1) % SIDES;

        const std::size_t top_a =
            2 + static_cast<std::size_t>(side);

        const std::size_t top_b =
            2 + static_cast<std::size_t>(next);

        const std::size_t bottom_a =
            2 + static_cast<std::size_t>(SIDES + side);

        const std::size_t bottom_b =
            2 + static_cast<std::size_t>(SIDES + next);

        faces.push_back({top_center, top_b, top_a});
        faces.push_back({bottom_center, bottom_a, bottom_b});

        faces.push_back({top_a, top_b, bottom_b});
        faces.push_back({top_a, bottom_b, bottom_a});
    }

    world.add(std::make_shared<TriangleMesh>(
        vertices,
        faces,
        material
    ));
}

// A round stone cistern holding a shallow sheet of still water.
// The water surface is a thin-glass sheet so the pebbles on the
// basin floor stay visible through it with a slight refraction.
inline void greenhouse_add_cistern(
    HittableList& world,
    double center_x,
    double center_z,
    const std::shared_ptr<const Material>& stone_material,
    const std::shared_ptr<const Material>& water_material,
    const std::shared_ptr<const Material>& basin_floor_material
) {
    constexpr int SIDES = 8;

    const double outer_radius = 0.58;
    const double inner_radius = 0.42;
    const double wall_top = 0.36;
    const double water_level = 0.34;
    const double basin_floor_y = 0.13;

    std::vector<Vec3> vertices;
    std::vector<TriangleMesh::Face> faces;

    vertices.reserve(4 * SIDES);

    for (int ring = 0; ring < 4; ++ring) {
        const double radius =
            (ring < 2) ? outer_radius : inner_radius;

        const double y =
            (ring % 2 == 0) ? 0.0 : wall_top;

        for (int side = 0; side < SIDES; ++side) {
            const double angle =
                2.0 * 3.14159265358979323846
                * static_cast<double>(side) / SIDES;

            vertices.emplace_back(
                center_x + std::cos(angle) * radius,
                y,
                center_z + std::sin(angle) * radius
            );
        }
    }

    for (int side = 0; side < SIDES; ++side) {
        const int next = (side + 1) % SIDES;

        const std::size_t outer_bottom =
            static_cast<std::size_t>(side);

        const std::size_t outer_top =
            static_cast<std::size_t>(SIDES + side);

        const std::size_t outer_bottom_next =
            static_cast<std::size_t>(next);

        const std::size_t outer_top_next =
            static_cast<std::size_t>(SIDES + next);

        // Outer wall.
        faces.push_back({outer_bottom, outer_bottom_next, outer_top_next});
        faces.push_back({outer_bottom, outer_top_next, outer_top});

        const std::size_t inner_ring = 2 * SIDES;

        const std::size_t inner_bottom =
            inner_ring + static_cast<std::size_t>(side);

        const std::size_t inner_top =
            inner_ring + static_cast<std::size_t>(SIDES + side);

        const std::size_t inner_bottom_next =
            inner_ring + static_cast<std::size_t>(next);

        const std::size_t inner_top_next =
            inner_ring + static_cast<std::size_t>(SIDES + next);

        // Inner wall.
        faces.push_back({inner_bottom, inner_top_next, inner_bottom_next});
        faces.push_back({inner_bottom, inner_top, inner_top_next});

        // Rim top ring.
        faces.push_back({outer_top, inner_top, inner_top_next});
        faces.push_back({outer_top, inner_top_next, outer_top_next});
    }

    world.add(std::make_shared<TriangleMesh>(
        vertices,
        faces,
        stone_material
    ));

    // Dark basin floor just below the water line.
    greenhouse_add_octagon_disc(
        world,
        center_x,
        basin_floor_y,
        center_z,
        inner_radius - 0.02,
        basin_floor_material
    );

    // Closed water body: refraction, Fresnel reflections and
    // absorption all behave like real water. The bottom rim is
    // buried below the opaque basin floor so no ray can travel in
    // the gap between water and floor while inside the medium.
    greenhouse_add_octagon_prism(
        world,
        center_x,
        basin_floor_y - 0.02,
        water_level,
        center_z,
        inner_radius - 0.01,
        water_material
    );

    // Pebbles rest on the basin floor, partly submerged.
    auto pebble_material = std::make_shared<PrincipledBSDF>(
        Vec3(0.30, 0.29, 0.26),
        0.0,
        0.62
    );

    for (int pebble = 0; pebble < 9; ++pebble) {
        const double value = std::sin(
            pebble * 12.9898 + 4.17
        ) * 43758.5453;

        const double fraction = value - std::floor(value);

        const double angle =
            2.0 * 3.14159265358979323846 * fraction
            + 0.7 * pebble;

        const double radial =
            inner_radius * (0.25 + 0.55 * fraction);

        const double radius =
            0.042 + 0.030 * (0.5 + 0.5 * fraction);

        world.add(std::make_shared<Sphere>(
            Vec3(
                center_x + std::cos(angle) * radial,
                basin_floor_y + radius,
                center_z + std::sin(angle) * radial
            ),
            radius,
            pebble_material
        ));
    }
}

// A rectangular stone trough with the same still-water treatment.
inline void greenhouse_add_stone_trough(
    HittableList& world,
    double min_x,
    double min_z,
    double max_x,
    double max_z,
    const std::shared_ptr<const Material>& stone_material,
    const std::shared_ptr<const Material>& water_material,
    const std::shared_ptr<const Material>& basin_floor_material
) {
    const double wall_top = 0.40;
    const double water_level = 0.37;
    const double floor_level = 0.15;
    const double wall = 0.11;
    const double water_bottom = 0.13;
    const double wx0 = min_x + wall + 0.01;
    const double wx1 = max_x - wall - 0.01;
    const double wz0 = min_z + wall + 0.01;
    const double wz1 = max_z - wall - 0.01;

    // Four walls.
    greenhouse_box(
        world,
        Vec3(min_x, 0.0, min_z),
        Vec3(max_x, wall_top, min_z + wall),
        stone_material
    );

    greenhouse_box(
        world,
        Vec3(min_x, 0.0, max_z - wall),
        Vec3(max_x, wall_top, max_z),
        stone_material
    );

    greenhouse_box(
        world,
        Vec3(min_x, 0.0, min_z),
        Vec3(min_x + wall, wall_top, max_z),
        stone_material
    );

    greenhouse_box(
        world,
        Vec3(max_x - wall, 0.0, min_z),
        Vec3(max_x, wall_top, max_z),
        stone_material
    );

    // Stone coping slabs overhang the walls slightly.
    greenhouse_box(
        world,
        Vec3(min_x - 0.02, wall_top, min_z - 0.02),
        Vec3(max_x + 0.02, wall_top + 0.05, min_z + wall + 0.02),
        stone_material
    );

    greenhouse_box(
        world,
        Vec3(min_x - 0.02, wall_top, max_z - wall - 0.02),
        Vec3(max_x + 0.02, wall_top + 0.05, max_z + 0.02),
        stone_material
    );

    greenhouse_box(
        world,
        Vec3(min_x - 0.02, wall_top, min_z),
        Vec3(min_x + wall + 0.02, wall_top + 0.05, max_z),
        stone_material
    );

    greenhouse_box(
        world,
        Vec3(max_x - wall - 0.02, wall_top, min_z),
        Vec3(max_x + 0.02, wall_top + 0.05, max_z),
        stone_material
    );

    // Basin floor below the water body.
    world.add(std::make_shared<Quad>(
        Vec3(wx0 + 0.01, floor_level, wz1 - 0.01),
        Vec3(wx1 - wx0 - 0.02, 0.0, 0.0),
        Vec3(0.0, 0.0, -(wz1 - wz0 - 0.02)),
        basin_floor_material
    ));

    // Closed water volume as a single watertight mesh so refraction
    // and Fresnel reflections behave like real water. The bottom is
    // buried below the basin floor so the medium stays consistent.
    {
        std::vector<Vec3> water_vertices = {
            Vec3(wx0, water_level, wz0),
            Vec3(wx1, water_level, wz0),
            Vec3(wx1, water_level, wz1),
            Vec3(wx0, water_level, wz1),
            Vec3(wx0, water_bottom, wz0),
            Vec3(wx1, water_bottom, wz0),
            Vec3(wx1, water_bottom, wz1),
            Vec3(wx0, water_bottom, wz1)
        };

        const std::vector<TriangleMesh::Face> water_faces = {
            {0, 2, 1}, {0, 3, 2},   // top, outward up
            {4, 5, 6}, {4, 6, 7},   // bottom, outward down
            {0, 1, 5}, {0, 5, 4},   // front z0
            {2, 3, 7}, {2, 7, 6},   // back z1
            {3, 0, 4}, {3, 4, 7},   // left x0
            {1, 2, 6}, {1, 6, 5}    // right x1
        };

        world.add(std::make_shared<TriangleMesh>(
            water_vertices,
            water_faces,
            water_material
        ));
    }

    // A few submerged pebbles.
    auto pebble_material = std::make_shared<PrincipledBSDF>(
        Vec3(0.30, 0.29, 0.26),
        0.0,
        0.62
    );

    for (int pebble = 0; pebble < 5; ++pebble) {
        const double value = std::sin(
            pebble * 37.719 + 2.53
        ) * 43758.5453;

        const double fraction = value - std::floor(value);

        const double x =
            wx0 + 0.10
            + fraction * (wx1 - wx0 - 0.24);

        const double z =
            wz0 + 0.12
            + (1.0 - fraction) * (wz1 - wz0 - 0.28);

        const double radius =
            0.045 + 0.028 * fraction;

        world.add(std::make_shared<Sphere>(
            Vec3(x, floor_level + radius, z),
            radius,
            pebble_material
        ));
    }
}

struct GreenhousePlantPlacement {
    Vec3 position;
    double target_height;
};

