
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <exception>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "acceleration/bvh.h"
#ifdef ACG_WITH_EMBREE
#include "acceleration/embree_scene.h"
#endif
#include "core/random.h"
#include "integrator/path_tracer.h"
#include "materials/environment_map.h"
#include "output/atrous_denoiser.h"
#include "output/bvh_overlay.h"
#include "output/image.h"
#include "output/output_paths.h"
#include "scene/render_config.h"
#include "scene/scene_factory.h"

namespace {

bool parse_request(int argc, char* argv[], SceneRequest& request) {
    if (argc == 1) return true;

    std::string scene_name;
    std::string test_name;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];

        if (arg == "--preview") {
            request.preview = true;
        } else if (arg == "--draft") {
            request.draft = true;
        } else if (arg == "--env-bilinear") {
            request.environment_bilinear = true;
        } else if (arg == "--width" || arg == "--height" || arg == "--samples") {
            if (++i >= argc) {
                std::cerr << "Missing value after " << arg << ".\n";
                return false;
            }

            const int value = std::atoi(argv[i]);

            if (value <= 0 || value > 8192) {
                std::cerr << "Invalid resolution: " << argv[i] << "\n";
                return false;
            }

            if (arg == "--width") {
                request.width = value;
            } else if (arg == "--height") {
                request.height = value;
            } else {
                request.samples = value;
            }
        } else if (arg == "--rr-depth") {
            if (++i >= argc) {
                std::cerr << "Missing value after " << arg << ".\n";
                return false;
            }

            request.rr_depth = std::atoi(argv[i]);

            if (request.rr_depth <= 0) {
                std::cerr << "Invalid Russian roulette depth: "
                    << argv[i] << "\n";
                return false;
            }
        } else if (arg == "--accel") {
            if (++i >= argc) {
                std::cerr << "Missing value after " << arg << ".\n";
                return false;
            }

            const std::string backend = argv[i];

            if (backend == "sah") {
                request.accel = AccelKind::Sah;
            } else if (backend == "embree") {
                request.accel = AccelKind::Embree;
            } else {
                std::cerr << "Unknown acceleration backend: " << backend
                    << " (expected sah or embree).\n";
                return false;
            }
        } else if (arg == "--scene" || arg == "--test" || arg == "--obj"
                || arg == "--output") {
            if (++i >= argc) {
                std::cerr << "Missing value after " << arg << ".\n";
                return false;
            }

            if (arg == "--scene") scene_name = argv[i];
            else if (arg == "--test") test_name = argv[i];
            else if (arg == "--output") request.output = argv[i];
            else request.obj_path = argv[i];
        } else if (arg == "--help" || arg == "-h") {
            std::cout
                << "Usage:\n"
                << "  Add --preview for a low-resolution preview render.\n"
                << "  --width, --height and --samples override the scene defaults.\n"
                << "  --rr-depth sets the bounce Russian roulette starts at.\n"
                << "  --env-bilinear blends the four environment texels around a direction instead of taking the nearest one.\n"
                << "  --accel sah traces through the project's own BVH, --accel embree through embree.\n"
                << "  --output <file.ppm> writes the image there instead of the scene's default file.\n"
                << "  path_tracer --scene showcase\n"
                << "  path_tracer --scene greenhouse\n"
                << "  path_tracer --scene gallery --test <panel> [--accel sah|embree]\n"
                << "  path_tracer --scene test --test <uv|volume|inhomogeneous-volume|mipmap|mipmap-no-filter|obj|materials> [--obj path]\n"
                << "Gallery panels: " << gallery_panel_names() << '\n';
            return false;
        } else {
            std::cerr << "Unknown argument: " << arg << '\n';
            return false;
        }
    }

    if (scene_name == "showcase") {
        request.scene = SceneKind::Showcase;
        return test_name.empty() && request.obj_path.empty();
    }

    if (scene_name == "greenhouse") {
        request.scene = SceneKind::Greenhouse;
        return test_name.empty() && request.obj_path.empty();
    }

    if (scene_name == "gallery") {
        GalleryKind gallery;

        if (test_name.empty()
                || !parse_gallery_kind(test_name, gallery)) {
            std::cerr << "Unknown gallery panel: " << test_name << '\n';
            return false;
        }

        request.scene = SceneKind::Gallery;
        request.gallery = gallery;
        return request.obj_path.empty();
    }

    if (scene_name != "test" || test_name.empty()) {
        std::cerr << "Select --scene showcase, greenhouse, gallery, or test.\n";
        return false;
    }

    request.scene = SceneKind::Test;

    if (test_name == "uv") request.test = TestKind::UV;
    else if (test_name == "volume") request.test = TestKind::Volume;
    else if (test_name == "inhomogeneous-volume")
        request.test = TestKind::InhomogeneousVolume;
    else if (test_name == "mipmap") request.test = TestKind::Mipmap;
    else if (test_name == "mipmap-no-filter")
        request.test = TestKind::MipmapNoFilter;
    else if (test_name == "obj") request.test = TestKind::OBJ;
    else if (test_name == "materials") request.test = TestKind::Materials;
    else {
        std::cerr << "Unknown test: " << test_name << '\n';
        return false;
    }

    if ((request.test == TestKind::OBJ) != !request.obj_path.empty()) {
        std::cerr << "Only --test obj accepts and requires --obj <path>.\n";
        return false;
    }

    if (request.preview && request.draft) {
        std::cerr << "--preview and --draft cannot be used together.\n";
        return false;
    }

    if ((request.preview || request.draft) &&
        request.scene != SceneKind::Greenhouse) {
        std::cerr << "--preview and --draft are currently for Greenhouse only.\n";
        return false;
    }

    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    try {
        SceneRequest request;

        if (!parse_request(argc, argv, request)) {
            return 1;
        }

        const auto build_start = std::chrono::steady_clock::now();

        RenderSetup setup = make_render_setup(request);

        const auto setup_done = std::chrono::steady_clock::now();

        Image image(setup.width, setup.height);

        // Embree is the default backend; --accel sah traces the same
        // frame through the project's own binned SAH BVH.
        const Hittable* world = nullptr;
        const char* acceleration_name = "SAH BVH";

#ifdef ACG_WITH_EMBREE
        std::unique_ptr<EmbreeScene> embree_world;
        std::unique_ptr<BVHNode> sah_world;

        if (request.accel == AccelKind::Sah) {
            sah_world = std::make_unique<BVHNode>(
                setup.geometry.objects());
            world = sah_world.get();
        } else {
            embree_world = std::make_unique<EmbreeScene>(
                setup.geometry.objects());
            world = embree_world.get();
            acceleration_name = "embree";
        }
#else
        const BVHNode sah_world(setup.geometry.objects());
        world = &sah_world;
#endif

        const auto bvh_done = std::chrono::steady_clock::now();

        std::cout
            << "[timing] scene build: "
            << std::chrono::duration_cast<
                std::chrono::milliseconds>(
                setup_done - build_start
            ).count() << " ms"
            << ", world acceleration (" << acceleration_name << "): "
            << std::chrono::duration_cast<
                std::chrono::milliseconds>(
                bvh_done - setup_done
            ).count() << " ms"
            << std::endl;

        PathTracer tracer(
            setup.max_depth,
            setup.russian_roulette_start_depth,
            setup.firefly_clamp,
            setup.next_event_estimation
        );

        EnvironmentMap environment;
        const EnvironmentMap* active_environment = nullptr;

        if (setup.use_environment) {
            environment.load(setup.environment_file);
            environment.set_intensity(setup.environment_intensity);
            environment.set_bilinear_filtering(
                setup.environment_bilinear);
            active_environment = &environment;
        }

        const auto light_indices =
            DirectLighting::collect_light_indices(setup.geometry);

        const auto* point_lights = setup.point_lights.empty()
            ? nullptr
            : &setup.point_lights;

        const unsigned int hardware_threads =
            std::max(1U, std::thread::hardware_concurrency());

        const unsigned int worker_count =
            std::min(
                hardware_threads,
                static_cast<unsigned int>(setup.height)
            );

        std::atomic<int> next_row{0};
        std::atomic<int> completed_rows{0};
        std::atomic<bool> stop_workers{false};

        std::mutex output_mutex;
        std::mutex exception_mutex;
        std::exception_ptr worker_exception;

        const auto render_start =
            std::chrono::steady_clock::now();

        std::cout
            << "Rendering "
            << setup.width << " x " << setup.height
            << ", " << setup.samples << " samples, "
            << setup.max_depth << " max depth\n"
            << "Using " << worker_count
            << " worker threads\n";

        // Denoiser guide buffers: accumulated per pixel over all
        // samples, describing the first diffuse surface each camera
        // path reaches (glass and water in front are seen through).
        AtrousDenoiser::Guides guides;
        const std::size_t pixel_count =
            static_cast<std::size_t>(setup.width) * setup.height;

        guides.has_diffuse.assign(pixel_count, 0);
        guides.normals.assign(pixel_count, Vec3{});
        guides.albedos.assign(pixel_count, Vec3{});
        guides.depths.assign(pixel_count, 0.0);
        guides.variances.assign(pixel_count, 0.0);

        std::vector<Vec3> normal_sums(pixel_count, Vec3{});
        std::vector<Vec3> albedo_sums(pixel_count, Vec3{});
        std::vector<double> depth_sums(pixel_count, 0.0);
        std::vector<int> diffuse_counts(pixel_count, 0);

        auto render_worker = [&](unsigned int worker_index) {
            // Each worker owns an independent thread-local RNG state.
            const std::uint64_t seed =
                2026ULL
                + static_cast<std::uint64_t>(worker_index)
                    * 0x9E3779B97F4A7C15ULL;

            Random::seed(seed);

            try {
                while (!stop_workers.load(std::memory_order_relaxed)) {
                    const int y =
                        next_row.fetch_add(1, std::memory_order_relaxed);

                    if (y >= setup.height) {
                        break;
                    }

                    for (int x = 0; x < setup.width; ++x) {
                        Vec3 color(0.0, 0.0, 0.0);

                        const std::size_t pixel_index =
                            static_cast<std::size_t>(y) * setup.width
                            + x;

                        Vec3 normal_sum(0.0, 0.0, 0.0);
                        Vec3 albedo_sum(0.0, 0.0, 0.0);
                        double depth_sum = 0.0;
                        int diffuse_count = 0;

                        // Welford accumulation of the per-sample
                        // luminance, for the noise variance guide.
                        double luma_mean = 0.0;
                        double luma_m2 = 0.0;
                        int luma_n = 0;

                        // Welford accumulation of the PER-SAMPLE
                        // luminance drives the adaptive stopping
                        // test (the denoiser variance guide keeps
                        // its own, deliberately tuned estimate).
                        double adaptive_mean = 0.0;
                        double adaptive_m2 = 0.0;
                        int adaptive_n = 0;

                        int sample = 0;

                        for (;
                             sample < setup.samples;
                             ++sample) {
                            const double u =
                                (x + Random::random_double())
                                / setup.width;

                            const double v =
                                1.0
                                - (y + Random::random_double())
                                    / setup.height;

                            const Ray ray = setup.camera->get_ray(
                                u,
                                v,
                                1.0 / setup.width,
                                -1.0 / setup.height
                            );

                            PathAux aux;

                            const Vec3 before = color;

                            color = color + tracer.trace(
                                ray,
                                *world,
                                setup.geometry,
                                point_lights,
                                active_environment,
                                &light_indices,
                                &aux
                            );

                            const Vec3 sample_radiance =
                                color - before;

                            if (aux.has_diffuse) {
                                normal_sum = normal_sum + aux.normal;
                                albedo_sum = albedo_sum + aux.albedo;
                                depth_sum += aux.depth;
                                ++diffuse_count;
                            }

                            const double sample_luma =
                                0.299 * sample_radiance.x
                                + 0.587 * sample_radiance.y
                                + 0.114 * sample_radiance.z;

                            ++luma_n;
                            ++adaptive_n;

                            const double luma_delta =
                                sample_luma - luma_mean;

                            luma_mean += luma_delta / luma_n;
                            luma_m2 +=
                                luma_delta * (sample_luma - luma_mean);

                            const double adaptive_delta =
                                sample_luma - adaptive_mean;

                            adaptive_mean +=
                                adaptive_delta / adaptive_n;
                            adaptive_m2 += adaptive_delta
                                * (sample_luma - adaptive_mean);

                            // Convergence check on a batch cadence:
                            // the standard error of the mean
                            // luminance must fall below a floor
                            // plus a fraction of the mean, so dark
                            // pixels are not held to the same
                            // absolute bar as bright ones.
                            if (setup.adaptive_sampling
                                    && adaptive_n >= 32
                                    && adaptive_n % 8 == 0) {
                                const double variance_of_mean =
                                    adaptive_m2
                                    / (adaptive_n - 1)
                                    / adaptive_n;

                                const double sigma =
                                    std::sqrt(
                                        std::max(variance_of_mean, 0.0)
                                    );

                                if (sigma
                                        < 0.012
                                            + 0.035
                                                * std::abs(
                                                    adaptive_mean)) {
                                    break;
                                }
                            }
                        }

                        const double samples_taken =
                            static_cast<double>(sample) + 1.0;

                        if (diffuse_count > 0 && luma_n > 1) {
                            guides.has_diffuse[pixel_index] = 1;
                            guides.normals[pixel_index] =
                                normalize(normal_sum);
                            guides.albedos[pixel_index] =
                                albedo_sum / diffuse_count;
                            guides.depths[pixel_index] =
                                depth_sum / diffuse_count;

                            // Variance of the pixel mean estimate.
                            guides.variances[pixel_index] =
                                luma_m2 / (luma_n - 1) / luma_n;
                        }

                        color = color / samples_taken;
                        image.set_pixel(x, y, color);
                    }

                    const int finished =
                        completed_rows.fetch_add(
                            1,
                            std::memory_order_relaxed
                        ) + 1;

                    // Avoid excessive console synchronization.
                    if (finished % 5 == 0 ||
                        finished == setup.height) {
                        std::lock_guard<std::mutex> lock(output_mutex);

                        std::cout
                            << "\rRendering rows: "
                            << finished << " / " << setup.height
                            << std::flush;
                    }
                }
            } catch (...) {
                stop_workers.store(true, std::memory_order_relaxed);

                std::lock_guard<std::mutex> lock(exception_mutex);

                if (!worker_exception) {
                    worker_exception = std::current_exception();
                }
            }
        };

        std::vector<std::thread> workers;
        workers.reserve(worker_count);

        try {
            for (unsigned int i = 0; i < worker_count; ++i) {
                workers.emplace_back(render_worker, i);
            }
        } catch (...) {
            stop_workers.store(true, std::memory_order_relaxed);

            for (std::thread& worker : workers) {
                if (worker.joinable()) {
                    worker.join();
                }
            }

            throw;
        }

        for (std::thread& worker : workers) {
            worker.join();
        }

        if (worker_exception) {
            std::rethrow_exception(worker_exception);
        }

        const auto render_end =
            std::chrono::steady_clock::now();

        const double elapsed_seconds =
            std::chrono::duration<double>(
                render_end - render_start
            ).count();

        std::cout << '\n';

        // A denoiser comparison keeps the noisy input of the very
        // same render.
        if (!setup.output_raw.empty()) {
            image.write_ppm(setup.output_raw);
        }

        if (setup.denoise) {
            const auto denoise_start =
                std::chrono::steady_clock::now();

            AtrousDenoiser denoiser(
                setup.denoise_color_sigma,
                setup.denoise_normal_sigma,
                setup.denoise_depth_sigma);

            denoiser.denoise(image, guides);

            const auto denoise_end =
                std::chrono::steady_clock::now();

            std::cout
                << "Denoise time: "
                << std::chrono::duration<double>(
                    denoise_end - denoise_start).count()
                << " seconds"
                << std::endl;
        }

        if (setup.bvh_overlay) {
            // The overlay always draws the project's own SAH BVH,
            // whichever backend traced the frame.
            BVHNode scene_bvh(setup.geometry.objects());

            const BVHNode& drawn = setup.bvh_focus_mesh
                ? setup.bvh_focus_mesh->acceleration()
                : scene_bvh;

            const bvh_overlay::Statistics stats = bvh_overlay::draw(
                image,
                *setup.camera,
                drawn,
                setup.bvh_overlay_max_depth,
                setup.bvh_overlay_dim,
                setup.bvh_overlay_focus
                    ? &*setup.bvh_overlay_focus
                    : nullptr
            );

            std::cout
                << "[bvh] nodes: " << stats.node_count
                << ", leaves: " << stats.leaf_count
                << ", primitives: " << stats.primitive_count
                << ", max leaf size: " << stats.max_leaf_size
                << ", max depth: " << stats.max_depth
                << std::endl;
        }

        image.write_ppm(setup.output);

        std::cout
            << "Render complete: " << setup.output << '\n'
            << "Render time: " << elapsed_seconds << " seconds\n";

        return 0;
    } catch (const std::exception& error) {
        std::cerr << "\nRender failed: " << error.what() << '\n';
        return 1;
    }
}
