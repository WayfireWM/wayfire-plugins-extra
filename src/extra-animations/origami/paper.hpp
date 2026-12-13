// SPDX-License-Identifier: MIT
#pragma once
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>
#include <vector>

namespace plane
{
using glm::dvec2;
using glm::dvec3;
using glm::dvec4;
constexpr double pi = std::numbers::pi;

// Interface shared by the Wayfire adapter, Swan and the three renderers.
struct box
{
    double x{}, y{}, width{}, height{};
    bool operator ==(const box&) const = default;
};

struct motion
{
    double progress{}, path{1};
    bool incoming{};
    dvec2 output{1280, 720};
    std::optional<dvec2> target;
    bool swan{}, opening{};
    double bottom{};
    double fold_ratio{.56};
    double loop_ratio{}; // Added flight time divided by the original duration.
};

struct vertex
{
    glm::vec2 xy;
    float w;
    glm::vec2 uv;
    float light;
    glm::vec4 crease{0}; // Distances to two hinges and their travelling fronts.
};

struct mesh
{
    std::vector<vertex> vertices;
    box bounds;
    double alpha{1}, paper{};
    dvec2 pivot{0};
};

inline double phase(double p, double start, double length)
{
    return glm::clamp((p - start) / length, 0., 1.);
}

inline double cross(dvec2 u, dvec2 v)
{
    return glm::determinant(glm::dmat2(u, v));
}

namespace detail
{
struct corner
{
    dvec3 xyz;
    dvec2 uv;
};

struct panel
{
    std::array<corner, 3> points;
    dvec3 normal;
    float light;
    glm::vec2 fronts{0};
};

inline glm::dmat4 rotate(double angle, dvec3 axis, dvec3 origin = dvec3(0))
{
    auto r = glm::rotate(glm::dmat4(1), glm::radians(angle), axis);
    r[3] = dvec4(origin - glm::dmat3(r) * origin, 1.);
    return r;
}

// All backends consume a back-to-front triangle stream. Stable ties preserve
// the author's layer order for coplanar markings and folded edges.
inline void paint(std::vector<panel> triangles, double lens, mesh& frame)
{
    auto depth = [] (const panel& f)
    {
        return f.points[0].xyz.z + f.points[1].xyz.z + f.points[2].xyz.z;
    };
    std::stable_sort(triangles.begin(), triangles.end(),
        [&] (const panel& a, const panel& b) {return depth(a) < depth(b);});
    frame.vertices.reserve(frame.vertices.size() + 3 * triangles.size());
    for (const auto& face : triangles)
    {
        const auto begin = frame.vertices.size();
        for (const auto& pt : face.points)
        {
            double w = std::max(.05, 1. - pt.xyz.z / lens);
            frame.vertices.push_back({frame.pivot + dvec2(pt.xyz) / w, float(w), pt.uv, face.light});
        }

        if ((face.fronts.x > 0) || (face.fronts.y > 0))
        {
            // Distance to a radial edge is zero on the edge and reaches
            // the triangle altitude at its opposite vertex.
            auto v = frame.vertices.data() + begin;
            auto a = face.points[1].xyz - face.points[0].xyz;
            auto b = face.points[2].xyz - face.points[0].xyz;
            double area = glm::length(glm::cross(a, b));
            v[0].crease = glm::vec4(0, 0, face.fronts);
            v[1].crease = glm::vec4(0, area / std::max(1e-6, glm::length(
                b)), face.fronts.x - 1, face.fronts.y - 1);
            v[2].crease = glm::vec4(area / std::max(1e-6, glm::length(
                a)), 0, face.fronts.x - 1, face.fronts.y - 1);
        }
    }
}
} // namespace detail

// Invert the projection using barycentric weights. Search frontmost first.
// Wake triangles are decoration and do not belong to the window.
inline std::optional<dvec2> map_point(const mesh& frame, dvec2 query, bool to_uv)
{
    for (auto end = frame.vertices.size(); end >= 3; end -= 3)
    {
        const vertex *v = frame.vertices.data() + end - 3;
        if (v->light == -3)
        {
            continue;
        }

        auto src = [&] (int i) {return dvec2(to_uv ? v[i].xy : v[i].uv);};
        glm::dmat2 basis(src(1) - src(0), src(2) - src(0));
        if (std::abs(glm::determinant(basis)) < 1e-12)
        {
            continue;
        }

        auto st = glm::inverse(basis) * (query - src(0));
        dvec3 weights(1 - st.x - st.y, st.x, st.y);
        if (glm::any(glm::lessThan(weights, dvec3(-1e-6))))
        {
            continue;
        }

        dvec3 h(v[0].w, v[1].w, v[2].w);
        weights = to_uv ? weights / h : weights * h;
        dvec2 result(0);
        for (int i = 0; i < 3; ++i)
        {
            result += weights[i] * dvec2(to_uv ? v[i].uv : v[i].xy);
        }

        return result / glm::dot(weights, dvec3(1));
    }

    return std::nullopt;
}
} // namespace plane
