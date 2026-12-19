#include "scene/scene_factory.h"
#include "geometry/constant_medium.h"
#include "geometry/inhomogeneous_medium.h"
#include "geometry/obj_loader.h"
#include "geometry/quad.h"
#include "geometry/sphere.h"
#include "materials/diffuse_light.h"
#include "materials/image_texture.h"
#include "materials/lambertian.h"
#include "output/output_paths.h"
#include "scene/greenhouse_scene.h"
#include "scene/obj_scene.h"
#include "scene/showcase_scene.h"
#include "scene/test_scene.h"

RenderSetup make_render_setup(const SceneRequest& request) {
    RenderSetup s;
    s.point_lights.emplace_back(
        Vec3(-1, 2.8, -.8), Vec3(18, 12, 7));

    Vec3 from(4, 2.35, 5.8);
    Vec3 at(0, 1.45, -1.7);
    Vec3 up(0, 1, 0);
    double fov = 42;
    double aperture = .10;
    double focus = 8.6;

    if (request.scene == SceneKind::Showcase) {
        s.geometry = make_showcase_scene();
        s.output = OutputPaths::RenderDirectory + "showcase_scene.ppm";
    } else if (request.scene == SceneKind::Greenhouse) {
        s.width = 960;
        s.height = 540;
        s.samples = 288;
        s.max_depth = 24;
        // Eye-level interior view from the entrance: pulled back and
        // widened so the left pond, both planted borders and the deep
        // hall vista share one frame.
        from = Vec3(1.10, 1.88, 3.72);
        at = Vec3(-0.35, 1.22, -4.80);
        fov = 52;
        s.geometry = make_greenhouse_scene();
        s.output = OutputPaths::RenderDirectory + "greenhouse_scene.ppm";
        s.point_lights.clear();
        // A high warm sun acts as the directional key light; its
        // shadow rays rake through the roof glazing and cast the
        // frame pattern onto the floor. A point keeps the shadow
        // rays deterministic: an area sun's stochastic Fresnel
        // passage through the glazing turns every surface into
        // speckle, which no sample budget can wash out.
        s.point_lights.emplace_back(
            Vec3(17.0, 15.0, 19.0),
            Vec3(7300.0, 6900.0, 6000.0)
        );
        // The forest sky only fills the shadows; the sun carries
        // the highlights. A slight aperture gives photographic DOF
        // with the foreground pond kept near the focal plane.
        s.environment_intensity = 0.85;
        aperture = 0.006;
        focus = 8.0;
        // The dense foliage and the dielectric glazing generate high
        // per-pixel variance that the a-trous denoiser otherwise
        // turns into blocky patches; a wider color sigma and a lower
        // firefly clamp smooth the through-glass regions.
        s.denoise_color_sigma = 0.7;
        s.firefly_clamp = 5.0;
    } else if (request.scene == SceneKind::Gallery) {
        // Panels carry their own render settings and camera.
        GallerySetup gallery = make_gallery_scene(request.gallery);

        s = std::move(gallery.render);

        from = gallery.from;
        at = gallery.at;
        up = gallery.up;
        fov = gallery.fov;
        aperture = gallery.aperture;
        focus = gallery.focus;
    } else {
        switch (request.test) {
        case TestKind::Mipmap:
        case TestKind::MipmapNoFilter: {
            s.width = 320; s.height = 240;
            s.samples = 16; s.max_depth = 8;
            from = Vec3(0, 0, 3.2); at = Vec3(0, 0, 0);
            fov = 40; aperture = 0; focus = 1;
            const bool filtered = request.test == TestKind::Mipmap;
            auto texture = std::make_shared<ImageTexture>(
                "assets/tests/textures/bump_test.ppm", filtered);
            auto material = std::make_shared<Lambertian>(texture);
            s.geometry.add(std::make_shared<Sphere>(
                Vec3(0, 0, 0), 1, material));
            s.output = OutputPaths::RenderDirectory
                + (filtered ? "mipmap_test.ppm" : "mipmap_test_lod0.ppm");
            break;
        }
        case TestKind::UV: {
            s.height = 360; s.samples = 64; s.max_depth = 12;
            from = Vec3(3.2, 2.4, 4.2); at = Vec3(0, 0, 0);
            fov = 38; aperture = 0; focus = 1;
            auto texture = std::make_shared<UVCheckerTexture>(
                8, Vec3(.95, .12, .08), Vec3(.95, .85, .12));
            auto material = std::make_shared<Lambertian>(texture);
            TriangleMesh mesh = ObjLoader::load_file(
                "assets/tests/models/uv_test.obj", material);
            s.geometry.add(std::make_shared<TriangleMesh>(std::move(mesh)));
            s.output = OutputPaths::RenderDirectory + "uv_test.ppm";
            break;
        }
        case TestKind::Volume: {
            s.width = 320; s.height = 270;
            s.samples = 128; s.max_depth = 12;
            s.geometry = make_showcase_scene();
            auto boundary = std::make_shared<Sphere>(
                Vec3(0, 1.5, -1.8), 1.05, nullptr);
            s.geometry.add(std::make_shared<ConstantMedium>(
                boundary, .9, Vec3(.85, .92, 1)));
            s.output = OutputPaths::RenderDirectory + "volume_test.ppm";
            break;
        }
        case TestKind::InhomogeneousVolume: {
            s.width = 320; s.height = 270;
            s.samples = 128; s.max_depth = 12;
            s.use_environment = false;
            s.point_lights.clear();
            auto floor = std::make_shared<Lambertian>(Vec3(.75, .75, .75));
            s.geometry.add(std::make_shared<Quad>(
                Vec3(-4, 0, 2), Vec3(8, 0, 0), Vec3(0, 0, -8), floor));
            auto light = std::make_shared<DiffuseLight>(Vec3(4, 4, 4));
            s.geometry.add(std::make_shared<Quad>(
                Vec3(-1.5, 3.8, -2.8), Vec3(3, 0, 0),
                Vec3(0, 0, 2), light));
            auto boundary = std::make_shared<Sphere>(
                Vec3(0, 1.5, -1.8), 1.05, nullptr);
            s.geometry.add(std::make_shared<InhomogeneousMedium>(
                boundary, .55, Vec3(.85, .92, 1)));

            // Volumetric emission demo: a small glowing fog volume
            // inside the same test frame.
            auto glow_boundary = std::make_shared<Sphere>(
                Vec3(0.7, 1.3, 0.4), 0.55, nullptr);
            s.geometry.add(std::make_shared<InhomogeneousMedium>(
                glow_boundary, 0.9, Vec3(0.3, 0.3, 0.3),
                Vec3(2.0, 0.9, 0.35)));

            s.output = OutputPaths::RenderDirectory
                + "inhomogeneous_volume_test.ppm";
            break;
        }
        case TestKind::OBJ:
            if (request.obj_path.empty()) {
                throw std::invalid_argument("OBJ test requires an OBJ path.");
            }
            from = Vec3(4, -6, 4); at = Vec3(0, 0, .8);
            up = Vec3(0, 0, 1); fov = 38;
            aperture = 0; focus = 1;
            s.geometry = make_obj_scene(request.obj_path);
            s.output = OutputPaths::RenderDirectory + "obj_scene.ppm";
            break;
        case TestKind::Materials:
            s.geometry = make_material_test_scene();
            s.output = OutputPaths::RenderDirectory + "material_test.ppm";
            break;
        }
    }

    if (request.draft) {
        s.samples = 24;
        s.max_depth = 16;

        const std::size_t extension = s.output.rfind(".ppm");
        if (extension != std::string::npos) {
            s.output.insert(extension, "_draft");
        }
    }

    if (request.preview) {
        s.width = std::max(1, s.width / 2);
        s.height = std::max(1, s.height / 2);
        s.samples = 48;
        s.max_depth = 16;

        const std::size_t extension = s.output.rfind(".ppm");
        if (extension != std::string::npos) {
            s.output.insert(extension, "_preview");
        }
    }

    if (request.width > 0) {
        s.width = request.width;
    }

    if (request.height > 0) {
        s.height = request.height;
    }

    if (request.samples > 0) {
        s.samples = request.samples;
    }

    if (request.rr_depth > 0) {
        s.russian_roulette_start_depth = request.rr_depth;
    }

    if (request.environment_bilinear) {
        s.environment_bilinear = true;
    }

    // --output names the file exactly; a raw companion follows its stem.
    if (!request.output.empty()) {
        if (!s.output_raw.empty()) {
            const std::string stem =
                request.output.substr(0, request.output.rfind(".ppm"));
            s.output_raw = stem + "_raw.ppm";
        }

        s.output = request.output;
    }

    const double aspect =
        static_cast<double>(s.width) / static_cast<double>(s.height);
    s.camera = std::make_shared<Camera>(
        from, at, up, fov, aspect, aperture, focus);
    return s;
}
