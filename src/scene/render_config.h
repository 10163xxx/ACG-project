#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "camera/camera.h"
#include "geometry/hittable_list.h"
#include "materials/point_light.h"

class TriangleMesh;

enum class SceneKind { Showcase, Greenhouse, Test, Gallery };
enum class TestKind {
    UV, Volume, InhomogeneousVolume, Mipmap, MipmapNoFilter, OBJ, Materials
};

// Which acceleration structure intersects the scene. Embree is the
// default when it is vendored; Sah selects the project's own binned
// SAH BVH so both backends can be compared on the same frame.
enum class AccelKind { Default, Embree, Sah };

// Panels of the feature gallery (--scene gallery --test <name>). Each
// one isolates a group of the announced features so the figure built
// from it shows exactly what the renderer does.
enum class GalleryKind {
    // Path tracing and lighting: one room, three lighting setups.
    LightPoint,
    LightBsdfOnly,
    LightMis,
    // Materials.
    MaterialsLineup,
    PrincipledGrid,
    // Textures: the same scene with and without the mapping features.
    TexturesPlain,
    TexturesMapped,
    // The same scene at a few samples per pixel, where sampling the
    // base texture level alone aliases and mipmaps do not.
    TexturesAliased,
    TexturesFiltered,
    // Environment lighting: one scene under three HDR maps.
    HdrRainforest,
    HdrSky,
    HdrForest,
    // Participating media.
    Volumes,
    // Camera: anti-aliasing and depth of field.
    CameraOneSample,
    CameraPinhole,
    CameraThinLens,
    // SAH BVH drawn over the greenhouse and over one mesh.
    BvhScene,
    BvhMesh
};

struct SceneRequest {
    SceneKind scene = SceneKind::Showcase;
    TestKind test = TestKind::UV;
    std::string obj_path;
    bool preview = false;
    bool draft = false;

    // Optional output resolution overrides; zero keeps the scene
    // default.
    int width = 0;
    int height = 0;

    // Optional sample-count override; zero keeps the scene default.
    int samples = 0;

    // Optional Russian roulette start bounce; zero keeps the scene
    // default, a value at or beyond the path depth never terminates
    // a path early.
    int rr_depth = 0;

    // Ask for bilinear filtering of the HDR environment lookup.
    bool environment_bilinear = false;

    // Optional output file; empty keeps the scene default.
    std::string output;

    AccelKind accel = AccelKind::Default;

    // Selected panel of --scene gallery.
    GalleryKind gallery = GalleryKind::LightPoint;
};

struct RenderSetup {
    HittableList geometry;
    std::shared_ptr<Camera> camera;
    int width = 480;
    int height = 270;
    int samples = 256;
    int max_depth = 24;
    std::string output;
    std::vector<PointLight> point_lights;
    bool use_environment = true;
    double environment_intensity = 1.0;

    // HDR map loaded when use_environment is set.
    std::string environment_file =
        "assets/environments/rainforest_trail_2k.hdr";

    // Next-event estimation with multiple importance sampling. Off
    // leaves a BSDF-sampled-only integrator, for variance comparisons.
    bool next_event_estimation = true;

    // Bounce from which paths start playing Russian roulette; a value
    // at or beyond max_depth never terminates a path early.
    int russian_roulette_start_depth = 5;

    // Luminance cap applied to indirect environment and emission
    // contributions. Tames firefly speckle from rare glossy rays
    // that reach a very bright sky through the glazing; 0 disables.
    double firefly_clamp = 8.0;

    // Adaptive per-pixel sampling: pixels whose luminance standard
    // error has converged stop early and donate their budget to
    // noisier pixels. Quality-neutral at the same sample cap.
    bool adaptive_sampling = true;

    // Edge-avoiding a-trous denoising applied to the finished
    // image before it is written.
    bool denoise = true;
    double denoise_color_sigma = 0.4;
    double denoise_normal_sigma = 0.15;
    double denoise_depth_sigma = 0.04;

    // When set, the undenoised image is written here as well, so a
    // denoiser comparison pair comes from one render.
    std::string output_raw;

    // Debug visualization: draw the SAH BVH over the finished image.
    // Nodes deeper than the limit are omitted. With a focus mesh the
    // triangle-level BVH of that mesh is drawn instead of the
    // top-level object BVH.
    bool bvh_overlay = false;
    int bvh_overlay_max_depth = 5;
    double bvh_overlay_dim = 0.35;
    std::shared_ptr<const TriangleMesh> bvh_focus_mesh;

    // When set, only BVH nodes overlapping this world-space box are
    // drawn.
    std::optional<AABB> bvh_overlay_focus;

    // Bilinear filtering of the HDR environment lookup. Off keeps the
    // single-texel (nearest) lookup the existing renders were made
    // with.
    bool environment_bilinear = false;
};

// Maps a --test name such as "light-mis" to its panel; false when the
// name is not a panel.
bool parse_gallery_kind(const std::string& name, GalleryKind& kind);

// All panel names, separated by "|", for the usage text.
std::string gallery_panel_names();

// One gallery panel: its render settings together with the camera
// placement it is composed with.
struct GallerySetup {
    RenderSetup render;
    Vec3 from;
    Vec3 at;
    Vec3 up = Vec3(0.0, 1.0, 0.0);
    double fov = 40.0;
    double aperture = 0.0;
    double focus = 1.0;
};

GallerySetup make_gallery_scene(GalleryKind kind);
