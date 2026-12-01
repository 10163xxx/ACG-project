#pragma once

#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <utility>

#include "core/math_utils.h"
#include "geometry/hittable.h"

class Triangle : public Hittable {
public:
    Triangle(
        const Vec3& a,
        const Vec3& b,
        const Vec3& c,
        std::shared_ptr<const Material> material = nullptr,
        const Vec3& uv_a = Vec3(0.0, 0.0, 0.0),
        const Vec3& uv_b = Vec3(1.0, 0.0, 0.0),
        const Vec3& uv_c = Vec3(0.0, 1.0, 0.0),
        bool has_uv = false,
        const Vec3& normal_a = Vec3(0.0, 0.0, 0.0),
        const Vec3& normal_b = Vec3(0.0, 0.0, 0.0),
        const Vec3& normal_c = Vec3(0.0, 0.0, 0.0),
        bool has_normals = false
    )
        : a_(a),
          b_(b),
          c_(c),
          edge1_(b - a),
          edge2_(c - a),
          uv_a_(uv_a),
          uv_b_(uv_b),
          uv_c_(uv_c),
          has_uv_(has_uv),
          normal_a_(normal_a),
          normal_b_(normal_b),
          normal_c_(normal_c),
          has_normals_(has_normals),
          material_(std::move(material)) {
        const Vec3 normal = cross(edge1_, edge2_);
        const double normal_length = normal.length();

        if (normal_length <= 1e-12) {
            throw std::invalid_argument(
                "Triangle vertices must not be collinear."
            );
        }

        area_ = 0.5 * normal_length;
        normal_ = normal / normal_length;

        compute_tangent_frame();
    }

    bool hit(
        const Ray& ray,
        const Interval& ray_t,
        HitRecord& record
    ) const override {
        constexpr double EPSILON = 1e-12;

        // Moller-Trumbore ray-triangle intersection.
        const Vec3 pvec = cross(ray.direction, edge2_);
        const double determinant = dot(edge1_, pvec);

        if (std::abs(determinant) < EPSILON) {
            return false;
        }

        const double inv_determinant = 1.0 / determinant;
        const Vec3 tvec = ray.origin - a_;

        const double beta = dot(tvec, pvec) * inv_determinant;

        if (beta < 0.0 || beta > 1.0) {
            return false;
        }

        const Vec3 qvec = cross(tvec, edge1_);
        const double gamma =
            dot(ray.direction, qvec) * inv_determinant;

        if (gamma < 0.0 || beta + gamma > 1.0) {
            return false;
        }

        const double t =
            dot(edge2_, qvec) * inv_determinant;

        if (!ray_t.surrounds(t)) {
            return false;
        }

        fill_hit_record(ray, t, beta, gamma, record);

        return true;
    }

    // Complete a hit record for a hit at barycentrics (beta, gamma)
    // and ray parameter t. Shared by hit() and by the embree
    // acceleration adapter, which supplies the barycentrics from the
    // SIMD intersection kernels.
    void fill_hit_record(
        const Ray& ray,
        double t,
        double beta,
        double gamma,
        HitRecord& record
    ) const {
        const double alpha = 1.0 - beta - gamma;

        record.t = t;
        record.point = ray.at(t);
        record.set_face_normal(ray, normal_);

        if (has_normals_) {
            Vec3 interpolated_normal =
                alpha * normal_a_ +
                beta * normal_b_ +
                gamma * normal_c_;

            interpolated_normal = math_utils::normalize_or(
                interpolated_normal,
                normal_
            );

            // Vertex normals must remain in the geometric hemisphere.
            if (dot(interpolated_normal, normal_) < 0.0) {
                interpolated_normal = -1.0 * interpolated_normal;
            }

            // Match the orientation of the face-forward geometric normal.
            if (!record.front_face) {
                interpolated_normal = -1.0 * interpolated_normal;
            }

            record.shading_normal = interpolated_normal;
            record.has_shading_normal = true;
        }

        if (has_uv_) {
            record.u =
                alpha * uv_a_.x +
                beta * uv_b_.x +
                gamma * uv_c_.x;

            record.v =
                alpha * uv_a_.y +
                beta * uv_b_.y +
                gamma * uv_c_.y;
        } else {
            record.u = beta;
            record.v = gamma;
        }

        record.tangent = tangent_;
        record.bitangent = record.front_face
            ? bitangent_
            : -1.0 * bitangent_;

        compute_uv_parameterization(record);
        compute_uv_differentials(ray, record);

        record.material = material_;
    }

    AABB bounding_box() const override {
        constexpr double PADDING = 1e-4;

        const Vec3 minimum(
            std::min({a_.x, b_.x, c_.x}) - PADDING,
            std::min({a_.y, b_.y, c_.y}) - PADDING,
            std::min({a_.z, b_.z, c_.z}) - PADDING
        );

        const Vec3 maximum(
            std::max({a_.x, b_.x, c_.x}) + PADDING,
            std::max({a_.y, b_.y, c_.y}) + PADDING,
            std::max({a_.z, b_.z, c_.z}) + PADDING
        );

        return AABB(minimum, maximum);
    }

    // Uniformly sample the triangle surface.
    // The returned area PDF is 1 / area.
    bool sample_surface(
        double u,
        double v,
        HitRecord& sample,
        double& pdf_area
    ) const override {
        pdf_area = 0.0;

        if (!std::isfinite(u) ||
            !std::isfinite(v) ||
            u < 0.0 || u >= 1.0 ||
            v < 0.0 || v >= 1.0) {
            return false;
        }

        const double sqrt_u = std::sqrt(u);

        const double alpha = 1.0 - sqrt_u;
        const double beta = sqrt_u * (1.0 - v);
        const double gamma = sqrt_u * v;

        sample.point =
            alpha * a_ +
            beta * b_ +
            gamma * c_;

        sample.normal = normal_;
        sample.front_face = true;

        if (has_normals_) {
            Vec3 interpolated_normal =
                alpha * normal_a_ +
                beta * normal_b_ +
                gamma * normal_c_;

            interpolated_normal = math_utils::normalize_or(
                interpolated_normal,
                normal_
            );

            if (dot(interpolated_normal, normal_) < 0.0) {
                interpolated_normal = -1.0 * interpolated_normal;
            }

            sample.shading_normal = interpolated_normal;
            sample.has_shading_normal = true;
        }

        if (has_uv_) {
            sample.u =
                alpha * uv_a_.x +
                beta * uv_b_.x +
                gamma * uv_c_.x;

            sample.v =
                alpha * uv_a_.y +
                beta * uv_b_.y +
                gamma * uv_c_.y;
        } else {
            sample.u = beta;
            sample.v = gamma;
        }

        // Keep sampled surface records consistent with ray-hit records.
        sample.tangent = tangent_;
        sample.bitangent = bitangent_;

        compute_uv_parameterization(sample);

        sample.material = material_;

        pdf_area = 1.0 / area_;

        return true;
    }

    const std::shared_ptr<const Material>& material() const {
        return material_;
    }

    const Vec3& a() const { return a_; }
    const Vec3& b() const { return b_; }
    const Vec3& c() const { return c_; }

    double area() const {
        return area_;
    }

private:
    Vec3 a_;
    Vec3 b_;
    Vec3 c_;

    Vec3 uv_a_;
    Vec3 uv_b_;
    Vec3 uv_c_;

    bool has_uv_ = false;

    Vec3 normal_a_;
    Vec3 normal_b_;
    Vec3 normal_c_;

    bool has_normals_ = false;

    Vec3 edge1_;
    Vec3 edge2_;

    Vec3 normal_;
    Vec3 tangent_;
    Vec3 bitangent_;

    double area_ = 0.0;

    std::shared_ptr<const Material> material_;



    bool intersect_differential_ray(
        const Vec3& ray_origin,
        const Vec3& ray_direction,
        Vec3& point
    ) const {
        const double denominator =
            dot(normal_, ray_direction);

        if (!std::isfinite(denominator) ||
            std::abs(denominator) < 1e-12) {
            return false;
        }

        const double t =
            dot(a_ - ray_origin, normal_) / denominator;

        if (!std::isfinite(t) || t <= 0.0) {
            return false;
        }

        point = ray_origin + t * ray_direction;

        return std::isfinite(point.x) &&
               std::isfinite(point.y) &&
               std::isfinite(point.z);
    }

    bool compute_barycentric_coordinates(
        const Vec3& point,
        double& beta,
        double& gamma
    ) const {
        const Vec3 offset = point - a_;

        const double d00 = dot(edge1_, edge1_);
        const double d01 = dot(edge1_, edge2_);
        const double d11 = dot(edge2_, edge2_);
        const double d20 = dot(offset, edge1_);
        const double d21 = dot(offset, edge2_);

        const double denominator =
            d00 * d11 - d01 * d01;

        if (!std::isfinite(denominator) ||
            std::abs(denominator) < 1e-20) {
            return false;
        }

        beta =
            (d11 * d20 - d01 * d21) / denominator;

        gamma =
            (d00 * d21 - d01 * d20) / denominator;

        return std::isfinite(beta) &&
               std::isfinite(gamma);
    }

    void compute_uv_parameterization(
        HitRecord& record
    ) const {
        // Compute the world-space surface parameterization.
        if (has_uv_) {
            const double du1 = uv_b_.x - uv_a_.x;
            const double dv1 = uv_b_.y - uv_a_.y;
            const double du2 = uv_c_.x - uv_a_.x;
            const double dv2 = uv_c_.y - uv_a_.y;

            const double determinant =
                du1 * dv2 - dv1 * du2;

            const double uv_scale =
                std::sqrt(
                    (du1 * du1 + dv1 * dv1) *
                    (du2 * du2 + dv2 * dv2)
                );

            if (std::isfinite(determinant) &&
                std::isfinite(uv_scale) &&
                uv_scale > 0.0 &&
                std::abs(determinant) > 1e-12 * uv_scale) {
                record.dpdu =
                    (dv2 * edge1_ - dv1 * edge2_)
                    / determinant;

                record.dpdv =
                    (du1 * edge2_ - du2 * edge1_)
                    / determinant;

                const double dpdu_length_squared =
                    record.dpdu.length_squared();

                const double dpdv_length_squared =
                    record.dpdv.length_squared();

                record.has_uv_parameterization =
                    std::isfinite(dpdu_length_squared) &&
                    std::isfinite(dpdv_length_squared) &&
                    dpdu_length_squared > 1e-20 &&
                    dpdv_length_squared > 1e-20;
            } else {
                record.has_uv_parameterization = false;
            }
        } else {
            // The existing fallback UVs are beta and gamma.
            record.dpdu = edge1_;
            record.dpdv = edge2_;
            record.has_uv_parameterization = true;
        }
    }

    bool compute_uv_differentials(
        const Ray& ray,
        HitRecord& record
    ) const {
        record.has_surface_differentials = false;
        record.has_uv_differentials = false;

        if (!ray.has_differentials) {
            return false;
        }

        Vec3 point_x;
        Vec3 point_y;

        if (!intersect_differential_ray(
                ray.rx_origin,
                ray.rx_direction,
                point_x) ||
            !intersect_differential_ray(
                ray.ry_origin,
                ray.ry_direction,
                point_y)) {
            return false;
        }

        record.dpdx = point_x - record.point;
        record.dpdy = point_y - record.point;

        // A triangle has a constant geometric normal over its face.
        record.dndx = Vec3(0.0, 0.0, 0.0);
        record.dndy = Vec3(0.0, 0.0, 0.0);

        record.has_surface_differentials =
            std::isfinite(record.dpdx.x) &&
            std::isfinite(record.dpdx.y) &&
            std::isfinite(record.dpdx.z) &&
            std::isfinite(record.dpdy.x) &&
            std::isfinite(record.dpdy.y) &&
            std::isfinite(record.dpdy.z);

        if (!record.has_surface_differentials) {
            return false;
        }

        double beta_x = 0.0;
        double gamma_x = 0.0;
        double beta_y = 0.0;
        double gamma_y = 0.0;

        if (!compute_barycentric_coordinates(
                point_x, beta_x, gamma_x) ||
            !compute_barycentric_coordinates(
                point_y, beta_y, gamma_y)) {
            return false;
        }

        const double alpha_x =
            1.0 - beta_x - gamma_x;

        const double alpha_y =
            1.0 - beta_y - gamma_y;

        double u_x;
        double v_x;
        double u_y;
        double v_y;

        if (has_uv_) {
            u_x =
                alpha_x * uv_a_.x +
                beta_x * uv_b_.x +
                gamma_x * uv_c_.x;

            v_x =
                alpha_x * uv_a_.y +
                beta_x * uv_b_.y +
                gamma_x * uv_c_.y;

            u_y =
                alpha_y * uv_a_.x +
                beta_y * uv_b_.x +
                gamma_y * uv_c_.x;

            v_y =
                alpha_y * uv_a_.y +
                beta_y * uv_b_.y +
                gamma_y * uv_c_.y;
        } else {
            u_x = beta_x;
            v_x = gamma_x;
            u_y = beta_y;
            v_y = gamma_y;
        }

        record.dudx = u_x - record.u;
        record.dvdx = v_x - record.v;
        record.dudy = u_y - record.u;
        record.dvdy = v_y - record.v;

        record.has_uv_differentials =
            std::isfinite(record.dudx) &&
            std::isfinite(record.dvdx) &&
            std::isfinite(record.dudy) &&
            std::isfinite(record.dvdy);

        return record.has_uv_differentials;
    }

    void compute_tangent_frame() {
        constexpr double UV_EPSILON = 1e-12;

        bool valid_uv_frame = false;
        Vec3 tangent;
        double handedness = 1.0;

        if (has_uv_) {
            const Vec3 duv1(
                uv_b_.x - uv_a_.x,
                uv_b_.y - uv_a_.y,
                0.0
            );

            const Vec3 duv2(
                uv_c_.x - uv_a_.x,
                uv_c_.y - uv_a_.y,
                0.0
            );

            const double determinant =
                duv1.x * duv2.y -
                duv1.y * duv2.x;

            const double uv_scale =
                std::sqrt(
                    duv1.length_squared() *
                    duv2.length_squared()
                );

            if (std::isfinite(determinant) &&
                std::isfinite(uv_scale) &&
                uv_scale > 0.0 &&
                std::abs(determinant) >
                    UV_EPSILON * uv_scale) {
                tangent =
                    (duv2.y * edge1_ -
                     duv1.y * edge2_) / determinant;

                // Preserve mirrored UV orientation.
                handedness = determinant < 0.0
                    ? -1.0
                    : 1.0;

                valid_uv_frame =
                    std::isfinite(tangent.length_squared()) &&
                    tangent.length_squared() > 1e-20;
            }
        }

        if (valid_uv_frame) {
            // Gram-Schmidt: make tangent orthogonal to the normal.
            tangent =
                tangent - dot(tangent, normal_) * normal_;

            valid_uv_frame =
                std::isfinite(tangent.length_squared()) &&
                tangent.length_squared() > 1e-20;
        }

        if (!valid_uv_frame) {
            // Stable fallback for missing or degenerate UVs.
            const Vec3 helper =
                std::abs(normal_.x) < 0.8
                    ? Vec3(1.0, 0.0, 0.0)
                    : Vec3(0.0, 1.0, 0.0);

            tangent = cross(helper, normal_);
            handedness = 1.0;
        }

        tangent_ = math_utils::normalize_or(
            tangent,
            Vec3(1.0, 0.0, 0.0)
        );

        bitangent_ = handedness * math_utils::normalize_or(
            cross(normal_, tangent_),
            Vec3(0.0, 0.0, 1.0)
        );
    }
};
