#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

#include "acceleration/bvh.h"
#include "camera/camera.h"
#include "core/vec3.h"
#include "output/image.h"

// Draws the bounding boxes of a BVH over a finished render, for
// figures that show the acceleration structure actually built over a
// scene. Boxes are colored by tree depth, blue at the root through
// green to red at the deepest level, and the render underneath is
// dimmed so the wireframe reads clearly. An optional focus box
// restricts the drawing to nodes that overlap it and clips every
// line to its extent, so far-away geometry never drags lines across
// the frame.
namespace bvh_overlay {

struct Statistics {
    std::size_t node_count = 0;
    std::size_t leaf_count = 0;
    std::size_t primitive_count = 0;
    std::size_t max_leaf_size = 0;
    int max_depth = 0;
};

inline Statistics collect_statistics(const BVHNode& root) {
    Statistics stats;

    root.visit_nodes(
        [&stats](
            const AABB&,
            int depth,
            bool leaf,
            std::size_t size
        ) {
            ++stats.node_count;
            stats.max_depth = std::max(stats.max_depth, depth);

            if (!leaf) {
                return;
            }

            ++stats.leaf_count;
            stats.primitive_count += size;
            stats.max_leaf_size = std::max(stats.max_leaf_size, size);
        }
    );

    return stats;
}

// Inverse of the display transform Image applies on output (ACES
// tone mapping, then the sRGB curve), so a line keeps its exact sRGB
// color after the image is written.
inline double display_to_linear(double display) {
    display = std::clamp(display, 0.0, 0.995);

    const auto to_display = [](double value) {
        constexpr double a = 2.51;
        constexpr double b = 0.03;
        constexpr double c = 2.43;
        constexpr double d = 0.59;
        constexpr double e = 0.14;

        const double mapped = std::clamp(
            (value * (a * value + b)) /
            (value * (c * value + d) + e),
            0.0,
            1.0
        );

        return mapped <= 0.0031308
            ? 12.92 * mapped
            : 1.055 * std::pow(mapped, 1.0 / 2.4) - 0.055;
    };

    double low = 0.0;
    double high = 1.0;

    while (to_display(high) < display && high < 1e6) {
        high *= 2.0;
    }

    for (int iteration = 0; iteration < 60; ++iteration) {
        const double middle = 0.5 * (low + high);

        if (to_display(middle) < display) {
            low = middle;
        } else {
            high = middle;
        }
    }

    return 0.5 * (low + high);
}

inline Vec3 display_color(double hue, double saturation, double value) {
    hue -= std::floor(hue);

    const double sector = std::floor(hue * 6.0);
    const double fraction = hue * 6.0 - sector;

    const double p = value * (1.0 - saturation);
    const double q = value * (1.0 - saturation * fraction);
    const double w = value * (1.0 - saturation * (1.0 - fraction));

    Vec3 rgb;

    switch (static_cast<int>(sector)) {
        case 0: rgb = Vec3(value, w, p); break;
        case 1: rgb = Vec3(q, value, p); break;
        case 2: rgb = Vec3(p, value, w); break;
        case 3: rgb = Vec3(p, q, value); break;
        case 4: rgb = Vec3(w, p, value); break;
        default: rgb = Vec3(value, p, q); break;
    }

    return Vec3(
        display_to_linear(rgb.x),
        display_to_linear(rgb.y),
        display_to_linear(rgb.z)
    );
}

inline bool boxes_overlap(const AABB& a, const AABB& b) {
    return a.minimum.x <= b.maximum.x && a.maximum.x >= b.minimum.x
        && a.minimum.y <= b.maximum.y && a.maximum.y >= b.minimum.y
        && a.minimum.z <= b.maximum.z && a.maximum.z >= b.minimum.z;
}

// Clips the parametric range [t0, t1] of segment a + t * (b - a) to
// the part inside box. Returns false when the segment misses it.
inline bool clip_segment_to_box(
    const Vec3& a,
    const Vec3& b,
    const AABB& box,
    double& t0,
    double& t1
) {
    t0 = 0.0;
    t1 = 1.0;

    const double start[3] = {a.x, a.y, a.z};
    const double direction[3] = {b.x - a.x, b.y - a.y, b.z - a.z};
    const double low[3] = {box.minimum.x, box.minimum.y, box.minimum.z};
    const double high[3] = {box.maximum.x, box.maximum.y, box.maximum.z};

    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(direction[axis]) < 1e-12) {
            if (start[axis] < low[axis] || start[axis] > high[axis]) {
                return false;
            }

            continue;
        }

        double enter = (low[axis] - start[axis]) / direction[axis];
        double leave = (high[axis] - start[axis]) / direction[axis];

        if (enter > leave) {
            std::swap(enter, leave);
        }

        t0 = std::max(t0, enter);
        t1 = std::min(t1, leave);

        if (t0 > t1) {
            return false;
        }
    }

    return true;
}

// Blue at the root, through cyan, green and yellow, to red at the
// deepest drawn level.
inline Vec3 depth_color(int depth, int color_depth) {
    const double t = color_depth <= 0
        ? 0.0
        : static_cast<double>(depth) / static_cast<double>(color_depth);

    return display_color(0.66 - 0.66 * t, 0.95, 1.0);
}

inline Statistics draw(
    Image& image,
    const Camera& camera,
    const BVHNode& root,
    int max_depth,
    double dim = 0.35,
    const AABB* focus = nullptr
) {
    const int width = image.width();
    const int height = image.height();

    // Dim the render so the wireframe reads clearly.
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            image.set_pixel(
                x,
                y,
                dim * image.get_pixel(x, y)
            );
        }
    }

    const Statistics stats = collect_statistics(root);

    const int color_depth = std::max(
        1,
        std::min(max_depth, stats.max_depth)
    );

    const Vec3 half = camera.image_plane_half_extent();

    constexpr double NEAR = 0.02;

    using Segment = std::array<double, 4>;

    // Segments grouped by depth and drawn deepest first, so the
    // coarse outer boxes stay on top of the fine inner ones.
    std::vector<std::vector<Segment>> segments(
        static_cast<std::size_t>(color_depth) + 1
    );

    const auto to_pixel = [&](const Vec3& local, double& px, double& py) {
        px = width * 0.5 * (local.x / (local.z * half.x) + 1.0);
        py = height * (1.0 - 0.5 * (local.y / (local.z * half.y) + 1.0));
    };

    root.visit_nodes(
        [&](const AABB& box, int depth, bool, std::size_t) {
            if (focus != nullptr
                    && !boxes_overlap(box, *focus)) {
                return;
            }

            std::array<Vec3, 8> corner;

            for (int index = 0; index < 8; ++index) {
                corner[index] = camera.to_camera_space(
                    Vec3(
                        (index & 1) ? box.maximum.x : box.minimum.x,
                        (index & 2) ? box.maximum.y : box.minimum.y,
                        (index & 4) ? box.maximum.z : box.minimum.z
                    )
                );
            }

            // World-space corners of the same box, for clipping.
            std::array<Vec3, 8> world_corner;

            for (int index = 0; index < 8; ++index) {
                world_corner[index] = Vec3(
                    (index & 1) ? box.maximum.x : box.minimum.x,
                    (index & 2) ? box.maximum.y : box.minimum.y,
                    (index & 4) ? box.maximum.z : box.minimum.z
                );
            }

            // The twelve edges of the box, as corner index pairs.
            static constexpr int edges[12][2] = {
                {0, 1}, {2, 3}, {4, 5}, {6, 7},
                {0, 2}, {1, 3}, {4, 6}, {5, 7},
                {0, 4}, {1, 5}, {2, 6}, {3, 7}
            };

            for (const auto& edge : edges) {
                Vec3 a = corner[edge[0]];
                Vec3 b = corner[edge[1]];

                if (focus != nullptr) {
                    double t0 = 0.0;
                    double t1 = 1.0;

                    if (!clip_segment_to_box(
                            world_corner[edge[0]],
                            world_corner[edge[1]],
                            *focus,
                            t0,
                            t1)) {
                        continue;
                    }

                    const Vec3 span = b - a;

                    a = a + t0 * span;
                    b = a + (t1 - t0) * span;
                }

                // Clip the edge against the near plane.
                if (a.z < NEAR && b.z < NEAR) {
                    continue;
                }

                if (a.z < NEAR || b.z < NEAR) {
                    const double t =
                        (NEAR - a.z) / (b.z - a.z);

                    const Vec3 clipped = a + t * (b - a);

                    if (a.z < NEAR) {
                        a = clipped;
                    } else {
                        b = clipped;
                    }
                }

                double ax = 0.0;
                double ay = 0.0;
                double bx = 0.0;
                double by = 0.0;

                to_pixel(a, ax, ay);
                to_pixel(b, bx, by);

                segments[static_cast<std::size_t>(depth)]
                    .push_back({ax, ay, bx, by});
            }
        },
        0,
        color_depth
    );

    for (int depth = color_depth; depth >= 0; --depth) {
        const Vec3 color = depth_color(depth, color_depth);

        // Outer boxes are drawn opaque, inner ones slightly lighter.
        const double alpha =
            1.0 - 0.3 * static_cast<double>(depth) /
                static_cast<double>(color_depth + 1);

        for (const Segment& segment : segments[static_cast<std::size_t>(depth)]) {
            const double length = std::hypot(
                segment[2] - segment[0],
                segment[3] - segment[1]
            );

            const int steps = std::max(
                1,
                static_cast<int>(std::ceil(2.0 * length))
            );

            for (int step = 0; step <= steps; ++step) {
                const double t =
                    static_cast<double>(step) / static_cast<double>(steps);

                const double px = segment[0] + t * (segment[2] - segment[0]);
                const double py = segment[1] + t * (segment[3] - segment[1]);

                const int x = static_cast<int>(px);
                const int y = static_cast<int>(py);

                // A two-pixel-wide brush keeps lines visible when the
                // figure is scaled down.
                for (int dy = 0; dy < 2; ++dy) {
                    for (int dx = 0; dx < 2; ++dx) {
                        const int sx = x + dx;
                        const int sy = y + dy;

                        if (sx < 0 || sx >= width ||
                            sy < 0 || sy >= height) {
                            continue;
                        }

                        image.set_pixel(
                            sx,
                            sy,
                            (1.0 - alpha) * image.get_pixel(sx, sy)
                                + alpha * color
                        );
                    }
                }
            }
        }
    }

    return stats;
}

} // namespace bvh_overlay
