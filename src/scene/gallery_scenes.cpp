#include <stdexcept>
#include <string>
#include <vector>

#include "scene/render_config.h"

#include "geometry/constant_medium.h"
#include "geometry/hittable_list.h"
#include "geometry/inhomogeneous_medium.h"
#include "geometry/mesh.h"
#include "geometry/obj_loader.h"
#include "geometry/quad.h"
#include "geometry/sphere.h"
#include "materials/bump_mapped_material.h"
#include "materials/clearcoat_material.h"
#include "materials/dielectric.h"
#include "materials/diffuse_light.h"
#include "materials/image_texture.h"
#include "materials/lambertian.h"
#include "materials/metal.h"
#include "materials/normal_mapped_lambertian.h"
#include "materials/principled.h"
#include "materials/textured_material.h"
#include "materials/texture.h"
#include "materials/texture_transform.h"
#include "output/output_paths.h"
#include "scene/greenhouse_scene.h"

// Feature gallery: small, self-contained scenes that each isolate a
// group of the announced features, so a figure built from the panels
// shows exactly what the renderer does. Every panel renders with
//   path_tracer --scene gallery --test <name>
// and writes results/renders/gallery_<name>.ppm, with the hyphens of
// the panel name spelled as underscores.

static struct GalleryPanel {
    const char* name;
    GalleryKind kind;
} const kPanels[] = {
    {"light-point", GalleryKind::LightPoint},
    {"light-bsdf-only", GalleryKind::LightBsdfOnly},
    {"light-mis", GalleryKind::LightMis},
    {"materials", GalleryKind::MaterialsLineup},
    {"principled-grid", GalleryKind::PrincipledGrid},
    {"textures-plain", GalleryKind::TexturesPlain},
    {"textures-mapped", GalleryKind::TexturesMapped},
    {"textures-aliased", GalleryKind::TexturesAliased},
    {"textures-filtered", GalleryKind::TexturesFiltered},
    {"hdr-rainforest", GalleryKind::HdrRainforest},
    {"hdr-sky", GalleryKind::HdrSky},
    {"hdr-forest", GalleryKind::HdrForest},
    {"volumes", GalleryKind::Volumes},
    {"camera-1spp", GalleryKind::CameraOneSample},
    {"camera-pinhole", GalleryKind::CameraPinhole},
    {"camera-thin-lens", GalleryKind::CameraThinLens},
    {"bvh-scene", GalleryKind::BvhScene},
    {"bvh-mesh", GalleryKind::BvhMesh},
};

static const char* const kTextureDirectory = "assets/gallery/";
static const char* const kRainforestEnvironment =
    "assets/environments/rainforest_trail_2k.hdr";
static const char* const kSkyEnvironment =
    "assets/environments/kloofendal_48d_partly_cloudy_puresky_2k.hdr";
static const char* const kForestEnvironment =
    "assets/environments/mossy_forest_2k.hdr";

bool parse_gallery_kind(const std::string& name, GalleryKind& kind) {
    for (const GalleryPanel& panel : kPanels) {
        if (name == panel.name) {
            kind = panel.kind;
            return true;
        }
    }

    return false;
}

std::string gallery_panel_names() {
    std::string names;

    for (const GalleryPanel& panel : kPanels) {
        if (!names.empty()) {
            names += "|";
        }

        names += panel.name;
    }

    return names;
}

// Textures authored by scripts/make_gallery_textures.py.
static std::shared_ptr<const Texture> gallery_texture(
    const char* filename,
    bool mipmaps = true,
    TextureAddressMode address_mode = TextureAddressMode::Clamp
) {
    return std::make_shared<ImageTexture>(
        std::string(kTextureDirectory) + filename,
        mipmaps,
        false,
        address_mode
    );
}

// A closed box with outward-facing normals; each face maps the full
// UV unit square, so a texture appears once per face.
static void gallery_box(
    HittableList& world,
    const Vec3& minimum,
    const Vec3& maximum,
    std::shared_ptr<const Material> material
) {
    const Vec3 extent = maximum - minimum;

    // Front (+z) and back (-z) faces.
    world.add(std::make_shared<Quad>(
        Vec3(minimum.x, minimum.y, maximum.z),
        Vec3(extent.x, 0.0, 0.0),
        Vec3(0.0, extent.y, 0.0),
        material
    ));

    world.add(std::make_shared<Quad>(
        Vec3(maximum.x, minimum.y, minimum.z),
        Vec3(-extent.x, 0.0, 0.0),
        Vec3(0.0, extent.y, 0.0),
        material
    ));

    // Left (-x) and right (+x) faces.
    world.add(std::make_shared<Quad>(
        Vec3(minimum.x, minimum.y, maximum.z),
        Vec3(0.0, 0.0, -extent.z),
        Vec3(0.0, extent.y, 0.0),
        material
    ));

    world.add(std::make_shared<Quad>(
        Vec3(maximum.x, minimum.y, minimum.z),
        Vec3(0.0, 0.0, extent.z),
        Vec3(0.0, extent.y, 0.0),
        material
    ));

    // Top and bottom faces.
    world.add(std::make_shared<Quad>(
        Vec3(minimum.x, maximum.y, maximum.z),
        Vec3(extent.x, 0.0, 0.0),
        Vec3(0.0, 0.0, -extent.z),
        material
    ));

    world.add(std::make_shared<Quad>(
        Vec3(minimum.x, minimum.y, minimum.z),
        Vec3(extent.x, 0.0, 0.0),
        Vec3(0.0, 0.0, extent.z),
        material
    ));
}

static std::string gallery_output(const char* panel) {
    return OutputPaths::RenderDirectory + "gallery_" + panel + ".ppm";
}

static GallerySetup make_panel_base() {
    GallerySetup g;

    g.render.width = 960;
    g.render.height = 540;

    return g;
}

// ---------------------------------------------------------------------------
// Path tracing and lighting: one room, three lighting setups.
// ---------------------------------------------------------------------------

// A Cornell-style room with a ceiling light panel: diffuse, metal,
// glass and Principled spheres on two stone pedestals.
static HittableList make_gallery_room(bool with_area_light) {
    HittableList world;

    auto floor = std::make_shared<Lambertian>(
        Vec3(0.70, 0.69, 0.66));
    auto ceiling = std::make_shared<Lambertian>(
        Vec3(0.74, 0.74, 0.72));
    auto back_wall = std::make_shared<Lambertian>(
        Vec3(0.74, 0.74, 0.76));
    auto left_wall = std::make_shared<Lambertian>(
        Vec3(0.70, 0.12, 0.08));
    auto right_wall = std::make_shared<Lambertian>(
        Vec3(0.10, 0.45, 0.16));

    world.add(std::make_shared<Quad>(
        Vec3(-3.0, 0.0, 2.0), Vec3(6.0, 0.0, 0.0), Vec3(0.0, 0.0, -6.0),
        floor));
    world.add(std::make_shared<Quad>(
        Vec3(-3.0, 4.0, -4.0), Vec3(6.0, 0.0, 0.0), Vec3(0.0, 0.0, 6.0),
        ceiling));
    world.add(std::make_shared<Quad>(
        Vec3(-3.0, 0.0, -4.0), Vec3(6.0, 0.0, 0.0), Vec3(0.0, 4.0, 0.0),
        back_wall));
    world.add(std::make_shared<Quad>(
        Vec3(-3.0, 0.0, 2.0), Vec3(0.0, 0.0, -6.0), Vec3(0.0, 4.0, 0.0),
        left_wall));
    world.add(std::make_shared<Quad>(
        Vec3(3.0, 0.0, -4.0), Vec3(0.0, 0.0, 6.0), Vec3(0.0, 4.0, 0.0),
        right_wall));

    // The ceiling panel is either the area light or, for the point
    // light panel, an unlit fixture of the same size.
    auto panel_material = with_area_light
        ? static_cast<std::shared_ptr<const Material>>(
              std::make_shared<DiffuseLight>(Vec3(6.0, 5.8, 5.5)))
        : static_cast<std::shared_ptr<const Material>>(
              std::make_shared<Lambertian>(Vec3(0.16, 0.16, 0.17)));

    world.add(std::make_shared<Quad>(
        Vec3(-1.2, 3.98, -2.2),
        Vec3(2.4, 0.0, 0.0),
        Vec3(0.0, 0.0, 1.6),
        panel_material
    ));

    auto pedestal = std::make_shared<Lambertian>(
        Vec3(0.72, 0.66, 0.55));

    gallery_box(
        world, Vec3(-1.85, 0.0, -2.1), Vec3(-0.45, 0.65, -0.7), pedestal);
    gallery_box(
        world, Vec3(0.35, 0.0, -2.1), Vec3(1.75, 0.65, -0.7), pedestal);

    world.add(std::make_shared<Sphere>(
        Vec3(-1.15, 1.15, -1.4), 0.50,
        std::make_shared<Lambertian>(Vec3(0.80, 0.12, 0.08))));

    world.add(std::make_shared<Sphere>(
        Vec3(1.05, 1.12, -1.4), 0.47,
        std::make_shared<Metal>(Vec3(0.82, 0.86, 0.90), 0.08)));

    world.add(std::make_shared<Sphere>(
        Vec3(0.0, 0.44, -2.45), 0.42,
        std::make_shared<Dielectric>(
            1.5, Vec3(1.0, 1.0, 1.0), Vec3(0.9, 0.12, 0.45))));

    world.add(std::make_shared<Sphere>(
        Vec3(-0.05, 0.28, -0.45), 0.28,
        std::make_shared<PrincipledBSDF>(
            Vec3(0.85, 0.58, 0.16), 0.65, 0.24)));

    world.add(std::make_shared<Sphere>(
        Vec3(2.05, 0.34, -2.9), 0.34,
        std::make_shared<Lambertian>(Vec3(0.08, 0.16, 0.62))));

    return world;
}

static GallerySetup make_lighting_panel(GalleryKind kind) {
    GallerySetup g = make_panel_base();
    RenderSetup& s = g.render;

    s.max_depth = 12;
    s.use_environment = false;
    s.point_lights.clear();
    s.geometry = make_gallery_room(kind != GalleryKind::LightPoint);

    g.from = Vec3(2.4, 2.4, 7.2);
    g.at = Vec3(-0.2, 1.35, -1.6);
    g.fov = 30.0;

    if (kind == GalleryKind::LightPoint) {
        // A single point light: every shadow has a sharp edge.
        s.point_lights.emplace_back(
            Vec3(-0.6, 3.6, 0.2), Vec3(34.0, 32.0, 29.0));
        // A closed room lit by one small source converges slowly on
        // the walls, which are lit by indirect light only.
        s.samples = 1024;
        s.output = gallery_output("light_point");
        return g;
    }

    // The area panel is the only light. Both panels share the sample
    // budget, so the noise difference is the estimator's alone.
    s.samples = 32;

    if (kind == GalleryKind::LightBsdfOnly) {
        s.next_event_estimation = false;
        s.denoise = false;
        s.output = gallery_output("light_bsdf_only");
    } else {
        s.output_raw = gallery_output("light_mis_raw");
        s.output = gallery_output("light_mis");
    }

    return g;
}

// ---------------------------------------------------------------------------
// Materials.
// ---------------------------------------------------------------------------

static void gallery_use_sky(GallerySetup& g) {
    g.render.use_environment = true;
    g.render.environment_file = kSkyEnvironment;
    g.render.environment_bilinear = true;
}

static GallerySetup make_materials_lineup() {
    GallerySetup g = make_panel_base();
    RenderSetup& s = g.render;

    gallery_use_sky(g);
    s.environment_intensity = 0.65;
    s.samples = 384;
    s.max_depth = 16;
    s.output = gallery_output("materials");

    HittableList& world = s.geometry;

    // A checker floor gives the glass something structured to
    // refract; a checker panel behind the glass pair repeats that
    // contrast at eye level, where the dispersion fringes show.
    auto checker = std::make_shared<UVCheckerTexture>(
        56.0, Vec3(0.84, 0.82, 0.78), Vec3(0.58, 0.56, 0.53));

    world.add(std::make_shared<Quad>(
        Vec3(-14.0, 0.0, 9.0), Vec3(28.0, 0.0, 0.0), Vec3(0.0, 0.0, -28.0),
        std::make_shared<Lambertian>(checker)));

    world.add(std::make_shared<Quad>(
        Vec3(-1.3, 0.0, -1.6), Vec3(2.6, 0.0, 0.0), Vec3(0.0, 2.6, 0.0),
        std::make_shared<Lambertian>(std::make_shared<UVCheckerTexture>(
            8.0, Vec3(0.95, 0.95, 0.95), Vec3(0.04, 0.04, 0.04)))));

    const double radius = 0.5;

    // Lambertian diffuse.
    world.add(std::make_shared<Sphere>(
        Vec3(-3.25, radius, 0.0), radius,
        std::make_shared<Lambertian>(Vec3(0.75, 0.12, 0.08))));

    // Metal reflection.
    world.add(std::make_shared<Sphere>(
        Vec3(-1.95, radius, 0.0), radius,
        std::make_shared<Metal>(Vec3(0.92, 0.93, 0.95), 0.02)));

    // Dielectric transmission against the same glass with
    // per-channel refractive indices (chromatic dispersion).
    world.add(std::make_shared<Sphere>(
        Vec3(-0.65, radius, 0.0), radius,
        std::make_shared<Dielectric>(1.5)));

    world.add(std::make_shared<Sphere>(
        Vec3(0.65, radius, 0.0), radius,
        std::make_shared<Dielectric>(
            1.5,
            Vec3(1.0, 1.0, 1.0),
            Vec3(0.0, 0.0, 0.0),
            Vec3(-0.05, 0.0, 0.05)
        )));

    // Multi-layer clearcoat: the same matte paint, bare and under a
    // glossy coat.
    auto paint = std::make_shared<PrincipledBSDF>(
        Vec3(0.55, 0.03, 0.02), 0.0, 0.55);

    world.add(std::make_shared<Sphere>(
        Vec3(1.95, radius, 0.0), radius, paint));

    world.add(std::make_shared<Sphere>(
        Vec3(3.25, radius, 0.0), radius,
        std::make_shared<ClearcoatMaterial>(paint, 1.5, 0.04)));

    // A small overhead softbox: its reflection is a crisp highlight
    // under the coat and a broad sheen on the bare paint.
    world.add(std::make_shared<Quad>(
        Vec3(-0.9, 5.6, 6.0), Vec3(1.8, 0.0, 0.0), Vec3(0.0, 0.0, 1.2),
        std::make_shared<DiffuseLight>(Vec3(6.0, 5.8, 5.6))
    ));

    g.from = Vec3(0.0, 2.0, 8.2);
    g.at = Vec3(0.0, 0.6, 0.0);
    g.fov = 30.0;

    return g;
}

static GallerySetup make_principled_grid() {
    GallerySetup g = make_panel_base();
    RenderSetup& s = g.render;

    gallery_use_sky(g);
    s.environment_intensity = 0.7;
    s.samples = 384;
    s.max_depth = 16;
    s.output = gallery_output("principled_grid");

    HittableList& world = s.geometry;

    world.add(std::make_shared<Quad>(
        Vec3(-14.0, 0.0, 9.0), Vec3(28.0, 0.0, 0.0), Vec3(0.0, 0.0, -28.0),
        std::make_shared<Lambertian>(Vec3(0.05, 0.05, 0.055))));

    // Metallic runs left to right, roughness front to back.
    constexpr int kSteps = 5;
    constexpr double kSpacing = 1.15;
    constexpr double kRadius = 0.5;

    for (int metallic_step = 0; metallic_step < kSteps;
         ++metallic_step) {
        for (int roughness_step = 0; roughness_step < kSteps;
             ++roughness_step) {
            const double metallic =
                static_cast<double>(metallic_step) / (kSteps - 1);

            const double roughness =
                0.08 + 0.23 * roughness_step;

            world.add(std::make_shared<Sphere>(
                Vec3(
                    (metallic_step - 2) * kSpacing,
                    kRadius,
                    -roughness_step * kSpacing
                ),
                kRadius,
                std::make_shared<PrincipledBSDF>(
                    Vec3(0.82, 0.50, 0.24), metallic, roughness
                )
            ));
        }
    }

    g.from = Vec3(0.0, 4.3, 5.3);
    g.at = Vec3(0.0, 0.3, -2.4);
    g.fov = 44.0;

    return g;
}

// ---------------------------------------------------------------------------
// Textures: one scene, with and without the mapping features.
// ---------------------------------------------------------------------------

static GallerySetup make_textures_panel(GalleryKind kind) {
    GallerySetup g = make_panel_base();
    RenderSetup& s = g.render;

    // Mipmapping matters where a pixel footprint covers many texels:
    // a high sample count averages the aliasing away on its own, so
    // the mipmap comparison is made at a few samples per pixel.
    const bool few_samples =
        kind == GalleryKind::TexturesAliased
        || kind == GalleryKind::TexturesFiltered;

    const bool mapped = kind != GalleryKind::TexturesPlain
        && kind != GalleryKind::TexturesAliased;

    s.samples = few_samples ? 8 : 256;
    s.denoise = !few_samples;
    s.max_depth = 12;
    s.use_environment = false;
    s.output = gallery_output(
        kind == GalleryKind::TexturesPlain ? "textures_plain"
        : kind == GalleryKind::TexturesAliased ? "textures_aliased"
        : kind == GalleryKind::TexturesFiltered ? "textures_filtered"
        : "textures_mapped");

    HittableList& world = s.geometry;

    // A room lit by a soft ceiling panel, plus a low side light whose
    // raking angle reveals surface relief.
    auto wall = std::make_shared<Lambertian>(Vec3(0.30, 0.30, 0.31));

    world.add(std::make_shared<Quad>(
        Vec3(-9.0, 5.0, 7.0), Vec3(18.0, 0.0, 0.0), Vec3(0.0, 0.0, -18.0),
        wall));
    world.add(std::make_shared<Quad>(
        Vec3(-9.0, 0.0, -6.0), Vec3(18.0, 0.0, 0.0), Vec3(0.0, 5.0, 0.0),
        wall));
    world.add(std::make_shared<Quad>(
        Vec3(-9.0, 0.0, 7.0), Vec3(0.0, 0.0, -13.0), Vec3(0.0, 5.0, 0.0),
        wall));
    world.add(std::make_shared<Quad>(
        Vec3(9.0, 0.0, -6.0), Vec3(0.0, 0.0, 13.0), Vec3(0.0, 5.0, 0.0),
        wall));

    world.add(std::make_shared<Quad>(
        Vec3(-4.0, 4.98, -5.0),
        Vec3(8.0, 0.0, 0.0),
        Vec3(0.0, 0.0, 6.0),
        std::make_shared<DiffuseLight>(Vec3(1.6, 1.55, 1.5))
    ));

    s.point_lights.emplace_back(
        Vec3(-6.0, 1.3, 1.4), Vec3(190.0, 176.0, 158.0));

    // Floor: the tile texture repeats eighteen times across the
    // room. With mipmaps off only the base level is sampled, and the
    // hatch inside each tile aliases into moire at a distance.
    auto tiles = gallery_texture(
        "tiles_color.ppm", mapped, TextureAddressMode::Repeat);

    world.add(std::make_shared<Quad>(
        Vec3(-9.0, 0.0, 7.0), Vec3(18.0, 0.0, 0.0), Vec3(0.0, 0.0, -13.0),
        std::make_shared<Lambertian>(
            std::make_shared<TextureTransform>(tiles, 18.0, 18.0)
        )
    ));

    // Color texture: a UV checker, once per cube face.
    gallery_box(
        world,
        Vec3(-3.3, 0.0, -1.6),
        Vec3(-2.1, 1.2, -0.4),
        std::make_shared<Lambertian>(std::make_shared<UVCheckerTexture>(
            8.0, Vec3(0.95, 0.12, 0.08), Vec3(0.95, 0.85, 0.12)
        ))
    );

    // Relief plaques: the left one is shaded with a tangent-space
    // normal map, the right one is bump mapped from the height field
    // the normal map was derived from.
    auto stone = std::make_shared<Lambertian>(Vec3(0.62, 0.56, 0.48));

    std::shared_ptr<const Material> normal_plaque = stone;
    std::shared_ptr<const Material> bump_plaque = stone;

    if (mapped) {
        normal_plaque = std::make_shared<NormalMappedMaterial>(
            stone, gallery_texture("bricks_normal.ppm"), 1.0);

        bump_plaque = std::make_shared<BumpMappedMaterial>(
            stone, gallery_texture("bricks_height.ppm"), 0.035);
    }

    gallery_box(
        world, Vec3(-1.3, 0.0, -1.75), Vec3(-0.1, 1.2, -1.55), normal_plaque);

    gallery_box(
        world, Vec3(0.1, 0.0, -1.75), Vec3(1.3, 1.2, -1.55), bump_plaque);

    // Attribute maps: albedo, metallic and roughness textures drive
    // a Principled sphere, so the bare-metal patches reflect like a
    // mirror while the painted ones stay matte.
    std::shared_ptr<const Material> sphere_material =
        std::make_shared<PrincipledBSDF>(
            Vec3(0.82, 0.83, 0.86), 1.0, 0.35);

    if (mapped) {
        sphere_material = std::make_shared<TexturedMaterial>(
            std::make_shared<PrincipledBSDF>(
                Vec3(1.0, 1.0, 1.0),
                1.0,
                0.35,
                Vec3(0.04, 0.04, 0.04),
                gallery_texture("paint_metallic.ppm"),
                gallery_texture("paint_roughness.ppm")
            ),
            gallery_texture("paint_color.ppm")
        );
    }

    world.add(std::make_shared<Sphere>(
        Vec3(2.7, 0.6, -1.0), 0.6, sphere_material));

    // The low-sample pair looks along an empty stretch of floor, so
    // the only noise in the frame is the texture's.
    if (few_samples) {
        g.from = Vec3(6.5, 1.2, 4.0);
        g.at = Vec3(7.0, 0.0, -5.0);
    } else {
        g.from = Vec3(0.0, 1.7, 3.9);
        g.at = Vec3(0.0, 0.75, -1.2);
    }

    g.fov = 40.0;

    return g;
}

// ---------------------------------------------------------------------------
// Environment lighting: one scene under three HDR maps.
// ---------------------------------------------------------------------------

static GallerySetup make_hdr_panel(GalleryKind kind) {
    GallerySetup g = make_panel_base();
    RenderSetup& s = g.render;

    gallery_use_sky(g);
    s.samples = 384;
    s.max_depth = 16;

    // Bright sky seen through leaves is a high-variance environment;
    // the two forest maps get more samples and a wider denoise filter.
    if (kind != GalleryKind::HdrSky) {
        s.samples = 512;
        s.denoise_color_sigma = 0.6;
    }

    const char* panel = "hdr_sky";

    if (kind == GalleryKind::HdrRainforest) {
        s.environment_file = kRainforestEnvironment;
        s.environment_intensity = 1.2;
        panel = "hdr_rainforest";
    } else if (kind == GalleryKind::HdrForest) {
        s.environment_file = kForestEnvironment;
        s.environment_intensity = 1.2;
        panel = "hdr_forest";
    }

    s.output = gallery_output(panel);

    HittableList& world = s.geometry;

    // A dark glossy floor mirrors the spheres and the environment.
    world.add(std::make_shared<Quad>(
        Vec3(-60.0, 0.0, 60.0),
        Vec3(120.0, 0.0, 0.0),
        Vec3(0.0, 0.0, -120.0),
        std::make_shared<PrincipledBSDF>(
            Vec3(0.05, 0.05, 0.055), 0.0, 0.22)
    ));

    const double radius = 0.6;

    // A mirror sphere shows the environment itself.
    world.add(std::make_shared<Sphere>(
        Vec3(-1.3, radius, 0.0), radius,
        std::make_shared<Metal>(Vec3(0.95, 0.95, 0.96), 0.0)));

    // Rough gold blends it into a highlight.
    world.add(std::make_shared<Sphere>(
        Vec3(0.0, radius, 0.0), radius,
        std::make_shared<PrincipledBSDF>(
            Vec3(0.90, 0.68, 0.30), 1.0, 0.28)));

    // Glossy paint takes the environment's diffuse light and colour.
    world.add(std::make_shared<Sphere>(
        Vec3(1.3, radius, 0.0), radius,
        std::make_shared<PrincipledBSDF>(
            Vec3(0.65, 0.04, 0.03), 0.0, 0.12)));

    g.from = Vec3(0.0, 1.5, 5.0);
    g.at = Vec3(0.0, 0.7, 0.0);
    g.fov = 36.0;

    return g;
}

// ---------------------------------------------------------------------------
// Participating media.
// ---------------------------------------------------------------------------

static GallerySetup make_volumes_panel() {
    GallerySetup g = make_panel_base();
    RenderSetup& s = g.render;

    s.samples = 512;
    s.max_depth = 16;
    s.use_environment = false;
    s.output = gallery_output("volumes");

    HittableList& world = s.geometry;

    // A dark stage: the only light is a single lamp high above, so the
    // media are seen by their single scattering.
    auto floor = std::make_shared<Lambertian>(Vec3(0.16, 0.155, 0.15));
    auto backdrop = std::make_shared<Lambertian>(Vec3(0.03, 0.03, 0.035));

    world.add(std::make_shared<Quad>(
        Vec3(-14.0, 0.0, 16.0), Vec3(28.0, 0.0, 0.0), Vec3(0.0, 0.0, -30.0),
        floor));
    world.add(std::make_shared<Quad>(
        Vec3(-14.0, 0.0, -12.0), Vec3(28.0, 0.0, 0.0), Vec3(0.0, 20.0, 0.0),
        backdrop));
    world.add(std::make_shared<Quad>(
        Vec3(-14.0, 0.0, 16.0), Vec3(0.0, 0.0, -28.0), Vec3(0.0, 20.0, 0.0),
        backdrop));
    world.add(std::make_shared<Quad>(
        Vec3(14.0, 0.0, -12.0), Vec3(0.0, 0.0, 28.0), Vec3(0.0, 20.0, 0.0),
        backdrop));
    world.add(std::make_shared<Quad>(
        Vec3(-14.0, 20.0, -12.0), Vec3(28.0, 0.0, 0.0), Vec3(0.0, 0.0, 28.0),
        backdrop));

    s.point_lights.emplace_back(
        Vec3(-2.5, 10.5, 5.0), Vec3(450.0, 437.0, 420.0));

    // The spheres span a couple of wavelengths of the inhomogeneous
    // density field, so its structure is visible inside them.
    const double radius = 2.0;
    const double height = 2.3;
    // A low single-scattering albedo keeps the multiple scattering
    // from washing the density variations out to flat white.
    const Vec3 mist(0.50, 0.52, 0.55);

    // Homogeneous fog: one density everywhere in the sphere.
    world.add(std::make_shared<ConstantMedium>(
        std::make_shared<Sphere>(Vec3(-4.8, height, 0.0), radius, nullptr),
        0.5,
        mist
    ));

    // Inhomogeneous fog: delta tracking through a density field that
    // varies across the sphere.
    world.add(std::make_shared<InhomogeneousMedium>(
        std::make_shared<Sphere>(Vec3(0.0, height, 0.0), radius, nullptr),
        1.0,
        mist
    ));

    // Volumetric emission: the same wispy medium, glowing.
    world.add(std::make_shared<InhomogeneousMedium>(
        std::make_shared<Sphere>(Vec3(4.8, height, 0.0), radius, nullptr),
        0.6,
        Vec3(0.25, 0.25, 0.25),
        Vec3(1.6, 0.50, 0.10)
    ));

    // Opaque balls hung inside the top of the two lit volumes. The
    // lamp's light reaches the fog and floor behind them only after
    // passing through the medium, so their shadows are attenuated by
    // the fog they cross (volumetric alpha shadow) instead of cut out
    // sharply, and the floor under each volume is a grey patch rather
    // than black.
    auto white = std::make_shared<Lambertian>(Vec3(0.80, 0.80, 0.78));

    world.add(std::make_shared<Sphere>(
        Vec3(-4.8, height + 0.9, 0.40), 0.30, white));
    world.add(std::make_shared<Sphere>(
        Vec3(0.0, height + 0.9, 0.30), 0.30, white));

    g.from = Vec3(0.0, 3.4, 14.5);
    g.at = Vec3(0.0, 2.1, 0.0);
    g.fov = 40.0;

    return g;
}

// ---------------------------------------------------------------------------
// Camera: anti-aliasing and depth of field.
// ---------------------------------------------------------------------------

static GallerySetup make_camera_panel(GalleryKind kind) {
    GallerySetup g = make_panel_base();
    RenderSetup& s = g.render;

    gallery_use_sky(g);
    s.environment_intensity = 0.35;
    s.max_depth = 12;
    s.point_lights.emplace_back(
        Vec3(3.5, 7.0, 3.0), Vec3(250.0, 238.0, 220.0));

    HittableList& world = s.geometry;

    // A checker floor and thin white sticks: both alias badly at one
    // sample per pixel.
    world.add(std::make_shared<Quad>(
        Vec3(-12.0, 0.0, 12.0), Vec3(24.0, 0.0, 0.0), Vec3(0.0, 0.0, -24.0),
        std::make_shared<Lambertian>(std::make_shared<UVCheckerTexture>(
            20.0, Vec3(0.60, 0.58, 0.54), Vec3(0.20, 0.19, 0.18)
        ))));

    auto stick = std::make_shared<Lambertian>(Vec3(0.85, 0.85, 0.84));

    for (int index = 0; index < 6; ++index) {
        const double z = 0.5 - 1.1 * index;

        gallery_box(
            world,
            Vec3(-2.62, 0.0, z - 0.02),
            Vec3(-2.58, 1.5, z + 0.02),
            stick
        );
    }

    // A row of spheres receding from the camera.
    static const Vec3 kColors[5] = {
        Vec3(0.80, 0.10, 0.08),
        Vec3(0.90, 0.72, 0.08),
        Vec3(0.10, 0.55, 0.14),
        Vec3(0.08, 0.22, 0.75),
        Vec3(0.50, 0.12, 0.62),
    };

    static const Vec3 kCenters[5] = {
        Vec3(-0.9, 0.5, 0.6),
        Vec3(0.2, 0.5, -1.4),
        Vec3(-0.3, 0.5, -3.4),
        Vec3(0.5, 0.5, -5.4),
        Vec3(-0.2, 0.5, -7.4),
    };

    for (int index = 0; index < 5; ++index) {
        world.add(std::make_shared<Sphere>(
            kCenters[index], 0.5,
            std::make_shared<Lambertian>(kColors[index])));
    }

    // An imported fern with alpha-cutout leaves: its shadow is the
    // leaf shapes, not the quads that carry them.
    world.add(std::make_shared<TriangleMesh>(
        ObjLoader::load_file(
            "assets/fern_02_2k.blend/fern_02_2k.obj",
            std::make_shared<PrincipledBSDF>(
                Vec3(0.075, 0.24, 0.055), 0.0, 0.52),
            1.5,
            Vec3(1.55, 0.0, 0.5),
            {"fern_02_b"}
        )
    ));

    g.from = Vec3(1.9, 1.75, 5.6);
    g.at = Vec3(-0.1, 0.55, -2.6);
    g.fov = 38.0;

    if (kind == GalleryKind::CameraOneSample) {
        // Pinhole, one jittered sample per pixel: stair-stepped
        // edges and broken thin geometry.
        s.samples = 1;
        s.denoise = false;
        s.output = gallery_output("camera_1spp");
    } else {
        // Averaging the jittered samples filters the edges.
        s.samples = 512;
        g.aperture = 0.0;

        if (kind == GalleryKind::CameraThinLens) {
            // A thin lens focused on the middle sphere.
            g.aperture = 0.22;
            g.focus = 9.3;
            s.output = gallery_output("camera_thin_lens");
        } else {
            s.output = gallery_output("camera_pinhole");
        }
    }

    return g;
}

// ---------------------------------------------------------------------------
// SAH BVH drawn over a render.
// ---------------------------------------------------------------------------

static GallerySetup make_bvh_panel(GalleryKind kind) {
    GallerySetup g = make_panel_base();
    RenderSetup& s = g.render;

    s.bvh_overlay = true;

    if (kind == GalleryKind::BvhScene) {
        // The full greenhouse, with the top-level object BVH over it.
        // An exterior overview keeps the root box inside the frame;
        // lighting matches the greenhouse render.
        s.geometry = make_greenhouse_scene();
        s.samples = 64;
        s.max_depth = 24;
        s.point_lights.clear();
        s.point_lights.emplace_back(
            Vec3(17.0, 15.0, 19.0), Vec3(7300.0, 6900.0, 6000.0));
        s.environment_intensity = 0.85;
        s.denoise_color_sigma = 0.7;
        s.firefly_clamp = 5.0;
        //
        // Only the nodes over the house itself are drawn: the sun
        // disc and the exterior trees sit far outside it and would
        // drag their boxes across the whole frame.
        s.bvh_overlay_max_depth = 5;
        s.bvh_overlay_focus = AABB(
            Vec3(-4.6, 0.0, -11.6), Vec3(4.6, 6.6, 4.6));
        s.output = gallery_output("bvh_scene");

        g.from = Vec3(10.5, 8.5, 13.5);
        g.at = Vec3(-0.3, 1.8, -3.6);
        g.fov = 45.0;

        return g;
    }

    // One imported mesh, with the SAH BVH over its own triangles.
    gallery_use_sky(g);
    s.environment_file = kRainforestEnvironment;
    s.samples = 192;
    s.max_depth = 16;
    s.bvh_overlay_max_depth = 6;
    s.bvh_overlay_dim = 0.55;
    s.output = gallery_output("bvh_mesh");

    HittableList& world = s.geometry;

    auto statue = std::make_shared<TriangleMesh>(
        ObjLoader::load_file(
            "assets/gothic_statue_2k.blend/gothic_statue_2k_flat.obj",
            std::make_shared<PrincipledBSDF>(
                Vec3(0.62, 0.58, 0.52), 0.0, 0.70),
            1.6,
            Vec3(0.0, 0.9, 0.0),
            {"gothic_statue"}
        )
    );

    world.add(statue);
    s.bvh_focus_mesh = statue;

    gallery_box(
        world,
        Vec3(-0.45, 0.0, -0.45),
        Vec3(0.45, 0.9, 0.45),
        std::make_shared<Lambertian>(Vec3(0.60, 0.56, 0.50))
    );

    world.add(std::make_shared<Quad>(
        Vec3(-14.0, 0.0, 9.0), Vec3(28.0, 0.0, 0.0), Vec3(0.0, 0.0, -28.0),
        std::make_shared<Lambertian>(Vec3(0.34, 0.36, 0.30))));

    g.from = Vec3(2.2, 1.9, 3.4);
    g.at = Vec3(0.0, 1.75, 0.0);
    g.fov = 34.0;

    return g;
}

GallerySetup make_gallery_scene(GalleryKind kind) {
    switch (kind) {
        case GalleryKind::LightPoint:
        case GalleryKind::LightBsdfOnly:
        case GalleryKind::LightMis:
            return make_lighting_panel(kind);

        case GalleryKind::MaterialsLineup:
            return make_materials_lineup();

        case GalleryKind::PrincipledGrid:
            return make_principled_grid();

        case GalleryKind::TexturesPlain:
        case GalleryKind::TexturesMapped:
        case GalleryKind::TexturesAliased:
        case GalleryKind::TexturesFiltered:
            return make_textures_panel(kind);

        case GalleryKind::HdrRainforest:
        case GalleryKind::HdrSky:
        case GalleryKind::HdrForest:
            return make_hdr_panel(kind);

        case GalleryKind::Volumes:
            return make_volumes_panel();

        case GalleryKind::CameraOneSample:
        case GalleryKind::CameraPinhole:
        case GalleryKind::CameraThinLens:
            return make_camera_panel(kind);

        case GalleryKind::BvhScene:
        case GalleryKind::BvhMesh:
            return make_bvh_panel(kind);
    }

    throw std::invalid_argument("Unknown gallery panel.");
}
