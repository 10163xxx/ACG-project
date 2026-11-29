#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/vec3.h"
#include "output/image.h"

// Edge-avoiding a-trous wavelet denoiser for path-traced images.
//
// The color buffer is filtered with progressive 2x2-dilated kernels
// (a-trous decomposition) for a few iterations. Each tap is weighted
// by color similarity and by auxiliary guides -- surface normal and
// depth recorded along with the color -- so silhouettes and material
// boundaries are preserved while flat noisy regions smooth out. A
// per-pixel variance estimate from the sample variance drives how
// strongly each pixel is filtered.
class AtrousDenoiser {
public:
    struct Guides {
        // Per-pixel guides aligned with the color buffer. A pixel
        // with has_diffuse == false (sky, pure specular, volume
        // interiors) is left unfiltered.
        std::vector<char> has_diffuse;
        std::vector<Vec3> normals;
        std::vector<Vec3> albedos;
        std::vector<double> depths;

        // Variance of the per-pixel mean colour estimate (luma),
        // accumulated over the samples of each pixel. Drives how
        // strongly the filter may act: converged pixels keep their
        // detail, noisy pixels smooth out.
        std::vector<double> variances;
    };

    AtrousDenoiser(
        double color_sigma = 1.0,
        double normal_sigma = 0.35,
        double depth_sigma = 0.05
    )
        : color_sigma_(std::max(1e-3, color_sigma)),
          normal_sigma_(std::max(1e-3, normal_sigma)),
          depth_sigma_(std::max(1e-3, depth_sigma)) {}

    // In-place: denoises color using the recorded guides.
    void denoise(
        Image& color,
        const Guides& guides
    ) const {
        const int width = color.width();
        const int height = color.height();
        const std::size_t count =
            static_cast<std::size_t>(width) * height;

        if (count == 0) {
            return;
        }



        // Albedo demodulation (as in SVGF): the noisy radiance is
        // divided by the albedo guide before filtering and restored
        // afterwards. Texture detail lives in the albedo and passes
        // the filter untouched; the noise lives in the radiance and
        // is smoothed away.
        Image demodulated(width, height);

        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const std::size_t i =
                    static_cast<std::size_t>(y) * width + x;

                const Vec3& c = color.get_pixel(x, y);

                if (!guides.has_diffuse[i]) {
                    demodulated.set_pixel(x, y, c);
                    continue;
                }

                const Vec3& a = guides.albedos[i];

                // Per-component division by the clamped albedo.
                demodulated.set_pixel(x, y, Vec3(
                    c.x / std::max(a.x, 0.05),
                    c.y / std::max(a.y, 0.05),
                    c.z / std::max(a.z, 0.05)));
            }
        }

        // Two a-trous passes with hole distances 1, 2: the wider
        // kernels of further passes also smooth mid-frequency
        // surface texture (bump shading), which must survive.
        Image current = demodulated;

        double step = 1.0;
        for (int pass = 0; pass < 2; ++pass) {
            Image filtered(width, height);

            for (int y = 0; y < height; ++y) {
                for (int x = 0; x < width; ++x) {
                    const std::size_t center =
                        static_cast<std::size_t>(y) * width + x;

                    if (!guides.has_diffuse[center]) {
                        filtered.set_pixel(
                            x, y, current.get_pixel(x, y));
                        continue;
                    }

                    const Vec3& center_color =
                        current.get_pixel(x, y);
                    const Vec3& center_normal =
                        guides.normals[center];
                    const double center_depth =
                        guides.depths[center];
                    const double center_variance = std::max(
                        guides.variances[center], 1e-6);

                    Vec3 sum(0.0, 0.0, 0.0);
                    double weight_sum = 0.0;

                    for (int dy = -2; dy <= 2; ++dy) {
                        const int ny = y + dy * static_cast<int>(step);

                        if (ny < 0 || ny >= height) {
                            continue;
                        }

                        for (int dx = -2; dx <= 2; ++dx) {
                            const int nx =
                                x + dx * static_cast<int>(step);

                            if (nx < 0 || nx >= width) {
                                continue;
                            }

                            const std::size_t neighbour =
                                static_cast<std::size_t>(ny) * width
                                + nx;

                            if (!guides.has_diffuse[neighbour]) {
                                continue;
                            }

                            const Vec3& neighbour_color =
                                current.get_pixel(nx, ny);

                            // Colour similarity weight.
                            const Vec3 delta =
                                neighbour_color - center_color;

                            const double delta_luminance =
                                std::abs(
                                    0.299 * delta.x
                                    + 0.587 * delta.y
                                    + 0.114 * delta.z);

                            const double color_weight = std::exp(
                                -delta_luminance * delta_luminance
                                / (color_sigma_ * color_sigma_
                                   * center_variance + 1e-6));

                            // Normal similarity: 1 - dot is in [0, 2].
                            const double normal_weight = std::exp(
                                -(1.0 - std::max(0.0,
                                    dot(center_normal,
                                        guides.normals[neighbour])))
                                / (normal_sigma_ * normal_sigma_));

                            // Depth similarity, scaled by the centre
                            // depth so far surfaces tolerate more.
                            const double depth_delta =
                                std::abs(
                                    guides.depths[neighbour]
                                    - center_depth);

                            const double depth_weight = std::exp(
                                -depth_delta
                                / (depth_sigma_
                                   * (std::abs(center_depth) + 0.1)));

                            // Bilinear a-trous kernel weights.
                            const double kernel =
                                kernel_weight(dx) * kernel_weight(dy);

                            const double weight =
                                kernel
                                * color_weight
                                * normal_weight
                                * depth_weight;

                            sum = sum + neighbour_color * weight;
                            weight_sum += weight;
                        }
                    }

                    if (weight_sum > 0.0) {
                        filtered.set_pixel(
                            x, y, sum / weight_sum);
                    } else {
                        filtered.set_pixel(
                            x, y, center_color);
                    }
                }
            }

            current = filtered;
            step *= 2.0;
        }

        // Restore the albedo that was divided out.
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const std::size_t i =
                    static_cast<std::size_t>(y) * width + x;

                if (!guides.has_diffuse[i]) {
                    continue;
                }

                const Vec3& d = current.get_pixel(x, y);
                const Vec3& a = guides.albedos[i];

                current.set_pixel(x, y, d * Vec3(
                    std::max(a.x, 0.05),
                    std::max(a.y, 0.05),
                    std::max(a.z, 0.05)));
            }
        }

        color = current;
    }

private:
    // Bilinear a-trous kernel: 1/4 at distance 1, 1/16 at distance 2.
    static double kernel_weight(int offset) {
        switch (std::abs(offset)) {
        case 0: return 3.0 / 8.0;
        case 1: return 1.0 / 4.0;
        case 2: return 1.0 / 16.0;
        default: return 0.0;
        }
    }

    double color_sigma_;
    double normal_sigma_;
    double depth_sigma_;
};
