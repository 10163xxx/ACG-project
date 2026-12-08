#pragma once

#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include <map>
#include <unordered_map>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

#include "geometry/mesh.h"
#include "materials/mtl_loader.h"
#include "materials/tinted_material.h"

class ObjLoader {
private:
    struct ParsedObj {
        std::vector<Vec3> vertices;
        std::vector<Vec3> texcoords;
        std::vector<Vec3> normals;

        std::vector<TriangleMesh::Face> faces;
        std::vector<TriangleMesh::FaceUV> face_texcoords;
        std::vector<TriangleMesh::FaceNormal> face_normals;

        std::vector<bool> face_has_uv;
        std::vector<bool> face_has_normals;

        // Per-corner explicit normal availability.
        std::vector<std::array<bool, 3>> face_corner_has_normals;

        // Empty string means smoothing is disabled.
        std::vector<std::string> face_smoothing_groups;

        std::vector<std::string> face_material_names;
        std::vector<std::string> face_object_names;
        std::vector<std::string> face_group_names;
        std::vector<std::string> material_libraries;
    };

    static int parse_index(
        const std::string& token,
        std::size_t count
    ) {
        std::size_t consumed = 0;
        const long long index =
            std::stoll(token, &consumed);

        if (consumed != token.size()) {
            throw std::runtime_error(
                "Invalid OBJ index: " + token
            );
        }

        if (index == 0) {
            throw std::runtime_error(
                "OBJ index cannot be zero."
            );
        }

        if (count >
            static_cast<std::size_t>(
                std::numeric_limits<int>::max()
            )) {
            throw std::runtime_error(
                "OBJ attribute count exceeds supported index range."
            );
        }

        const long long attribute_count =
            static_cast<long long>(count);

        if (index > 0) {
            if (index > attribute_count) {
                throw std::out_of_range(
                    "OBJ index is out of range: " + token
                );
            }

            return static_cast<int>(index - 1);
        }

        if (index < -attribute_count) {
            throw std::out_of_range(
                "OBJ relative index is out of range: " + token
            );
        }

        return static_cast<int>(
            attribute_count + index
        );
    }

    static void parse_face_vertex(
        const std::string& token,
        std::size_t vertex_count,
        std::size_t texcoord_count,
        std::size_t normal_count,
        int& vertex_index,
        int& texcoord_index,
        int& normal_index,
        bool& has_uv,
        bool& has_normal
    ) {
        const std::size_t first_slash = token.find('/');
        const std::string vertex_token =
            token.substr(0, first_slash);

        vertex_index = parse_index(
            vertex_token,
            vertex_count
        );

        texcoord_index = -1;
        normal_index = -1;
        has_uv = false;
        has_normal = false;

        if (first_slash == std::string::npos) {
            return;
        }

        const std::size_t second_slash =
            token.find('/', first_slash + 1);

        const std::string texcoord_token =
            token.substr(
                first_slash + 1,
                second_slash == std::string::npos
                    ? std::string::npos
                    : second_slash - first_slash - 1
            );

        if (!texcoord_token.empty()) {
            texcoord_index = parse_index(
                texcoord_token,
                texcoord_count
            );

            has_uv = true;
        }

        if (second_slash == std::string::npos) {
            return;
        }

        const std::string normal_token =
            token.substr(second_slash + 1);

        if (normal_token.empty()) {
            throw std::runtime_error(
                "OBJ face vertex has an empty normal index: " + token
            );
        }

        if (normal_token.find('/') != std::string::npos) {
            throw std::runtime_error(
                "Invalid OBJ face vertex: " + token
            );
        }

        normal_index = parse_index(
            normal_token,
            normal_count
        );

        has_normal = true;
    }

    struct Point2D {
        double x;
        double y;
    };

    static double cross_2d(
        const Point2D& a,
        const Point2D& b,
        const Point2D& c
    ) {
        return
            (b.x - a.x) * (c.y - a.y) -
            (b.y - a.y) * (c.x - a.x);
    }

    static std::vector<std::array<std::size_t, 3>>
    triangulate_polygon(
        const std::vector<int>& vertex_indices,
        const std::vector<Vec3>& vertices
    ) {
        if (vertex_indices.size() < 3) {
            throw std::runtime_error(
                "OBJ polygon must contain at least three vertices."
            );
        }

        // Keep indices into the original polygon corners.
        // This is important because UVs and normals are per-corner.
        std::vector<std::size_t> polygon;

        polygon.reserve(vertex_indices.size());

        for (std::size_t i = 0;
             i < vertex_indices.size();
             ++i) {
            polygon.push_back(i);
        }

        // OBJ files sometimes repeat the first vertex at the end.
        if (vertex_indices.front() == vertex_indices.back()) {
            polygon.pop_back();
        }

        if (polygon.size() < 3) {
            throw std::runtime_error(
                "OBJ polygon is degenerate."
            );
        }

        // Reject consecutive duplicate vertex positions.
        for (std::size_t i = 0; i < polygon.size(); ++i) {
            const std::size_t current =
                static_cast<std::size_t>(
                    vertex_indices[polygon[i]]
                );

            const std::size_t next =
                static_cast<std::size_t>(
                    vertex_indices[
                        polygon[(i + 1) % polygon.size()]
                    ]
                );

            const Vec3& a = vertices[current];
            const Vec3& b = vertices[next];

            if (a.x == b.x &&
                a.y == b.y &&
                a.z == b.z) {
                throw std::runtime_error(
                    "OBJ polygon contains consecutive duplicate vertices."
                );
            }
        }

        // Calculate the 3D bounding extent first.
        Vec3 minimum(
            std::numeric_limits<double>::max(),
            std::numeric_limits<double>::max(),
            std::numeric_limits<double>::max()
        );

        Vec3 maximum(
            -std::numeric_limits<double>::max(),
            -std::numeric_limits<double>::max(),
            -std::numeric_limits<double>::max()
        );

        for (const std::size_t corner : polygon) {
            const Vec3& vertex =
                vertices[
                    static_cast<std::size_t>(
                        vertex_indices[corner]
                    )
                ];

            if (!std::isfinite(vertex.x) ||
                !std::isfinite(vertex.y) ||
                !std::isfinite(vertex.z)) {
                throw std::runtime_error(
                    "OBJ polygon contains a non-finite vertex."
                );
            }

            minimum.x = std::min(minimum.x, vertex.x);
            minimum.y = std::min(minimum.y, vertex.y);
            minimum.z = std::min(minimum.z, vertex.z);

            maximum.x = std::max(maximum.x, vertex.x);
            maximum.y = std::max(maximum.y, vertex.y);
            maximum.z = std::max(maximum.z, vertex.z);
        }

        const double extent_x = maximum.x - minimum.x;
        const double extent_y = maximum.y - minimum.y;
        const double extent_z = maximum.z - minimum.z;

        const double extent = std::max(
            extent_x,
            std::max(extent_y, extent_z)
        );

        if (!std::isfinite(extent) || extent <= 0.0) {
            throw std::runtime_error(
                "OBJ polygon has an invalid or zero extent."
            );
        }

        // A non-planar quad can appear self-intersecting after
        // projection onto a 2D plane. Triangulate quads directly
        // in 3D and choose the shorter valid diagonal instead.
        //
        // The returned indices still refer to original polygon
        // corners, preserving per-corner UVs and normals.
        if (polygon.size() == 4) {
            const Vec3& p0 = vertices[
                static_cast<std::size_t>(
                    vertex_indices[polygon[0]]
                )
            ];

            const Vec3& p1 = vertices[
                static_cast<std::size_t>(
                    vertex_indices[polygon[1]]
                )
            ];

            const Vec3& p2 = vertices[
                static_cast<std::size_t>(
                    vertex_indices[polygon[2]]
                )
            ];

            const Vec3& p3 = vertices[
                static_cast<std::size_t>(
                    vertex_indices[polygon[3]]
                )
            ];

            // Normalize coordinates before evaluating triangle areas.
            const Vec3 q0 = (p0 - p0) / extent;
            const Vec3 q1 = (p1 - p0) / extent;
            const Vec3 q2 = (p2 - p0) / extent;
            const Vec3 q3 = (p3 - p0) / extent;

            auto twice_triangle_area = [](
                const Vec3& a,
                const Vec3& b,
                const Vec3& c
            ) {
                return cross(b - a, c - a).length();
            };

            const double area_012 =
                twice_triangle_area(q0, q1, q2);

            const double area_023 =
                twice_triangle_area(q0, q2, q3);

            const double area_013 =
                twice_triangle_area(q0, q1, q3);

            const double area_123 =
                twice_triangle_area(q1, q2, q3);

            constexpr double QUAD_AREA_EPSILON = 1e-12;

            const bool diagonal_02_valid =
                std::isfinite(area_012) &&
                std::isfinite(area_023) &&
                area_012 > QUAD_AREA_EPSILON &&
                area_023 > QUAD_AREA_EPSILON;

            const bool diagonal_13_valid =
                std::isfinite(area_013) &&
                std::isfinite(area_123) &&
                area_013 > QUAD_AREA_EPSILON &&
                area_123 > QUAD_AREA_EPSILON;

            if (!diagonal_02_valid &&
                !diagonal_13_valid) {
                throw std::runtime_error(
                    "OBJ quad has no valid non-degenerate triangulation."
                );
            }

            const Vec3 diagonal_02 = p2 - p0;
            const Vec3 diagonal_13 = p3 - p1;

            const double length_02 =
                dot(diagonal_02, diagonal_02);

            const double length_13 =
                dot(diagonal_13, diagonal_13);

            if (diagonal_02_valid &&
                (!diagonal_13_valid ||
                 length_02 <= length_13)) {
                return {
                    {polygon[0], polygon[1], polygon[2]},
                    {polygon[0], polygon[2], polygon[3]}
                };
            }

            return {
                {polygon[0], polygon[1], polygon[3]},
                {polygon[1], polygon[2], polygon[3]}
            };
        }

        // Translate and scale the polygon before calculating its normal.
        // This avoids precision loss from large world-space offsets and
        // keeps the following geometric tolerances scale-independent.
        const Vec3 origin =
            vertices[
                static_cast<std::size_t>(
                    vertex_indices[polygon[0]]
                )
            ];

        Vec3 newell_normal(0.0, 0.0, 0.0);

        for (std::size_t i = 0; i < polygon.size(); ++i) {
            const Vec3& a =
                vertices[
                    static_cast<std::size_t>(
                        vertex_indices[polygon[i]]
                    )
                ];

            const Vec3& b =
                vertices[
                    static_cast<std::size_t>(
                        vertex_indices[
                            polygon[(i + 1) % polygon.size()]
                        ]
                    )
                ];

            const Vec3 pa = (a - origin) / extent;
            const Vec3 pb = (b - origin) / extent;

            newell_normal.x +=
                (pa.y - pb.y) * (pa.z + pb.z);

            newell_normal.y +=
                (pa.z - pb.z) * (pa.x + pb.x);

            newell_normal.z +=
                (pa.x - pb.x) * (pa.y + pb.y);
        }

        const double normal_length = std::hypot(
            newell_normal.x,
            newell_normal.y,
            newell_normal.z
        );

        if (!std::isfinite(normal_length) ||
            normal_length <= 1e-12) {
            throw std::runtime_error(
                "OBJ polygon has a degenerate or invalid normal."
            );
        }

        // Drop the axis corresponding to the largest normal component.
        const double abs_x = std::abs(newell_normal.x);
        const double abs_y = std::abs(newell_normal.y);
        const double abs_z = std::abs(newell_normal.z);

        int dropped_axis = 0;

        if (abs_y > abs_x && abs_y >= abs_z) {
            dropped_axis = 1;
        } else if (abs_z > abs_x && abs_z > abs_y) {
            dropped_axis = 2;
        }

        std::vector<Point2D> projected;
        projected.reserve(polygon.size());

        for (const std::size_t corner : polygon) {
            const Vec3& vertex =
                vertices[
                    static_cast<std::size_t>(
                        vertex_indices[corner]
                    )
                ];

            const Vec3 relative = (vertex - origin) / extent;

            if (dropped_axis == 0) {
                projected.push_back({
                    relative.y,
                    relative.z
                });
            } else if (dropped_axis == 1) {
                projected.push_back({
                    relative.x,
                    relative.z
                });
            } else {
                projected.push_back({
                    relative.x,
                    relative.y
                });
            }
        }

        double minimum_x = projected[0].x;
        double maximum_x = projected[0].x;
        double minimum_y = projected[0].y;
        double maximum_y = projected[0].y;

        for (const Point2D& point : projected) {
            minimum_x = std::min(minimum_x, point.x);
            maximum_x = std::max(maximum_x, point.x);
            minimum_y = std::min(minimum_y, point.y);
            maximum_y = std::max(maximum_y, point.y);
        }

        const double projected_extent = std::max(
            maximum_x - minimum_x,
            maximum_y - minimum_y
        );

        if (!std::isfinite(projected_extent) ||
            projected_extent <= 0.0) {
            throw std::runtime_error(
                "OBJ polygon projection is degenerate."
            );
        }

        // Orientation tests use area units; bounding-box tests use
        // coordinate units. Keep their tolerances separate.
        constexpr double AREA_EPSILON = 1e-12;
        constexpr double COORDINATE_EPSILON = 1e-12;

        auto sign_with_epsilon = [=](
            double value
        ) {
            if (value > AREA_EPSILON) {
                return 1;
            }

            if (value < -AREA_EPSILON) {
                return -1;
            }

            return 0;
        };

        auto on_segment = [=](
            const Point2D& a,
            const Point2D& b,
            const Point2D& point
        ) {
            return
                point.x >=
                    std::min(a.x, b.x) - COORDINATE_EPSILON &&
                point.x <=
                    std::max(a.x, b.x) + COORDINATE_EPSILON &&
                point.y >=
                    std::min(a.y, b.y) - COORDINATE_EPSILON &&
                point.y <=
                    std::max(a.y, b.y) + COORDINATE_EPSILON;
        };

        auto segments_intersect = [&](
            const Point2D& a,
            const Point2D& b,
            const Point2D& c,
            const Point2D& d
        ) {
            const double o1 = cross_2d(a, b, c);
            const double o2 = cross_2d(a, b, d);
            const double o3 = cross_2d(c, d, a);
            const double o4 = cross_2d(c, d, b);

            const int s1 = sign_with_epsilon(o1);
            const int s2 = sign_with_epsilon(o2);
            const int s3 = sign_with_epsilon(o3);
            const int s4 = sign_with_epsilon(o4);

            if (s1 * s2 < 0 && s3 * s4 < 0) {
                return true;
            }

            if (s1 == 0 && on_segment(a, b, c)) {
                return true;
            }

            if (s2 == 0 && on_segment(a, b, d)) {
                return true;
            }

            if (s3 == 0 && on_segment(c, d, a)) {
                return true;
            }

            if (s4 == 0 && on_segment(c, d, b)) {
                return true;
            }

            return false;
        };

        for (std::size_t i = 0; i < projected.size(); ++i) {
            const std::size_t i_next =
                (i + 1) % projected.size();

            for (std::size_t j = i + 1;
                 j < projected.size();
                 ++j) {
                const std::size_t j_next =
                    (j + 1) % projected.size();

                // Adjacent polygon edges are allowed to share
                // their common endpoint.
                if (i == j ||
                    i_next == j ||
                    j_next == i) {
                    continue;
                }

                if (segments_intersect(
                        projected[i],
                        projected[i_next],
                        projected[j],
                        projected[j_next])) {
                    throw std::runtime_error(
                        "OBJ polygon is self-intersecting."
                    );
                }
            }
        }

        // Use a triangle fan relative to the first projected point.
        // This avoids cancellation from absolute-coordinate shoelace sums.
        double signed_area = 0.0;

        for (std::size_t i = 1;
             i + 1 < projected.size();
             ++i) {
            signed_area += cross_2d(
                projected[0],
                projected[i],
                projected[i + 1]
            );
        }

        if (!std::isfinite(signed_area) ||
            std::abs(signed_area) <= AREA_EPSILON) {
            throw std::runtime_error(
                "OBJ polygon has zero projected area."
            );
        }

        const double orientation =
            signed_area > 0.0 ? 1.0 : -1.0;

        auto point_blocks_ear = [&](
            const Point2D& point,
            const Point2D& a,
            const Point2D& b,
            const Point2D& c
        ) {
            const double ab =
                orientation * cross_2d(a, b, point);

            const double bc =
                orientation * cross_2d(b, c, point);

            const double ca =
                orientation * cross_2d(c, a, point);

            // Strictly interior points block the ear.
            const bool strictly_inside =
                ab > AREA_EPSILON &&
                bc > AREA_EPSILON &&
                ca > AREA_EPSILON;

            // A point on the proposed diagonal also blocks the ear.
            // Points on the two original polygon edges do not.
            const bool on_diagonal =
                std::abs(cross_2d(a, c, point))
                    <= AREA_EPSILON &&
                on_segment(a, c, point);

            return strictly_inside || on_diagonal;
        };

        std::vector<std::array<std::size_t, 3>> triangles;
        triangles.reserve(polygon.size() - 2);

        // Ear clipping.
        while (polygon.size() > 3) {
            bool ear_found = false;

            for (std::size_t i = 0;
                 i < polygon.size();
                 ++i) {
                const std::size_t previous =
                    (i + polygon.size() - 1) % polygon.size();

                const std::size_t next =
                    (i + 1) % polygon.size();

                const std::size_t corner_a =
                    polygon[previous];

                const std::size_t corner_b =
                    polygon[i];

                const std::size_t corner_c =
                    polygon[next];

                const Point2D& a = projected[corner_a];
                const Point2D& b = projected[corner_b];
                const Point2D& c = projected[corner_c];

                // An ear must be strictly convex in the original winding.
                const double corner_cross =
                    orientation * cross_2d(a, b, c);

                if (corner_cross <= AREA_EPSILON) {
                    continue;
                }

                // No other remaining vertex may lie inside or on
                // the candidate ear.
                bool contains_vertex = false;

                for (std::size_t j = 0;
                     j < polygon.size();
                     ++j) {
                    if (j == previous ||
                        j == i ||
                        j == next) {
                        continue;
                    }

                    const Point2D& point =
                        projected[polygon[j]];

                    if (point_blocks_ear(
                            point,
                            a,
                            b,
                            c)) {
                        contains_vertex = true;
                        break;
                    }
                }

                if (contains_vertex) {
                    continue;
                }

                // Preserve the original polygon winding.
                triangles.push_back({
                    corner_a,
                    corner_b,
                    corner_c
                });

                polygon.erase(
                    polygon.begin() +
                    static_cast<std::ptrdiff_t>(i)
                );

                ear_found = true;
                break;
            }

            if (!ear_found) {
                throw std::runtime_error(
                    "OBJ polygon cannot be triangulated. "
                    "It may be self-intersecting or degenerate."
                );
            }
        }

        // The final three vertices must also form a valid triangle.
        const double final_cross =
            orientation * cross_2d(
                projected[polygon[0]],
                projected[polygon[1]],
                projected[polygon[2]]
            );

        if (final_cross <= AREA_EPSILON) {
            throw std::runtime_error(
                "OBJ polygon produced a degenerate final triangle."
            );
        }

        triangles.push_back({
            polygon[0],
            polygon[1],
            polygon[2]
        });

        return triangles;
    }

    // Split the parsed mesh into connected components (faces joined
    // through shared vertex indices) and shift every component so its
    // own minimum y equals the global minimum y. Multi-plant clumps
    // are authored with their sub-plants at different heights; per-
    // component alignment grounds each plant at the same level, so
    // none of them floats after placement.
    static void align_component_bases(ParsedObj& parsed) {
        const std::size_t face_count = parsed.faces.size();

        if (face_count == 0) {
            return;
        }

        // Union-find over faces, joined through shared vertices.
        std::vector<std::size_t> face_parent(face_count);

        for (std::size_t f = 0; f < face_count; ++f) {
            face_parent[f] = f;
        }

        std::unordered_map<std::size_t, std::size_t> vertex_face;

        const auto find_root = [&](std::size_t f) {
            while (face_parent[f] != f) {
                face_parent[f] = face_parent[face_parent[f]];
                f = face_parent[f];
            }

            return f;
        };

        for (std::size_t f = 0; f < face_count; ++f) {
            for (const std::size_t vertex_index :
                     parsed.faces[f]) {
                const auto it = vertex_face.find(vertex_index);

                if (it == vertex_face.end()) {
                    vertex_face.emplace(vertex_index, f);
                } else {
                    const std::size_t root_a = find_root(it->second);
                    const std::size_t root_b = find_root(f);

                    if (root_a != root_b) {
                        face_parent[root_b] = root_a;
                    }
                }
            }
        }

        // Per-component minimum y (and the global minimum).
        std::unordered_map<std::size_t, double> component_min;

        double global_min = std::numeric_limits<double>::infinity();

        for (std::size_t f = 0; f < face_count; ++f) {
            const std::size_t root = find_root(f);

            for (const std::size_t vertex_index :
                     parsed.faces[f]) {
                const double y =
                    parsed.vertices[vertex_index].y;

                const auto it = component_min.find(root);

                if (it == component_min.end()) {
                    component_min.emplace(root, y);
                } else if (y < it->second) {
                    it->second = y;
                }

                if (y < global_min) {
                    global_min = y;
                }
            }
        }

        // Shift each vertex down onto its component's shared base
        // level. Iterating vertex_face (one entry per vertex) keeps
        // shared vertices from shifting once per face.
        for (const auto& entry : vertex_face) {
            const std::size_t root = find_root(entry.second);

            const auto it = component_min.find(root);

            if (it == component_min.end() || it->second <= global_min) {
                continue;
            }

            const double shift = it->second - global_min;

            parsed.vertices[entry.first].y -= shift;
        }
    }

    static ParsedObj parse(
        std::istream& input,
        const std::string& source_name = "<stream>"
    ) {
        ParsedObj parsed;
        std::string current_material;
        std::string current_smoothing_group;
        std::string current_object;
        std::string current_group;
        std::string line;
        std::size_t line_number = 0;

        while (std::getline(input, line)) {
            ++line_number;
            const std::size_t comment = line.find('#');

            if (comment != std::string::npos) {
                line.erase(comment);
            }

            std::istringstream stream(line);
            std::string command;

            if (!(stream >> command)) {
                continue;
            }

            if (command == "v") {
                Vec3 vertex;
                stream >> vertex.x >> vertex.y >> vertex.z;
                parsed.vertices.push_back(vertex);
            } else if (command == "vt") {
                Vec3 texcoord(0.0, 0.0, 0.0);
                stream >> texcoord.x >> texcoord.y;
                parsed.texcoords.push_back(texcoord);
            } else if (command == "vn") {
                Vec3 normal;
                stream >> normal.x >> normal.y >> normal.z;

                if (!stream) {
                    throw std::runtime_error(
                        "Invalid OBJ vertex normal."
                    );
                }

                parsed.normals.push_back(normal);
            } else if (command == "mtllib") {
                std::string library;

                while (stream >> library) {
                    parsed.material_libraries.push_back(library);
                }
            } else if (command == "o") {
                std::getline(stream, current_object);

                const std::size_t first =
                    current_object.find_first_not_of(" \t\r\n");

                if (first == std::string::npos) {
                    current_object.clear();
                } else {
                    const std::size_t last =
                        current_object.find_last_not_of(" \t\r\n");

                    current_object = current_object.substr(
                        first,
                        last - first + 1
                    );
                }

            } else if (command == "g") {
                std::getline(stream, current_group);

                const std::size_t first =
                    current_group.find_first_not_of(" \t\r\n");

                if (first == std::string::npos) {
                    current_group.clear();
                } else {
                    const std::size_t last =
                        current_group.find_last_not_of(" \t\r\n");

                    current_group = current_group.substr(
                        first,
                        last - first + 1
                    );
                }
            } else if (command == "usemtl") {
                stream >> current_material;
            } else if (command == "s") {
                std::string group;

                if (!(stream >> group) ||
                    group == "off" ||
                    group == "0") {
                    current_smoothing_group.clear();
                } else {
                    current_smoothing_group = group;
                }
            } else if (command == "f") {
                std::vector<int> vertex_indices;
                std::vector<int> texcoord_indices;
                std::vector<int> normal_indices;

                std::vector<bool> vertex_has_uv;
                std::vector<bool> vertex_has_normal;

                std::string token;

                while (stream >> token) {
                    int vertex_index = -1;
                    int texcoord_index = -1;
                    int normal_index = -1;

                    bool has_uv = false;
                    bool has_normal = false;

                    parse_face_vertex(
                        token,
                        parsed.vertices.size(),
                        parsed.texcoords.size(),
                        parsed.normals.size(),
                        vertex_index,
                        texcoord_index,
                        normal_index,
                        has_uv,
                        has_normal
                    );

                    vertex_indices.push_back(vertex_index);
                    texcoord_indices.push_back(texcoord_index);
                    normal_indices.push_back(normal_index);

                    vertex_has_uv.push_back(has_uv);
                    vertex_has_normal.push_back(has_normal);
                }

                if (vertex_indices.size() < 3) {
                    throw std::runtime_error(
                        "OBJ face must contain at least three vertices."
                    );
                }

                std::vector<std::array<std::size_t, 3>> triangles;

                try {
                    triangles = triangulate_polygon(
                        vertex_indices,
                        parsed.vertices
                    );
                } catch (const std::exception& error) {
                    throw std::runtime_error(
                        source_name + ":" +
                        std::to_string(line_number) + ": " +
                        error.what()
                    );
                }

                for (const auto& triangle : triangles) {
                    const std::size_t corner_a = triangle[0];
                    const std::size_t corner_b = triangle[1];
                    const std::size_t corner_c = triangle[2];

                    parsed.faces.push_back({
                        static_cast<std::size_t>(
                            vertex_indices[corner_a]
                        ),
                        static_cast<std::size_t>(
                            vertex_indices[corner_b]
                        ),
                        static_cast<std::size_t>(
                            vertex_indices[corner_c]
                        )
                    });

                    const bool has_uv =
                        vertex_has_uv[corner_a] &&
                        vertex_has_uv[corner_b] &&
                        vertex_has_uv[corner_c];

                    parsed.face_has_uv.push_back(has_uv);

                    if (has_uv) {
                        parsed.face_texcoords.push_back({
                            static_cast<std::size_t>(
                                texcoord_indices[corner_a]
                            ),
                            static_cast<std::size_t>(
                                texcoord_indices[corner_b]
                            ),
                            static_cast<std::size_t>(
                                texcoord_indices[corner_c]
                            )
                        });
                    } else {
                        parsed.face_texcoords.push_back({
                            0, 0, 0
                        });
                    }

                    const bool has_normals =
                        vertex_has_normal[corner_a] &&
                        vertex_has_normal[corner_b] &&
                        vertex_has_normal[corner_c];

                    parsed.face_has_normals.push_back(has_normals);

                    parsed.face_corner_has_normals.push_back({
                        vertex_has_normal[corner_a],
                        vertex_has_normal[corner_b],
                        vertex_has_normal[corner_c]
                    });

                    parsed.face_normals.push_back({
                        vertex_has_normal[corner_a]
                            ? static_cast<std::size_t>(
                                normal_indices[corner_a]
                            )
                            : 0,
                        vertex_has_normal[corner_b]
                            ? static_cast<std::size_t>(
                                normal_indices[corner_b]
                            )
                            : 0,
                        vertex_has_normal[corner_c]
                            ? static_cast<std::size_t>(
                                normal_indices[corner_c]
                            )
                            : 0
                    });

                    parsed.face_smoothing_groups.push_back(
                        current_smoothing_group
                    );

                    parsed.face_material_names.push_back(
                        current_material
                    );

                    parsed.face_object_names.push_back(
                        current_object
                    );

                    parsed.face_group_names.push_back(
                        current_group
                    );
                }
            }
        }

        return parsed;
    }

    static void filter_objects(
        ParsedObj& parsed,
        const std::vector<std::string>& object_names
    ) {
        if (object_names.empty()) {
            return;
        }

        auto is_selected = [&](
            const std::string& object_name,
            const std::string& group_name
        ) {
            return
                std::find(
                    object_names.begin(),
                    object_names.end(),
                    object_name
                ) != object_names.end()
                ||
                std::find(
                    object_names.begin(),
                    object_names.end(),
                    group_name
                ) != object_names.end();
        };

        std::vector<TriangleMesh::Face> faces;
        std::vector<TriangleMesh::FaceUV> face_texcoords;
        std::vector<TriangleMesh::FaceNormal> face_normals;

        std::vector<bool> face_has_uv;
        std::vector<bool> face_has_normals;

        std::vector<std::array<bool, 3>>
            face_corner_has_normals;

        std::vector<std::string> face_smoothing_groups;
        std::vector<std::string> face_material_names;
        std::vector<std::string> face_object_names;
        std::vector<std::string> face_group_names;

        for (std::size_t i = 0; i < parsed.faces.size(); ++i) {
            if (!is_selected(
                    parsed.face_object_names[i],
                    parsed.face_group_names[i]
                )) {
                continue;
            }

            faces.push_back(parsed.faces[i]);
            face_texcoords.push_back(parsed.face_texcoords[i]);
            face_normals.push_back(parsed.face_normals[i]);

            face_has_uv.push_back(parsed.face_has_uv[i]);
            face_has_normals.push_back(
                parsed.face_has_normals[i]
            );

            face_corner_has_normals.push_back(
                parsed.face_corner_has_normals[i]
            );

            face_smoothing_groups.push_back(
                parsed.face_smoothing_groups[i]
            );

            face_material_names.push_back(
                parsed.face_material_names[i]
            );

            face_object_names.push_back(
                parsed.face_object_names[i]
            );

            face_group_names.push_back(
                parsed.face_group_names[i]
            );
        }

        if (faces.empty()) {
            std::string requested;

            for (const std::string& name : object_names) {
                requested += " '" + name + "'";
            }

            throw std::runtime_error(
                "OBJ object selection produced no faces. Requested:" +
                requested
            );
        }

        for (const std::string& requested_name : object_names) {
            const bool found =
                std::any_of(
                    face_object_names.begin(),
                    face_object_names.end(),
                    [&](const std::string& name) {
                        return name == requested_name;
                    }
                )
                ||
                std::any_of(
                    face_group_names.begin(),
                    face_group_names.end(),
                    [&](const std::string& name) {
                        return name == requested_name;
                    }
                );

            if (!found) {
                throw std::runtime_error(
                    "Requested OBJ object or group was not found: " +
                    requested_name
                );
            }
        }

        parsed.faces = std::move(faces);
        parsed.face_texcoords = std::move(face_texcoords);
        parsed.face_normals = std::move(face_normals);

        parsed.face_has_uv = std::move(face_has_uv);
        parsed.face_has_normals = std::move(face_has_normals);

        parsed.face_corner_has_normals =
            std::move(face_corner_has_normals);

        parsed.face_smoothing_groups =
            std::move(face_smoothing_groups);

        parsed.face_material_names =
            std::move(face_material_names);

        parsed.face_object_names =
            std::move(face_object_names);

        parsed.face_group_names =
            std::move(face_group_names);
    }

    static void generate_smoothing_normals(
        ParsedObj& parsed
    ) {
        using SmoothingKey =
            std::pair<std::size_t, std::string>;

        std::map<SmoothingKey, Vec3> accumulated_normals;

        // First pass: accumulate area-weighted face normals.
        for (std::size_t face_index = 0;
             face_index < parsed.faces.size();
             ++face_index) {
            const std::string& group =
                parsed.face_smoothing_groups[face_index];

            if (group.empty()) {
                continue;
            }

            const TriangleMesh::Face& face =
                parsed.faces[face_index];

            const Vec3& a = parsed.vertices[face[0]];
            const Vec3& b = parsed.vertices[face[1]];
            const Vec3& c = parsed.vertices[face[2]];

            const Vec3 weighted_normal =
                cross(b - a, c - a);

            for (const std::size_t vertex_index : face) {
                const SmoothingKey key(
                    vertex_index,
                    group
                );

                accumulated_normals[key] =
                    accumulated_normals[key] + weighted_normal;
            }
        }

        // Normalize the accumulated normals.
        for (auto& entry : accumulated_normals) {
            const double length_squared =
                entry.second.length_squared();

            if (!std::isfinite(length_squared) ||
                length_squared < 1e-20) {
                entry.second = Vec3(0.0, 0.0, 0.0);
            } else {
                entry.second =
                    entry.second / std::sqrt(length_squared);
            }
        }

        // Second pass: resolve every triangle corner independently.
        for (std::size_t face_index = 0;
             face_index < parsed.faces.size();
             ++face_index) {
            const std::string& group =
                parsed.face_smoothing_groups[face_index];

            const TriangleMesh::Face& face =
                parsed.faces[face_index];

            const auto& explicit_normals =
                parsed.face_corner_has_normals[face_index];

            const Vec3& a = parsed.vertices[face[0]];
            const Vec3& b = parsed.vertices[face[1]];
            const Vec3& c = parsed.vertices[face[2]];

            const Vec3 cross_normal =
                cross(b - a, c - a);

            const double cross_length_squared =
                cross_normal.length_squared();

            if (!std::isfinite(cross_length_squared) ||
                cross_length_squared < 1e-20) {
                throw std::runtime_error(
                    "Cannot generate normals for a degenerate OBJ face."
                );
            }

            const Vec3 geometric_normal =
                cross_normal / std::sqrt(cross_length_squared);

            TriangleMesh::FaceNormal resolved_indices = {
                0, 0, 0
            };

            bool has_any_shading_normal = false;

            for (std::size_t corner = 0;
                 corner < 3;
                 ++corner) {
                if (explicit_normals[corner]) {
                    resolved_indices[corner] =
                        parsed.face_normals[face_index][corner];

                    has_any_shading_normal = true;
                    continue;
                }

                Vec3 resolved_normal = geometric_normal;

                if (!group.empty()) {
                    const SmoothingKey key(
                        face[corner],
                        group
                    );

                    const auto it =
                        accumulated_normals.find(key);

                    if (it != accumulated_normals.end() &&
                        it->second.length_squared() >= 1e-20) {
                        resolved_normal = it->second;
                    }

                    has_any_shading_normal = true;
                }

                resolved_indices[corner] =
                    parsed.normals.size();

                parsed.normals.push_back(resolved_normal);
            }

            if (has_any_shading_normal) {
                parsed.face_normals[face_index] =
                    resolved_indices;

                parsed.face_has_normals[face_index] = true;
            } else {
                parsed.face_has_normals[face_index] = false;
            }
        }
    }

    static TriangleMesh build_mesh(
        ParsedObj parsed,
        std::shared_ptr<const Material> fallback_material,
        const MtlLoader::MaterialMap* materials
    ) {
        generate_smoothing_normals(parsed);

        std::vector<std::shared_ptr<const Material>> face_materials;
        bool has_face_material = false;

        if (materials != nullptr) {
            face_materials.reserve(
                parsed.face_material_names.size()
            );

            for (const std::string& name :
                 parsed.face_material_names) {
                const auto it = materials->find(name);

                if (!name.empty() && it != materials->end()) {
                    face_materials.push_back(it->second);
                    has_face_material = true;
                } else {
                    face_materials.push_back(fallback_material);
                }
            }
        }

        if (!has_face_material) {
            face_materials.clear();
        }

        return TriangleMesh(
            std::move(parsed.vertices),
            std::move(parsed.faces),
            std::move(fallback_material),
            std::move(parsed.texcoords),
            std::move(parsed.face_texcoords),
            std::move(parsed.face_has_uv),
            face_materials,
            std::move(parsed.normals),
            std::move(parsed.face_normals),
            std::move(parsed.face_has_normals)
        );
    }

public:
    static TriangleMesh load(
        std::istream& input,
        std::shared_ptr<const Material> material = nullptr
    ) {
        ParsedObj parsed = parse(input);

        return build_mesh(
            std::move(parsed),
            std::move(material),
            nullptr
        );
    }

    // Load a model once at natural size (as parsed, no scaling or
    // placement) and share it among all instanced placements of the
    // same (file, object selection) combination. Scene building is
    // single-threaded, so a plain static cache is safe. Pairs with
    // MeshInstance, which positions, scales and tints per placement.
    struct SharedMesh {
        std::shared_ptr<const TriangleMesh> mesh;
        AABB natural_bounds;
    };

    static SharedMesh load_shared(
        const std::string& filename,
        std::shared_ptr<const Material> fallback_material = nullptr,
        const std::vector<std::string>& object_names = {}
    ) {
        static std::map<std::string, SharedMesh> mesh_cache;

        // The key includes the fallback material: the same file can
        // legitimately be shared-loaded with different fallbacks
        // (dry bed rocks vs. wet pond rocks use distinct materials),
        // and those must not share one mesh.
        std::ostringstream key_stream;

        key_stream << filename
                   << "|" << fallback_material.get();

        for (const std::string& object_name : object_names) {
            key_stream << "|" << object_name;
        }

        const std::string cache_signature = key_stream.str();

        const auto cached = mesh_cache.find(cache_signature);

        if (cached != mesh_cache.end()) {
            return cached->second;
        }

        TriangleMesh mesh = load_file(
            filename,
            std::move(fallback_material),
            0.0,
            Vec3(0.0, 0.0, 0.0),
            object_names,
            0.0
        );

        SharedMesh entry;
        entry.natural_bounds = mesh.bounding_box();
        entry.mesh =
            std::make_shared<const TriangleMesh>(std::move(mesh));

        return mesh_cache
            .emplace(cache_signature, std::move(entry))
            .first->second;
    }

    static TriangleMesh load_file(
        const std::string& filename,
        std::shared_ptr<const Material> fallback_material = nullptr,
        double target_height = 0.0,
        const Vec3& base_position = Vec3(0.0, 0.0, 0.0),
        const std::vector<std::string>& object_names = {},
        double target_width = 0.0,
        const AABB* allowed_bounds = nullptr,
        const Vec3& tint = Vec3(1.0, 1.0, 1.0)
    ) {
        // Dense scenes place the same plant dozens of times; parse
        // each (file, object selection) combination once and reuse
        // the filtered result. Scene building is single-threaded, so
        // a plain static cache is safe. The cached copy is pristine:
        // scale/position below mutate only the local working copy.
        static std::map<std::string, ParsedObj> parse_cache;

        std::string cache_signature = filename;

        for (const std::string& object_name : object_names) {
            cache_signature += "|";
            cache_signature += object_name;
        }

        ParsedObj parsed;

        const auto cached = parse_cache.find(cache_signature);

        if (cached != parse_cache.end()) {
            parsed = cached->second;
        } else {
            std::ifstream file(filename);

            if (!file) {
                throw std::runtime_error(
                    "Failed to open OBJ file: " + filename
                );
            }

            parsed = parse(file, filename);
            filter_objects(parsed, object_names);

        // Multi-plant clumps: ground every connected component at the
        // shared base level before placement (see the helper above).
        align_component_bases(parsed);

            parse_cache.emplace(
                cache_signature,
                parsed
            );
        }

        if (!std::isfinite(target_height) ||
            target_height < 0.0 ||
            !std::isfinite(target_width) ||
            target_width < 0.0 ||
            (target_height > 0.0 && target_width > 0.0)) {
            throw std::invalid_argument(
                "OBJ target dimensions must be finite and non-negative. "
                "Specify either target height or target width, not both."
            );
        }

        if (allowed_bounds != nullptr) {
            const Vec3& bounds_min = allowed_bounds->minimum;
            const Vec3& bounds_max = allowed_bounds->maximum;

            if (!std::isfinite(bounds_min.x) ||
                !std::isfinite(bounds_min.y) ||
                !std::isfinite(bounds_min.z) ||
                !std::isfinite(bounds_max.x) ||
                !std::isfinite(bounds_max.y) ||
                !std::isfinite(bounds_max.z) ||
                bounds_min.x >= bounds_max.x ||
                bounds_min.y >= bounds_max.y ||
                bounds_min.z >= bounds_max.z) {
                throw std::invalid_argument(
                    "OBJ allowed bounds are invalid."
                );
            }

            if (target_height <= 0.0 &&
                target_width <= 0.0) {
                throw std::invalid_argument(
                    "Bounded OBJ loading requires a target height or width."
                );
            }

            if (!std::isfinite(base_position.x) ||
                !std::isfinite(base_position.y) ||
                !std::isfinite(base_position.z) ||
                base_position.y < bounds_min.y ||
                base_position.y >= bounds_max.y) {
                throw std::invalid_argument(
                    "OBJ base position is outside the allowed vertical range: ("
                    + std::to_string(base_position.x) + ", "
                    + std::to_string(base_position.y) + ", "
                    + std::to_string(base_position.z) + ")"
                );
            }
        }

        if (target_height > 0.0 ||
            target_width > 0.0) {
            if (parsed.faces.empty()) {
                throw std::runtime_error(
                    "OBJ model contains no faces."
                );
            }

            const TriangleMesh::Face& first_face =
                parsed.faces.front();

            Vec3 minimum = parsed.vertices[first_face[0]];
            Vec3 maximum = parsed.vertices[first_face[0]];

            std::vector<double> vertex_ys;

            for (const TriangleMesh::Face& face : parsed.faces) {
                for (const std::size_t vertex_index : face) {
                    const Vec3& vertex =
                        parsed.vertices[vertex_index];

                    minimum.x = std::min(minimum.x, vertex.x);
                    minimum.y = std::min(minimum.y, vertex.y);
                    minimum.z = std::min(minimum.z, vertex.z);

                    maximum.x = std::max(maximum.x, vertex.x);
                    maximum.y = std::max(maximum.y, vertex.y);
                    maximum.z = std::max(maximum.z, vertex.z);

                    vertex_ys.push_back(vertex.y);
                }
            }

            // Robust grounding reference: a low quantile of the
            // vertex y distribution instead of the absolute minimum.
            // A single drooping frond tip below the trunk would
            // otherwise ground the model there and leave the visible
            // trunk floating above the soil.
            std::sort(vertex_ys.begin(), vertex_ys.end());

            // The 5% quantile instead of the 1% quantile or the raw
            // minimum: palms and tree ferns carry sparse drooping
            // frond tips below the crown, and any grounding reference
            // inside those tips leaves the visible trunk hovering.
            // Five percent of the vertices sit below the true crown
            // base, so this quantile tracks it for both sparse-tip
            // and dense-base models.
            const double ground_y = vertex_ys.empty()
                ? 0.0
                : vertex_ys[
                    std::min(
                        vertex_ys.size() - 1,
                        vertex_ys.size() / 20
                    )
                ];

            const double source_height =
                maximum.y - minimum.y;

            const double source_width =
                maximum.x - minimum.x;

            const double source_depth =
                maximum.z - minimum.z;

            const double source_dimension =
                target_width > 0.0
                    ? source_width
                    : source_height;

            if (!std::isfinite(source_dimension) ||
                source_dimension <= 1e-8) {
                throw std::runtime_error(
                    "OBJ model has an invalid normalization dimension."
                );
            }

            double scale =
                target_width > 0.0
                    ? target_width / source_width
                    : target_height / source_height;

            const double center_x =
                0.5 * (minimum.x + maximum.x);

            const double center_z =
                0.5 * (minimum.z + maximum.z);

            if (allowed_bounds != nullptr) {
                const Vec3 allowed_extent =
                    allowed_bounds->maximum -
                    allowed_bounds->minimum;

                const double available_height =
                    allowed_bounds->maximum.y -
                    base_position.y;

                if (source_width > 1e-8) {
                    scale = std::min(
                        scale,
                        allowed_extent.x / source_width
                    );
                }

                if (source_depth > 1e-8) {
                    scale = std::min(
                        scale,
                        allowed_extent.z / source_depth
                    );
                }

                if (source_height > 1e-8) {
                    scale = std::min(
                        scale,
                        available_height / source_height
                    );
                }

                if (!std::isfinite(scale) || scale <= 0.0) {
                    throw std::runtime_error(
                        "OBJ model cannot fit inside the allowed bounds."
                    );
                }
            }

            double fitted_center_x = base_position.x;
            double fitted_center_z = base_position.z;

            if (allowed_bounds != nullptr) {
                const double half_width =
                    0.5 * source_width * scale;

                const double half_depth =
                    0.5 * source_depth * scale;

                fitted_center_x = std::clamp(
                    base_position.x,
                    allowed_bounds->minimum.x + half_width,
                    allowed_bounds->maximum.x - half_width
                );

                fitted_center_z = std::clamp(
                    base_position.z,
                    allowed_bounds->minimum.z + half_depth,
                    allowed_bounds->maximum.z - half_depth
                );
            }

                for (Vec3& vertex : parsed.vertices) {
                    vertex = Vec3(
                        (vertex.x - center_x) * scale
                            + fitted_center_x,
                        (vertex.y - ground_y) * scale
                            + base_position.y,
                        (vertex.z - center_z) * scale
                            + fitted_center_z
                    );
                }

            if (allowed_bounds != nullptr) {
                constexpr double BOUNDS_EPSILON = 1e-8;

                Vec3 fitted_minimum = parsed.vertices[
                    parsed.faces.front()[0]
                ];

                Vec3 fitted_maximum = fitted_minimum;

                for (const TriangleMesh::Face& face : parsed.faces) {
                    for (const std::size_t vertex_index : face) {
                        const Vec3& vertex =
                            parsed.vertices[vertex_index];

                        fitted_minimum.x = std::min(
                            fitted_minimum.x,
                            vertex.x
                        );
                        fitted_minimum.y = std::min(
                            fitted_minimum.y,
                            vertex.y
                        );
                        fitted_minimum.z = std::min(
                            fitted_minimum.z,
                            vertex.z
                        );

                        fitted_maximum.x = std::max(
                            fitted_maximum.x,
                            vertex.x
                        );
                        fitted_maximum.y = std::max(
                            fitted_maximum.y,
                            vertex.y
                        );
                        fitted_maximum.z = std::max(
                            fitted_maximum.z,
                            vertex.z
                        );
                    }
                }

                const Vec3& bounds_min =
                    allowed_bounds->minimum;

                const Vec3& bounds_max =
                    allowed_bounds->maximum;

                if (fitted_minimum.x < bounds_min.x - BOUNDS_EPSILON ||
                    fitted_minimum.y < bounds_min.y - BOUNDS_EPSILON ||
                    fitted_minimum.z < bounds_min.z - BOUNDS_EPSILON ||
                    fitted_maximum.x > bounds_max.x + BOUNDS_EPSILON ||
                    fitted_maximum.y > bounds_max.y + BOUNDS_EPSILON ||
                    fitted_maximum.z > bounds_max.z + BOUNDS_EPSILON) {
                    throw std::runtime_error(
                        "OBJ model remains outside the allowed bounds "
                        "after fitting: " + filename
                    );
                }
            }
        }

        const std::filesystem::path obj_path(filename);
        const std::filesystem::path directory =
            obj_path.parent_path();

        MtlLoader::MaterialMap materials;

        const bool has_tint =
            tint.x != 1.0 || tint.y != 1.0 || tint.z != 1.0;

        for (const std::string& library :
             parsed.material_libraries) {
            const std::filesystem::path mtl_path =
                directory / library;

            MtlLoader::MaterialMap loaded =
                MtlLoader::load_file(mtl_path.string());

            for (auto& entry : loaded) {
                if (entry.second && has_tint) {
                    entry.second = std::make_shared<TintedMaterial>(
                        entry.second,
                        tint
                    );
                }
            }

            materials.insert(loaded.begin(), loaded.end());
        }

        if (fallback_material && has_tint) {
            fallback_material = std::make_shared<TintedMaterial>(
                fallback_material,
                tint
            );
        }

        return build_mesh(
            std::move(parsed),
            std::move(fallback_material),
            &materials
        );
    }
};