#include "scene/greenhouse_scene.h"

#include <algorithm>

#include "geometry/hittable_list.h"
#include "geometry/mesh.h"
#include "geometry/mesh_instance.h"
#include "geometry/obj_loader.h"
#include "geometry/quad.h"
#include "geometry/sphere.h"
#include "materials/bump_mapped_material.h"
#include "materials/clearcoat_material.h"
#include "materials/dielectric.h"
#include "materials/diffuse_light.h"
#include "materials/image_texture.h"
#include "materials/lambertian.h"
#include "materials/normal_mapped_lambertian.h"
#include "materials/principled.h"
#include "materials/procedural_texture.h"
#include "materials/rippled_water_material.h"
#include "materials/texture_transform.h"
#include "materials/thin_glass.h"
#include "materials/tinted_material.h"

// Geometry builders: internal to this translation unit.
inline const AABB& greenhouse_plant_bounds() {
    static const AABB bounds(
        Vec3(-4.08, 0.0, -11.10),
        Vec3(4.08, 4.0, 3.70)
    );

    return bounds;
}

// fern_02_2k packs four whole-plant variants as separate objects
// (fern_02_a/b/c/d, laid out side by side at different heights in
// the file). Each placement selects one variant -- loading the whole
// pack collapses it into a flat mat -- and the choice rotates by
// position so dense plantings do not read as clones. b/c are the
// large plants, a/d the small ones.
static const char* greenhouse_fern_variant(double x, double z) {
    static const char* const variants[] = {
        "fern_02_b", "fern_02_c", "fern_02_a", "fern_02_d"
    };

    const double spin =
        std::fmod(std::abs(x * 7.31 + z * 3.97), 4.0);

    return variants[static_cast<int>(spin) & 3];
}

static void greenhouse_validate_plant_bounds(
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

static Vec3 greenhouse_plant_tint(double x, double z, double seed) {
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
        0.50 + 0.12 * (value_a - std::floor(value_a)),
        0.76 + 0.10 * (value_b - std::floor(value_b)),
        0.44 + 0.12 * (value_c - std::floor(value_c))
    );
}

// Load an imported model as a MeshInstance: the triangle list and
// its BVH are parsed and built once per (file, object selection)
// and shared among every placement, instead of duplicating them per
// instance. The scale / fit / bounds semantics replicate what the
// loader used to bake into each mesh.
static std::shared_ptr<Hittable> greenhouse_load_plant_obj(
    const std::string& filename,
    std::shared_ptr<const Material> fallback_material,
    double target_height,
    const Vec3& base_position,
    const std::vector<std::string>& object_names = {},
    double target_width = 0.0,
    const Vec3& tint = Vec3(1.0, 1.0, 1.0),
    double minimum_y = 0.0
) {
    // Submerged rocks legitimately sit below the floor plane; the
    // caller lowers the allowed base for them.
    AABB allowed = greenhouse_plant_bounds();

    if (minimum_y < allowed.minimum.y) {
        allowed.minimum.y = minimum_y;
    }

    if (!std::isfinite(target_height) || target_height < 0.0 ||
        !std::isfinite(target_width) || target_width < 0.0 ||
        (target_height > 0.0 && target_width > 0.0)) {
        throw std::invalid_argument(
            "Plant target dimensions must be valid: specify either "
            "height or width."
        );
    }

    if (base_position.y < allowed.minimum.y ||
        base_position.y >= allowed.maximum.y) {
        throw std::runtime_error(
            "OBJ base position is outside the allowed vertical range: ("
            + std::to_string(base_position.x) + ", "
            + std::to_string(base_position.y) + ", "
            + std::to_string(base_position.z) + ")"
        );
    }

    const ObjLoader::SharedMesh& shared =
        ObjLoader::load_shared(filename, fallback_material, object_names);

    const AABB& natural = shared.natural_bounds;

    const double source_width =
        natural.maximum.x - natural.minimum.x;

    const double source_height =
        natural.maximum.y - natural.minimum.y;

    const double source_depth =
        natural.maximum.z - natural.minimum.z;

    double scale = target_width > 0.0
        ? target_width / source_width
        : target_height / source_height;

    const Vec3 allowed_extent = allowed.maximum - allowed.minimum;
    const double available_height = allowed.maximum.y - base_position.y;

    if (source_width > 1e-8) {
        scale = std::min(scale, allowed_extent.x / source_width);
    }

    if (source_depth > 1e-8) {
        scale = std::min(scale, allowed_extent.z / source_depth);
    }

    if (source_height > 1e-8) {
        scale = std::min(scale, available_height / source_height);
    }

    if (!std::isfinite(scale) || scale <= 0.0) {
        throw std::runtime_error(
            "OBJ model cannot fit inside the allowed bounds: "
            + filename
        );
    }

    const double half_width = 0.5 * source_width * scale;
    const double half_depth = 0.5 * source_depth * scale;

    const double fitted_center_x = std::clamp(
        base_position.x,
        allowed.minimum.x + half_width,
        allowed.maximum.x - half_width
    );

    const double fitted_center_z = std::clamp(
        base_position.z,
        allowed.minimum.z + half_depth,
        allowed.maximum.z - half_depth
    );

    // Alignment has grounded every connected component on its own
    // per-component low quantile at y = 0, so that quantile level is
    // the plant's visible base. Anchor it at the requested base.
    // natural.minimum.y is only sparse frond tips poking below the
    // base; sinking those into the soil is what "planted" means, and
    // anchoring the raw minimum instead would re-float the visible
    // mass above the ground by exactly the tip depth.
    const Vec3 translation(
        fitted_center_x
            - 0.5 * (natural.minimum.x + natural.maximum.x) * scale,
        base_position.y,
        fitted_center_z
            - 0.5 * (natural.minimum.z + natural.maximum.z) * scale
    );

    const AABB placed(
        natural.minimum * scale + translation,
        natural.maximum * scale + translation
    );

    constexpr double BOUNDS_EPSILON = 1e-8;

    // The frond tips below the base may legitimately dip under the
    // floor plane; allow exactly that much tip burial.
    const double tip_burial = std::max(
        0.0,
        -natural.minimum.y * scale
    );

    if (placed.minimum.x < allowed.minimum.x - BOUNDS_EPSILON ||
        placed.minimum.y < allowed.minimum.y - tip_burial - BOUNDS_EPSILON ||
        placed.minimum.z < allowed.minimum.z - BOUNDS_EPSILON ||
        placed.maximum.x > allowed.maximum.x + BOUNDS_EPSILON ||
        placed.maximum.y > allowed.maximum.y + BOUNDS_EPSILON ||
        placed.maximum.z > allowed.maximum.z + BOUNDS_EPSILON) {
        throw std::runtime_error(
            "OBJ model remains outside the allowed bounds after "
            "fitting: " + filename
        );
    }

    return std::make_shared<MeshInstance>(
        shared.mesh,
        translation,
        scale,
        tint
    );
}

// Exterior placements (island trees, approach shrubs) live outside
// the interior bounds and skip the fit validation.
static std::shared_ptr<Hittable> greenhouse_load_exterior_obj(
    const std::string& filename,
    std::shared_ptr<const Material> fallback_material,
    double target_height,
    const Vec3& base_position,
    const std::vector<std::string>& object_names = {},
    double target_width = 0.0
) {
    const ObjLoader::SharedMesh& shared =
        ObjLoader::load_shared(filename, fallback_material, object_names);

    const AABB& natural = shared.natural_bounds;

    const double source_width =
        natural.maximum.x - natural.minimum.x;

    const double source_height =
        natural.maximum.y - natural.minimum.y;

    const double scale = target_width > 0.0
        ? target_width / source_width
        : target_height / source_height;

    const Vec3 translation(
        base_position.x
            - 0.5 * (natural.minimum.x + natural.maximum.x) * scale,
        // Per-component alignment grounds the visible base at y = 0;
        // anchor that level (not the raw minimum, which is only
        // buried root/tip vertices) at the requested base.
        base_position.y,
        base_position.z
            - 0.5 * (natural.minimum.z + natural.maximum.z) * scale
    );

    return std::make_shared<MeshInstance>(
        shared.mesh,
        translation,
        scale
    );
}

static void greenhouse_box(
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

static void greenhouse_add_stone_slab_path(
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

    // Sandy joint substrate sits just below the slab rims: gaps
    // between stones read as lit sand joints, not deep black pits.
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
            top_y - 0.045,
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
                (variation(row, column, 2) - 0.5) * 0.20;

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
                top_y + 0.010 * (variation(row, column, 21) - 0.5);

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
                    * (0.92 + 0.10 * variation(row, column, side + 24));

                const double corner_z =
                    z_sign
                    * half_length
                    * (0.92 + 0.10 * variation(row, column, side + 28));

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
                    0.004 * (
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

static void greenhouse_add_leaf(
    HittableList& world,
    const Vec3& base,
    const Vec3& direction,
    double width,
    double curvature,
    const std::shared_ptr<const Material>& material,
    bool validate_bounds = true,
    bool with_uvs = false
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
    std::vector<Vec3> texcoords;
    std::vector<TriangleMesh::FaceUV> face_texcoords;
    std::vector<bool> face_has_uv;

    vertices.reserve((SEGMENTS + 1) * 3);
    faces.reserve(SEGMENTS * 4);

    for (int i = 0; i <= SEGMENTS; ++i) {
        const double t =
            static_cast<double>(i) / SEGMENTS;

        if (with_uvs) {
            // u runs along the blade (base 0 -> tip 1), v across the
            // width (0 -> 1) through the centre rib.
            texcoords.emplace_back(t, 0.0, 0.0);
            texcoords.emplace_back(t, 0.5, 0.0);
            texcoords.emplace_back(t, 1.0, 0.0);
        }

        const double profile =
            0.04 + 0.96 * std::pow(
                std::sin(math_utils::PI * t),
                0.85
            );

        const double local_width =
            width * profile;

        const Vec3 center =
            base
            + t * direction
            + Vec3(
                0.0,
                curvature * std::sin(math_utils::PI * t),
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

        const TriangleMesh::Face quad[4] = {
            {a, b, a + 1},
            {a + 1, b, b + 1},
            {a + 1, b + 1, a + 2},
            {a + 2, b + 1, b + 2}
        };

        for (const auto& face : quad) {
            faces.push_back(face);

            if (with_uvs) {
                face_texcoords.push_back(face);
                face_has_uv.push_back(true);
            }
        }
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
        material,
        texcoords,
        face_texcoords,
        face_has_uv
    ));
}

static void greenhouse_add_plant(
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
            2.0 * math_utils::PI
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
            math_utils::PI * i + 0.6;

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

static void greenhouse_add_tapered_pot(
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

static void greenhouse_add_hanging_basket(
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
            math_utils::PI / 2.0
            + 2.0 * math_utils::PI * static_cast<double>(chain) / 3.0;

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
            2.0 * math_utils::PI * static_cast<double>(side_index) / SIDES;

        vertices.emplace_back(
            x + std::cos(angle) * top_half,
            rim_y,
            z + std::sin(angle) * top_half
        );
    }

    for (int side_index = 0; side_index < SIDES; ++side_index) {
        const double angle =
            2.0 * math_utils::PI * static_cast<double>(side_index) / SIDES;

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
            2.0 * math_utils::PI * static_cast<double>(vine) / 10.0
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
            2.0 * math_utils::PI * static_cast<double>(upright) / 4.0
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

static void greenhouse_add_octagon_disc(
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
            2.0 * math_utils::PI * static_cast<double>(side) / 8.0;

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
static void greenhouse_add_polygon_prism(
    HittableList& world,
    double center_x,
    double center_z,
    double bottom_y,
    double top_y,
    const std::vector<double>& radii,
    const std::shared_ptr<const Material>& material
) {
    const int sides = static_cast<int>(radii.size());

    std::vector<Vec3> vertices;
    std::vector<TriangleMesh::Face> faces;

    vertices.reserve(2 * static_cast<std::size_t>(sides) + 2);

    vertices.emplace_back(center_x, top_y, center_z);
    vertices.emplace_back(center_x, bottom_y, center_z);

    for (int side = 0; side < sides; ++side) {
        const double angle =
            2.0 * math_utils::PI * static_cast<double>(side) / sides;

        vertices.emplace_back(
            center_x + std::cos(angle) * radii[side],
            top_y,
            center_z + std::sin(angle) * radii[side]
        );
    }

    for (int side = 0; side < sides; ++side) {
        const double angle =
            2.0 * math_utils::PI * static_cast<double>(side) / sides;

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
static void greenhouse_add_polygon_ring(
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

    std::vector<Vec3> vertices;
    std::vector<TriangleMesh::Face> faces;

    vertices.reserve(4 * static_cast<std::size_t>(sides));

    for (int ring = 0; ring < 2; ++ring) {
        const bool inner = (ring == 0);

        for (int side = 0; side < sides; ++side) {
            const double angle =
                2.0 * math_utils::PI * static_cast<double>(side) / sides;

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
                2.0 * math_utils::PI * static_cast<double>(side) / sides;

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

// Bed soil surface with the pond excavated out of it. The inner
// boundary parallels the pond polygon just outside the liner; the
// outer boundary is the bed outline, so the pond sits in a real
// depression instead of a water slab resting on the soil quads.
//
// The two boundary loops have different vertex counts (the outer
// loop also samples the outline corners, which straight chords
// would otherwise cut across and leave uncovered bed slivers), so
// the top face is triangulated by merging the loops in angular
// order: each step emits one triangle advancing whichever loop
// comes next in angle.
static void greenhouse_add_soil_ring_with_hole(
    HittableList& world,
    double center_x,
    double center_z,
    const std::vector<double>& pond_radii,
    double hole_offset,
    const std::vector<Vec3>& outline,
    double y_top,
    double y_bottom,
    const std::shared_ptr<const Material>& material
) {
    const std::size_t sides = pond_radii.size();

    constexpr double TWO_PI = 2.0 * math_utils::PI;

    // Radial distance from the pond center to the bed outline along
    // a direction. The outline must contain the center.
    const auto outline_radius_at = [&](double angle) {
        const double dx = std::cos(angle);
        const double dz = std::sin(angle);

        double best = 0.0;

        for (std::size_t i = 0; i < outline.size(); ++i) {
            const Vec3& a = outline[i];
            const Vec3& b = outline[(i + 1) % outline.size()];

            // Ray (center + t * d) against segment a -> b in XZ.
            const double ex = b.x - a.x;
            const double ez = b.z - a.z;
            const double wx = a.x - center_x;
            const double wz = a.z - center_z;

            const double denominator = dx * ez - dz * ex;

            if (std::abs(denominator) < 1e-12) {
                continue;
            }

            const double t = (wx * ez - wz * ex) / denominator;

            if (t <= best) {
                continue;
            }

            const double s = (wx * dz - wz * dx) / denominator;

            if (s < 0.0 || s > 1.0) {
                continue;
            }

            best = t;
        }

        return best;
    };

    // Pond radius at an arbitrary angle, linearly interpolated
    // between the polygon vertices like the pond mesh itself.
    const auto pond_radius_at = [&](double angle) {
        const double a = angle
            - std::floor(angle / TWO_PI) * TWO_PI;

        const double step = TWO_PI
            / static_cast<double>(sides);

        const std::size_t k = static_cast<std::size_t>(a / step)
            % sides;

        const double t = (a - static_cast<double>(k) * step)
            / step;

        return pond_radii[k] * (1.0 - t)
            + pond_radii[(k + 1) % sides] * t;
    };

    // Outer loop samples: three points between each pair of pond
    // angles (offset so they never coincide with them) plus the
    // exact outline corners.
    std::vector<double> outer_angles;

    outer_angles.reserve(outline.size() + 3 * sides);

    for (const Vec3& corner : outline) {
        const double angle = std::atan2(
            corner.z - center_z,
            corner.x - center_x
        );

        outer_angles.push_back(
            angle - std::floor(angle / TWO_PI) * TWO_PI);
    }

    for (std::size_t k = 0; k < sides; ++k) {
        for (std::size_t j = 0; j < 3; ++j) {
            outer_angles.push_back(
                TWO_PI
                * (static_cast<double>(k)
                   + (static_cast<double>(j) + 0.5) / 3.0)
                / static_cast<double>(sides));
        }
    }

    std::sort(outer_angles.begin(), outer_angles.end());

    // Vertex layout: inner top ring, outer top ring, inner bottom
    // ring, outer bottom ring. World-planar UVs keep the soil bump
    // working on the new surface.
    std::vector<Vec3> vertices;
    std::vector<Vec3> texcoords;
    std::vector<TriangleMesh::Face> faces;
    std::vector<TriangleMesh::FaceUV> face_texcoords;
    std::vector<bool> face_has_uv;

    const auto add_vertex = [&](const Vec3& position) {
        texcoords.emplace_back(
            position.x * 2.5,
            position.z * 2.5,
            0.0
        );

        vertices.push_back(position);
    };

    const auto add_face = [&](std::size_t a,
                              std::size_t b,
                              std::size_t c) {
        const TriangleMesh::Face face = {a, b, c};

        faces.push_back(face);
        face_texcoords.push_back(face);
        face_has_uv.push_back(true);
    };

    std::vector<std::size_t> inner_top;
    std::vector<std::size_t> outer_top;

    for (std::size_t k = 0; k < sides; ++k) {
        const double angle =
            TWO_PI * static_cast<double>(k)
            / static_cast<double>(sides);

        const double radius =
            pond_radius_at(angle) + hole_offset;

        add_vertex(Vec3(
            center_x + std::cos(angle) * radius,
            y_top,
            center_z + std::sin(angle) * radius
        ));

        inner_top.push_back(vertices.size() - 1);
    }

    for (double angle : outer_angles) {
        const double radius = outline_radius_at(angle);

        if (radius <= 0.0) {
            throw std::runtime_error(
                "Pond bed outline does not contain the pond."
            );
        }

        add_vertex(Vec3(
            center_x + std::cos(angle) * radius,
            y_top,
            center_z + std::sin(angle) * radius
        ));

        outer_top.push_back(vertices.size() - 1);
    }

    // Bottom rings duplicate the top rings at y_bottom for the
    // skirt walls. The bases account for both top rings already
    // occupying the front of the vertex list.
    for (std::size_t index : inner_top) {
        add_vertex(Vec3(
            vertices[index].x, y_bottom, vertices[index].z));
    }

    const std::size_t inner_bottom_base =
        inner_top.size() + outer_top.size();

    for (std::size_t index : outer_top) {
        add_vertex(Vec3(
            vertices[index].x, y_bottom, vertices[index].z));
    }

    const std::size_t outer_bottom_base =
        inner_bottom_base + inner_top.size();

    // Angular merge of the two top loops into an annulus fan.
    struct Event {
        double angle;
        bool from_inner;
        std::size_t index;
    };

    std::vector<Event> events;
    events.reserve(inner_top.size() + outer_top.size());

    for (std::size_t k = 0; k < sides; ++k) {
        events.push_back({
            TWO_PI * static_cast<double>(k)
                / static_cast<double>(sides),
            true,
            k
        });
    }

    for (std::size_t k = 0; k < outer_top.size(); ++k) {
        events.push_back({outer_angles[k], false, k});
    }

    std::sort(events.begin(), events.end(),
        [](const Event& a, const Event& b) {
            return a.angle < b.angle;
        });

    // Start from the last vertices of each loop so the first event
    // triangle wraps across the 2*pi boundary.
    std::size_t current_inner = inner_top.size() - 1;
    std::size_t current_outer = outer_top.size() - 1;

    for (const Event& event : events) {
        if (event.from_inner) {
            add_face(
                inner_top[current_inner],
                outer_top[current_outer],
                inner_top[event.index]
            );

            current_inner = event.index;
        } else {
            add_face(
                inner_top[current_inner],
                outer_top[current_outer],
                outer_top[event.index]
            );

            current_outer = event.index;
        }
    }

    // Inner skirt: the bank rising from the liner to the soil top.
    for (std::size_t k = 0; k < inner_top.size(); ++k) {
        const std::size_t next = (k + 1) % inner_top.size();

        add_face(
            inner_top[k],
            inner_bottom_base + k,
            inner_bottom_base + next
        );

        add_face(
            inner_top[k],
            inner_bottom_base + next,
            inner_top[next]
        );
    }

    // Outer skirt along the bed outline, buried against the curb.
    for (std::size_t k = 0; k < outer_top.size(); ++k) {
        const std::size_t next = (k + 1) % outer_top.size();

        add_face(
            outer_top[k],
            outer_top[next],
            outer_bottom_base + next
        );

        add_face(
            outer_top[k],
            outer_bottom_base + next,
            outer_bottom_base + k
        );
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
// Fan disc with per-vertex radii: pond basin and lily pads.
static void greenhouse_add_polygon_disc(
    HittableList& world,
    double center_x,
    double y,
    double center_z,
    const std::vector<double>& radii,
    const std::shared_ptr<const Material>& material
) {
    const int sides = static_cast<int>(radii.size());

    std::vector<Vec3> vertices;
    std::vector<TriangleMesh::Face> faces;

    vertices.emplace_back(center_x, y, center_z);

    for (int side = 0; side < sides; ++side) {
        const double angle =
            2.0 * math_utils::PI * static_cast<double>(side) / sides;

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
static void greenhouse_add_lily_pad(
    HittableList& world,
    double center_x,
    double y,
    double center_z,
    double radius,
    const std::shared_ptr<const Material>& material,
    int seed
) {
    constexpr int SIDES = 16;

    const auto variation = [&](int index) {
        const double value =
            std::sin(seed * 12.9898 + index * 37.719) * 43758.5453;

        return value - std::floor(value);
    };

    // Real pads show two clefts: one deep, one shallower across the
    // leaf, with the rim rolling between them.
    const int notch_side =
        static_cast<int>(variation(0) * SIDES) % SIDES;

    const int notch2_side =
        (notch_side + SIDES / 2 + 2) % SIDES;

    const double rotation = variation(1) * 2.0 * math_utils::PI;
    const double lean_direction = variation(2) * 2.0 * math_utils::PI;
    const double lean_amount = 0.005 + 0.007 * variation(3);

    // One lobe sags into the water: its tip sits just below the
    // surface instead of riding the rim.
    const int droop_side = (notch_side + 5) % SIDES;

    // Regular waves beat random jitter: a continuous rim wave and a
    // scalloped edge read as a living leaf, per-vertex noise reads
    // as crumpled paper.
    const double wave_phase = variation(30) * 2.0 * math_utils::PI;
    const double scallop_phase = variation(31) * 2.0 * math_utils::PI;

    const auto side_angle = [&](int side) {
        return rotation
            + 2.0 * math_utils::PI * static_cast<double>(side) / SIDES;
    };

    const auto lobe_radius = [&](int side) {
        double lobe = 0.70 + 0.52 * variation(4 + side);

        if (side == notch_side) {
            lobe *= 0.16;
        } else if (
            side == (notch_side + 1) % SIDES ||
            side == (notch_side + SIDES - 1) % SIDES) {
            lobe *= 0.75;
        }

        if (side == notch2_side) {
            lobe *= 0.58;
        } else if (
            side == (notch2_side + 1) % SIDES ||
            side == (notch2_side + SIDES - 1) % SIDES) {
            lobe *= 0.82;
        }

        lobe *= 1.0
            + 0.032 * std::cos(3.0 * side_angle(side) + scallop_phase);

        return radius * lobe;
    };

    const auto rim_height = [&](int side) {
        if (side == droop_side) {
            return y - 0.007;
        }

        const double angle = side_angle(side);

        return y + 0.007
            + 0.005 * std::cos(4.0 * angle + wave_phase)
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
static void greenhouse_add_petal(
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
            + 0.72 * std::sin(math_utils::PI * std::min(1.0, t * 1.02));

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
                bend * std::sin(math_utils::PI * t);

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

static void greenhouse_add_octagon_prism(
    HittableList& world,
    double center_x,
    double bottom_y,
    double top_y,
    double center_z,
    double radius,
    const std::shared_ptr<const Material>& material
) {
    constexpr int SIDES = 8;

    std::vector<Vec3> vertices;
    std::vector<TriangleMesh::Face> faces;

    vertices.reserve(2 * SIDES + 2);

    vertices.emplace_back(center_x, top_y, center_z);
    vertices.emplace_back(center_x, bottom_y, center_z);

    for (int side = 0; side < SIDES; ++side) {
        const double angle =
            2.0 * math_utils::PI * static_cast<double>(side) / SIDES;

        vertices.emplace_back(
            center_x + std::cos(angle) * radius,
            top_y,
            center_z + std::sin(angle) * radius
        );
    }

    for (int side = 0; side < SIDES; ++side) {
        const double angle =
            2.0 * math_utils::PI * static_cast<double>(side) / SIDES;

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
static void greenhouse_add_cistern(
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
                2.0 * math_utils::PI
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
            2.0 * math_utils::PI * fraction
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
static void greenhouse_add_stone_trough(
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



// Scene assembly: the single externally visible entry point.
HittableList make_greenhouse_scene() {
    HittableList world;

    auto floor_texture = std::make_shared<PerlinNoiseTexture>(
        Vec3(0.155, 0.15, 0.135),
        Vec3(0.295, 0.285, 0.255),
        3.0,
        2,
        417
    );

    // Worn-concrete bump: a tileable height map drives normal
    // perturbation so the paving catches light like real stone.
    auto floor_bump_texture = std::make_shared<TextureTransform>(
        std::make_shared<ImageTexture>(
            "assets/textures/floor_bump_soft.ppm",
            true,
            false,
            TextureAddressMode::Repeat
        ),
        5.0,
        7.0,
        0.0,
        0.0
    );

    auto floor = std::make_shared<BumpMappedMaterial>(
        std::make_shared<Lambertian>(floor_texture),
        floor_bump_texture,
        0.7
    );

    // Shared stone height map: the kerb stone uses a coarser tile,
    // the walkway flags a finer one.
    // Soft multi-scale stone height map: a blurred tileable noise
    // whose texels stay below shading frequency, so the bump reads
    // as smooth undulation instead of a dotted grid.
    auto stone_bump_image = std::make_shared<ImageTexture>(
        "assets/textures/stone_bump_soft.ppm",
        true,
        false,
        TextureAddressMode::Repeat
    );

    auto stone_bump_texture = std::make_shared<TextureTransform>(
        stone_bump_image,
        2.0,
        2.0,
        0.0,
        0.0
    );

    auto slab_bump_texture = std::make_shared<TextureTransform>(
        stone_bump_image,
        1.5,
        1.5,
        0.0,
        0.0
    );

    // Flagstone palette: four weathered granite albedos crossed with
    // two slab-level tints, all sharing the stone bump. Individual
    // slabs pick from the palette, so the walkway reads as
    // pieced-together dressed stone. The tones sit darker than the
    // surrounding concrete so plants and pale joints read against
    // the path.
    // Gray-brown family, tone-on-tone: the four variants differ
    // mainly in lightness and warmth, so slabs read as siblings
    // instead of unrelated stones. The mottle is low-frequency
    // with a narrow range -- per-slab texture is a hint, not a
    // black-and-white speckle field.
    const std::array<Vec3, 4> granite_lo = {
        Vec3(0.076, 0.070, 0.062),
        Vec3(0.069, 0.064, 0.056),
        Vec3(0.083, 0.076, 0.066),
        Vec3(0.073, 0.068, 0.059)
    };

    const std::array<Vec3, 4> granite_hi = {
        Vec3(0.123, 0.115, 0.100),
        Vec3(0.114, 0.106, 0.094),
        Vec3(0.131, 0.122, 0.105),
        Vec3(0.118, 0.110, 0.098)
    };

    const std::array<double, 4> granite_scale = {
        2.4, 2.1, 2.6, 2.3
    };

    const std::array<Vec3, 3> granite_tints = {
        Vec3(1.0, 1.0, 1.0),
        Vec3(0.96, 0.93, 0.90),
        Vec3(1.04, 1.01, 0.95)
    };

    std::vector<std::shared_ptr<const Material>> stone_path_materials;

    for (int variant = 0; variant < 4; ++variant) {
        for (int tint = 0; tint < 3; ++tint) {
            auto albedo = std::make_shared<Lambertian>(
                std::make_shared<PerlinNoiseTexture>(
                    granite_lo[variant],
                    granite_hi[variant],
                    granite_scale[variant],
                    2,
                    2026 + variant
                )
            );

            stone_path_materials.push_back(
                std::make_shared<BumpMappedMaterial>(
                    std::make_shared<TintedMaterial>(
                        albedo,
                        granite_tints[tint]
                    ),
                    slab_bump_texture,
                    0.06
                )
            );
        }
    }

    auto stone_joint_material =
        std::make_shared<Lambertian>(
            Vec3(0.112, 0.101, 0.086)
        );

    auto stone = std::make_shared<BumpMappedMaterial>(
        std::make_shared<PrincipledBSDF>(
            Vec3(0.36, 0.31, 0.23), 0.0, 0.72),
        stone_bump_texture,
        0.3
    );

    // Painted steel, not raw metal: the paint layer is dielectric,
    // so the frame does not mirror the noisy environment specular.
    auto iron = std::make_shared<PrincipledBSDF>(
        Vec3(0.045, 0.095, 0.065), 0.0, 0.48);

    // Mottled painted steel for the exterior spandrel panels: two
    // green tones plus a bump layer, so the sheets read as real
    // painted metal with wear instead of flat coloured paper.
    auto painted_steel = std::make_shared<BumpMappedMaterial>(
        std::make_shared<Lambertian>(
            std::make_shared<PerlinNoiseTexture>(
                Vec3(0.060, 0.112, 0.076),
                Vec3(0.118, 0.196, 0.130),
                3.5,
                4,
                771)),
        stone_bump_texture,
        0.20
    );

    // Secondary ironwork tone: mullions, transomes and glazing bars
    // sit one step lighter than the primary columns so the big
    // members recede and the glass reads larger.
    auto iron_light = std::make_shared<PrincipledBSDF>(
        Vec3(0.12, 0.28, 0.20), 0.0, 0.55);

    // Pale stone accent for caps and sills: the cream lines against
    // the green frame give painted conservatories their crisp
    // horizontal rhythm. Bump-mapped so the caps catch light.
    auto cream_stone = std::make_shared<BumpMappedMaterial>(
        std::make_shared<PrincipledBSDF>(
            Vec3(0.50, 0.47, 0.38), 0.0, 0.60),
        stone_bump_texture,
        0.15);

    auto copper = std::make_shared<PrincipledBSDF>(
        Vec3(0.20, 0.12, 0.075), 0.0, 0.78);

    // Thin architectural glazing.
    // This material is designed for open Quad surfaces,
    // not closed dielectric volumes.
    // Roof panes carry a partial coating: physical glass mirrored
    // the interior planting onto the sky as floating leaf rosettes,
    // but full AR also kills the sky mirror that makes the pond
    // read as water. 0.35 keeps a soft sky reflection.
    auto glass_pane = std::make_shared<ThinGlass>(
        1.58,
        Vec3(0.74, 0.83, 0.81),
        0.30
    );

    // Weathered panes alternate with clean ones so the glazing
    // reads as individual sheets of glass rather than open air.
    auto glass_pane_weathered = std::make_shared<ThinGlass>(
        1.58,
        Vec3(0.82, 0.92, 0.87),
        0.35
    );

    // Side and rear walls use AR-coated panes: physical glass
    // superimposes a stochastic mirror image of the bright
    // interior over the view through, which reads as dirt at
    // render distance. Vivarium-style coated glass keeps the
    // planting visible.
    auto glass_pane_wall = std::make_shared<ThinGlass>(
        1.58,
        Vec3(0.88, 0.95, 0.92),
        0.10
    );

    auto glass_pane_wall_weathered = std::make_shared<ThinGlass>(
        1.58,
        Vec3(0.82, 0.92, 0.87),
        0.10
    );

    // The concrete floor is a single slab at y = 0. The pond is dug
    // BELOW that level, so the slab is laid as four pieces around
    // the pond's excavation rectangle -- otherwise the slab roofs
    // over the depression and the water, pads and basin all
    // disappear under pale concrete.
    // Excavation rectangle: x in [-3.55, -1.15], z in [-1.25, 1.25].
    // All pieces keep the original winding (+x, then -z) so the
    // bump parameterization stays consistent across the seams.
    world.add(std::make_shared<Quad>(
        Vec3(-4.6, 0, 4.0), Vec3(9.2, 0, 0), Vec3(0, 0, -2.75),
        floor));

    world.add(std::make_shared<Quad>(
        Vec3(-4.6, 0, -1.25), Vec3(9.2, 0, 0), Vec3(0, 0, -10.25),
        floor));

    world.add(std::make_shared<Quad>(
        Vec3(-4.6, 0, 1.25), Vec3(1.05, 0, 0), Vec3(0, 0, -2.5),
        floor));

    world.add(std::make_shared<Quad>(
        Vec3(-1.15, 0, 1.25), Vec3(5.75, 0, 0), Vec3(0, 0, -2.5),
        floor));

    greenhouse_add_stone_slab_path(
        world,
        stone_path_materials,
        stone_joint_material,
        0.0,
        3.40,
        8,
        2,
        0.40,
        0.90,
        0.38,
        0.44,
        0.105,
        3
    );

    greenhouse_add_stone_slab_path(
        world,
        stone_path_materials,
        stone_joint_material,
        0.0,
        3.94,
        1,
        1,
        0.0,
        0.88,
        0.40,
        0.38,
        0.090,
        29
    );

    greenhouse_add_stone_slab_path(
        world,
        stone_path_materials,
        stone_joint_material,
        0.0,
        12.60,
        9,
        3,
        0.54,
        1.04,
        0.46,
        0.48,
        0.075,
        17
    );

    // Exterior landscape surrounding the conservatory.
    auto exterior_ground_texture = std::make_shared<PerlinNoiseTexture>(
        Vec3(0.042, 0.064, 0.024),
        Vec3(0.15, 0.20, 0.075),
        0.22,
        6,
        913
    );

    auto exterior_ground = std::make_shared<Lambertian>(
        exterior_ground_texture
    );

    world.add(std::make_shared<Quad>(
        Vec3(-30.0, -0.08, 30.0),
        Vec3(60.0, 0.0, 0.0),
        Vec3(0.0, 0.0, -60.0),
        exterior_ground
    ));

    // Irregular gravel stays outside the greenhouse, along both edges
    // of the approach path (whose z range is 4.0 to 15.0).
    auto gravel_material = std::make_shared<PrincipledBSDF>(
        Vec3(0.29, 0.27, 0.22),
        0.0,
        0.94
    );

    for (int i = 0; i < 72; ++i) {
        const double a = std::sin(i * 12.9898 + 4.17);
        const double b = std::sin(i * 78.233 + 1.91);
        const double c = std::sin(i * 37.719 + 8.31);

        const double side = (i % 2 == 0) ? -1.0 : 1.0;
        const double x = side * (1.38 + 0.30 * std::abs(a));
        const double z = 4.25 + 10.45 * (i / 2) / 35.0
            + 0.12 * b;
        const double radius = 0.022 + 0.020 * (0.5 + 0.5 * c);

        world.add(std::make_shared<Sphere>(
            Vec3(x, -0.025 + 0.006 * b, z),
            radius,
            gravel_material
        ));
    }

    // Exterior planting visible through the glazing, so the view
    // outward reads as garden instead of bare lawn. These plants
    // stand outside the interior bounds and are loaded without the
    // interior clearance validation.
    auto exterior_foliage = std::make_shared<PrincipledBSDF>(
        Vec3(0.085, 0.155, 0.045),
        0.0,
        0.62
    );

    const auto add_exterior_shrub01 = [&](
        const std::string& variant,
        double x,
        double z,
        double height
    ) {
        world.add(greenhouse_load_exterior_obj(
            "assets/shrub_01_2k.blend/shrub_01_2k.obj",
            exterior_foliage,
            height,
            Vec3(x, 0.0, z),
            { "shrub_01_" + variant + "_LOD0" }
        ));
    };

    const auto add_exterior_model = [&](
        const std::string& path,
        double x,
        double z,
        double height,
        double width,
        const std::vector<std::string>& object_names = {}
    ) {
        world.add(greenhouse_load_exterior_obj(
            path,
            exterior_foliage,
            height,
            Vec3(x, 0.0, z),
            object_names,
            width
        ));
    };

    // Left of the conservatory. Ferns used to fill these gaps, but
    // the knee wall hides their base from inside, so only their
    // upper fronds showed through the glass and read as floating
    // leaves. Dense shrub masses cut by the wall read correctly.
    add_exterior_shrub01("b", -4.60, 0.50, 1.50);
    add_exterior_shrub01("d", -5.00, -2.20, 1.70);
    add_exterior_shrub01("a", -4.30, -1.20, 1.30);
    add_exterior_shrub01("a", -4.50, -4.00, 1.45);
    add_exterior_model(
        "assets/shrub_03_2k.blend/shrub_03_2k.obj",
        -4.90, -5.20, 0.0, 0.60,
        { "shrub_03_a_LOD0" });
    add_exterior_shrub01("h", -4.40, -6.20, 1.40);

    // Right of the conservatory.
    add_exterior_shrub01("c", 4.50, 0.20, 1.60);
    add_exterior_shrub01("a", 4.40, -1.60, 1.30);
    add_exterior_shrub01("e", 5.00, -3.40, 1.70);
    add_exterior_model(
        "assets/shrub_04_2k.blend/shrub_04_2k.obj",
        4.60, -5.00, 0.0, 0.60,
        { "shrub_04_d_LOD0" });
    add_exterior_shrub01("a", 4.30, -6.40, 1.25);

    // Behind the rear wall.
    add_exterior_shrub01("g", -1.60, -8.90, 1.50);
    add_exterior_shrub01("i", 0.80, -9.20, 1.60);
    add_exterior_shrub01("h", 2.20, -8.80, 1.30);

    greenhouse_box(world, Vec3(-4.6, 0, -11.5), Vec3(-4.278, .62, 4), stone);
    greenhouse_box(world, Vec3(4.278, 0, -11.5), Vec3(4.6, .62, 4), stone);

    // Side columns: composite posts -- a stone plinth rising out of
    // the knee band, a painted steel shaft, and a steel capital that
    // ties into the top rail. Plain full-height boxes read as flat
    // green sticks; the three-part profile gives them architecture.
    for (int z = 3; z >= -9; z -= 3) {
        greenhouse_box(world, Vec3(-4.6, 0.62, z - .11),
            Vec3(-4.222, .90, z + .11), stone);
        greenhouse_box(world, Vec3(4.222, 0.62, z - .11),
            Vec3(4.6, .90, z + .11), stone);

        greenhouse_box(world, Vec3(-4.462, .90, z - .11),
            Vec3(-4.232, 3.91, z + .11), iron);
        greenhouse_box(world, Vec3(4.232, .90, z - .11),
            Vec3(4.462, 3.91, z + .11), iron);

        greenhouse_box(world, Vec3(-4.472, 3.91, z - .11),
            Vec3(-4.222, 4.12, z + .11), iron);
        greenhouse_box(world, Vec3(4.222, 3.91, z - .11),
            Vec3(4.472, 4.12, z + .11), iron);

        greenhouse_box(world, Vec3(-4.393, 3.82, z - .075),
            Vec3(4.393, 4.02, z + .075), iron);
    }


    greenhouse_box(world, Vec3(-.10, 5.98, -11.5),
        Vec3(.10, 6.20, 4), copper);

    // Ridge cresting: a repeating finial every 1.5m turns the bare
    // copper bar into the structure's crowning rhythm line.
    for (double z = 3.50; z >= -11.0; z -= 1.5) {
        greenhouse_box(world, Vec3(-0.045, 6.20, z - 0.045),
            Vec3(0.045, 6.34, z + 0.045), iron_light);
    }

    greenhouse_box(world, Vec3(-0.075, 6.20, 3.75),
        Vec3(0.075, 6.46, 3.90), iron_light);
    greenhouse_box(world, Vec3(-4.6, 3.91, -11.5),
        Vec3(-4.393, 4.12, 4), iron);
    greenhouse_box(world, Vec3(4.393, 3.91, -11.5),
        Vec3(4.6, 4.12, 4), iron);

    // Eave gutter: an outward-stepped band above the fascia closes
    // the roof edge with a shadow line instead of a bare rafter end.
    greenhouse_box(world, Vec3(-4.64, 4.12, -11.45),
        Vec3(-4.44, 4.22, 3.95), iron);
    greenhouse_box(world, Vec3(4.44, 4.12, -11.45),
        Vec3(4.64, 4.22, 3.95), iron);
    greenhouse_box(world, Vec3(-4.64, 4.12, -11.45),
        Vec3(4.64, 4.22, -11.25), iron);

    // Roof cross rafters: real beams on the INSIDE face of the
    // glass, one per wall module (every 1.5m, lining up with the
    // wall mullions and columns below). Each rafter is a pair of
    // slope-aligned quads with a small gap between them, so the
    // beam keeps a visible thickness at every viewing angle instead
    // of vanishing edge-on like a single flat ribbon.
    for (double z = 3.00; z >= -10.51; z -= 1.5) {
        const Vec3 eave_left(-4.499, 4.025, z);
        const Vec3 ridge_left(-0.06, 5.905, z);
        const Vec3 left_span = ridge_left - eave_left;

        world.add(std::make_shared<Quad>(
            eave_left - Vec3(0.0, 0.0, 0.0375),
            left_span,
            Vec3(0, 0, 0.075),
            iron));
        world.add(std::make_shared<Quad>(
            eave_left + Vec3(0.0, 0.0, 0.0375),
            left_span,
            Vec3(0, 0, 0.075),
            iron));

        const Vec3 ridge_right(0.14, 5.905, z);
        const Vec3 eave_right(4.499, 4.025, z);
        const Vec3 right_span = eave_right - ridge_right;

        world.add(std::make_shared<Quad>(
            ridge_right - Vec3(0.0, 0.0, 0.0375),
            right_span,
            Vec3(0, 0, 0.075),
            iron));
        world.add(std::make_shared<Quad>(
            ridge_right + Vec3(0.0, 0.0, 0.0375),
            right_span,
            Vec3(0, 0, 0.075),
            iron));
    }

    // Rear glazed wall and mullions.
    for (double x : {-2.76, -1.38, 0.0, 1.38, 2.76}) {
        greenhouse_box(world, Vec3(x - .035, .72, -11.48),
            Vec3(x + .035, 3.95, -11.32), iron);
    }

    // Side-wall glazing: individual panes separated from metal frames.
    // The glass is slightly offset toward the interior to avoid
    // coplanar intersections with the structural mullions.
    //
    // The module is locked to the structural rhythm: columns stand
    // every 3.0m, a slim mid-bay mullion splits each bay, and the
    // glazing rows run 1.70-2.60-3.30-3.91 so every pane edge lands
    // on either a column or a continuous rail.
    const double side_glass_left_x = -4.295;
    const double side_glass_right_x = 4.295;

    const std::array<double, 12> pane_z = {
        3.82, 3.00, 1.50, 0.00, -1.50, -3.00,
        -4.50, -6.00, -7.50, -9.00, -10.15, -11.30
    };

    const std::array<double, 4> pane_y = {
        1.70, 2.60, 3.30, 3.91
    };

    for (std::size_t zi = 0; zi + 1 < pane_z.size(); ++zi) {
        for (std::size_t yi = 0; yi + 1 < pane_y.size(); ++yi) {
            const double z_start = pane_z[zi];
            const double z_end = pane_z[zi + 1];
            const double y_start = pane_y[yi];
            const double pane_height = pane_y[yi + 1] - y_start;

            const Vec3 pane_u(0.0, 0.0, z_end - z_start);
            const Vec3 pane_v(0.0, pane_height, 0.0);

            // One weathered pane per bay (middle segment) -- reads as
            // age rather than a checkerboard.
            const auto pane_material =
                (zi % 3 == 1) ? glass_pane_wall_weathered
                              : glass_pane_wall;

            world.add(std::make_shared<Quad>(
                Vec3(side_glass_left_x, y_start, z_start),
                pane_u,
                pane_v,
                pane_material
            ));

            world.add(std::make_shared<Quad>(
                Vec3(side_glass_right_x, y_start, z_start),
                pane_u,
                pane_v,
                pane_material
            ));
        }
    }

    // Solid painted-steel spandrels replace the bottom pane row:
    // real conservatories ground their glazing this way, and the
    // opaque band removes the eye-level reflection grime while
    // speeding the render up (no stochastic glass passage on the
    // shadow rays that graze the base band).
    for (std::size_t zi = 0; zi + 1 < pane_z.size(); ++zi) {
        greenhouse_box(
            world,
            Vec3(side_glass_left_x - 0.03, 0.76, pane_z[zi]),
            Vec3(side_glass_left_x + 0.03, 1.70, pane_z[zi + 1]),
            painted_steel
        );
        greenhouse_box(
            world,
            Vec3(side_glass_right_x - 0.03, 0.76, pane_z[zi]),
            Vec3(side_glass_right_x + 0.03, 1.70, pane_z[zi + 1]),
            painted_steel
        );

        // Recessed horizontal groove across each panel face: paints
        // a shadow line that splits the sheet into two courses.
        greenhouse_box(
            world,
            Vec3(side_glass_left_x - 0.02, 1.17, pane_z[zi] + 0.06),
            Vec3(side_glass_left_x + 0.05, 1.23, pane_z[zi + 1] - 0.06),
            iron
        );
        greenhouse_box(
            world,
            Vec3(side_glass_right_x - 0.05, 1.17, pane_z[zi] + 0.06),
            Vec3(side_glass_right_x + 0.02, 1.23, pane_z[zi + 1] - 0.06),
            iron
        );

        // Raised seam at each panel joint: the sheet-metal jointing
        // that keeps painted spandrels from reading as paper.
        if (zi + 1 < pane_z.size() - 1) {
            greenhouse_box(
                world,
                Vec3(side_glass_left_x - 0.045,
                     0.80,
                     pane_z[zi + 1] - 0.015),
                Vec3(side_glass_left_x + 0.015,
                     1.66,
                     pane_z[zi + 1] + 0.015),
                iron
            );
            greenhouse_box(
                world,
                Vec3(side_glass_right_x - 0.015,
                     0.80,
                     pane_z[zi + 1] - 0.015),
                Vec3(side_glass_right_x + 0.045,
                     1.66,
                     pane_z[zi + 1] + 0.015),
                iron
            );
        }
    }

    // Vertical side-wall mullions: slim secondary members at the
    // mid-bay positions, one step lighter than the columns.
    for (double z : {1.50, -1.50, -4.50, -7.50, -10.15}) {
        greenhouse_box(
            world,
            Vec3(-4.402, 0.72, z - 0.030),
            Vec3(-4.342, 3.91, z + 0.030),
            iron_light
        );

        greenhouse_box(
            world,
            Vec3(4.342, 0.72, z - 0.030),
            Vec3(4.402, 3.91, z + 0.030),
            iron_light
        );
    }

    // Continuous horizontal rails on the structural plane: spandrel
    // cap (cream sill accent), transome and clerestory sill.
    for (const auto& rail : std::array<std::pair<double, int>, 3>{
             std::make_pair(1.675, 0),
             std::make_pair(2.5775, 0),
             std::make_pair(3.2775, 0)}) {
        const std::shared_ptr<const Material> rail_material =
            (rail.second == 0)
                ? std::shared_ptr<const Material>(cream_stone)
                : std::shared_ptr<const Material>(iron_light);

        greenhouse_box(
            world,
            Vec3(-4.439, rail.first, -11.5),
            Vec3(-4.347, rail.first + 0.045, 4.0),
            rail_material
        );

        greenhouse_box(
            world,
            Vec3(4.347, rail.first, -11.5),
            Vec3(4.439, rail.first + 0.045, 4.0),
            rail_material
        );
    }

    // Tertiary glazing bars: one thin vertical bar at each pane's
    // center line, plus dense ticks subdividing the clerestory row
    // -- the fine grid that makes painted ironwork read as crafted.
    for (std::size_t zi = 0; zi + 1 < pane_z.size(); ++zi) {
        const double z_center =
            0.5 * (pane_z[zi] + pane_z[zi + 1]);
        const double z_width = pane_z[zi + 1] - pane_z[zi];

        for (const double x_glass :
             {side_glass_left_x, side_glass_right_x}) {
            greenhouse_box(
                world,
                Vec3(x_glass - 0.0125, 1.70, z_center - 0.0125),
                Vec3(x_glass + 0.0125, 3.91, z_center + 0.0125),
                iron_light
            );

            const int ticks = std::max(
                1, static_cast<int>(z_width / 0.40));

            for (int k = 1; k < ticks; ++k) {
                const double tick_z =
                    pane_z[zi] + z_width * k / ticks;

                greenhouse_box(
                    world,
                    Vec3(x_glass - 0.010,
                         3.30,
                         tick_z - 0.010),
                    Vec3(x_glass + 0.010,
                         3.91,
                         tick_z + 0.010),
                    iron_light
                );
            }
        }
    }

    // Rear wall glazing with a solid painted-steel spandrel below
    // it, matching the side walls.
    world.add(std::make_shared<Quad>(
        Vec3(-4.347, 1.20, -11.32),
        Vec3(8.694, 0.0, 0.0),
        Vec3(0.0, 2.70, 0.0),
        glass_pane_wall
    ));

    greenhouse_box(
        world,
        Vec3(-4.385, 0.62, -11.36),
        Vec3(4.385, 1.20, -11.28),
        painted_steel
    );

    // Roof glazing: left slope.
    world.add(std::make_shared<Quad>(
        Vec3(-4.554, 4.08, 3.82),
        Vec3(4.508, 1.94, 0.0),
        Vec3(0.0, 0.0, -15.14),
        glass_pane
    ));

    // Roof glazing: right slope.
    world.add(std::make_shared<Quad>(
        Vec3(0.04, 5.98, 3.82),
        Vec3(4.508, -1.94, 0.0),
        Vec3(0.0, 0.0, -15.14),
        glass_pane
    ));

    // Slim pressure caps divide the roof glazing into believable panels.
    // These sit just above the glass, follow each roof pitch, and
    // land on the same quarter-points as the wall grid.
    for (double t : {0.25, 0.75}) {
        const double left_x = -4.554 + 4.508 * t;
        const double left_y = 4.08 + 1.94 * t;

        world.add(std::make_shared<Quad>(
            Vec3(left_x, left_y + 0.018, 3.82),
            Vec3(0.05, 0.025, 0.0),
            Vec3(0.0, 0.0, -15.14),
            iron_light
        ));

        const double right_x = 0.04 + 4.508 * t;
        const double right_y = 5.98 - 1.94 * t;

        world.add(std::make_shared<Quad>(
            Vec3(right_x, right_y + 0.018, 3.82),
            Vec3(0.05, -0.025, 0.0),
            Vec3(0.0, 0.0, -15.14),
            iron_light
        ));
    }

    // Gable glass fills the triangular wall-to-roof gap at the
    // front and rear ends of the house.
    auto add_gable_triangle = [&](double z) {
        const std::vector<Vec3> vertices = {
            Vec3(-4.347, 3.90, z),
            Vec3(4.347, 3.90, z),
            Vec3(0.0, 6.02, z)
        };

        const std::vector<TriangleMesh::Face> faces = {
            {0, 1, 2}
        };

        world.add(std::make_shared<TriangleMesh>(
            vertices,
            faces,
            glass_pane
        ));
    };

    add_gable_triangle(3.82);
    add_gable_triangle(-11.32);

    // Gable fan: thin bars radiating from the apex to the base give
    // the empty triangles a designed focus instead of bare glass.
    const auto add_gable_fan = [&](double z, double inward) {
        for (double base_x : {-3.26, -1.63, 1.63, 3.26}) {
            const Vec3 apex(0.0, 5.98, z);
            const Vec3 base(base_x, 3.90, z);

            const Vec3 span = base - apex;
            const Vec3 side = Vec3(span.y, -span.x, 0)
                * (0.018 / span.length());

            world.add(std::make_shared<Quad>(
                apex - side * inward,
                span,
                side * 2.0,
                iron_light
            ));
        }
    };

    add_gable_fan(3.82, 1.0);
    add_gable_fan(-11.32, 1.0);

    // Knee walls close the 0.72 m slot under the perimeter glazing:
    // without them the house reads as floating glass and low sun
    // leaks under every wall.
    greenhouse_box(
        world,
        Vec3(-4.40, 0.0, -11.40),
        Vec3(-4.30, 0.76, 3.90),
        stone
    );

    greenhouse_box(
        world,
        Vec3(4.30, 0.0, -11.40),
        Vec3(4.40, 0.76, 3.90),
        stone
    );

    greenhouse_box(
        world,
        Vec3(-4.40, 0.0, -11.40),
        Vec3(4.40, 0.76, -11.30),
        stone
    );

    greenhouse_box(
        world,
        Vec3(-4.40, 0.0, 3.80),
        Vec3(-1.36, 0.76, 3.90),
        stone
    );

    // Two-step knee-wall caps: the stepped overhang casts two
    // horizontal shadow lines and the cream top course reads as a
    // designed sill instead of a cut-off wall.
    const auto add_knee_cap = [&](
        double x0, double x1, double z0, double z1,
        double ox, double oz) {
        greenhouse_box(
            world,
            Vec3(x0 - 0.5 * ox, 0.76, z0 - 0.5 * oz),
            Vec3(x1 + 0.5 * ox, 0.84, z1 + 0.5 * oz),
            stone
        );
        greenhouse_box(
            world,
            Vec3(x0 - ox, 0.84, z0 - oz),
            Vec3(x1 + ox, 0.90, z1 + oz),
            cream_stone
        );
    };

    add_knee_cap(-4.40, -4.30, -11.40, 3.90, 0.08, 0.08);
    add_knee_cap(4.30, 4.40, -11.40, 3.90, 0.08, 0.08);
    add_knee_cap(-4.40, 4.40, -11.40, -11.30, 0.08, 0.08);
    add_knee_cap(-4.40, -1.36, 3.80, 3.90, 0.08, 0.08);
    add_knee_cap(1.36, 4.40, 3.80, 3.90, 0.08, 0.08);

    greenhouse_box(
        world,
        Vec3(1.36, 0.0, 3.80),
        Vec3(4.40, 0.76, 3.90),
        stone
    );

    // Stone threshold step across the open doorway.
    greenhouse_box(
        world,
        Vec3(-1.36, 0.0, 3.80),
        Vec3(1.36, 0.055, 3.96),
        stone
    );

    // Front entrance glazing, leaving a central doorway.
    world.add(std::make_shared<Quad>(
        Vec3(-4.347, 0.72, 3.82),
        Vec3(2.967, 0.0, 0.0),
        Vec3(0.0, 3.18, 0.0),
        glass_pane
    ));

    world.add(std::make_shared<Quad>(
        Vec3(1.38, 0.72, 3.82),
        Vec3(2.967, 0.0, 0.0),
        Vec3(0.0, 3.18, 0.0),
        glass_pane
    ));

    // Entrance portal: paired posts, a moulded lintel and a
    // transome light frame the doorway as the front elevation's
    // designed focus instead of a hole in the glass.
    greenhouse_box(world, Vec3(-1.46, 0.72, 3.74),
        Vec3(-1.34, 3.90, 3.90), iron_light);
    greenhouse_box(world, Vec3(1.34, 0.72, 3.74),
        Vec3(1.46, 3.90, 3.90), iron_light);
    greenhouse_box(world, Vec3(-1.46, 3.62, 3.74),
        Vec3(1.46, 3.78, 3.90), iron_light);
    greenhouse_box(world, Vec3(-1.40, 3.28, 3.78),
        Vec3(1.40, 3.34, 3.86), iron_light);
    greenhouse_box(world, Vec3(-1.50, 0.72, 3.76),
        Vec3(-1.34, 0.90, 3.88), cream_stone);
    greenhouse_box(world, Vec3(1.34, 0.72, 3.76),
        Vec3(1.50, 0.90, 3.88), cream_stone);

    // Imported botanical assets.
    auto anthurium_fallback =
        std::make_shared<PrincipledBSDF>(
            Vec3(0.12, 0.30, 0.075),
            0.0,
            0.48
        );

    // Anthurium: the main botanical subject on the exhibition
    // plinth. A real potted anthurium stands under a metre, so the
    // specimen stays at bench-plant scale. The asset packs six plant
    // variants side by side, so the placement selects one -- loading
    // the whole row scaled it ~5x and spread giant fronds clear
    // across the greenhouse.
    world.add(greenhouse_load_plant_obj(
        "assets/anthurium_botany_01_2k.blend/"
        "anthurium_botany_01_2k.obj",
        anthurium_fallback,
        1.05,
        Vec3(2.185, 0.82, -2.70),
        { "anthurium_botany_01_b" }
    ));

    auto dark_planting_soil = std::make_shared<Lambertian>(
        Vec3(0.075, 0.052, 0.028)
    );

    auto fern_fallback =
        std::make_shared<PrincipledBSDF>(
            Vec3(0.075, 0.24, 0.055),
            0.0,
            0.52
        );

    // Ground ferns: one plant per placement (single variant from the
    // packed file), so each keeps its natural silhouette and the
    // loader grounds it on its own base level -- no floating mats.
    const auto add_ground_fern = [&](
        double x,
        double z,
        double height,
        double base_y
    ) {
        world.add(greenhouse_load_plant_obj(
            "assets/fern_02_2k.blend/fern_02_2k.obj",
            fern_fallback,
            height,
            Vec3(x, base_y, z),
            { greenhouse_fern_variant(x, z) },
            0.0,
            greenhouse_plant_tint(x, z, height)
        ));
    };

    // Foreground Monstera: the source model includes its own planter.
    auto monstera_fallback =
        std::make_shared<PrincipledBSDF>(
            Vec3(0.075, 0.24, 0.045),
            0.0,
            0.52
        );

    world.add(greenhouse_load_plant_obj(
        "assets/potted-split-leaf-monstera.obj",
        monstera_fallback,
        1.30,
        Vec3(2.70, 0.0, 1.55),
        {},
        0.0,
        greenhouse_plant_tint(2.70, 1.55, 7.0)
    ));

    // Background Pachira: a single tall focal silhouette.
    auto pachira_fallback =
        std::make_shared<PrincipledBSDF>(
            Vec3(0.16, 0.25, 0.075),
            0.0,
            0.62
        );

    auto pachira_pot =
        std::make_shared<PrincipledBSDF>(
            Vec3(0.095, 0.075, 0.060),
            0.0,
            0.82
        );

    const double pachira_pot_height = 0.52;

    // Large-canopy layer: the packed pachira asset carries three
    // more full tree variants (bark + leaves pairs) that were never
    // placed, an island tree anchors the rear-right corner from the
    // interior side for the first time, and extra monstera and
    // anthurium specimens widen the big-leaf layer. All are bed-
    // level placements, grounded like every other plant.
    world.add(greenhouse_load_plant_obj(
        "assets/pachira_aquatica_01_2k.blend/"
        "pachira_aquatica_01_2k.obj",
        pachira_fallback,
        3.00,
        Vec3(-2.60, 0.02, -8.40),
        {
            "pachira_aquatica_01_bark_a",
            "pachira_aquatica_01_leaves_a"
        }
    ));

    world.add(greenhouse_load_plant_obj(
        "assets/pachira_aquatica_01_2k.blend/"
        "pachira_aquatica_01_2k.obj",
        pachira_fallback,
        2.70,
        Vec3(2.70, 0.02, -8.30),
        {
            "pachira_aquatica_01_bark_c",
            "pachira_aquatica_01_leaves_c"
        }
    ));

    world.add(greenhouse_load_plant_obj(
        "assets/pachira_aquatica_01_2k.blend/"
        "pachira_aquatica_01_2k.obj",
        pachira_fallback,
        2.20,
        Vec3(3.30, 0.02, -7.30),
        {
            "pachira_aquatica_01_bark_b",
            "pachira_aquatica_01_leaves_b"
        }
    ));

    world.add(greenhouse_load_plant_obj(
        "assets/island_tree_02_2k.blend/island_tree_02_2k.obj",
        exterior_foliage,
        3.55,
        Vec3(2.95, 0.02, -8.95),
        { "island_tree_02_LOD1" }
    ));

    // Two more monsteras stand where the beds bend, adding the
    // broad-leaf mid layer that was missing on the left.
    world.add(greenhouse_load_plant_obj(
        "assets/potted-split-leaf-monstera.obj",
        monstera_fallback,
        1.45,
        Vec3(-2.95, 0.0, -5.30)
    ));

    world.add(greenhouse_load_plant_obj(
        "assets/potted-split-leaf-monstera.obj",
        monstera_fallback,
        1.00,
        Vec3(2.55, 0.0, 0.75),
        {},
        0.0,
        greenhouse_plant_tint(2.55, 0.75, 7.0)
    ));

    // Wide anthurium varieties (previously unused in the packed
    // asset) bridge the bed mid layer with tall paddle foliage.
    world.add(greenhouse_load_plant_obj(
        "assets/anthurium_botany_01_2k.blend/"
        "anthurium_botany_01_2k.obj",
        anthurium_fallback,
        1.15,
        Vec3(1.75, 0.02, -5.80),
        { "anthurium_botany_04_d" }
    ));

    world.add(greenhouse_load_plant_obj(
        "assets/anthurium_botany_01_2k.blend/"
        "anthurium_botany_01_2k.obj",
        anthurium_fallback,
        0.80,
        Vec3(-1.55, 0.02, -5.10),
        { "anthurium_botany_06_f" }
    ));

    greenhouse_add_tapered_pot(
        world,
        0.0,
        -6.15,
        0.34,
        0.43,
        pachira_pot_height,
        pachira_pot
    );

    world.add(std::make_shared<Quad>(
        Vec3(-0.36, pachira_pot_height - 0.025, -6.51),
        Vec3(0.72, 0.0, 0.0),
        Vec3(0.0, 0.0, 0.72),
        dark_planting_soil
    ));

    world.add(greenhouse_load_plant_obj(
        "assets/pachira_aquatica_01_2k.blend/"
        "pachira_aquatica_01_2k.obj",
        pachira_fallback,
        2.30,
        Vec3(0.0, pachira_pot_height, -6.15),
        {
            "pachira_aquatica_01_bark_d",
            "pachira_aquatica_01_leaves_d"
        }
    ));

    // Dense rear understory: overlapping low shrub clusters.
    auto shrub_fallback =
        std::make_shared<PrincipledBSDF>(
            Vec3(0.075, 0.22, 0.045),
            0.0,
            0.72
        );

    // Single-variant shrub placement: the shrub assets pack several
    // plant variants per file, so each placement names its object
    // and sizes by height. Loading a whole variant row used to
    // spread a row of shrubs through the bed.
    auto add_shrub = [&](
        const std::string& path,
        const std::string& object_name,
        double x,
        double z,
        double height
    ) {
        world.add(greenhouse_load_plant_obj(
            path,
            shrub_fallback,
            height,
            Vec3(x, 0.0, z),
            { object_name }
        ));
    };

    // Rear understory is arranged as an irregular, overlapping mass.
    // Larger shrubs anchor the outer ends; smaller shrubs soften the
    // transition toward the central Pachira without blocking its trunk.
    add_shrub(
        "assets/shrub_03_2k.blend/shrub_03_2k.obj",
        "shrub_03_d_LOD0",
        -2.25,
        -6.95,
        1.00
    );

    add_shrub(
        "assets/shrub_04_2k.blend/shrub_04_2k.obj",
        "shrub_04_a_LOD0",
        -1.05,
        -7.18,
        0.75
    );

    add_shrub(
        "assets/shrub_04_2k.blend/shrub_04_2k.obj",
        "shrub_04_c_LOD0",
        1.05,
        -7.05,
        0.85
    );

    add_shrub(
        "assets/shrub_03_2k.blend/shrub_03_2k.obj",
        "shrub_03_c_LOD0",
        2.30,
        -6.90,
        1.10
    );

    // Calathea: broad, low foliage on both sides of the walkway.
    auto calathea_fallback =
        std::make_shared<PrincipledBSDF>(
            Vec3(0.12, 0.28, 0.075),
            0.0,
            0.55
        );

    auto calathea_pot =
        std::make_shared<PrincipledBSDF>(
            Vec3(0.12, 0.085, 0.065),
            0.0,
            0.78
        );

    // Calathea: the packed asset carries five plant variants side
    // by side; each placement selects one (rotated by position) so
    // single specimens stand alone instead of five plants stacking
    // at one point.
    auto add_calathea = [&](double x, double z, double base_y) {
        static const char* const variants[] = {
            "calathea_orbifolia_01_a", "calathea_orbifolia_01_b",
            "calathea_orbifolia_01_c", "calathea_orbifolia_01_d",
            "calathea_orbifolia_01_e"
        };

        const double spin = std::sin(
            x * 12.9898 + z * 78.233
        ) * 43758.5453;

        const int index = static_cast<int>(
            (spin - std::floor(spin)) * 5.0) % 5;

        world.add(greenhouse_load_plant_obj(
            "assets/calathea_orbifolia_01_2k.blend/"
            "calathea_orbifolia_01_2k.obj",
            calathea_fallback,
            0.0,
            Vec3(x, base_y, z),
            { variants[index] },
            1.25,
            greenhouse_plant_tint(x, z, 7.0)
        ));
    };

    // Broad-leaved calatheas grow straight out of the beds and
    // soften the hard edges of the paved areas.
    add_calathea(-2.25, -2.75, 0.02);
    add_calathea(-1.50, -1.60, 0.02);

    // Hanging baskets suspended from the transverse roof ties.
    // They fill the empty upper volume without crowding the
    // central sight line down the walkway.
    auto basket_weave = std::make_shared<PrincipledBSDF>(
        Vec3(0.36, 0.25, 0.13),
        0.0,
        0.85
    );

    auto vine_a = std::make_shared<PrincipledBSDF>(
        Vec3(0.075, 0.155, 0.042),
        0.0,
        0.58
    );

    auto vine_b = std::make_shared<PrincipledBSDF>(
        Vec3(0.13, 0.215, 0.055),
        0.0,
        0.62
    );





    // Wooden specimen display bench along the front-left wall.
    // Iron legs carry slatted timber tops holding a small curated
    // collection of potted plants with species labels, filling the
    // bare floor near the entrance.
    auto bench_wood_texture = std::make_shared<PerlinNoiseTexture>(
        Vec3(0.26, 0.165, 0.09),
        Vec3(0.42, 0.30, 0.18),
        6.0,
        2,
        517
    );

    auto bench_wood = std::make_shared<Lambertian>(
        bench_wood_texture
    );

    auto terracotta = std::make_shared<PrincipledBSDF>(
        Vec3(0.45, 0.23, 0.13),
        0.0,
        0.78
    );

    auto label_plaque = std::make_shared<PrincipledBSDF>(
        Vec3(0.78, 0.74, 0.62),
        0.0,
        0.60
    );

    constexpr double BENCH_MIN_X = -3.97;
    constexpr double BENCH_MIN_Z = 1.30;
    constexpr double BENCH_MAX_Z = 3.20;
    constexpr double BENCH_TOP_Y = 0.595;

    // Four iron legs, inset from the bench corners.
    for (double leg_x : {-3.87, -2.57}) {
        for (double leg_z : {1.42, 3.08}) {
            greenhouse_box(
                world,
                Vec3(leg_x - 0.028, 0.0, leg_z - 0.028),
                Vec3(leg_x + 0.028, 0.56, leg_z + 0.028),
                iron
            );
        }
    }

    // Five timber slats form the bench top.
    for (int slat = 0; slat < 5; ++slat) {
        const double slat_center_x =
            BENCH_MIN_X + 0.10 + slat * 0.275;

        greenhouse_box(
            world,
            Vec3(slat_center_x - 0.10, 0.56, BENCH_MIN_Z),
            Vec3(slat_center_x + 0.10, BENCH_TOP_Y, BENCH_MAX_Z),
            bench_wood
        );
    }

    // Three lower shelf boards between the legs.
    for (int shelf = 0; shelf < 3; ++shelf) {
        const double shelf_center_x =
            BENCH_MIN_X + 0.21 + shelf * 0.45;

        greenhouse_box(
            world,
            Vec3(shelf_center_x - 0.19, 0.16, BENCH_MIN_Z + 0.05),
            Vec3(shelf_center_x + 0.19, 0.185, BENCH_MAX_Z - 0.05),
            bench_wood
        );
    }

    // A display pot with a small species label plaque facing the
    // walkway, the way botanical gardens annotate their exhibits.
    const auto add_bench_specimen_pot = [&](
        double x,
        double z,
        double bottom_hw,
        double top_hw,
        double pot_h
    ) {
        greenhouse_add_tapered_pot(
            world,
            x,
            z,
            bottom_hw,
            top_hw,
            pot_h,
            terracotta,
            BENCH_TOP_Y
        );

        world.add(std::make_shared<Quad>(
            Vec3(
                x + top_hw * 0.92,
                BENCH_TOP_Y + pot_h - 0.012,
                z + top_hw * 0.92
            ),
            Vec3(-top_hw * 1.84, 0.0, 0.0),
            Vec3(0.0, 0.0, -top_hw * 1.84),
            dark_planting_soil
        ));

        const double post_x = x + top_hw + 0.10;
        const double post_z = z + 0.10;
        const double post_top = BENCH_TOP_Y + 0.17;

        greenhouse_box(
            world,
            Vec3(post_x - 0.007, BENCH_TOP_Y, post_z - 0.007),
            Vec3(post_x + 0.007, post_top, post_z + 0.007),
            iron
        );

        constexpr double PLAQUE_WIDTH = 0.15;
        constexpr double PLAQUE_HEIGHT = 0.09;
        constexpr double PLAQUE_TILT = 0.35;

        world.add(std::make_shared<Quad>(
            Vec3(
                post_x,
                post_top - 0.03,
                post_z + PLAQUE_WIDTH / 2
            ),
            Vec3(0.0, 0.0, -PLAQUE_WIDTH),
            Vec3(
                -std::sin(PLAQUE_TILT) * PLAQUE_HEIGHT,
                std::cos(PLAQUE_TILT) * PLAQUE_HEIGHT,
                0.0
            ),
            label_plaque
        ));
    };

    // Specimen 1: young tree fern in a deep pot.
    add_bench_specimen_pot(-3.02, 1.85, 0.13, 0.175, 0.25);

    world.add(greenhouse_load_plant_obj(
        "assets/fern_02_2k.blend/fern_02_2k.obj",
        fern_fallback,
        0.52,
        Vec3(-3.02, BENCH_TOP_Y + 0.24, 1.85),
        { "fern_02_b" }
    ));

    // Specimen 2: calathea with broad ornamental leaves.
    add_bench_specimen_pot(-2.50, 2.35, 0.155, 0.20, 0.27);

    world.add(greenhouse_load_plant_obj(
        "assets/calathea_orbifolia_01_2k.blend/"
        "calathea_orbifolia_01_2k.obj",
        calathea_fallback,
        0.0,
        Vec3(-2.50, BENCH_TOP_Y + 0.26, 2.35),
        { "calathea_orbifolia_01_b" },
        0.55
    ));

    // Specimen 3: compact fern.
    add_bench_specimen_pot(-2.90, 2.90, 0.125, 0.165, 0.23);

    world.add(greenhouse_load_plant_obj(
        "assets/fern_02_2k.blend/fern_02_2k.obj",
        fern_fallback,
        0.44,
        Vec3(-2.90, BENCH_TOP_Y + 0.22, 2.90),
        { "fern_02_d" }
    ));

    // Naturalistic rear planting bed.
    // The bed edge wanders instead of running straight, and the
    // planting inside is layered and irregular so it reads as a
    // curated garden border rather than a nursery row.
    auto bed_soil_texture = std::make_shared<PerlinNoiseTexture>(
        Vec3(0.108, 0.080, 0.055),
        Vec3(0.145, 0.108, 0.075),
        3.5,
        2,
        731
    );

    auto soil_bump_texture = std::make_shared<TextureTransform>(
        std::make_shared<ImageTexture>(
            "assets/textures/soil_bump.ppm",
            true,
            false,
            TextureAddressMode::Repeat
        ),
        1.0,
        1.0,
        0.0,
        0.0
    );

    auto bed_soil = std::make_shared<BumpMappedMaterial>(
        std::make_shared<Lambertian>(bed_soil_texture),
        soil_bump_texture,
        0.22
    );

    const auto add_bed_segment = [&](
        double x0,
        double x1,
        double front_z,
        double back_z
    ) {
        world.add(std::make_shared<Quad>(
            Vec3(x0, 0.012, front_z),
            Vec3(x1 - x0, 0.0, 0.0),
            Vec3(0.0, 0.0, back_z - front_z),
            bed_soil
        ));

        // Low stone curb along the wandering bed edge.
        greenhouse_box(
            world,
            Vec3(x0, 0.0, front_z - 0.075),
            Vec3(x1, 0.10, front_z + 0.02),
            stone
        );
    };

    add_bed_segment(-4.05, -2.35, -9.90, -11.00);
    add_bed_segment(-2.35, -0.65, -9.75, -11.00);
    add_bed_segment(-0.65, 1.35, -10.00, -11.00);
    add_bed_segment(1.35, 4.05, -9.80, -11.00);

    // Weathered stones scattered along the bed edge.
    const auto add_bed_stone = [&](double x, double z, double radius) {
        world.add(std::make_shared<Sphere>(
            Vec3(x, radius * 0.55, z),
            radius,
            stone
        ));
    };

    add_bed_stone(-2.85, -6.34, 0.09);
    add_bed_stone(-2.05, -6.28, 0.07);
    add_bed_stone(-1.15, -6.24, 0.11);
    add_bed_stone(0.85, -6.44, 0.08);
    add_bed_stone(1.75, -6.30, 0.12);
    add_bed_stone(2.72, -6.26, 0.07);

    // Corner shrubs close the understory mass against the walls.
    add_shrub(
        "assets/shrub_04_2k.blend/shrub_04_2k.obj",
        "shrub_04_b_LOD0",
        -3.10,
        -6.70,
        0.60
    );

    add_shrub(
        "assets/shrub_04_2k.blend/shrub_04_2k.obj",
        "shrub_04_a_LOD0",
        3.05,
        -6.75,
        0.62
    );

    // Low ferns knit the rear-bed shrubs together at ground level.
    const auto add_bed_fern = [&](double x, double z, double height) {
        world.add(greenhouse_load_plant_obj(
            "assets/fern_02_2k.blend/fern_02_2k.obj",
            fern_fallback,
            height,
            Vec3(x, 0.02, z),
            { greenhouse_fern_variant(x, z) }
        ));
    };

    add_bed_fern(-3.15, -6.90, 0.55);
    add_bed_fern(-1.55, -6.65, 0.50);
    add_bed_fern(0.42, -6.95, 0.52);
    add_bed_fern(3.02, -6.55, 0.48);

    // A second pair of calatheas softens the bed front.
    add_calathea(-2.85, -5.55, 0.02);
    add_calathea(2.75, -5.90, 0.02);

    // Interior water features and stone dressing.
    // Water is a closed dielectric volume so refraction, Fresnel
    // reflections and absorption all behave like real water. The
    // absorption is strong enough that the deep centre (about 45 cm
    // of round-trip path) falls to a dark teal while the shallow
    // margins stay nearly clear -- the classic pond depth gradient.
    auto water_surface = std::make_shared<Dielectric>(
        1.33,
        Vec3(0.90, 0.97, 0.94),
        Vec3(2.40, 0.72, 0.42)
    );

    // The open pond gets wind-ruffled water: two slow swells plus
    // four chop waves perturb the surface normal, so reflections and
    // refractions break up like a real pond. The slope budget is
    // deliberately moderate: steeper chop tilts too many normals
    // into grazing incidence, where Fresnel spikes and the bright
    // sky behind the roof glass turns the surface into clamped
    // white patches instead of a dark mirror with sparse glints.
    // The cistern and trough keep still water on purpose.
    std::vector<RippledWaterMaterial::Wave> pond_waves = {
        {Vec3(1.0, 0.0, 0.30), 0.90, 0.034, 0.8},
        {Vec3(-0.55, 0.0, 0.90), 0.55, 0.022, 2.1},
        {Vec3(0.95, 0.0, -0.55), 0.34, 0.014, 4.2},
        {Vec3(-0.30, 0.0, -1.0), 0.21, 0.0070, 1.3},
        {Vec3(1.0, 0.0, 0.10), 0.13, 0.0036, 5.4},
        {Vec3(-0.80, 0.0, 0.60), 0.085, 0.0022, 3.0},
        {Vec3(0.65, 0.0, 0.76), 0.062, 0.0016, 1.9},
        {Vec3(-0.92, 0.0, -0.39), 0.048, 0.0011, 4.8}
    };

    auto pond_water = std::make_shared<RippledWaterMaterial>(
        water_surface,
        pond_waves,
        2.0
    );

    // Wet granite for the pond kerb: much darker than the dry bed
    // stone. Sunlit kerb tops used to blow out to white while shaded
    // ones fell to black, reading as a black-and-white band around
    // the waterline; darker, slightly glossier stone keeps both in
    // range and reads as wet rock at the water's edge. Three tones
    // picked per stone keep the rim from reading as one extruded
    // cobble band.
    auto pond_kerb = std::make_shared<BumpMappedMaterial>(
        std::make_shared<PrincipledBSDF>(
            Vec3(0.155, 0.150, 0.140),
            0.0,
            0.55
        ),
        stone_bump_texture,
        0.3
    );

    auto pond_kerb_b = std::make_shared<BumpMappedMaterial>(
        std::make_shared<PrincipledBSDF>(
            Vec3(0.115, 0.108, 0.100),
            0.0,
            0.50
        ),
        stone_bump_texture,
        0.3
    );

    auto pond_kerb_c = std::make_shared<BumpMappedMaterial>(
        std::make_shared<PrincipledBSDF>(
            Vec3(0.205, 0.200, 0.190),
            0.0,
            0.60
        ),
        stone_bump_texture,
        0.3
    );

    // Pond levels: the water surface sits just below the surrounding
    // bed soil (y = 0.012) so the pond reads as dug into the bed,
    // with the floor low enough for the absorption tint to build a
    // depth gradient from the clear margins to the dark center.
    constexpr double POND_WATER_TOP = -0.005;
    constexpr double POND_WATER_BOTTOM = -0.220;
    constexpr double POND_SOIL_TOP = 0.013;
    constexpr double POND_FLOOR_Y = -0.228;

    // Pond basin: dark silt with strong lighter sand patches. The
    // patchiness has to survive the water tint, so the contrast is
    // much higher than a dry bed would need.
    auto basin_floor = std::make_shared<Lambertian>(
        std::make_shared<PerlinNoiseTexture>(
            Vec3(0.030, 0.028, 0.024),
            Vec3(0.200, 0.175, 0.135),
            2.5,
            3,
            4171
        )
    );

    // Shallow shelf: lighter sandy sediment ringing the basin just
    // under the waterline, so the margins show the bottom through a
    // few centimetres of clear water while the centre drops away.
    auto shelf_sediment = std::make_shared<Lambertian>(
        std::make_shared<PerlinNoiseTexture>(
            Vec3(0.048, 0.043, 0.036),
            Vec3(0.160, 0.140, 0.108),
            3.0,
            2,
            4297
        )
    );

    auto rock_fallback = std::make_shared<PrincipledBSDF>(
        Vec3(0.28, 0.27, 0.25),
        0.0,
        0.78
    );

    auto moss_fallback = std::make_shared<PrincipledBSDF>(
        Vec3(0.10, 0.18, 0.05),
        0.0,
        0.85
    );

    // Rectangular trough tucked into the front-right corner.
    greenhouse_add_stone_trough(
        world,
        3.128,
        2.32,
        4.048,
        3.32,
        stone,
        water_surface,
        basin_floor
    );

    // Mossy boulders from the imported rock set.
    const auto add_rock = [&](
        const std::string& rock_name,
        double x,
        double z,
        double width,
        double base_y
    ) {
        world.add(greenhouse_load_plant_obj(
            "assets/rock_moss_set_01_2k.blend/rock_moss_set_01_2k.obj",
            rock_fallback,
            0.0,
            Vec3(x, base_y, z),
            { rock_name },
            width
        ));
    };

    add_rock("rock_moss_set_01_rock03", -1.10, 2.45, 0.50, 0.0);
    add_rock("rock_moss_set_01_rock01", 2.30, 3.10, 0.55, 0.0);
    add_rock("rock_moss_set_01_rock02", -2.85, -6.80, 0.45, 0.02);
    add_rock("rock_moss_set_01_rock04", 0.95, -6.90, 0.55, 0.02);
    add_rock("rock_moss_set_01_rock05", 2.60, -6.72, 0.42, 0.02);
    add_rock("rock_moss_set_01_rock06", 3.10, -2.30, 0.45, 0.0);

    // Moss tufts layer the bed, wall bases and stone edges.
    const auto add_moss = [&](
        const std::string& clump_name,
        double x,
        double y,
        double z,
        double size
    ) {
        world.add(greenhouse_load_plant_obj(
            "assets/moss_01_2k.blend/moss_01_2k.obj",
            moss_fallback,
            size,
            Vec3(x, y, z),
            { clump_name },
            0.0,
            greenhouse_plant_tint(x, z, size)
        ));
    };

    // Around the cistern.

    // At the pachira base.
    add_moss("moss_01_d_LOD0", -0.45, 0.02, -5.80, 0.08);
    add_moss("moss_01_g_LOD0", 0.50, 0.02, -5.65, 0.07);

    // Rear bed ground layer.
    add_moss("moss_01_f_LOD0", -2.55, 0.02, -6.90, 0.09);
    add_moss("moss_01_h_LOD0", -1.55, 0.02, -7.05, 0.08);
    add_moss("moss_01_i_LOD0", -0.55, 0.02, -6.85, 0.075);
    add_moss("moss_01_g_LOD0", 1.45, 0.02, -6.95, 0.085);
    add_moss("moss_01_j_LOD0", 2.10, 0.02, -6.80, 0.08);
    add_moss("moss_01_i_LOD0", 2.95, 0.02, -7.00, 0.09);

    // Along the side wall bases.
    add_moss("moss_01_a_LOD0", -3.30, 0.005, -2.20, 0.075);
    add_moss("moss_01_f_LOD0", 3.30, 0.005, -4.30, 0.075);

    // Beside the trough.

    // Layered planting pass: the imported shrub 01 variants knit
    // the bed into a deep understory, and periwinkle accents
    // edge the walkway.
    auto periwinkle_fallback = std::make_shared<PrincipledBSDF>(
        Vec3(0.30, 0.20, 0.30),
        0.0,
        0.60
    );

    const auto add_shrub01 = [&](
        const std::string& variant,
        double x,
        double z,
        double height,
        double base_y
    ) {
        world.add(greenhouse_load_plant_obj(
            "assets/shrub_01_2k.blend/shrub_01_2k.obj",
            shrub_fallback,
            height,
            Vec3(x, base_y, z),
            { "shrub_01_" + variant + "_LOD0" },
            0.0,
            greenhouse_plant_tint(x, z, 13.0)
        ));
    };

    const auto add_shrub02 = [&](
        const std::string& variant,
        double x,
        double z,
        double height,
        double base_y
    ) {
        world.add(greenhouse_load_plant_obj(
            "assets/shrub_02_2k.blend/shrub_02_2k.obj",
            shrub_fallback,
            height,
            Vec3(x, base_y, z),
            { "shrub_02_" + variant + "_LOD0" },
            0.0,
            greenhouse_plant_tint(x, z, 17.0)
        ));
    };

    const auto add_shrub04 = [&](
        const std::string& variant,
        double x,
        double z,
        double height
    ) {
        world.add(greenhouse_load_plant_obj(
            "assets/shrub_04_2k.blend/shrub_04_2k.obj",
            shrub_fallback,
            height,
            Vec3(x, 0.0, z),
            { "shrub_04_" + variant + "_LOD0" }
        ));
    };

    const auto add_nettle = [&](
        const std::string& variant,
        double x,
        double z,
        double height,
        double base_y
    ) {
        world.add(greenhouse_load_plant_obj(
            "assets/nettle_plant_2k.blend/nettle_plant_2k.obj",
            shrub_fallback,
            height,
            Vec3(x, base_y, z),
            { "nettle_plant_" + variant + "_LOD0" },
            0.0,
            greenhouse_plant_tint(x, z, 23.0)
        ));
    };

    // Weeds stay rare and small: a few tufts gather at the boulder
    // group and pond margin the way they would in a real potting
    // yard -- scattered widely they read as unkempt.
    const auto add_weed = [&](
        const std::string& variant,
        double x,
        double z,
        double height,
        double base_y
    ) {
        world.add(greenhouse_load_plant_obj(
            "assets/weed_plant_02_2k.blend/weed_plant_02_2k.obj",
            shrub_fallback,
            height,
            Vec3(x, base_y, z),
            { "weed_plant_02_" + variant + "_LOD0" },
            0.0,
            greenhouse_plant_tint(x, z, 29.0)
        ));
    };

    add_weed("c", -1.75, -1.70, 0.24, 0.02);
    add_weed("a", -2.10, -2.60, 0.22, 0.02);
    add_weed("b", -1.30, -2.20, 0.20, 0.02);
    add_weed("d", -3.05, -0.85, 0.22, 0.02);
    add_weed("e", 1.70, -1.55, 0.22, 0.02);
    add_weed("b", -0.60, -6.50, 0.20, 0.02);
    add_weed("d", 2.00, -6.45, 0.22, 0.02);

    const auto add_periwinkle = [&](
        const std::string& variant,
        double x,
        double z,
        double height,
        double base_y
    ) {
        world.add(greenhouse_load_plant_obj(
            "assets/periwinkle_plant_2k.blend/"
            "periwinkle_plant_2k.obj",
            periwinkle_fallback,
            height,
            Vec3(x, base_y, z),
            { "periwinkle_plant_" + variant + "_LOD0" },
            0.0,
            greenhouse_plant_tint(x, z, 31.0)
        ));
    };

    // Rear understory, filled between the established shrubs.
    add_shrub01("b", 0.00, -6.88, 0.70, 0.02);
    add_shrub01("c", -1.68, -7.12, 0.75, 0.02);
    add_shrub01("d", 1.70, -7.02, 0.80, 0.02);
    add_shrub01("a", 2.85, -7.05, 0.72, 0.02);
    add_shrub01("i", 1.78, -7.22, 0.50, 0.02);

    // Side wall bases: low shrubs rise over the moss layer.
    add_shrub01("f", -3.12, -3.80, 0.62, 0.005);
    add_shrub01("g", 3.15, 1.10, 0.70, 0.005);

    // Periwinkle border along the walkway edges. The pond-side
    // plants stand in the planting margin between the basin and the
    // bed curb (one previously sat on the curb itself) and companion
    // clusters knit the flowers into the bed instead of leaving
    // isolated dots on the gravel.
    add_periwinkle("01", 1.02, 2.30, 0.44, 0.005);
    add_periwinkle("03", 1.08, 0.55, 0.40, 0.005);
    add_periwinkle("05", 1.05, -1.65, 0.38, 0.005);
    add_periwinkle("06", -1.06, -3.35, 0.42, 0.005);
    add_periwinkle("02", -1.20, -6.70, 0.42, 0.02);
    add_periwinkle("03", 2.10, -6.72, 0.40, 0.02);
    add_periwinkle("03", -1.24, 0.58, 0.30, 0.005);
    add_periwinkle("05", -1.22, -0.14, 0.28, 0.005);

    // Two flowering pots on the bench lower shelf.
    greenhouse_add_tapered_pot(
        world,
        -3.24,
        2.00,
        0.075,
        0.105,
        0.16,
        terracotta,
        0.185
    );

    greenhouse_add_tapered_pot(
        world,
        -2.79,
        2.62,
        0.075,
        0.105,
        0.16,
        terracotta,
        0.185
    );

    world.add(std::make_shared<Quad>(
        Vec3(-3.14, 0.333, 2.10),
        Vec3(-0.20, 0.0, 0.0),
        Vec3(0.0, 0.0, -0.20),
        dark_planting_soil
    ));

    world.add(std::make_shared<Quad>(
        Vec3(-2.69, 0.333, 2.72),
        Vec3(-0.20, 0.0, 0.0),
        Vec3(0.0, 0.0, -0.20),
        dark_planting_soil
    ));

    add_periwinkle("05", -3.24, 2.00, 0.20, 0.333);
    add_periwinkle("06", -2.79, 2.62, 0.18, 0.333);

    // Tropical ground layer: continuous planted beds run along both
    // walls from the rear border up to the entrance corners, so the
    // house reads as jungle growth instead of arranged pots.
    // Segments overlapped by the pond pass with_soil = false: their
    // soil comes from the excavated pond ring instead.
    const auto add_side_bed_segment = [&](
        double z0,
        double z1,
        double walkway_edge,
        int side,
        bool with_curb,
        bool with_soil,
        const std::shared_ptr<const Material>& curb_material
    ) {
        const double soil_inner = side * walkway_edge;
        const double soil_outer = side * 4.02;

        if (with_soil) {
            world.add(std::make_shared<Quad>(
                Vec3(soil_inner, 0.012, z1),
                Vec3(soil_outer - soil_inner, 0.0, 0.0),
                Vec3(0.0, 0.0, z0 - z1),
                bed_soil
            ));
        }

        if (with_curb) {
            greenhouse_box(
                world,
                Vec3(
                    soil_inner - side * 0.045,
                    0.0,
                    z0
                ),
                Vec3(
                    soil_inner + side * 0.045,
                    0.10,
                    z1
                ),
                curb_material
            );
        }
    };

    // Left wall beds (the display bench backs onto the last strip).
    // The two segments the pond overlaps keep their curbs (in the
    // darker wet-stone material) but their soil is cut away.
    add_side_bed_segment(-9.95, -8.05, 1.10, -1, true, true, stone);
    add_side_bed_segment(-8.05, -6.45, 1.10, -1, true, true, stone);
    add_side_bed_segment(-6.45, -4.45, 1.10, -1, true, true, stone);
    add_side_bed_segment(-4.45, -2.45, 1.04, -1, true, true, stone);
    add_side_bed_segment(
        -2.45, -0.45, 1.12, -1, true, false, pond_kerb);
    add_side_bed_segment(
        -0.45, 1.25, 1.06, -1, true, false, pond_kerb);
    add_side_bed_segment(1.25, 3.50, 2.47, -1, false, true, stone);

    // Right wall beds (the water trough sits inside the bed).
    add_side_bed_segment(-9.95, -8.05, 1.10, 1, true, true, stone);
    add_side_bed_segment(-8.05, -6.45, 1.08, 1, true, true, stone);
    add_side_bed_segment(-6.45, -4.45, 1.10, 1, true, true, stone);
    add_side_bed_segment(-4.45, -2.45, 1.16, 1, true, true, stone);
    add_side_bed_segment(-2.45, -0.45, 1.06, 1, true, true, stone);
    add_side_bed_segment(-0.45, 1.55, 1.10, 1, true, true, stone);
    add_side_bed_segment(1.55, 3.45, 1.04, 1, true, true, stone);

    // Artificial pond: an irregular man-made lake dug into the left
    // bed, ringed with stone and dotted with lily pads. The basin
    // sits slightly back from the walkway so the whole water surface
    // reads from the entrance view.
    constexpr double POND_SCALE = 1.18;

    // Sixteen lobes with strong radius variation: the basin reads
    // as an irregular dug lake rather than a stamped circle. The
    // three lobes nearest the walkway (indices 15, 0 and 1) are
    // pulled in so the basin stays inside the bed with a planting
    // margin in front of the bed curb; previously the water ran
    // under the curb and the surface was clipped to a straight
    // line. The lobes pointing up- and down-bed (indices 5, 11 and
    // 12) are trimmed so the excavated hole stays inside the bed
    // outline for the soil ring to close around it.
    const std::vector<double> pond_base_radii = {
        0.62, 0.80, 0.90, 0.70, 0.95, 1.05, 1.40, 1.24,
        1.05, 0.80, 0.95, 1.05, 0.97, 0.82, 0.95, 0.68
    };

    std::vector<double> pond_radii;
    pond_radii.reserve(pond_base_radii.size());

    for (double radius : pond_base_radii) {
        pond_radii.push_back(radius * POND_SCALE);
    }

    const double pond_center_x = -2.10;
    const double pond_center_z = 0.00;

    const auto pond_offset = [&pond_radii](double delta) {
        std::vector<double> result;
        result.reserve(pond_radii.size());

        for (double radius : pond_radii) {
            result.push_back(radius + delta);
        }

        return result;
    };

    // Individual kerb stones set around the waterline instead of a
    // continuous band: size and spacing jitter makes the rim read
    // as pieced stone edging. The stones are low and half sunk so
    // they bridge the soil-to-water step naturally.
    const int kerb_count = 42;

    const auto pond_radius_at = [&](double angle) {
        const double two_pi = 2.0 * math_utils::PI;

        const double a = angle
            - std::floor(angle / two_pi) * two_pi;

        const double step = two_pi
            / static_cast<double>(pond_radii.size());

        const int k = static_cast<int>(a / step)
            % static_cast<int>(pond_radii.size());

        const double t = (a - static_cast<double>(k) * step)
            / step;

        return pond_radii[k] * (1.0 - t)
            + pond_radii[(k + 1) % pond_radii.size()] * t;
    };

    for (int i = 0; i < kerb_count; ++i) {
        const double jitter_value = std::sin(
            (i + 7) * 12.9898 + 3.3
        ) * 43758.5453;

        const double fraction =
            jitter_value - std::floor(jitter_value);

        const double angle =
            (2.0 * math_utils::PI)
            * (static_cast<double>(i) + (fraction - 0.5) * 0.6)
            / static_cast<double>(kerb_count);

        const double ring_radius =
            pond_radius_at(angle)
            + (0.065 + 0.105 * fraction);

        const double stone_radius =
            0.110 + 0.085 * fraction;

        const double stone_height =
            0.038 + 0.028 * fraction;

        // Pieced-stone variety: three wet-granite tones picked by
        // the same jitter that sizes the stone.
        const std::shared_ptr<const Material>& kerb_material =
            fraction < 0.40 ? pond_kerb
                : (fraction < 0.75 ? pond_kerb_b : pond_kerb_c);

        greenhouse_add_octagon_prism(
            world,
            pond_center_x + std::cos(angle) * ring_radius,
            -0.020,
            stone_height,
            pond_center_z + std::sin(angle) * ring_radius,
            stone_radius,
            kerb_material
        );
    }

    // Deep basin floor: dark silt well below the waterline, so the
    // absorption tint builds a depth gradient across the pond.
    greenhouse_add_polygon_disc(
        world,
        pond_center_x,
        POND_FLOOR_Y,
        pond_center_z,
        pond_offset(0.026 * POND_SCALE),
        basin_floor
    );

    // Shallow margins: a sediment shelf ringing the basin just under
    // the waterline. Its inner wall is the drop-off into the deep
    // centre; seen through the clear margins it gives the pond its
    // near-shore / deep-water structure.
    greenhouse_add_polygon_ring(
        world,
        pond_center_x,
        pond_center_z,
        POND_FLOOR_Y,
        -0.045,
        pond_offset(-0.30 * POND_SCALE),
        pond_offset(0.010 * POND_SCALE),
        shelf_sediment
    );

    // Half-submerged pebbles breaking the surface near the rim:
    // small, but they give the waterline scale and sparkle.
    world.add(std::make_shared<Sphere>(
        Vec3(-1.46, -0.030, 0.45), 0.045, stone));
    world.add(std::make_shared<Sphere>(
        Vec3(-1.69, -0.034, 0.59), 0.040, pond_kerb_b));
    world.add(std::make_shared<Sphere>(
        Vec3(-2.96, -0.038, -0.31), 0.050, stone));
    world.add(std::make_shared<Sphere>(
        Vec3(-3.21, -0.036, 0.30), 0.044, pond_kerb));

    // Bed soil with the pond excavated out of it: replaces the soil
    // quads of the two overlapping bed segments, so the shaft walls
    // and liner are real geometry instead of the water slab simply
    // resting on the surface. The hole sits just outside the liner.
    const std::vector<Vec3> pond_bed_outline = {
        Vec3(-4.02, 0.0, 1.25),
        Vec3(-1.06, 0.0, 1.25),
        Vec3(-1.06, 0.0, -0.45),
        Vec3(-1.12, 0.0, -0.45),
        Vec3(-1.12, 0.0, -2.45),
        Vec3(-4.02, 0.0, -2.45)
    };

    greenhouse_add_soil_ring_with_hole(
        world,
        pond_center_x,
        pond_center_z,
        pond_radii,
        0.024 * POND_SCALE,
        pond_bed_outline,
        POND_SOIL_TOP,
        0.002,
        bed_soil
    );

    // Dark liner: runs from below the basin floor up past the soil
    // level, so the waterline gets a wet dark band and the submerged
    // shaft wall reads through the clear margins.
    auto pond_liner = std::make_shared<Lambertian>(
        Vec3(0.028, 0.026, 0.024)
    );

    greenhouse_add_polygon_ring(
        world,
        pond_center_x,
        pond_center_z,
        POND_WATER_BOTTOM - 0.005,
        0.012,
        pond_offset(0.002 * POND_SCALE),
        pond_offset(0.020 * POND_SCALE),
        pond_liner
    );

    // Closed water body: refraction, Fresnel reflections and
    // absorption all behave like real water. The surface sits just
    // below the soil level.
    greenhouse_add_polygon_prism(
        world,
        pond_center_x,
        pond_center_z,
        POND_WATER_BOTTOM,
        POND_WATER_TOP,
        pond_radii,
        pond_water
    );

    // Rocks in and around the water: imported irregular stones in a
    // wet dark granite, based low in the basin so some sit fully
    // submerged and some break the surface at the new waterline.
    auto pond_rock_fallback = std::make_shared<PrincipledBSDF>(
        Vec3(0.155, 0.165, 0.155),
        0.0,
        0.30
    );

    const auto add_pond_rock = [&](
        const std::string& rock_name,
        double x,
        double z,
        double width,
        double base_y
    ) {
        world.add(greenhouse_load_plant_obj(
            "assets/rock_moss_set_01_2k.blend/rock_moss_set_01_2k.obj",
            pond_rock_fallback,
            0.0,
            Vec3(x, base_y, z),
            { rock_name },
            width,
            Vec3(1.0, 1.0, 1.0),
            -0.30
        ));
    };

    // Boulder island: the imported lichen boulder stands in the
    // pond itself, based below the waterline, with smaller wet
    // rocks around it.
    world.add(greenhouse_load_plant_obj(
        "assets/boulder_01_2k.blend/boulder_01_2k.obj",
        pond_rock_fallback,
        0.0,
        Vec3(-2.95, -0.14, -0.40),
        { "boulder_01_LOD0" },
        0.75,
        Vec3(1.0, 1.0, 1.0),
        -0.30
    ));

    add_pond_rock("rock_moss_set_01_rock02", -1.48, -0.18, 0.24, -0.140);
    add_pond_rock("rock_moss_set_01_rock04", -1.55, 0.10, 0.22, -0.150);
    add_pond_rock("rock_moss_set_01_rock03", -2.24, 0.38, 0.17, -0.170);
    add_pond_rock("rock_moss_set_01_rock05", -3.15, 0.42, 0.20, -0.150);
    add_pond_rock("rock_moss_set_01_rock06", -1.92, -0.62, 0.15, -0.160);
    add_pond_rock("rock_moss_set_01_rock01", -2.42, -0.10, 0.13, -0.170);

    // Lily pads float on the pond surface: a generated radial-vein
    // diffuse texture whose luminance also drives a bump map, so the
    // veins and domed centre shade like a real leaf surface.
    // Synthesised vein texture (scripts/make_lily_pad_textures.py):
    // radial primary/secondary veins, mottling and speckles in the
    // albedo; veins, rim roll and centre dome in the height map.
    auto lily_pad_texture = std::make_shared<ImageTexture>(
        "assets/textures/lily_pad_vein.ppm",
        true,
        false,
        TextureAddressMode::Repeat
    );

    auto lily_pad_height = std::make_shared<ImageTexture>(
        "assets/textures/lily_pad_vein_height.ppm",
        true,
        false,
        TextureAddressMode::Repeat
    );

    auto lily_pad = std::make_shared<BumpMappedMaterial>(
        std::make_shared<Lambertian>(lily_pad_texture),
        lily_pad_height,
        0.15
    );

    const auto add_lily_pad = [&](double x, double z, double radius) {
        // Multi-layer: waxy clearcoat over the bumped leaf surface.
        // Three leaf greens crossed with the house plant tint keep
        // the colonies from reading as one clone.
        static const std::array<Vec3, 3> pad_tints = {
            Vec3(1.00, 0.95, 0.88),
            Vec3(0.84, 0.92, 0.86),
            Vec3(1.06, 1.03, 0.90)
        };

        const int pad_seed = static_cast<int>(
            std::lround((x + 7.0) * 53.0 + (z + 11.0) * 29.0));

        auto pad_material = std::make_shared<TintedMaterial>(
            std::make_shared<ClearcoatMaterial>(
                lily_pad,
                1.35,
                0.32
            ),
            pad_tints[std::abs(pad_seed) % 3]
                * greenhouse_plant_tint(x, z, 47.0)
        );

        greenhouse_add_lily_pad(
            world,
            x,
            POND_WATER_TOP + 0.001,
            z,
            radius,
            pad_material,
            pad_seed
        );
    };

    // Pads cluster into colonies with a size hierarchy -- broad
    // established leaves, mid-size followers and small young pads
    // filling the gaps -- with open water kept between clusters.
    add_lily_pad(-2.72, 0.30, 0.23);
    add_lily_pad(-2.95, 0.05, 0.13);
    add_lily_pad(-2.55, 0.08, 0.11);
    add_lily_pad(-3.10, 0.30, 0.12);
    add_lily_pad(-2.30, 0.62, 0.15);
    add_lily_pad(-2.05, 0.40, 0.26);
    add_lily_pad(-1.80, 0.55, 0.11);
    add_lily_pad(-2.25, 0.18, 0.13);
    add_lily_pad(-1.55, 0.28, 0.13);
    add_lily_pad(-1.75, 0.12, 0.16);
    add_lily_pad(-2.15, -0.30, 0.24);
    add_lily_pad(-1.85, -0.48, 0.12);
    add_lily_pad(-2.45, -0.55, 0.13);
    add_lily_pad(-2.60, -0.28, 0.11);
    add_lily_pad(-2.75, -0.80, 0.13);
    add_lily_pad(-3.05, -0.55, 0.10);
    add_lily_pad(-2.85, -0.30, 0.11);
    add_lily_pad(-1.62, -0.05, 0.10);

    // Pond-side emergent vegetation: imported nettles from the
    // recorded asset set stand in for the reeds -- real textured
    // models beat the procedural blades.

    // Three lotus flowers and two buds: rosettes of mottled pale
    // petals with a warm centre, standing on the largest pads. The
    // petals use a noise-mottled albedo -- flat white blew out in
    // the sun and read as paper -- the inner ring cups low around
    // the core instead of towering over it, and every bloom leans
    // on its own axis so no two read as clones.
    auto flower_core = std::make_shared<PrincipledBSDF>(
        Vec3(0.85, 0.62, 0.18),
        0.0,
        0.55
    );

    auto petal_outer = std::make_shared<Lambertian>(
        std::make_shared<PerlinNoiseTexture>(
            Vec3(0.800, 0.600, 0.760),
            Vec3(0.910, 0.845, 0.885),
            26.0,
            2,
            9121
        )
    );

    auto petal_inner = std::make_shared<Lambertian>(
        std::make_shared<PerlinNoiseTexture>(
            Vec3(0.860, 0.800, 0.840),
            Vec3(0.930, 0.900, 0.920),
            34.0,
            2,
            9137
        )
    );

    auto flower_stem = std::make_shared<PrincipledBSDF>(
        Vec3(0.13, 0.28, 0.09),
        0.0,
        0.55
    );

    const auto add_lily_flower = [&](double x, double z, int seed) {
        const auto variation = [&](int index) {
            const double value = std::sin(
                seed * 12.9898 + index * 37.719
            ) * 43758.5453;

            return value - std::floor(value);
        };

        // Each bloom leans on its own axis: the rosette plane tips
        // so the flowers do not all stand bolt upright.
        const double lean_x = 0.030 * (variation(10) - 0.5);
        const double lean_z = 0.030 * (variation(11) - 0.5);

        const double bloom_base = POND_WATER_TOP + 0.055;

        // The bloom rises on a stem out of the water.
        greenhouse_add_octagon_prism(
            world,
            x,
            POND_WATER_TOP - 0.025,
            bloom_base,
            z,
            0.0085,
            flower_stem
        );

        // Outer ring: eight pinker petals spread with gaps so water
        // shows between them instead of a solid white mass.
        for (int i = 0; i < 8; ++i) {
            const double angle =
                (2.0 * math_utils::PI)
                * (static_cast<double>(i) + 0.4 * variation(i)) / 8.0;

            const double reach =
                0.058 + 0.018 * variation(20 + i);

            greenhouse_add_petal(
                world,
                Vec3(x, bloom_base, z),
                Vec3(
                    lean_x + reach * std::cos(angle),
                    0.020 + 0.018 * variation(30 + i),
                    lean_z + reach * std::sin(angle)
                ),
                0.026,
                12.0,
                0.018,
                petal_outer
            );
        }

        // Inner ring: five whiter petals cupping upward around the
        // core, their tips just above the centre.
        for (int i = 0; i < 5; ++i) {
            const double fraction = variation(40 + i);

            const double angle =
                (2.0 * math_utils::PI)
                * (static_cast<double>(i) + 0.5) / 5.0
                + 0.3 * fraction;

            greenhouse_add_petal(
                world,
                Vec3(x, bloom_base + 0.008, z),
                Vec3(
                    lean_x * 0.5 + 0.022 * std::cos(angle),
                    0.030 + 0.010 * fraction,
                    lean_z * 0.5 + 0.022 * std::sin(angle)
                ),
                0.022,
                16.0,
                0.012,
                petal_inner
            );
        }

        // Stamens: a ring of golden filaments around the core, so
        // the centre reads as a flower rather than a bare ball.
        for (int i = 0; i < 6; ++i) {
            const double fraction = variation(50 + i);

            const double angle =
                (2.0 * math_utils::PI)
                * (static_cast<double>(i) + 0.3 * fraction) / 6.0;

            greenhouse_add_petal(
                world,
                Vec3(x, bloom_base + 0.020, z),
                Vec3(
                    lean_x * 0.25 + 0.016 * std::cos(angle),
                    0.026 + 0.008 * fraction,
                    lean_z * 0.25 + 0.016 * std::sin(angle)
                ),
                0.007,
                5.0,
                0.004,
                flower_core
            );
        }

        world.add(std::make_shared<Sphere>(
            Vec3(
                x + lean_x * 0.6,
                bloom_base + 0.034,
                z + lean_z * 0.6
            ),
            0.010,
            flower_core
        ));
    };

    const auto add_lily_bud = [&](double x, double z, int seed) {
        const auto variation = [&](int index) {
            const double value = std::sin(
                seed * 12.9898 + index * 37.719
            ) * 43758.5453;

            return value - std::floor(value);
        };

        const double lean_x = 0.045 * (variation(10) - 0.5);
        const double lean_z = 0.045 * (variation(11) - 0.5);

        const double bud_base = POND_WATER_TOP + 0.038;

        greenhouse_add_octagon_prism(
            world,
            x,
            POND_WATER_TOP - 0.025,
            bud_base,
            z,
            0.0075,
            flower_stem
        );

        // Two vertical petals wrapped into a closed bud, tipping
        // with the stem lean.
        for (int i = 0; i < 2; ++i) {
            const double angle =
                (i == 0) ? 0.0 : math_utils::PI * 0.9;

            greenhouse_add_petal(
                world,
                Vec3(x, bud_base, z),
                Vec3(
                    lean_x + 0.016 * std::cos(angle),
                    0.058,
                    lean_z + 0.016 * std::sin(angle)
                ),
                0.020,
                22.0,
                0.006,
                petal_outer
            );
        }

        world.add(std::make_shared<Sphere>(
            Vec3(
                x + lean_x * 0.7,
                bud_base + 0.052,
                z + lean_z * 0.7
            ),
            0.008,
            flower_core
        ));
    };

    add_lily_flower(-2.05, 0.40, 71);
    add_lily_flower(-2.15, -0.30, 83);
    add_lily_flower(-1.75, 0.12, 97);

    add_lily_bud(-2.72, 0.30, 113);
    add_lily_bud(-1.85, -0.48, 127);

    // Pond-side emergent vegetation: tall nettles ring the
    // margins, moisture-loving plants gathered at the water the
    // way a real planted pond grows in.
    add_nettle("tall_a", -3.32, -1.30, 0.95, 0.02);
    add_nettle("tall_b", -0.85, -1.12, 1.05, 0.02);
    add_nettle("tall_a", -1.02, 1.22, 0.90, 0.02);


    // Bed-edge transition: moss ribbons and small stone clusters
    // mark where dense planting relaxes into open soil, so the
    // bare patches read as tended ground instead of gaps.
    add_moss("moss_01_f_LOD0", 1.32, 0.02, 2.55, 0.075);
    add_moss("moss_01_g_LOD0", 1.30, 0.02, 1.35, 0.07);
    add_moss("moss_01_a_LOD0", 1.35, 0.02, -0.85, 0.07);
    add_moss("moss_01_c_LOD0", 1.30, 0.02, -2.20, 0.075);
    add_moss("moss_01_b_LOD0", -1.32, 0.02, 1.35, 0.07);
    add_moss("moss_01_d_LOD0", -1.35, 0.02, -1.05, 0.07);
    add_moss("moss_01_e_LOD0", -1.30, 0.02, -2.30, 0.07);
    add_moss("moss_01_h_LOD0", -1.90, 0.02, -5.55, 0.07);
    add_moss("moss_01_i_LOD0", 0.30, 0.02, -5.60, 0.07);
    add_moss("moss_01_j_LOD0", 1.60, 0.02, -5.50, 0.07);

    add_bed_stone(1.90, 2.50, 0.06);
    add_bed_stone(2.15, 2.20, 0.05);
    add_bed_stone(1.75, 1.70, 0.055);
    add_bed_stone(-1.60, 1.80, 0.06);
    add_bed_stone(-1.50, 2.30, 0.05);
    add_bed_stone(0.90, -5.40, 0.06);
    add_bed_stone(-1.10, -5.50, 0.05);

    // Front-right bed: the strip nearest the camera reads sparse
    // against the walkway, so it carries its own light planting
    // in the open stretch between the monstera planter and the
    // trough.
    add_shrub02("c", 1.55, 2.75, 0.70, 0.02);
    add_nettle("medium_b", 1.75, 1.05, 0.50, 0.02);

    // Right bed infill: the open stretches between the statue and
    // the rear border carry a mid layer of shrubs so the soil
    // reads as planted, with the tall accents kept sparse.
    add_shrub02("b", 1.80, -0.90, 0.85, 0.02);
    add_shrub02("d", 2.55, -1.40, 0.90, 0.02);
    add_nettle("medium_b", 2.60, 0.60, 0.60, 0.02);
    add_nettle("medium_a", 1.65, 0.25, 0.55, 0.02);

    // Specular sun: a small emissive disc far along the key light's
    // direction, outside the glazing. The point light carries the
    // diffuse sun through next-event estimation, but specular
    // reflections had nothing bright to reflect, so the water
    // features read as dead matte slabs. The disc gives the pond,
    // cistern and trough a real sun glint modulated by their
    // surfaces; its tiny solid angle keeps the extra diffuse energy
    // it contributes through NEE negligible.
    world.add(std::make_shared<Sphere>(
        Vec3(23.0, 20.0, 26.0),
        0.55,
        std::make_shared<DiffuseLight>(Vec3(1500.0, 1450.0, 1300.0))
    ));

    // Dispersive glass prism on the exhibition plinth: a triangular
    // crown-glass prism beside the anthurium. The strong sun through
    // the roof glazing splits into rainbow fringes on the stone.
    auto prism_material = std::make_shared<Dielectric>(
        1.55,
        Vec3(0.96, 0.96, 0.95),
        Vec3(0.0, 0.0, 0.0),
        Vec3(-0.025, 0.0, 0.025)
    );

    // A dispersive glass prism stands on the approach lawn: the
    // non-parallel faces turn the wavelength split into an angular
    // rainbow on the grass.
    // Vertex layout matches the trough water mesh: top cap first,
    // then bottom cap, so the trough's face winding carries over.
    greenhouse_add_polygon_prism(
        world,
        2.60,
        -2.35,
        0.822,
        1.10,
        {0.20, 0.20, 0.20},
        prism_material
    );

    // Rockery: large mossy boulders massed behind the far rim of
    // the pond, framed by the water from the entrance view.
    add_rock("rock_moss_set_01_rock03", -2.85, -2.15, 1.10, 0.0);
    add_rock("rock_moss_set_01_rock01", -1.60, -1.35, 0.85, 0.0);
    add_rock("rock_moss_set_01_rock05", -3.45, -2.00, 0.60, 0.0);
    add_rock("rock_moss_set_01_rock06", -3.15, -1.70, 0.45, 0.0);
    add_rock("rock_moss_set_01_rock02", -2.45, -1.85, 0.42, 0.0);
    add_rock("rock_moss_set_01_rock04", -1.95, -2.45, 0.38, 0.0);
    add_rock("rock_moss_set_01_rock05", -2.30, -2.75, 0.34, 0.0);

    add_moss("moss_01_c_LOD0", -2.80, 0.42, -2.10, 0.09);
    add_moss("moss_01_f_LOD0", -2.25, 0.30, -2.42, 0.08);

    // Left bed planting: moss rising out of the ground layer, with
    // an upright mid-story where the ferns used to stand.
    add_moss("moss_01_f_LOD0", -3.50, 0.02, 0.28, 0.08);
    add_moss("moss_01_d_LOD0", -1.35, 0.02, -1.90, 0.08);
    add_moss("moss_01_j_LOD0", -2.45, 0.02, -3.15, 0.075);
    add_moss("moss_01_g_LOD0", -1.55, 0.02, -4.40, 0.085);
    add_moss("moss_01_a_LOD0", -3.25, 0.02, -5.60, 0.075);
    add_shrub02("a", -3.15, 0.55, 0.70, 0.02);
    add_nettle("medium_b", -3.30, 0.30, 0.55, 0.02);
    add_nettle("medium_a", -3.05, 0.90, 0.55, 0.02);
    add_shrub02("b", -3.25, -2.80, 0.75, 0.02);
    add_nettle("tall_a", -2.85, -3.55, 0.90, 0.02);
    add_shrub02("c", -2.60, -4.85, 0.80, 0.02);
    add_shrub02("d", -2.55, -5.85, 0.85, 0.02);
    add_periwinkle("05", -1.15, -2.60, 0.36, 0.02);
    add_periwinkle("02", -1.30, 0.60, 0.34, 0.02);
    add_periwinkle("04", -3.45, -0.75, 0.38, 0.02);

    // Right bed planting: upright mid-story in the old fern spots.
    add_calathea(1.60, -1.20, 0.02);
    add_calathea(1.45, -4.90, 0.02);
    add_shrub01("b", 1.30, 2.10, 0.60, 0.02);
    add_shrub01("h", 2.60, -4.30, 0.70, 0.02);
    add_shrub02("a", 3.10, -1.95, 0.70, 0.02);
    add_nettle("tall_a", 3.20, 2.00, 0.90, 0.02);
    add_nettle("medium_b", 3.15, 3.30, 0.55, 0.02);
    add_shrub02("d", 3.15, -4.90, 0.80, 0.02);
    add_nettle("tall_b", 2.95, -4.10, 0.90, 0.02);
    add_shrub02("b", 3.20, -5.75, 0.75, 0.02);

    // Bed-opening accents: an anchor fern where the old anchor fern
    // stood, layered over the upright shrub beside it.
    add_ground_fern(-2.20, -5.30, 1.30, 0.02);
    add_ground_fern(2.45, -0.55, 1.20, 0.02);

    // Ground ferns: tucked into the gaps between the upright
    // accents, one layer below them.
    add_ground_fern(-2.85, 0.75, 0.60, 0.02);
    add_ground_fern(-3.42, 0.12, 0.55, 0.02);
    add_ground_fern(-3.05, -0.95, 0.70, 0.02);
    add_ground_fern(-2.62, -3.10, 0.70, 0.02);
    add_ground_fern(-3.05, -4.50, 0.75, 0.02);
    add_ground_fern(-2.30, -6.30, 0.60, 0.02);
    add_ground_fern(2.60, -2.40, 0.65, 0.02);
    add_ground_fern(3.30, -3.30, 0.70, 0.02);
    add_ground_fern(2.70, -6.30, 0.65, 0.02);
    add_ground_fern(3.30, 1.00, 0.60, 0.02);
    add_ground_fern(2.60, 0.35, 0.55, 0.02);
    add_ground_fern(2.30, 2.75, 0.70, 0.02);

    // Front-right bed: light planting in the open stretch.
    add_shrub02("c", 2.30, 2.75, 0.70, 0.02);
    add_nettle("medium_b", 1.45, 1.10, 0.50, 0.02);
    add_nettle("tall_a", 2.25, -0.20, 0.85, 0.02);
    add_shrub02("a", 1.90, -2.60, 0.65, 0.02);
    add_nettle("medium_a", -2.75, -3.35, 0.60, 0.02);
    add_nettle("medium_a", 1.25, -0.20, 0.50, 0.02);

    // Entrance corners framed with planted foliage.
    add_shrub01("i", 1.90, 3.40, 0.55, 0.02);
    add_moss("moss_01_tall_b_LOD0", -2.60, 0.02, 3.00, 0.075);
    add_moss("moss_01_i_LOD0", -3.30, 0.02, 1.60, 0.08);

    // Jungle packing pass: clumps overlap their neighbours so the
    // beds read as one continuous canopy instead of single plants.
    // Upright shrub 01 variants only -- the b/c/d/e/f variants of
    // this asset are fern-morphology and read as floating rosettes.
    add_shrub01("a", -2.90, -2.20, 0.75, 0.02);
    add_shrub01("h", -1.40, -1.60, 0.70, 0.005);
    add_shrub01("i", -1.35, -3.30, 0.72, 0.02);
    add_shrub01("h", 3.15, -3.30, 0.75, 0.02);
    add_calathea(-2.20, -4.40, 0.02);
    add_calathea(2.30, -5.60, 0.02);
    add_shrub(
        "assets/shrub_03_2k.blend/shrub_03_2k.obj",
        "shrub_03_a_LOD0",
        -2.70,
        -5.60,
        1.20
    );

    add_shrub(
        "assets/shrub_04_2k.blend/shrub_04_2k.obj",
        "shrub_04_d_LOD0",
        2.70,
        -5.60,
        1.05
    );
    add_moss("moss_01_a_LOD0", -3.60, 0.02, -0.60, 0.085);
    add_moss("moss_01_c_LOD0", -1.55, 0.02, -2.35, 0.09);
    add_moss("moss_01_e_LOD0", -2.80, 0.02, -4.70, 0.09);
    add_moss("moss_01_g_LOD0", -1.25, 0.02, -3.30, 0.085);
    add_moss("moss_01_h_LOD0", -2.15, 0.02, -5.35, 0.08);
    add_moss("moss_01_j_LOD0", -1.30, 0.02, -4.60, 0.085);
    add_moss("moss_01_b_LOD0", 1.10, 0.02, -2.10, 0.085);
    add_moss("moss_01_d_LOD0", 2.95, 0.02, -2.95, 0.09);
    add_moss("moss_01_f_LOD0", 1.20, 0.02, -3.70, 0.08);
    add_moss("moss_01_a_LOD0", 3.25, 0.02, -3.60, 0.08);
    add_periwinkle("06", -1.32, -1.55, 0.36, 0.02);
    add_periwinkle("02", 1.28, -3.35, 0.36, 0.02);
    add_periwinkle("04", -1.20, -4.20, 0.38, 0.02);
    add_periwinkle("03", 1.30, -5.30, 0.36, 0.02);

    // Zone fill: a deterministic jittered grid packs each display
    // bed so densely that the ground reads as pure foliage. Every
    // cell picks a species from the zone palette and skips the
    // keep-out areas (pond, plinth, trough, bench, walkway).
    // Bed keep-outs shared by every ground-fill pass: pond, rockery,
    // pedestals, trough, bench, planters, walkway and curbs.
    const auto bed_point_blocked = [&](double px, double pz) {
        // Pond and its stone kerb.
        const double pond_dx = px + 2.10;
        const double pond_dz = pz;

        if (pond_dx * pond_dx + pond_dz * pond_dz < 4.15) {
            return true;
        }

        // Rockery massed behind the pond rim.
        if (px > -3.90 && px < -1.72 &&
            pz > -3.00 && pz < -1.45) {
            return true;
        }

        // Stacked-stone sculpture pedestal.
        const double sculpture_dx = px - 1.42;
        const double sculpture_dz = pz + 0.70;

        if (sculpture_dx * sculpture_dx
                + sculpture_dz * sculpture_dz < 0.42) {
            return true;
        }

        // Exhibition plinth.
        if (px > 1.32 && px < 3.05 &&
            pz > -3.45 && pz < -1.95) {
            return true;
        }

        // Water trough.
        if (px > 2.99 && px < 4.16 &&
            pz > 2.20 && pz < 3.42) {
            return true;
        }

        // Display bench.
        if (px > -4.10 && px < -2.35 &&
            pz > 1.15 && pz < 3.30) {
            return true;
        }

        // Monstera planter and pachira pot.
        const double monstera_dx = px - 2.70;
        const double monstera_dz = pz - 1.55;

        if (monstera_dx * monstera_dx
                + monstera_dz * monstera_dz < 1.15) {
            return true;
        }

        const double pachira_dz = pz + 6.15;

        if (px * px + pachira_dz * pachira_dz < 0.60) {
            return true;
        }

        // Walkway and stone curbs.
        return std::abs(px) < 1.25;
    };

    // Low-vegetation variant: moss and small clumps may grow
    // between the rockery stones -- only the walkway, water and
    // furniture remain off limits.
    const auto bed_point_blocked_for_cover = [&](double px, double pz) {
        if (px > -3.90 && px < -1.72 &&
            pz > -3.00 && pz < -1.45) {
            return false;
        }

        return bed_point_blocked(px, pz);
    };

    const auto fill_bed = [&](
        double x0,
        double x1,
        double z0,
        double z1,
        double spacing,
        int seed,
        int zone
    ) {
        int column_index = 0;

        for (double z = z0; z <= z1 + 1e-9; z += spacing) {
            int row_index = 0;

            for (double x = x0; x <= x1 + 1e-9; x += spacing) {
                const double pick_a = [](
                    double seed_v,
                    double i,
                    double j
                ) {
                    const double value = std::sin(
                        seed_v * 12.9898
                        + i * 127.1
                        + j * 311.7
                    ) * 43758.5453;

                    return value - std::floor(value);
                }(
                    static_cast<double>(seed),
                    static_cast<double>(column_index),
                    static_cast<double>(row_index)
                );

                const double pick_b = [](
                    double seed_v,
                    double i,
                    double j
                ) {
                    const double value = std::sin(
                        seed_v * 26.5432
                        + i * 269.5
                        + j * 183.3
                    ) * 43758.5453;

                    return value - std::floor(value);
                }(
                    static_cast<double>(seed),
                    static_cast<double>(column_index),
                    static_cast<double>(row_index)
                );

                const double pick_c = [](
                    double seed_v,
                    double i,
                    double j
                ) {
                    const double value = std::sin(
                        seed_v * 39.8712
                        + i * 419.2
                        + j * 137.9
                    ) * 43758.5453;

                    return value - std::floor(value);
                }(
                    static_cast<double>(seed),
                    static_cast<double>(column_index),
                    static_cast<double>(row_index)
                );

                ++row_index;

                const double px =
                    x + (pick_a - 0.5) * 0.30;

                const double pz =
                    z + (pick_b - 0.5) * 0.30;

                // Keep-out: pond, rockery, pedestals, trough, bench,
                // planters, walkway (shared helper).
                if (bed_point_blocked(px, pz)) {
                    continue;
                }

                const bool near_wall =
                    std::abs(px) > 3.10;

                // Foreground strip: the band along the walkway edge
                // reads closest to the camera -- broad leaves and
                // large ferns as the front layer.
                const bool front_strip =
                    std::abs(px) < 2.35;

                const auto pick_n = [&](int index) {
                    const double value = std::sin(
                        static_cast<double>(seed) * 51.17
                        + static_cast<double>(column_index) * 269.5
                        + static_cast<double>(row_index) * 183.3
                        + static_cast<double>(index) * 97.13
                    ) * 43758.5453;

                    return value - std::floor(value);
                };

                // Midground companion: a second plant set into the
                // same cell at a small offset, so masses overlap into
                // continuous communities instead of lone specimens.
                const auto place_companion = [&](bool tall) {
                    const double cx =
                        px + (pick_n(0) - 0.5) * 0.46;
                    const double cz =
                        pz + (pick_n(1) - 0.5) * 0.46;

                    if (bed_point_blocked(cx, cz)) {
                        return;
                    }

                    add_nettle(
                        tall
                            ? ((pick_n(2) < 0.5)
                                   ? "tall_a" : "tall_b")
                            : ((pick_n(2) < 0.5)
                                   ? "medium_a" : "medium_b"),
                        cx,
                        cz,
                        (tall ? 1.08 : 0.78) + 0.34 * pick_n(3),
                        0.02
                    );
                };

                if (front_strip) {
                    // Foreground layer: large ferns and broad
                    // calathea paddles screen the bed edge.
                    if (pick_c < 0.38) {
                        add_ground_fern(
                            px, pz, 0.90 + 0.30 * pick_b, 0.02);
                    } else if (pick_c < 0.68) {
                        add_calathea(px, pz, 0.02);
                    } else {
                        add_shrub01("a", px, pz,
                            1.02 + 0.34 * pick_b, 0.02);
                    }
                } else if (zone == 0) {
                    // Nettle bed: an overlapping nettle mass carries
                    // the midground; the wall base carries tall
                    // background growth.
                    if (near_wall) {
                        add_nettle(
                            (pick_a < 0.5) ? "tall_a" : "tall_b",
                            px, pz,
                            1.20 + 0.45 * pick_b, 0.02);
                        if (pick_n(4) < 0.70) {
                            if (pick_n(5) < 0.5) {
                                add_shrub04("d", px, pz,
                                    0.90 + 0.30 * pick_b);
                            } else {
                                place_companion(true);
                            }
                        }
                    } else {
                        // Species rotation: nettles, ferns and dense
                        // clumps interleave so the mid layer does not
                        // read as one repeated radial rosette.
                        if (pick_n(6) < 0.60) {
                            add_nettle(
                                (pick_a < 0.5) ? "medium_a" : "medium_b",
                                px, pz,
                                0.85 + 0.45 * pick_b, 0.02);
                        } else if (pick_n(6) < 0.85) {
                            add_ground_fern(
                                px, pz, 0.95 + 0.35 * pick_b, 0.02);
                        } else {
                            add_shrub01("a", px, pz,
                                0.70 + 0.24 * pick_b, 0.02);
                        }
                        if (pick_n(4) < 0.75) {
                            place_companion(false);
                        }
                    }
                } else if (zone == 1) {
                    // Broadleaf bed: calathea and shrub 04 paddle and
                    // branch canopies overlap into a continuous band,
                    // with nettles filling their shadow.
                    if (near_wall) {
                        add_shrub02(
                            (pick_a < 0.25) ? "a"
                                : (pick_a < 0.5) ? "b"
                                : (pick_a < 0.75) ? "c" : "d",
                            px, pz,
                            1.30 + 0.42 * pick_b, 0.02);
                        if (pick_n(4) < 0.70) {
                            if (pick_n(5) < 0.5) {
                                add_shrub04("d", px, pz,
                                    0.90 + 0.30 * pick_b);
                            } else {
                                place_companion(true);
                            }
                        }
                    } else {
                        if (pick_c < 0.40) {
                            add_calathea(px, pz, 0.02);
                        } else if (pick_c < 0.72) {
                            add_shrub04(
                                (pick_a < 0.5) ? "d" : "a",
                                px, pz,
                                1.10 + 0.40 * pick_b);
                        } else {
                            add_shrub02(
                                (pick_a < 0.5) ? "c" : "d",
                                px, pz,
                                1.00 + 0.35 * pick_b, 0.02);
                        }
                        if (pick_n(4) < 0.75) {
                            place_companion(false);
                        }
                    }
                } else {
                    // Shrub border along the rear wall: the tallest
                    // layer, deepening the far end of the hall.
                    add_shrub02(
                        (pick_a < 0.25) ? "b"
                            : (pick_a < 0.5) ? "c"
                            : (pick_a < 0.75) ? "d" : "a",
                        px, pz,
                        1.45 + 0.55 * pick_b, 0.02);
                    if (pick_n(4) < 0.70) {
                        place_companion(true);
                    }
                }

            ++column_index;
        }
    }
    };

    // Wall-to-wall understory: nettle, shrub 02 and weed tufts pack
    // every remaining gap so the beds read as continuous jungle
    // ground rather than spaced-out specimens.
    // Left bed, rear half.
    add_nettle("tall_a", -1.30, -5.10, 1.00, 0.02);
    add_nettle("tall_b", -2.10, -6.10, 1.10, 0.02);
    add_nettle("medium_a", -3.15, -6.10, 0.80, 0.02);
    add_nettle("medium_b", -1.60, -4.85, 0.75, 0.02);
    add_shrub02("a", -3.25, -3.90, 0.95, 0.02);
    add_shrub02("b", -1.75, -3.85, 0.85, 0.02);
    add_shrub02("d", -1.30, -6.30, 0.90, 0.02);
    add_nettle("medium_a", -1.45, -4.35, 0.47, 0.02);
    add_nettle("medium_b", -1.55, -5.55, 0.44, 0.02);
    add_nettle("medium_a", -3.25, -4.60, 0.42, 0.02);
    // Left bed, mid strip between pond and rear border.
    add_nettle("tall_a", -1.50, -1.90, 1.00, 0.02);
    add_nettle("medium_b", -1.30, -2.90, 0.42, 0.02);
    add_moss("moss_01_c_LOD0", -3.35, 0.02, 0.35, 0.08);
    add_nettle("medium_a", -1.42, -0.95, 0.42, 0.02);
    // Right bed, rear and mid.
    add_nettle("tall_a", 1.50, -2.70, 1.05, 0.02);
    add_nettle("tall_b", 1.30, -4.10, 1.00, 0.02);
    add_nettle("medium_a", 3.30, -1.85, 0.75, 0.02);
    add_nettle("medium_a", 1.32, 0.40, 0.50, 0.02);
    add_shrub02("b", 3.20, 0.30, 0.90, 0.02);
    add_shrub02("c", 1.15, -5.85, 1.00, 0.02);
    add_shrub02("d", 2.95, -6.10, 0.95, 0.02);
    add_nettle("medium_b", 1.30, -5.35, 0.42, 0.02);
    add_nettle("medium_a", 3.30, -4.90, 0.42, 0.02);
    add_nettle("medium_b", 1.20, -6.35, 0.42, 0.02);
    add_nettle("medium_a", 1.10, -3.60, 0.42, 0.02);
    // Right bed, front and entrance.
    add_nettle("medium_b", 1.15, 2.60, 0.75, 0.02);
    add_nettle("medium_b", 1.75, 3.20, 0.42, 0.02);
    // Rear bed fill between the pachira and the shrubs.
    add_nettle("medium_a", -0.55, -7.15, 0.75, 0.02);
    add_nettle("medium_a", 0.55, -7.30, 0.50, 0.02);
    add_nettle("medium_a", -0.85, -6.60, 0.42, 0.02);
    add_nettle("medium_b", -1.60, -6.50, 0.42, 0.02);

    // Final ground-cover fill over the remaining bare patches.
    add_nettle("medium_a", 1.95, -2.55, 0.42, 0.02);
    add_nettle("medium_b", 2.45, -1.60, 0.42, 0.02);
    add_nettle("medium_a", 2.65, -0.35, 0.42, 0.02);
    add_nettle("medium_a", -1.30, -3.75, 0.50, 0.02);
    add_nettle("medium_b", 2.30, 2.85, 0.50, 0.02);

    // The round stone cistern with still water, set beside the
    // pachira at the rear display corner (the moss cluster around
    // it was placed with this feature in mind).
    greenhouse_add_cistern(
        world,
        -0.50,
        -5.50,
        stone,
        water_surface,
        basin_floor
    );

    // Fallen leaves scattered along the near walkway: warm accents
    // that break up the stone expanse under the frame shadows.
    auto litter_base = std::make_shared<PerlinNoiseTexture>(
        Vec3(0.42, 0.28, 0.10),
        Vec3(0.58, 0.44, 0.18),
        6.0,
        2,
        5527
    );

    const auto add_fallen_leaf = [&](double x, double y, double z,
                                     double size, double angle, int tint) {
        auto litter = std::make_shared<TintedMaterial>(
            std::make_shared<Lambertian>(litter_base),
            (tint == 0) ? Vec3(1.0, 1.0, 1.0)
                : (tint == 1) ? Vec3(0.72, 0.62, 0.42)
                              : Vec3(0.52, 0.56, 0.36)
        );

        greenhouse_add_leaf(
            world,
            Vec3(x, y, z),
            Vec3(
                size * std::cos(angle),
                0.014,
                size * std::sin(angle)
            ),
            0.045 + 0.02 * std::abs(std::sin(x * 17.0 + z)),
            -0.03,
            litter,
            false
        );
    };

    // A few leaves blown onto the pond surface, resting on the new
    // waterline.
    add_fallen_leaf(-1.58, POND_WATER_TOP - 0.002, 0.10,
                    0.080, 1.1, 1);
    add_fallen_leaf(-2.30, POND_WATER_TOP - 0.002, 0.78,
                    0.075, 2.6, 0);
    add_fallen_leaf(-1.75, POND_WATER_TOP - 0.002, 0.42,
                    0.065, 4.2, 2);
    add_fallen_leaf(-2.75, POND_WATER_TOP - 0.002, 0.60,
                    0.085, 5.0, 1);

    // Spent petals drifting on the surface beside the blooms: a
    // handful of flat pale specks that sell the water as a wet
    // plane rather than paint.
    auto floater_petal = std::make_shared<Lambertian>(
        Vec3(0.72, 0.58, 0.66)
    );

    const auto add_drifting_petal = [&](double x, double z,
                                        double angle, int tint) {
        auto floater = std::make_shared<TintedMaterial>(
            floater_petal,
            (tint == 0) ? Vec3(1.00, 0.96, 1.02)
                        : (tint == 1) ? Vec3(0.88, 0.86, 0.96)
                                      : Vec3(1.04, 1.00, 0.94)
        );

        greenhouse_add_leaf(
            world,
            Vec3(x, POND_WATER_TOP + 0.0005, z),
            Vec3(
                0.055 * std::cos(angle),
                0.0015,
                0.055 * std::sin(angle)
            ),
            0.020,
            -0.004,
            floater,
            false
        );
    };

    add_drifting_petal(-1.90, 0.28, 0.8, 0);
    add_drifting_petal(-2.22, 0.54, 2.1, 1);
    add_drifting_petal(-1.68, 0.05, 3.7, 2);
    add_drifting_petal(-2.44, 0.18, 4.4, 1);
    add_drifting_petal(-1.96, -0.44, 5.2, 0);
    add_drifting_petal(-2.32, -0.62, 0.4, 2);

    // Island trees outside the glazing give the background a real
    // forest canopy instead of open lawn.
    const auto add_exterior_tree = [&](double x, double z, double height) {
        world.add(greenhouse_load_exterior_obj(
            "assets/island_tree_02_2k.blend/island_tree_02_2k.obj",
            exterior_foliage,
            height,
            Vec3(x, 0.0, z),
            { "island_tree_02_LOD1" }
        ));
    };

    add_exterior_tree(5.90, -1.50, 4.60);
    add_exterior_tree(-1.50, -13.30, 5.20);

    // Climbing vines wind up the wall columns, growing inward so
    // they stay clear of the glazing.
    const auto add_column_vine = [&](
        double column_x,
        double column_z,
        double inward_x,
        int seed
    ) {
        const auto vine_variation = [seed](int index) {
            const double value = std::sin(
                seed * 12.9898 + index * 78.233
            ) * 43758.5453;

            return value - std::floor(value);
        };

        for (int level = 0; level < 8; ++level) {
            const double height =
                0.35 + 0.32 * static_cast<double>(level);

            const double angle =
                1.1 * static_cast<double>(level)
                + 0.8 * vine_variation(level);

            const Vec3 base(
                column_x + inward_x * 0.07,
                height,
                column_z + 0.07 * std::sin(angle)
            );

            const Vec3 direction(
                inward_x * (0.26 + 0.10 * vine_variation(level + 8)),
                0.16 + 0.05 * vine_variation(level + 16),
                0.14 * std::cos(angle)
            );

            greenhouse_add_leaf(
                world,
                base,
                direction,
                0.15,
                -0.06,
                (level % 2 == 0) ? vine_a : vine_b,
                false
            );
        }
    };

    add_column_vine(4.347, 3.00, -1.0, 51);
    add_column_vine(-4.347, 3.00, 1.0, 67);
    add_column_vine(4.347, -6.00, -1.0, 83);
    add_column_vine(-4.347, -6.00, 1.0, 97);

    // Zone fills: left bed nettle zone, right bed broadleaf zone,
    // rear shrub border. Spacing keeps loose clusters with open
    // floor between them -- continuous canopy walls read as noise.
    // Ground-cover layer: broad moss mats and low fine clumps tile
    // the beds below the mid-story so only small patches of soil
    // peek through.
    const auto fill_ground_cover = [&](
        double x0,
        double x1,
        double z0,
        double z1,
        double spacing,
        int seed
    ) {
        int column_index = 0;

        for (double z = z0; z <= z1 + 1e-9; z += spacing) {
            int row_index = 0;

            for (double x = x0; x <= x1 + 1e-9; x += spacing) {
                const auto pick = [&](int index) {
                    const double value = std::sin(
                        static_cast<double>(seed) * 12.9898
                        + static_cast<double>(column_index) * 127.1
                        + static_cast<double>(row_index) * 311.7
                        + static_cast<double>(index) * 74.7
                    ) * 43758.5453;

                    return value - std::floor(value);
                };

                ++row_index;

                const double px =
                    x + (pick(0) - 0.5) * 0.34;
                const double pz =
                    z + (pick(1) - 0.5) * 0.34;

                if (bed_point_blocked_for_cover(px, pz)) {
                    continue;
                }

                static const char* const clumps[] = {
                    "moss_01_c_LOD0", "moss_01_f_LOD0",
                    "moss_01_g_LOD0", "moss_01_a_LOD0",
                    "moss_01_d_LOD0", "moss_01_e_LOD0"
                };

                if (pick(2) < 0.80) {
                    add_moss(
                        clumps[static_cast<int>(pick(3) * 5.99) % 6],
                        px,
                        0.02,
                        pz,
                        0.10 + 0.06 * pick(4)
                    );
                }

                if (pick(5) < 0.72) {
                    add_shrub01("a", px, pz,
                        0.28 + 0.14 * pick(7), 0.02);
                }
            }

            ++column_index;
        }
    };

    // Pond-margin transition: a ring of low clumps, moss pads and
    // small stones blends the water's stone kerb into the planted
    // bed through vegetation instead of a hard material edge.
    for (double ang = 0.0; ang < 6.2832; ang += 0.38) {
        const double ring_r =
            2.08 + 0.28 * (0.5 + 0.5 * std::sin(ang * 3.7));
        const double mx = -2.10 + std::cos(ang) * ring_r;
        const double mz = std::sin(ang) * ring_r;

        // Skip the walkway side and the rear rockery mass.
        if (std::abs(mx) < 1.25) {
            continue;
        }

        if (mx > -3.90 && mx < -1.72 &&
            mz > -3.00 && mz < -1.45) {
            continue;
        }

        const double pick_m =
            std::abs(std::sin(ang * 12.9)) * 0.5
            + std::abs(std::sin(ang * 5.3)) * 0.5;

        if (pick_m < 0.42) {
            add_moss(
                (pick_m < 0.14) ? "moss_01_c_LOD0"
                    : (pick_m < 0.28) ? "moss_01_f_LOD0"
                    : "moss_01_a_LOD0",
                mx, 0.02, mz,
                0.30 + 0.12 * pick_m
            );
        } else if (pick_m < 0.74) {
            add_nettle(
                (pick_m < 0.58) ? "medium_a" : "medium_b",
                mx, mz,
                0.80 + 0.28 * pick_m, 0.02
            );
        } else {
            add_rock(
                (pick_m < 0.88) ? "rock_moss_set_01_rock02"
                    : "rock_moss_set_01_rock04",
                mx, mz,
                0.34 + 0.12 * pick_m, 0.0
            );
        }
    }

    // Walkway-edge strip: a continuous line of low clumps and moss
    // hems the bed border so no bare soil strip shows along the
    // paving.
    const auto hem_walkway_edge = [&](
        double z0, double z1, double x_side, int seed) {
        double n = 0.0;

        for (double z = z0; z <= z1 + 1e-9; z += 0.30) {
            double jitter = std::sin(
                static_cast<double>(seed) * 12.9898 + n * 78.233
            ) * 43758.5453;
            jitter -= std::floor(jitter);

            double pick = std::sin(
                static_cast<double>(seed) * 26.5432 + n * 37.719
            ) * 43758.5453;
            pick -= std::floor(pick);

            n += 1.0;

            const double px =
                x_side + (jitter - 0.5) * 0.22;
            const double pz = z + (pick - 0.5) * 0.22;

            if (bed_point_blocked(px, pz)) {
                continue;
            }

            if (pick < 0.55) {
                add_shrub01(
                    (pick < 0.28) ? "g" : "i",
                    px, pz, 0.26 + 0.14 * jitter, 0.02);
            } else {
                add_moss(
                    (pick < 0.78) ? "moss_01_c_LOD0"
                        : "moss_01_e_LOD0",
                    px, 0.02, pz, 0.22 + 0.10 * jitter);
            }
        }
    };

    hem_walkway_edge(-9.60, 2.60, -1.42, 61);
    hem_walkway_edge(-9.60, 2.60, 1.42, 71);
    hem_walkway_edge(-9.40, -6.20, -3.30, 81);
    hem_walkway_edge(-9.40, -6.20, 3.30, 91);

    fill_ground_cover(-3.60, -1.30, -9.85, -0.85, 0.38, 41);
    fill_ground_cover(1.28, 3.98, -9.85, 3.30, 0.38, 53);
    fill_ground_cover(-3.60, 3.60, -10.85, -9.95, 0.38, 67);
    fill_ground_cover(-3.60, 3.60, -10.85, -9.95, 0.28, 101);

    // Targeted gap-fill for the two areas the review flagged: the
    // right bed's front section and the left bed's mid-rear. Tighter
    // passes that plant INTO the gaps between existing specimens --
    // moss pads and low clumps only, so the layer stays low.
    fill_ground_cover(1.28, 3.98, -0.85, 3.30, 0.30, 89);
    fill_ground_cover(-3.60, -1.30, -7.00, -3.00, 0.28, 97);

    // Wall-base hems: continuous low planting along both side-wall
    // and the rear-wall bases -- fills the bare band between the
    // knee-wall cap and the bed surface.
    for (double wz = -11.00; wz <= 3.60; wz += 0.28) {
        for (double wx : {-3.90, 3.90}) {
            const double j = std::abs(std::sin(
                wx * 12.9 + wz * 78.2)) * 0.5
                + std::abs(std::sin(wx * 5.3 + wz * 37.7)) * 0.5;
            const double px = wx + (j - 0.5) * 0.30;
            const double pz = wz + (std::sin(wz * 37.7) - 0.5) * 0.22;

            if (std::abs(px) < 1.25 || bed_point_blocked(px, pz)) {
                continue;
            }

            if (j < 0.50) {
                add_moss(
                    (j < 0.18) ? "moss_01_c_LOD0"
                        : (j < 0.34) ? "moss_01_f_LOD0"
                        : "moss_01_g_LOD0",
                    px, 0.02, pz, 0.10 + 0.06 * j);
            } else {
                add_shrub01(
                    (j < 0.75) ? "a" : "h",
                    px, pz, 0.30 + 0.18 * j, 0.02);
            }
        }
    }

    // Right-bed front strip: dense low planting fills the bare
    // soil between the walkway kerb and the bed's mid layer.
    for (double rz = -0.60; rz <= 2.80; rz += 0.32) {
        const double j = std::abs(std::sin(rz * 12.9 + 7.0))
            * 43758.5453;
        const double jn = j - std::floor(j);
        const double px = 1.42 + jn * 0.55;
        const double pz = rz + (std::sin(rz * 37.7) - 0.5) * 0.20;

        if (bed_point_blocked_for_cover(px, pz)) {
            continue;
        }

        if (jn < 0.55) {
            add_ground_fern(px, pz, 0.50 + 0.28 * jn, 0.02);
        } else {
            add_shrub01("a", px, pz,
                0.32 + 0.20 * jn, 0.02);
        }
    }

    // Left-bed mid-rear: fill the gaps between the rockery margin
    // and the rear border with low ferns and clumps.
    for (double lz = -7.20; lz <= -3.20; lz += 0.30) {
        const double j = std::abs(std::sin(lz * 12.9 + 3.0))
            * 43758.5453;
        const double jn = j - std::floor(j);
        const double px = -2.20 - jn * 0.60;
        const double pz = lz + (std::sin(lz * 37.7) - 0.5) * 0.24;

        if (bed_point_blocked_for_cover(px, pz)) {
            continue;
        }

        if (jn < 0.50) {
            add_ground_fern(px, pz, 0.55 + 0.32 * jn, 0.02);
        } else {
            add_shrub01("a", px, pz,
                0.34 + 0.20 * jn, 0.02);
        }
    }
    fill_bed(-3.60, -1.30, -9.85, -0.85, 0.58, 11, 0);
    fill_bed(1.28, 3.98, -9.85, 3.30, 0.46, 23, 1);
    fill_bed(-3.60, 3.60, -10.85, -9.95, 0.32, 37, 2);

    // Deep background: tall shrubs packed against the rear wall
    // base, closing off the far end of the hall with height.
    for (double bx = -3.90; bx <= 3.91; bx += 0.44) {
        const double jx = bx + std::sin(bx * 12.7) * 0.18;
        const double jh = 1.50 + 0.40 * std::abs(
            std::sin(bx * 3.1));

        if (std::abs(jx) > 2.2) {
            add_shrub04(
                (std::abs(jx) > 3.0) ? "a" : "d",
                jx, -11.02, jh);
        } else {
            add_shrub02("d", jx, -11.02, jh, 0.02);
        }
    }

    // Side exhibition plinth.
    greenhouse_box(
        world,
        Vec3(1.44, 0.0, -3.35),
        Vec3(2.93, 0.72, -2.05),
        stone
    );

    greenhouse_box(
        world,
        Vec3(1.357, 0.72, -3.42),
        Vec3(3.013, 0.82, -1.98),
        stone
    );

    // The imported gothic statue on a wide stone pedestal at the
    // inner edge of the right bed, framed by the walkway: the
    // sculptural centrepiece of the mid ground. The pedestal uses
    // its own lightly-bumped stone: the shared bumped stone
    // material stretches its texture into harsh vertical striping
    // on the tall prism sides.
    auto pedestal_stone = std::make_shared<BumpMappedMaterial>(
        std::make_shared<PrincipledBSDF>(
            Vec3(0.36, 0.31, 0.23), 0.0, 0.72),
        stone_bump_texture,
        0.04
    );

    greenhouse_add_octagon_prism(
        world,
        1.50,
        0.012,
        1.15,
        -0.70,
        0.380,
        pedestal_stone
    );

    // The statue uses the imported normal map for surface detail:
    // the flat OBJ variant drops the MTL so every face shares the
    // normal-mapped stone material below.
    auto pedestal_cap = std::make_shared<PrincipledBSDF>(
        Vec3(0.30, 0.19, 0.11),
        0.30,
        0.55
    );

    greenhouse_add_octagon_prism(
        world,
        1.50,
        1.15,
        1.185,
        -0.70,
        0.400,
        pedestal_cap
    );

    auto statue_normal = std::make_shared<ImageTexture>(
        "assets/gothic_statue_2k.blend/textures/gothic_statue_normal.ppm",
        true,
        false,
        TextureAddressMode::Repeat
    );

    // Polished bronze with the imported normal map: the dark metal
    // separates the figure sharply from its pale stone pedestal and
    // reads against the bright glazing behind it.
    // Multi-layer: an oxide clearcoat layer over the normal-mapped
    // bronze base, composed through the decorator stack.
    // Satin aged bronze: the base darkens and roughens so direct
    // sun no longer blows the figure out, and the oxide coat turns
    // from mirror gloss to a soft sheen that keeps the normal-mapped
    // surface detail readable.
    auto statue_material = std::make_shared<ClearcoatMaterial>(
        std::make_shared<NormalMappedMaterial>(
            std::make_shared<PrincipledBSDF>(
                Vec3(0.30, 0.19, 0.10),
                1.0,
                0.50
            ),
            statue_normal,
            0.85
        ),
        1.5,
        0.28
    );

    world.add(greenhouse_load_plant_obj(
        "assets/gothic_statue_2k.blend/gothic_statue_2k_flat.obj",
        statue_material,
        0.95,
        Vec3(1.50, 1.165, -0.70),
        { "gothic_statue" }
    ));

    // Large soft fill light, facing downward.
    // The panel stays inside the roof envelope: its outer corners
    // must remain below the glazing line 5.98 - 0.485 * |x|.
    auto emitter = std::make_shared<DiffuseLight>(
        Vec3(0.85, 0.95, 0.80)
    );

    world.add(std::make_shared<Quad>(
        Vec3(-1.4, 5.28, -4.0),
        Vec3(2.8, 0.0, 0.0),
        Vec3(0.0, 0.0, 2.0),
        emitter
    ));

    return world;
}
