#pragma once

// The greenhouse conservatory scene: layout, materials, lighting
// and placement. Geometry builders live in greenhouse_geometry.h.

#include <array>
#include <cmath>
#include <memory>
#include <vector>

#include "core/math_utils.h"
#include "geometry/hittable_list.h"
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
#include "scene/greenhouse_geometry.h"

inline HittableList make_greenhouse_scene() {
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
    const std::array<Vec3, 4> granite_lo = {
        Vec3(0.105, 0.098, 0.088),
        Vec3(0.092, 0.088, 0.080),
        Vec3(0.118, 0.108, 0.092),
        Vec3(0.098, 0.094, 0.086)
    };

    const std::array<Vec3, 4> granite_hi = {
        Vec3(0.205, 0.192, 0.172),
        Vec3(0.175, 0.168, 0.155),
        Vec3(0.230, 0.215, 0.185),
        Vec3(0.185, 0.176, 0.160)
    };

    const std::array<double, 4> granite_scale = {
        5.5, 4.5, 6.5, 5.0
    };

    const std::array<Vec3, 3> granite_tints = {
        Vec3(1.0, 1.0, 1.0),
        Vec3(0.74, 0.78, 0.84),
        Vec3(1.16, 1.11, 1.02)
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
                    0.65
                )
            );
        }
    }

    auto stone_joint_material =
        std::make_shared<Lambertian>(
            Vec3(0.105, 0.095, 0.082)
        );

    auto stone = std::make_shared<BumpMappedMaterial>(
        std::make_shared<PrincipledBSDF>(
            Vec3(0.36, 0.31, 0.23), 0.0, 0.72),
        stone_bump_texture,
        0.3
    );

    auto iron = std::make_shared<PrincipledBSDF>(
        Vec3(0.045, 0.095, 0.065), 0.45, 0.48);

    auto copper = std::make_shared<PrincipledBSDF>(
        Vec3(0.20, 0.12, 0.075), 0.0, 0.78);

    // Thin architectural glazing.
    // This material is designed for open Quad surfaces,
    // not closed dielectric volumes.
    auto glass_pane = std::make_shared<ThinGlass>(
        1.58,
        Vec3(0.88, 0.95, 0.92)
    );

    // Weathered panes alternate with clean ones so the glazing
    // reads as individual sheets of glass rather than open air.
    auto glass_pane_weathered = std::make_shared<ThinGlass>(
        1.58,
        Vec3(0.82, 0.92, 0.87)
    );

    world.add(std::make_shared<Quad>(
        Vec3(-4.6, 0, 4), Vec3(9.2, 0, 0), Vec3(0, 0, -15.5), floor));

    greenhouse_add_stone_slab_path(
        world,
        stone_path_materials,
        stone_joint_material,
        0.0,
        3.40,
        8,
        2,
        0.42,
        0.88,
        0.34,
        0.42,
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
        0.34,
        0.34,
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
        0.56,
        1.02,
        0.40,
        0.46,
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
        TriangleMesh plant = ObjLoader::load_file(
            "assets/shrub_01_2k.blend/shrub_01_2k.obj",
            exterior_foliage,
            height,
            Vec3(x, 0.0, z),
            { "shrub_01_" + variant + "_LOD0" }
        );

        world.add(
            std::make_shared<TriangleMesh>(
                std::move(plant)
            )
        );
    };

    const auto add_exterior_model = [&](
        const std::string& path,
        double x,
        double z,
        double height,
        double width
    ) {
        TriangleMesh plant = ObjLoader::load_file(
            path,
            exterior_foliage,
            height,
            Vec3(x, 0.0, z),
            {},
            width
        );

        world.add(
            std::make_shared<TriangleMesh>(
                std::move(plant)
            )
        );
    };

    // Left of the conservatory.
    add_exterior_shrub01("b", -4.60, 0.50, 1.50);
    add_exterior_shrub01("d", -5.00, -2.20, 1.70);
    add_exterior_model(
        "assets/fern_02_2k.blend/fern_02_2k.obj",
        -4.30, -1.20, 0.90, 0.0);
    add_exterior_model(
        "assets/fern_02_2k.blend/fern_02_2k.obj",
        -4.50, -4.00, 1.00, 0.0);
    add_exterior_model(
        "assets/shrub_03_2k.blend/shrub_03_2k.obj",
        -4.90, -5.20, 0.0, 1.60);
    add_exterior_shrub01("f", -4.40, -6.20, 1.40);

    // Right of the conservatory.
    add_exterior_shrub01("c", 4.50, 0.20, 1.60);
    add_exterior_model(
        "assets/fern_02_2k.blend/fern_02_2k.obj",
        4.40, -1.60, 0.90, 0.0);
    add_exterior_shrub01("e", 5.00, -3.40, 1.70);
    add_exterior_model(
        "assets/shrub_04_2k.blend/shrub_04_2k.obj",
        4.60, -5.00, 0.0, 1.50);
    add_exterior_model(
        "assets/fern_02_2k.blend/fern_02_2k.obj",
        4.30, -6.40, 0.85, 0.0);

    // Behind the rear wall.
    add_exterior_shrub01("g", -1.60, -8.90, 1.50);
    add_exterior_shrub01("i", 0.80, -9.20, 1.60);
    add_exterior_shrub01("h", 2.20, -8.80, 1.30);
    add_exterior_model(
        "assets/fern_02_2k.blend/fern_02_2k.obj",
        -0.20, -9.00, 1.00, 0.0);

    greenhouse_box(world, Vec3(-4.6, 0, -11.5), Vec3(-4.278, .62, 4), stone);
    greenhouse_box(world, Vec3(4.278, 0, -11.5), Vec3(4.6, .62, 4), stone);

    // Side columns and transverse ties.
    for (int z = 3; z >= -9; z -= 3) {
        greenhouse_box(world, Vec3(-4.462, .62, z - .11),
            Vec3(-4.232, 4.05, z + .11), iron);
        greenhouse_box(world, Vec3(4.232, .62, z - .11),
            Vec3(4.462, 4.05, z + .11), iron);
        greenhouse_box(world, Vec3(-4.393, 3.82, z - .075),
            Vec3(4.393, 4.02, z + .075), iron);
    }


    greenhouse_box(world, Vec3(-.10, 5.98, -11.5),
        Vec3(.10, 6.20, 4), copper);
    greenhouse_box(world, Vec3(-4.6, 3.91, -11.5),
        Vec3(-4.393, 4.12, 4), iron);
    greenhouse_box(world, Vec3(4.393, 3.91, -11.5),
        Vec3(4.6, 4.12, 4), iron);

    // Roof cross rafters.
    for (int i = 0; i <= 6; ++i) {
        const double z = 3.85 - 2.4 * i;
        world.add(std::make_shared<Quad>(
            Vec3(-4.6, 4.04, z), Vec3(4.6, 1.98, 0),
            Vec3(0, 0, -.075), iron));
        world.add(std::make_shared<Quad>(
            Vec3(0, 6.02, z), Vec3(4.6, -1.98, 0),
            Vec3(0, 0, -.075), iron));
    }

    // Rear glazed wall and mullions.
    for (double x : {-2.76, -1.38, 0.0, 1.38, 2.76}) {
        greenhouse_box(world, Vec3(x - .035, .72, -11.48),
            Vec3(x + .035, 3.95, -11.32), iron);
    }

    // Side-wall glazing: individual panes separated from metal frames.
    // The glass is slightly offset toward the interior to avoid
    // coplanar intersections with the structural mullions.
    const double side_glass_left_x = -4.295;
    const double side_glass_right_x = 4.295;

    const std::array<double, 10> pane_z = {
        3.82, 2.14, 0.46, -1.22, -2.90, -4.58, -6.26, -7.94, -9.62, -11.30
    };

    const std::array<double, 4> pane_y = {
        0.76, 1.70, 2.80, 3.86
    };

    for (std::size_t zi = 0; zi + 1 < pane_z.size(); ++zi) {
        for (std::size_t yi = 0; yi + 1 < pane_y.size(); ++yi) {
            const double z_start = pane_z[zi];
            const double z_end = pane_z[zi + 1];
            const double y_start = pane_y[yi];
            const double pane_height = pane_y[yi + 1] - y_start;

            const Vec3 pane_u(0.0, 0.0, z_end - z_start);
            const Vec3 pane_v(0.0, pane_height, 0.0);

            const auto pane_material =
                ((zi + yi) % 2 == 0) ? glass_pane : glass_pane_weathered;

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

    // Vertical side-wall mullions.
    for (int z = 2; z >= -10; z -= 2) {
        greenhouse_box(
            world,
            Vec3(-4.439, 0.72, z - 0.035),
            Vec3(-4.347, 3.90, z + 0.035),
            iron
        );

        greenhouse_box(
            world,
            Vec3(4.347, 0.72, z - 0.035),
            Vec3(4.439, 3.90, z + 0.035),
            iron
        );
    }

    // Horizontal side-wall glazing rails.
    for (double y : {1.75, 2.85}) {
        greenhouse_box(
            world,
            Vec3(-4.439, y, -11.5),
            Vec3(-4.347, y + 0.055, 4.0),
            iron
        );

        greenhouse_box(
            world,
            Vec3(4.347, y, -11.5),
            Vec3(4.439, y + 0.055, 4.0),
            iron
        );
    }

    // Rear wall glazing.
    world.add(std::make_shared<Quad>(
        Vec3(-4.347, 0.72, -11.32),
        Vec3(8.694, 0.0, 0.0),
        Vec3(0.0, 3.18, 0.0),
        glass_pane
    ));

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
    // These sit just above the glass and follow each roof pitch.
    for (double t : {0.25, 0.50, 0.75}) {
        const double left_x = -4.554 + 4.508 * t;
        const double left_y = 4.08 + 1.94 * t;

        world.add(std::make_shared<Quad>(
            Vec3(left_x, left_y + 0.018, 3.82),
            Vec3(0.035, 0.017, 0.0),
            Vec3(0.0, 0.0, -15.14),
            iron
        ));

        const double right_x = 0.04 + 4.508 * t;
        const double right_y = 5.98 - 1.94 * t;

        world.add(std::make_shared<Quad>(
            Vec3(right_x, right_y + 0.018, 3.82),
            Vec3(0.035, -0.017, 0.0),
            Vec3(0.0, 0.0, -15.14),
            iron
        ));
    }

    // Fine transverse glazing caps create smaller roof-light modules.

    for (int i = 0; i <= 13; ++i) {
        const double z = 3.82 - 1.164 * i;

        world.add(std::make_shared<Quad>(
            Vec3(-4.554, 4.105, z),
            Vec3(4.508, 1.94, 0.0),
            Vec3(0.0, 0.040, 0.0),
            iron
        ));

        world.add(std::make_shared<Quad>(
            Vec3(0.04, 5.985, z),
            Vec3(4.508, -1.94, 0.0),
            Vec3(0.0, -0.040, 0.0),
            iron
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

    // Imported botanical assets.
    auto anthurium_fallback =
        std::make_shared<PrincipledBSDF>(
            Vec3(0.12, 0.30, 0.075),
            0.0,
            0.48
        );

    auto fern_fallback =
        std::make_shared<PrincipledBSDF>(
            Vec3(0.075, 0.24, 0.055),
            0.0,
            0.52
        );

    // Anthurium: the main botanical subject on the exhibition plinth.
    TriangleMesh anthurium = greenhouse_load_plant_obj(
        "assets/anthurium_botany_01_2k.blend/"
        "anthurium_botany_01_2k.obj",
        anthurium_fallback,
        2.35,
        Vec3(2.185, 0.82, -2.70)
    );

    world.add(
        std::make_shared<TriangleMesh>(
            std::move(anthurium)
        )
    );

    auto fern_soil = std::make_shared<Lambertian>(
        Vec3(0.075, 0.052, 0.028)
    );

    // Ferns planted directly in the ground read as jungle undergrowth
    // rather than a nursery; the side beds below place them densely.
    const auto add_ground_fern = [&](
        double x,
        double z,
        double height,
        double base_y
    ) {
        TriangleMesh fern = greenhouse_load_plant_obj(
            "assets/fern_02_2k.blend/fern_02_2k.obj",
            fern_fallback,
            height,
            Vec3(x, base_y, z),
            {},
            0.0,
            greenhouse_plant_tint(x, z, height)
        );

        world.add(
            std::make_shared<TriangleMesh>(
                std::move(fern)
            )
        );
    };

    // A few taller ferns anchor the bed openings.
    add_ground_fern(-2.20, -5.30, 1.55, 0.02);
    add_ground_fern(2.45, -0.55, 1.35, 0.02);

    // Foreground Monstera: the source model includes its own planter.
    auto monstera_fallback =
        std::make_shared<PrincipledBSDF>(
            Vec3(0.075, 0.24, 0.045),
            0.0,
            0.52
        );

    TriangleMesh monstera = greenhouse_load_plant_obj(
        "assets/potted-split-leaf-monstera.obj",
        monstera_fallback,
        1.55,
        Vec3(2.70, 0.0, 1.55)
    );

    world.add(
        std::make_shared<TriangleMesh>(
            std::move(monstera)
        )
    );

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
        fern_soil
    ));

    TriangleMesh pachira = greenhouse_load_plant_obj(
        "assets/pachira_aquatica_01_2k.blend/"
        "pachira_aquatica_01_2k.obj",
        pachira_fallback,
        2.30,
        Vec3(0.0, pachira_pot_height, -6.15),
        {
            "pachira_aquatica_01_bark_d",
            "pachira_aquatica_01_leaves_d"
        }
    );
    
    world.add(
        std::make_shared<TriangleMesh>(
            std::move(pachira)
        )
    );

    // Dense rear understory: overlapping low shrub clusters.
    auto shrub_fallback =
        std::make_shared<PrincipledBSDF>(
            Vec3(0.075, 0.22, 0.045),
            0.0,
            0.72
        );

    auto add_shrub = [&](
        const std::string& path,
        double x,
        double z,
        double width
    ) {
        TriangleMesh shrub = greenhouse_load_plant_obj(
            path,
            shrub_fallback,
            0.0,
            Vec3(x, 0.0, z),
            {},
            width
        );

        world.add(
            std::make_shared<TriangleMesh>(
                std::move(shrub)
            )
        );
    };

    // Rear understory is arranged as an irregular, overlapping mass.
    // Larger shrubs anchor the outer ends; smaller shrubs soften the
    // transition toward the central Pachira without blocking its trunk.
    add_shrub(
        "assets/shrub_03_2k.blend/shrub_03_2k.obj",
        -2.25,
        -6.95,
        1.75
    );

    add_shrub(
        "assets/shrub_04_2k.blend/shrub_04_2k.obj",
        -1.05,
        -7.18,
        1.18
    );

    add_shrub(
        "assets/shrub_04_2k.blend/shrub_04_2k.obj",
        1.05,
        -7.05,
        1.28
    );

    add_shrub(
        "assets/shrub_03_2k.blend/shrub_03_2k.obj",
        2.30,
        -6.90,
        1.60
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

    auto add_calathea = [&](double x, double z, double base_y) {
        TriangleMesh calathea = greenhouse_load_plant_obj(
            "assets/calathea_orbifolia_01_2k.blend/"
            "calathea_orbifolia_01_2k.obj",
            calathea_fallback,
            0.0,
            Vec3(x, base_y, z),
            {
                "calathea_orbifolia_01_a",
                "calathea_orbifolia_01_b",
                "calathea_orbifolia_01_c",
                "calathea_orbifolia_01_d",
                "calathea_orbifolia_01_e"
            },
            1.25,
            greenhouse_plant_tint(x, z, 7.0)
        );

        world.add(
            std::make_shared<TriangleMesh>(
                std::move(calathea)
            )
        );
    };

    // Broad-leaved calatheas grow straight out of the beds and
    // soften the hard edges of the paved areas.
    add_calathea(-2.25, -2.75, 0.02);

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

    greenhouse_add_hanging_basket(
        world,
        -1.60,
        3.00,
        3.82,
        basket_weave,
        iron,
        fern_soil,
        vine_a,
        vine_b,
        11
    );

    greenhouse_add_hanging_basket(
        world,
        1.60,
        0.00,
        3.82,
        basket_weave,
        iron,
        fern_soil,
        vine_a,
        vine_b,
        29
    );

    greenhouse_add_hanging_basket(
        world,
        -1.60,
        -3.00,
        3.82,
        basket_weave,
        iron,
        fern_soil,
        vine_a,
        vine_b,
        47
    );

    greenhouse_add_hanging_basket(
        world,
        1.60,
        -6.00,
        3.82,
        basket_weave,
        iron,
        fern_soil,
        vine_a,
        vine_b,
        71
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
            fern_soil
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

    TriangleMesh bench_fern_a = greenhouse_load_plant_obj(
        "assets/fern_02_2k.blend/fern_02_2k.obj",
        fern_fallback,
        0.52,
        Vec3(-3.02, BENCH_TOP_Y + 0.24, 1.85)
    );

    world.add(
        std::make_shared<TriangleMesh>(
            std::move(bench_fern_a)
        )
    );

    // Specimen 2: calathea with broad ornamental leaves.
    add_bench_specimen_pot(-2.50, 2.35, 0.155, 0.20, 0.27);

    TriangleMesh bench_calathea = greenhouse_load_plant_obj(
        "assets/calathea_orbifolia_01_2k.blend/"
        "calathea_orbifolia_01_2k.obj",
        calathea_fallback,
        0.0,
        Vec3(-2.50, BENCH_TOP_Y + 0.26, 2.35),
        {
            "calathea_orbifolia_01_a",
            "calathea_orbifolia_01_b",
            "calathea_orbifolia_01_c",
            "calathea_orbifolia_01_d",
            "calathea_orbifolia_01_e"
        },
        0.55
    );

    world.add(
        std::make_shared<TriangleMesh>(
            std::move(bench_calathea)
        )
    );

    // Specimen 3: compact fern.
    add_bench_specimen_pot(-2.90, 2.90, 0.125, 0.165, 0.23);

    TriangleMesh bench_fern_b = greenhouse_load_plant_obj(
        "assets/fern_02_2k.blend/fern_02_2k.obj",
        fern_fallback,
        0.44,
        Vec3(-2.90, BENCH_TOP_Y + 0.22, 2.90)
    );

    world.add(
        std::make_shared<TriangleMesh>(
            std::move(bench_fern_b)
        )
    );

    // Naturalistic rear planting bed.
    // The bed edge wanders instead of running straight, and the
    // planting inside is layered and irregular so it reads as a
    // curated garden border rather than a nursery row.
    auto bed_soil_texture = std::make_shared<PerlinNoiseTexture>(
        Vec3(0.075, 0.052, 0.034),
        Vec3(0.185, 0.13, 0.085),
        5.0,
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
        0.8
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
        -3.10,
        -6.70,
        0.65
    );

    add_shrub(
        "assets/shrub_04_2k.blend/shrub_04_2k.obj",
        3.05,
        -6.75,
        0.70
    );

    // Low ferns knit the shrubs together at ground level.
    const auto add_bed_fern = [&](double x, double z, double height) {
        TriangleMesh bed_fern = greenhouse_load_plant_obj(
            "assets/fern_02_2k.blend/fern_02_2k.obj",
            fern_fallback,
            height,
            Vec3(x, 0.02, z)
        );

        world.add(
            std::make_shared<TriangleMesh>(
                std::move(bed_fern)
            )
        );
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
    // reflections and absorption all behave like real water.
    auto water_surface = std::make_shared<Dielectric>(
        1.33,
        Vec3(0.86, 0.95, 0.91),
        Vec3(0.9, 0.25, 0.15)
    );

    // The open pond gets wind-ruffled water: two slow swells plus
    // four chop waves perturb the surface normal, so reflections and
    // refractions break up like a real pond. The cistern and trough
    // keep still water on purpose.
    std::vector<RippledWaterMaterial::Wave> pond_waves = {
        {Vec3(1.0, 0.0, 0.30), 0.90, 0.034, 0.8},
        {Vec3(-0.55, 0.0, 0.90), 0.55, 0.020, 2.1},
        {Vec3(0.95, 0.0, -0.55), 0.34, 0.0120, 4.2},
        {Vec3(-0.30, 0.0, -1.0), 0.21, 0.0065, 1.3},
        {Vec3(1.0, 0.0, 0.10), 0.13, 0.0034, 5.4},
        {Vec3(-0.80, 0.0, 0.60), 0.08, 0.0018, 3.0}
    };

    auto pond_water = std::make_shared<RippledWaterMaterial>(
        water_surface,
        pond_waves,
        1.0
    );

    // Pond basin: dark sandy sediment mottled with silt. A darker
    // bottom keeps the sky sheen from washing the surface out, so
    // the pads and stones read against the water.
    // Pond basin: dark silt speckled with lighter sediment. A dark
    // bottom keeps the Fresnel reflection reading on the surface,
    // while the speckle stays visible through the clear water.
    auto basin_floor = std::make_shared<Lambertian>(
        std::make_shared<PerlinNoiseTexture>(
            Vec3(0.030, 0.028, 0.024),
            Vec3(0.135, 0.120, 0.095),
            4.0,
            2,
            4171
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
        TriangleMesh rock = greenhouse_load_plant_obj(
            "assets/rock_moss_set_01_2k.blend/rock_moss_set_01_2k.obj",
            rock_fallback,
            0.0,
            Vec3(x, base_y, z),
            { rock_name },
            width
        );

        world.add(
            std::make_shared<TriangleMesh>(
                std::move(rock)
            )
        );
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
        TriangleMesh clump = greenhouse_load_plant_obj(
            "assets/moss_01_2k.blend/moss_01_2k.obj",
            moss_fallback,
            size,
            Vec3(x, y, z),
            { clump_name },
            0.0,
            greenhouse_plant_tint(x, z, size)
        );

        world.add(
            std::make_shared<TriangleMesh>(
                std::move(clump)
            )
        );
    };

    // Around the cistern.

    // At the pachira base.
    add_moss("moss_01_d_LOD0", -0.45, 0.02, -5.80, 0.08);
    add_moss("moss_01_g_LOD0", 0.50, 0.02, -5.65, 0.07);
    add_moss("moss_01_tall_a_LOD0", 0.05, 0.02, -5.45, 0.06);
    add_moss("moss_01_e_LOD0", -0.20, 0.02, -5.90, 0.075);

    // Rear bed ground layer.
    add_moss("moss_01_f_LOD0", -2.55, 0.02, -6.90, 0.09);
    add_moss("moss_01_h_LOD0", -1.55, 0.02, -7.05, 0.08);
    add_moss("moss_01_i_LOD0", -0.55, 0.02, -6.85, 0.075);
    add_moss("moss_01_g_LOD0", 1.45, 0.02, -6.95, 0.085);
    add_moss("moss_01_j_LOD0", 2.10, 0.02, -6.80, 0.08);
    add_moss("moss_01_i_LOD0", 2.95, 0.02, -7.00, 0.09);
    add_moss("moss_01_c_LOD0", -3.20, 0.02, -6.65, 0.07);
    add_moss("moss_01_tall_b_LOD0", 1.30, 0.02, -7.25, 0.095);

    // Along the side wall bases.
    add_moss("moss_01_a_LOD0", -3.30, 0.005, -2.20, 0.075);
    add_moss("moss_01_b_LOD0", -3.35, 0.005, -4.90, 0.08);
    add_moss("moss_01_f_LOD0", 3.30, 0.005, -4.30, 0.075);
    add_moss("moss_01_e_LOD0", 3.35, 0.005, -1.10, 0.07);

    // Beside the trough.
    add_moss("moss_01_f_LOD0", 2.45, 0.005, 3.35, 0.07);
    add_moss("moss_01_h_LOD0", 3.30, 0.005, 2.15, 0.075);

    // Layered planting pass: the imported shrub 01 variants knit
    // the bed into a deep understory, ferns climb the wall bases,
    // and periwinkle accents edge the walkway.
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
        TriangleMesh plant = greenhouse_load_plant_obj(
            "assets/shrub_01_2k.blend/shrub_01_2k.obj",
            shrub_fallback,
            height,
            Vec3(x, base_y, z),
            { "shrub_01_" + variant + "_LOD0" },
            0.0,
            greenhouse_plant_tint(x, z, 13.0)
        );

        world.add(
            std::make_shared<TriangleMesh>(
                std::move(plant)
            )
        );
    };

    const auto add_shrub02 = [&](
        const std::string& variant,
        double x,
        double z,
        double height,
        double base_y
    ) {
        TriangleMesh plant = greenhouse_load_plant_obj(
            "assets/shrub_02_2k.blend/shrub_02_2k.obj",
            shrub_fallback,
            height,
            Vec3(x, base_y, z),
            { "shrub_02_" + variant + "_LOD0" },
            0.0,
            greenhouse_plant_tint(x, z, 17.0)
        );

        world.add(
            std::make_shared<TriangleMesh>(
                std::move(plant)
            )
        );
    };

    const auto add_nettle = [&](
        const std::string& variant,
        double x,
        double z,
        double height,
        double base_y
    ) {
        TriangleMesh plant = greenhouse_load_plant_obj(
            "assets/nettle_plant_2k.blend/nettle_plant_2k.obj",
            shrub_fallback,
            height,
            Vec3(x, base_y, z),
            { "nettle_plant_" + variant + "_LOD0" },
            0.0,
            greenhouse_plant_tint(x, z, 23.0)
        );

        world.add(
            std::make_shared<TriangleMesh>(
                std::move(plant)
            )
        );
    };

    const auto add_weed = [&](
        const std::string& variant,
        double x,
        double z,
        double height,
        double base_y
    ) {
        TriangleMesh plant = greenhouse_load_plant_obj(
            "assets/weed_plant_02_2k.blend/weed_plant_02_2k.obj",
            shrub_fallback,
            height,
            Vec3(x, base_y, z),
            { "weed_plant_02_" + variant + "_LOD0" },
            0.0,
            greenhouse_plant_tint(x, z, 29.0)
        );

        world.add(
            std::make_shared<TriangleMesh>(
                std::move(plant)
            )
        );
    };

    const auto add_periwinkle = [&](
        const std::string& variant,
        double x,
        double z,
        double height,
        double base_y
    ) {
        TriangleMesh plant = greenhouse_load_plant_obj(
            "assets/periwinkle_plant_2k.blend/"
            "periwinkle_plant_2k.obj",
            periwinkle_fallback,
            height,
            Vec3(x, base_y, z),
            { "periwinkle_plant_" + variant + "_LOD0" },
            0.0,
            greenhouse_plant_tint(x, z, 31.0)
        );

        world.add(
            std::make_shared<TriangleMesh>(
                std::move(plant)
            )
        );
    };

    // Rear understory, filled between the established shrubs.
    add_shrub01("b", 0.00, -6.88, 0.70, 0.02);
    add_shrub01("c", -1.68, -7.12, 0.75, 0.02);
    add_shrub01("d", 1.70, -7.02, 0.80, 0.02);
    add_shrub01("e", -3.15, -7.18, 0.60, 0.02);
    add_shrub01("a", 2.85, -7.05, 0.72, 0.02);
    add_shrub01("h", -2.85, -7.32, 0.55, 0.02);
    add_shrub01("i", 1.78, -7.22, 0.50, 0.02);

    // Side wall bases: ferns rise over the moss layer.
    add_bed_fern(-3.55, -0.30, 0.72);
    add_bed_fern(-3.25, -5.70, 0.66);
    add_bed_fern(3.25, -0.15, 0.72);
    add_bed_fern(3.30, -4.60, 0.68);
    add_shrub01("f", -3.12, -3.80, 0.62, 0.005);
    add_shrub01("g", 3.15, 1.10, 0.70, 0.005);

    // Periwinkle border along the walkway edges.
    add_periwinkle("01", 1.02, 2.30, 0.44, 0.005);
    add_periwinkle("02", -1.05, 1.90, 0.38, 0.005);
    add_periwinkle("03", 1.08, 0.55, 0.40, 0.005);
    add_periwinkle("04", -0.98, -0.35, 0.46, 0.005);
    add_periwinkle("05", 1.05, -1.65, 0.38, 0.005);
    add_periwinkle("06", -1.06, -3.35, 0.42, 0.005);
    add_periwinkle("01", 1.02, -3.70, 0.45, 0.005);
    add_periwinkle("02", -1.20, -6.70, 0.42, 0.02);
    add_periwinkle("03", 2.10, -6.72, 0.40, 0.02);
    add_periwinkle("04", -0.85, -5.30, 0.42, 0.005);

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
        fern_soil
    ));

    world.add(std::make_shared<Quad>(
        Vec3(-2.69, 0.333, 2.72),
        Vec3(-0.20, 0.0, 0.0),
        Vec3(0.0, 0.0, -0.20),
        fern_soil
    ));

    add_periwinkle("05", -3.24, 2.00, 0.20, 0.333);
    add_periwinkle("06", -2.79, 2.62, 0.18, 0.333);

    // Tropical ground layer: continuous planted beds run along both
    // walls from the rear border up to the entrance corners, so the
    // house reads as jungle growth instead of arranged pots.
    const auto add_side_bed_segment = [&](
        double z0,
        double z1,
        double walkway_edge,
        int side,
        bool with_curb
    ) {
        const double soil_inner = side * walkway_edge;
        const double soil_outer = side * 4.02;

        world.add(std::make_shared<Quad>(
            Vec3(soil_inner, 0.012, z1),
            Vec3(soil_outer - soil_inner, 0.0, 0.0),
            Vec3(0.0, 0.0, z0 - z1),
            bed_soil
        ));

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
                stone
            );
        }
    };

    // Left wall beds (the display bench backs onto the last strip).
    add_side_bed_segment(-9.95, -8.05, 1.10, -1, true);
    add_side_bed_segment(-8.05, -6.45, 1.10, -1, true);
    add_side_bed_segment(-6.45, -4.45, 1.10, -1, true);
    add_side_bed_segment(-4.45, -2.45, 1.04, -1, true);
    add_side_bed_segment(-2.45, -0.45, 1.12, -1, true);
    add_side_bed_segment(-0.45, 1.25, 1.06, -1, true);
    add_side_bed_segment(1.25, 3.50, 2.47, -1, false);

    // Right wall beds (the water trough sits inside the bed).
    add_side_bed_segment(-9.95, -8.05, 1.10, 1, true);
    add_side_bed_segment(-8.05, -6.45, 1.08, 1, true);
    add_side_bed_segment(-6.45, -4.45, 1.10, 1, true);
    add_side_bed_segment(-4.45, -2.45, 1.16, 1, true);
    add_side_bed_segment(-2.45, -0.45, 1.06, 1, true);
    add_side_bed_segment(-0.45, 1.55, 1.10, 1, true);
    add_side_bed_segment(1.55, 3.45, 1.04, 1, true);

    // Artificial pond: an irregular man-made lake sunk into the
    // left bed, ringed with stone and dotted with lily pads. The
    // basin sits slightly back from the walkway so the whole water
    // surface reads from the entrance view.
    constexpr double POND_SCALE = 1.18;

    // Sixteen lobes with strong radius variation: the basin reads
    // as an irregular dug lake rather than a stamped circle.
    const std::vector<double> pond_base_radii = {
        0.85, 1.12, 0.90, 0.70, 0.95, 1.20, 1.40, 1.24,
        1.05, 0.80, 0.95, 1.22, 1.05, 0.82, 0.95, 0.85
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
    // as pieced stone edging.
    const int kerb_count = 42;

    const auto pond_radius_at = [&](double angle) {
        const double two_pi = 6.28318530717958647692;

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
            6.28318530717958647692
            * (static_cast<double>(i) + (fraction - 0.5) * 0.6)
            / static_cast<double>(kerb_count);

        const double ring_radius =
            pond_radius_at(angle)
            + (0.05 + 0.09 * fraction);

        const double stone_radius =
            0.095 + 0.07 * fraction;

        const double stone_height =
            0.075 + 0.025 * fraction;

        greenhouse_add_octagon_prism(
            world,
            pond_center_x + std::cos(angle) * ring_radius,
            -0.020,
            stone_height,
            pond_center_z + std::sin(angle) * ring_radius,
            stone_radius,
            stone
        );
    }

    greenhouse_add_polygon_disc(
        world,
        pond_center_x,
        0.03,
        pond_center_z,
        pond_offset(-0.02 * POND_SCALE),
        basin_floor
    );

    // Dark liner collar just outside the water edge: reads as the
    // pond liner and gives the waterline a wet dark band.
    auto pond_liner = std::make_shared<Lambertian>(
        Vec3(0.028, 0.026, 0.024)
    );

    greenhouse_add_polygon_ring(
        world,
        pond_center_x,
        pond_center_z,
        0.020,
        0.084,
        pond_offset(0.002 * POND_SCALE),
        pond_offset(0.018 * POND_SCALE),
        pond_liner
    );

    greenhouse_add_polygon_prism(
        world,
        pond_center_x,
        pond_center_z,
        0.02,
        0.085,
        pond_radii,
        pond_water
    );

    // Rocks in and around the water: imported irregular stones in a
    // wet dark granite, some fully submerged and some breaking the
    // surface, so the pond bottom no longer reads as round balls.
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
        TriangleMesh rock = greenhouse_load_plant_obj(
            "assets/rock_moss_set_01_2k.blend/rock_moss_set_01_2k.obj",
            pond_rock_fallback,
            0.0,
            Vec3(x, base_y, z),
            { rock_name },
            width
        );

        world.add(
            std::make_shared<TriangleMesh>(
                std::move(rock)
            )
        );
    };

    // Boulder island: the imported lichen boulder stands in the
    // pond itself, half submerged, with smaller wet rocks around it.
    TriangleMesh pond_boulder = greenhouse_load_plant_obj(
        "assets/boulder_01_2k.blend/boulder_01_2k.obj",
        pond_rock_fallback,
        0.0,
        Vec3(-2.95, 0.00, -0.40),
        { "boulder_01_LOD0" },
        0.75
    );

    world.add(
        std::make_shared<TriangleMesh>(
            std::move(pond_boulder)
        )
    );

    add_pond_rock("rock_moss_set_01_rock02", -1.35, -0.30, 0.24, 0.020);
    add_pond_rock("rock_moss_set_01_rock04", -1.52, -0.12, 0.22, 0.020);
    add_pond_rock("rock_moss_set_01_rock03", -2.24, 0.38, 0.17, 0.025);
    add_pond_rock("rock_moss_set_01_rock05", -3.15, 0.42, 0.20, 0.020);
    add_pond_rock("rock_moss_set_01_rock06", -1.92, -0.62, 0.15, 0.030);
    add_pond_rock("rock_moss_set_01_rock01", -2.42, -0.10, 0.13, 0.030);

    // Lily pads float on the pond surface: a generated radial-vein
    // diffuse texture whose luminance also drives a bump map, so the
    // veins and domed centre shade like a real leaf surface.
    auto lily_pad_texture = std::make_shared<ImageTexture>(
        "assets/textures/lily_pad.ppm",
        true,
        false,
        TextureAddressMode::Repeat
    );

    // The bump uses a blurred copy of the vein texture: the full-
    // frequency texture has unbounded gradient where the veins
    // converge at the centre, which flips normals skyward.
    auto lily_pad_height = std::make_shared<ImageTexture>(
        "assets/textures/lily_pad_height.ppm",
        true,
        false,
        TextureAddressMode::Repeat
    );

    auto lily_pad = std::make_shared<BumpMappedMaterial>(
        std::make_shared<Lambertian>(lily_pad_texture),
        lily_pad_height,
        0.35
    );

    const auto add_lily_pad = [&](double x, double z, double radius) {
        // Multi-layer: waxy clearcoat over the bumped leaf surface.
        auto pad_material = std::make_shared<TintedMaterial>(
            std::make_shared<ClearcoatMaterial>(
                lily_pad,
                1.35,
                0.22
            ),
            greenhouse_plant_tint(x, z, 47.0)
        );

        greenhouse_add_lily_pad(
            world,
            x,
            0.089,
            z,
            radius,
            pad_material,
            static_cast<int>(
                std::lround(
                    (x + 7.0) * 53.0 + (z + 11.0) * 29.0
                )
            )
        );
    };

    add_lily_pad(-2.45, 0.25, 0.12);
    add_lily_pad(-1.80, -0.28, 0.19);
    add_lily_pad(-1.58, 0.22, 0.10);
    add_lily_pad(-2.10, -0.22, 0.17);
    add_lily_pad(-1.72, -0.42, 0.09);
    add_lily_pad(-1.88, 0.32, 0.12);
    add_lily_pad(-1.95, -0.75, 0.12);
    add_lily_pad(-1.45, -0.15, 0.085);
    add_lily_pad(-2.95, 0.35, 0.13);
    add_lily_pad(-2.20, 0.55, 0.07);
    add_lily_pad(-1.70, -0.60, 0.075);

    // Emergent reeds at the rim: tall thin blades rising from the
    // shallow margins sell the "dug lake" look.
    auto reed_material = std::make_shared<PrincipledBSDF>(
        Vec3(0.16, 0.34, 0.10),
        0.0,
        0.55
    );

    const auto add_reed_clump = [&](double x, double z, int seed) {
        for (int i = 0; i < 9; ++i) {
            const double value = std::sin(
                seed * 12.9898 + i * 37.719
            ) * 43758.5453;

            const double fraction = value - std::floor(value);

            const double angle =
                6.28318530717958647692 * static_cast<double>(i) / 9.0
                + 0.8 * fraction;

            const double spread = 0.05 + 0.09 * fraction;

            const double height = 0.52 + 0.36 * fraction;

            greenhouse_add_leaf(
                world,
                Vec3(x + 0.06 * std::cos(angle), 0.02,
                     z + 0.06 * std::sin(angle)),
                Vec3(
                    spread * std::cos(angle),
                    height,
                    spread * std::sin(angle)
                ),
                0.032 + 0.012 * fraction,
                -0.05,
                (i % 3 == 0) ? vine_a : reed_material,
                false
            );
        }
    };

    add_reed_clump(-1.85, -1.30, 21);
    add_reed_clump(-3.28, -0.72, 33);
    add_reed_clump(-2.98, 1.05, 45);

    // Two lotus flowers: small rosettes of pale petals with a warm
    // centre, standing on the largest pads.
    auto flower_core = std::make_shared<PrincipledBSDF>(
        Vec3(0.85, 0.62, 0.18),
        0.0,
        0.55
    );

    auto petal_outer = std::make_shared<PrincipledBSDF>(
        Vec3(0.90, 0.72, 0.88),
        0.0,
        0.50
    );

    auto petal_inner = std::make_shared<PrincipledBSDF>(
        Vec3(0.96, 0.93, 0.96),
        0.0,
        0.50
    );

    auto flower_stem = std::make_shared<PrincipledBSDF>(
        Vec3(0.13, 0.28, 0.09),
        0.0,
        0.55
    );

    const auto add_lily_flower = [&](double x, double z, int seed) {
        // The bloom rises on a stem out of the water.
        greenhouse_add_octagon_prism(
            world,
            x,
            0.020,
            0.125,
            z,
            0.008,
            flower_stem
        );

        // Outer ring: pinker petals spread with gaps so water shows
        // between them instead of a solid white mass.
        for (int i = 0; i < 7; ++i) {
            const double value = std::sin(
                seed * 12.9898 + i * 37.719
            ) * 43758.5453;

            const double fraction = value - std::floor(value);

            const double angle =
                6.28318530717958647692
                * (static_cast<double>(i) + 0.4 * fraction) / 7.0;

            greenhouse_add_petal(
                world,
                Vec3(x, 0.122, z),
                Vec3(
                    0.095 * std::cos(angle),
                    0.050 + 0.015 * fraction,
                    0.095 * std::sin(angle)
                ),
                0.036,
                14.0,
                0.016,
                petal_outer
            );
        }

        // Inner ring: whiter petals cupping upward around the core.
        for (int i = 0; i < 5; ++i) {
            const double value = std::sin(
                seed * 26.5432 + i * 43.117
            ) * 43758.5453;

            const double fraction = value - std::floor(value);

            const double angle =
                6.28318530717958647692
                * (static_cast<double>(i) + 0.5) / 5.0
                + 0.3 * fraction;

            greenhouse_add_petal(
                world,
                Vec3(x, 0.125, z),
                Vec3(
                    0.044 * std::cos(angle),
                    0.115 + 0.02 * fraction,
                    0.044 * std::sin(angle)
                ),
                0.032,
                18.0,
                0.010,
                petal_inner
            );
        }

        // Stamens: a ring of golden filaments around the core, so
        // the centre reads as a flower rather than a bare ball.
        for (int i = 0; i < 5; ++i) {
            const double value = std::sin(
                seed * 39.8712 + i * 51.317
            ) * 43758.5453;

            const double fraction = value - std::floor(value);

            const double angle =
                6.28318530717958647692
                * (static_cast<double>(i) + 0.3 * fraction) / 5.0;

            greenhouse_add_petal(
                world,
                Vec3(x, 0.150, z),
                Vec3(
                    0.017 * std::cos(angle),
                    0.048 + 0.012 * fraction,
                    0.017 * std::sin(angle)
                ),
                0.008,
                6.0,
                0.004,
                flower_core
            );
        }

        world.add(std::make_shared<Sphere>(
            Vec3(x, 0.162, z),
            0.011,
            flower_core
        ));
    };

    add_lily_flower(-1.80, -0.28, 71);
    add_lily_flower(-2.20, 0.55, 83);
    add_lily_flower(-1.58, 0.22, 97);

    // Rockery: large mossy boulders massed behind the far rim of
    // the pond, framed by the water from the entrance view.
    add_rock("rock_moss_set_01_rock03", -2.85, -2.15, 1.10, 0.0);
    add_rock("rock_moss_set_01_rock01", -1.60, -1.35, 0.85, 0.0);
    add_rock("rock_moss_set_01_rock05", -3.45, -2.00, 0.60, 0.0);
    add_rock("rock_moss_set_01_rock06", -3.15, -1.70, 0.45, 0.0);

    add_moss("moss_01_c_LOD0", -2.80, 0.42, -2.10, 0.09);
    add_moss("moss_01_f_LOD0", -2.25, 0.30, -2.42, 0.08);

    // Left bed planting: ferns rising out of the ground layer.
    add_ground_fern(-3.15, 0.55, 0.75, 0.02);
    add_ground_fern(-3.15, -2.20, 0.70, 0.02);
    add_ground_fern(-2.85, -3.55, 0.80, 0.02);
    add_ground_fern(-3.20, -5.05, 0.95, 0.02);
    add_ground_fern(-3.15, 2.60, 0.85, 0.02);
    add_moss("moss_01_f_LOD0", -3.50, 0.02, 0.28, 0.08);
    add_moss("moss_01_d_LOD0", -1.35, 0.02, -1.90, 0.08);
    add_moss("moss_01_j_LOD0", -2.45, 0.02, -3.15, 0.075);
    add_moss("moss_01_g_LOD0", -1.55, 0.02, -4.40, 0.085);
    add_moss("moss_01_a_LOD0", -3.25, 0.02, -5.60, 0.075);
    add_periwinkle("05", -1.15, -2.60, 0.36, 0.02);
    add_periwinkle("02", -1.30, 0.60, 0.34, 0.02);
    add_periwinkle("04", -3.45, -0.75, 0.38, 0.02);

    // Right bed planting.
    add_ground_fern(3.10, -1.95, 0.85, 0.02);
    add_ground_fern(3.20, 2.00, 0.75, 0.02);
    add_ground_fern(3.15, -4.90, 0.90, 0.02);
    add_calathea(1.60, -1.20, 0.02);
    add_calathea(1.45, -4.90, 0.02);
    add_shrub01("b", 1.30, 2.10, 0.60, 0.02);
    add_shrub01("h", 2.60, -4.30, 0.70, 0.02);
    add_moss("moss_01_e_LOD0", 1.25, 0.02, -0.60, 0.08);
    add_moss("moss_01_i_LOD0", 2.20, 0.02, -1.75, 0.085);
    add_moss("moss_01_c_LOD0", 3.30, 0.02, -0.65, 0.075);
    add_moss("moss_01_h_LOD0", 1.45, 0.02, -3.90, 0.08);
    add_moss("moss_01_tall_a_LOD0", 2.85, 0.02, -3.10, 0.075);
    add_moss("moss_01_f_LOD0", 1.15, 0.02, 1.60, 0.075);
    add_periwinkle("06", 1.15, -2.80, 0.38, 0.02);
    add_periwinkle("03", 1.10, 1.30, 0.36, 0.02);
    add_periwinkle("01", 3.30, 1.20, 0.38, 0.02);
    add_periwinkle("05", 2.10, 2.85, 0.36, 0.02);

    // Entrance corners framed with planted foliage.
    add_shrub01("d", 1.90, 3.40, 0.55, 0.02);
    add_ground_fern(3.15, 3.30, 0.80, 0.02);
    add_moss("moss_01_tall_b_LOD0", -2.60, 0.02, 3.00, 0.075);
    add_moss("moss_01_i_LOD0", -3.30, 0.02, 1.60, 0.08);

    // Jungle packing pass: clumps overlap their neighbours so the
    // beds read as one continuous canopy instead of single plants.
    add_ground_fern(-3.25, -2.80, 1.15, 0.02);
    add_ground_fern(-3.30, 0.30, 0.95, 0.02);
    add_ground_fern(-3.05, 0.90, 1.05, 0.02);
    add_ground_fern(-2.60, -4.85, 1.30, 0.02);
    add_ground_fern(-2.55, -5.85, 1.35, 0.02);
    add_ground_fern(2.95, -4.10, 1.20, 0.02);
    add_ground_fern(3.20, -5.75, 1.25, 0.02);
    add_shrub01("e", -2.90, -2.20, 0.75, 0.02);
    add_shrub01("f", -1.40, -1.60, 0.70, 0.005);
    add_shrub01("i", -1.35, -3.30, 0.72, 0.02);
    add_shrub01("h", 3.15, -3.30, 0.75, 0.02);
    add_calathea(-2.20, -4.40, 0.02);
    add_calathea(2.30, -5.60, 0.02);
    add_shrub(
        "assets/shrub_03_2k.blend/shrub_03_2k.obj",
        -2.70,
        -5.60,
        1.50
    );

    add_shrub(
        "assets/shrub_04_2k.blend/shrub_04_2k.obj",
        2.70,
        -5.60,
        1.30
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

                // Keep-out: pond and its stone kerb.
                const double pond_dx = px + 2.10;
                const double pond_dz = pz;

                if (pond_dx * pond_dx
                        + pond_dz * pond_dz < 4.15) {
                    continue;
                }

                // Keep-out: rockery massed behind the pond rim.
                if (px > -3.90 && px < -1.72 &&
                    pz > -3.00 && pz < -1.45) {
                    continue;
                }

                // Keep-out: stacked-stone sculpture pedestal.
                const double sculpture_dx = px - 1.42;
                const double sculpture_dz = pz + 0.70;

                if (sculpture_dx * sculpture_dx
                        + sculpture_dz * sculpture_dz < 0.42) {
                    continue;
                }

                // Keep-out: exhibition plinth.
                if (px > 1.32 && px < 3.05 &&
                    pz > -3.45 && pz < -1.95) {
                    continue;
                }

                // Keep-out: water trough.
                if (px > 2.99 && px < 4.16 &&
                    pz > 2.20 && pz < 3.42) {
                    continue;
                }

                // Keep-out: display bench.
                if (px > -4.10 && px < -2.35 &&
                    pz > 1.15 && pz < 3.30) {
                    continue;
                }

                // Keep-out: monstera planter and pachira pot.
                const double monstera_dx = px - 2.70;
                const double monstera_dz = pz - 1.55;

                if (monstera_dx * monstera_dx
                        + monstera_dz * monstera_dz < 1.15) {
                    continue;
                }

                const double pachira_dz = pz + 6.15;

                if (px * px + pachira_dz * pachira_dz < 0.60) {
                    continue;
                }

                // Keep-out: walkway and stone curbs.
                if (std::abs(px) < 1.25) {
                    continue;
                }

                const bool near_wall =
                    std::abs(px) > 3.10;

                if (zone == 0) {
                    // Fern bed: ferns dominate, nettle and weed
                    // knit the ground between them.
                    if (pick_c < 0.50) {
                        const double height =
                            near_wall
                                ? 0.75 + 0.20 * pick_b
                                : 0.80 + 0.45 * pick_b;

                        add_ground_fern(
                            px,
                            pz,
                            height,
                            0.02
                        );
                    } else if (pick_c < 0.75) {
                        add_nettle(
                            (pick_a < 0.5)
                                ? "small_a"
                                : "small_b",
                            px,
                            pz,
                            0.50 + 0.30 * pick_b,
                            0.02
                        );
                    } else {
                        add_weed(
                            (pick_a < 0.25)
                                ? "a"
                                : (pick_a < 0.5)
                                    ? "b"
                                    : (pick_a < 0.75)
                                        ? "c"
                                        : "e",
                            px,
                            pz,
                            0.30 + 0.12 * pick_b,
                            0.02
                        );
                    }
                } else if (zone == 1) {
                    // Broadleaf bed: calatheas and shrubs build a
                    // continuous paddle-leaf canopy.
                    if (pick_c < 0.32 && !near_wall) {
                        add_calathea(px, pz, 0.02);
                    } else if (pick_c < 0.58) {
                        add_shrub02(
                            (pick_a < 0.25)
                                ? "a"
                                : (pick_a < 0.5)
                                    ? "b"
                                    : (pick_a < 0.75)
                                        ? "c"
                                        : "d",
                            px,
                            pz,
                            near_wall
                                ? 0.80 + 0.15 * pick_b
                                : 0.85 + 0.30 * pick_b,
                            0.02
                        );
                    } else if (pick_c < 0.80) {
                        add_nettle(
                            (pick_a < 0.33)
                                ? "medium_a"
                                : (pick_a < 0.66)
                                    ? "medium_b"
                                    : "small_a",
                            px,
                            pz,
                            0.55 + 0.30 * pick_b,
                            0.02
                        );
                    } else {
                        add_weed(
                            (pick_a < 0.25)
                                ? "a"
                                : (pick_a < 0.5)
                                    ? "c"
                                    : (pick_a < 0.75)
                                        ? "d"
                                        : "e",
                            px,
                            pz,
                            0.30 + 0.12 * pick_b,
                            0.02
                        );
                    }
                } else {
                    // Shrub border along the rear wall.
                    if (pick_c < 0.40) {
                        add_shrub02(
                            (pick_a < 0.25)
                                ? "b"
                                : (pick_a < 0.5)
                                    ? "c"
                                    : (pick_a < 0.75)
                                        ? "d"
                                        : "a",
                            px,
                            pz,
                            0.90 + 0.35 * pick_b,
                            0.02
                        );
                    } else if (pick_c < 0.70) {
                        add_ground_fern(
                            px,
                            pz,
                            0.85 + 0.35 * pick_b,
                            0.02
                        );
                    } else {
                        add_nettle(
                            (pick_a < 0.5)
                                ? "medium_a"
                                : "tall_a",
                            px,
                            pz,
                            0.75 + 0.30 * pick_b,
                            0.02
                        );
                    }
                }
            }

            ++column_index;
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
    add_shrub02("c", -2.35, -6.35, 1.05, 0.02);
    add_shrub02("d", -1.30, -6.30, 0.90, 0.02);
    add_weed("a", -1.45, -4.35, 0.35, 0.02);
    add_weed("c", -1.55, -5.55, 0.32, 0.02);
    add_weed("d", -3.25, -4.60, 0.30, 0.02);
    // Left bed, mid strip between pond and rear border.
    add_nettle("tall_a", -1.50, -1.90, 1.00, 0.02);
    add_weed("e", -1.30, -2.90, 0.30, 0.02);
    add_ground_fern(-2.75, -3.35, 1.15, 0.02);
    add_moss("moss_01_c_LOD0", -3.35, 0.02, 0.35, 0.08);
    add_weed("b", -1.42, -0.95, 0.30, 0.02);
    // Right bed, rear and mid.
    add_nettle("tall_a", 1.50, -2.70, 1.05, 0.02);
    add_nettle("tall_b", 1.30, -4.10, 1.00, 0.02);
    add_nettle("medium_a", 3.30, -1.85, 0.75, 0.02);
    add_nettle("small_a", 1.32, 0.40, 0.50, 0.02);
    add_shrub02("b", 3.20, 0.30, 0.90, 0.02);
    add_shrub02("c", 1.15, -5.85, 1.00, 0.02);
    add_shrub02("d", 2.95, -6.10, 0.95, 0.02);
    add_weed("c", 1.30, -5.35, 0.30, 0.02);
    add_weed("d", 3.30, -4.90, 0.30, 0.02);
    add_weed("e", 1.20, -6.35, 0.30, 0.02);
    add_weed("a", 1.10, -3.60, 0.30, 0.02);
    add_moss("moss_01_tall_a_LOD0", 1.32, 0.02, -2.10, 0.085);
    add_moss("moss_01_d_LOD0", 2.95, 0.02, -2.95, 0.09);
    // Right bed, front and entrance.
    add_nettle("medium_b", 1.15, 2.60, 0.75, 0.02);
    add_weed("b", 1.75, 3.20, 0.30, 0.02);
    add_ground_fern(1.25, -0.20, 0.95, 0.02);
    // Rear bed fill between the pachira and the shrubs.
    add_nettle("medium_a", -0.55, -7.15, 0.75, 0.02);
    add_nettle("small_a", 0.55, -7.30, 0.50, 0.02);
    add_weed("a", -0.85, -6.60, 0.30, 0.02);
    add_weed("e", -1.60, -6.50, 0.30, 0.02);

    // Final ground-cover fill over the remaining bare patches.
    add_weed("b", 1.95, -2.55, 0.30, 0.02);
    add_weed("c", 2.45, -1.60, 0.30, 0.02);
    add_weed("d", 2.65, -0.35, 0.30, 0.02);
    add_nettle("small_a", -1.30, -3.75, 0.50, 0.02);
    add_nettle("small_b", 2.30, 2.85, 0.50, 0.02);
    add_periwinkle("01", 1.40, -1.70, 0.36, 0.02);
    add_periwinkle("04", -1.35, -3.35, 0.36, 0.02);
    add_moss("moss_01_g_LOD0", -3.10, 0.02, -1.25, 0.085);
    add_moss("moss_01_h_LOD0", -1.45, 0.02, -3.10, 0.085);
    add_moss("moss_01_i_LOD0", 2.15, 0.02, -3.05, 0.085);
    add_moss("moss_01_j_LOD0", 1.60, 0.02, -0.35, 0.085);
    add_moss("moss_01_a_LOD0", 2.55, 0.02, 1.45, 0.085);
    add_moss("moss_01_b_LOD0", -1.55, 0.02, -5.95, 0.085);
    add_moss("moss_01_c_LOD0", 1.05, 0.02, 2.45, 0.085);
    add_moss("moss_01_d_LOD0", 3.25, 0.02, 2.75, 0.08);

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

    for (int i = 0; i < 20; ++i) {
        const double pick = std::sin(i * 12.9898 + 7.7)
            * 43758.5453;

        const double fraction = pick - std::floor(pick);

        const double leaf_x =
            -0.60 + 1.20 * std::abs(std::sin(i * 78.233 + 1.3));

        const double leaf_z =
            3.10 - 4.60 * fraction;

        add_fallen_leaf(
            leaf_x,
            0.112 + 0.004 * std::sin(leaf_x * 91.0 + leaf_z),
            leaf_z,
            0.07 + 0.05 * fraction,
            6.28318530717958647692 * fraction,
            i % 3
        );
    }

    // A few leaves blown onto the pond surface.
    add_fallen_leaf(-1.55, 0.0875, 0.05, 0.080, 1.1, 1);
    add_fallen_leaf(-2.30, 0.0875, 0.80, 0.075, 2.6, 0);
    add_fallen_leaf(-1.75, 0.0875, 0.42, 0.065, 4.2, 2);
    add_fallen_leaf(-2.75, 0.0875, 0.60, 0.085, 5.0, 1);

    // Island trees outside the glazing give the background a real
    // forest canopy instead of open lawn.
    const auto add_exterior_tree = [&](double x, double z, double height) {
        TriangleMesh tree = ObjLoader::load_file(
            "assets/island_tree_02_2k.blend/island_tree_02_2k.obj",
            exterior_foliage,
            height,
            Vec3(x, 0.0, z),
            { "island_tree_02_LOD1" }
        );

        world.add(
            std::make_shared<TriangleMesh>(
                std::move(tree)
            )
        );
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

    // Zone fills: left bed fern zone, right bed broadleaf zone,
    // rear shrub border. Spacing is tight enough that canopies
    // merge into continuous masses.
    fill_bed(-3.60, -1.30, -9.85, -0.85, 0.44, 11, 0);
    fill_bed(1.28, 3.98, -9.85, 3.30, 0.50, 23, 1);
    fill_bed(-3.60, 3.60, -10.85, -9.95, 0.42, 37, 2);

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
    // sculptural centrepiece of the mid ground.
    greenhouse_add_octagon_prism(
        world,
        1.50,
        0.012,
        1.15,
        -0.70,
        0.380,
        stone
    );

    // The statue uses the imported normal map for surface detail:
    // the flat OBJ variant drops the MTL so every face shares the
    // normal-mapped stone material below.
    auto pedestal_cap = std::make_shared<PrincipledBSDF>(
        Vec3(0.30, 0.19, 0.11),
        1.0,
        0.45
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
    auto statue_material = std::make_shared<ClearcoatMaterial>(
        std::make_shared<NormalMappedMaterial>(
            std::make_shared<PrincipledBSDF>(
                Vec3(0.44, 0.28, 0.15),
                1.0,
                0.38
            ),
            statue_normal,
            0.85
        ),
        1.5,
        0.12
    );

    TriangleMesh gothic_statue = greenhouse_load_plant_obj(
        "assets/gothic_statue_2k.blend/gothic_statue_2k_flat.obj",
        statue_material,
        0.95,
        Vec3(1.50, 1.165, -0.70),
        { "gothic_statue" }
    );

    world.add(
        std::make_shared<TriangleMesh>(
            std::move(gothic_statue)
        )
    );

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
