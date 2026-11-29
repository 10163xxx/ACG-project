#pragma once

#include <memory>
#include <string>
#include <vector>

#include "camera/camera.h"
#include "geometry/hittable_list.h"
#include "materials/point_light.h"

enum class SceneKind { Showcase, Greenhouse, Test };
enum class TestKind {
    UV, Volume, InhomogeneousVolume, Mipmap, MipmapNoFilter, OBJ, Materials
};

struct SceneRequest {
    SceneKind scene = SceneKind::Showcase;
    TestKind test = TestKind::UV;
    std::string obj_path;
    bool preview = false;
    bool draft = false;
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

    // Luminance cap applied to indirect environment and emission
    // contributions. Tames firefly speckle from rare glossy rays
    // that reach a very bright sky through the glazing; 0 disables.
    double firefly_clamp = 8.0;

    // Edge-avoiding a-trous denoising applied to the finished
    // image before it is written.
    bool denoise = true;
    double denoise_color_sigma = 0.5;
    double denoise_normal_sigma = 0.35;
    double denoise_depth_sigma = 0.05;
};
