// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Andrew Pliatsikas <futurebytestore@gmail.com>
// Swan 3D and Wayfire port contributions, 2026-12-12
#pragma once
#include "paper.hpp"

namespace plane
{
inline mesh swan_mesh(box win, const motion & a)
{
    mesh out;
    if ((win.width <= 0) || (win.height <= 0))
    {
        return out;
    }

    // Mapping starts with a short forward swim. Keep the same path if
    // Wayfire reverses a running animation, so the mesh never jumps.
    const double progress = std::clamp(a.progress, 0., 1.);
    double p = a.opening ? progress * .69 : progress;
    auto ease = [&] (double start, double end)
    {
        double t = phase(p, start, end - start);
        return t * t * (3 - 2 * t);
    };
    double sw = std::max(1., a.output.x), sh = std::max(1., a.output.y);
    double bottom = a.bottom > 0 && a.bottom < sh ? a.bottom : sh - std::min(44., sh * .065);
    double square = ease(0, .12), body = ease(.122, .25), lift = ease(.19, .32);
    double head = ease(.255, .345), land = ease(.33, .52);
    double turn = a.opening ? 0. : ease(.655, .74), back = ease(.785, .865);
    double swim = phase(p, .5, .5), wave = swim * 7 * pi;
    double unit = std::min({sw* .089, sh * .145, 145.});
    double size = glm::mix(std::min({win.width * .5, win.height * .5, sw * .27, sh * .32}), unit, land);
    double sx = glm::mix(win.width * .5, size, square), sy = glm::mix(win.height * .5, size, square);
    double x    = sw * (.26 + .44 * ease(.51, .7) - .32 * ease(.7, .825));
    double exit = phase(p, .825, .175);
    x += (sw * 1.04 + unit * 1.7 - .38 * sw) * exit * exit * (2 - exit);
    double y = bottom - unit * (.155 + .02 * std::sin(wave) + .04 * turn) - 5;
    dvec2 center(win.x + win.width * .5, win.y + win.height * .5);
    auto safe = [] (double v, double span, double margin)
    {
        margin = std::min(margin, span * .5);
        return std::clamp(v, margin, span - margin);
    };
    dvec2 stage(safe(center.x, sw, size * 1.1), safe(center.y + size * .36, bottom, size * 1.15));
    if (a.opening)
    {
        // Start just beyond the left edge, facing the direction of travel.
        // Slow down before lifting the swan towards the window centre.
        double entry = phase(p, .52, .17);
        double dock  = std::clamp(center.x, sw * .18, sw * .48);
        x    = glm::mix(dock, -unit * 1.12, entry * entry * (2. - entry));
        swim = (.69 - p) * 1.65;
        y    = bottom - unit * (.155 + .02 * std::sin(swim * 7 * pi)) - 5;
        wave = swim * 7 * pi;
    }

    out.pivot = glm::mix(glm::mix(center, stage, square), dvec2(x, y), land);
    out.alpha = progress >= 1 ? 0 : 1;
    out.paper = ease(.035, .094);
    double yaw = 180 * (turn - back) - 14 * body + 11 * land;
    out.pivot.x += .31 * unit * land * std::cos(glm::radians(yaw));
    auto view = detail::rotate(77 * body, {1, 0, 0}) * detail::rotate(yaw, {0, 0, 1}) *
        detail::rotate(2 * land * std::sin(wave), {0, 1, 0});
    double focal = 2 * std::max({sw, sh, win.width, win.height});
    std::vector<detail::panel> faces;
    auto triangle = [&] (detail::corner A, detail::corner B, detail::corner C, double tint)
    {
        auto n = glm::cross(B.xyz - A.xyz, C.xyz - A.xyz);
        if (glm::length(n) < 1e-8)
        {
            return;
        }

        n = glm::normalize(n);
        if (glm::dot(n, dvec3(0, 0, focal) - A.xyz) < 0)
        {
            n = -n;
        }

        double l    = .77 + .24 * glm::dot(n, dvec3(-.3, -.7, .67));
        float shade =
            tint < 0 ? tint : glm::mix(1., l * tint, std::max(body, .75 * std::sin(pi * square)));
        faces.push_back({{A, B, C}, n, shade});
    };
    // A diamond cut into longitudinal stations. Each side has a keel,
    // shoulder and free rim. Fold the four outside triangles onto this
    // diamond first. Their UVs are reflections across the actual hinges.
    struct station
    {
        double u, x, z, width, rise, rake;
    };

    const station rows[] = {{-1, -.92, .36, .001, .001, 0}, {-.72, -.69, .095, .165, .165, -.10},
        {-.40, -.46, 0, .265, .57, -.285}, {0, -.16, 0, .245, .34, -.16},
        {.22, .04, .08, .145, .145, -.08}, {.37, .15, .245, .079, .105, -.11},
        {.54, .13, .475, .055, .035, -.101}, {.68, .105, .68, .046, -.012, -.084},
        {.78, .151, .803, .056, .054, -.069}, {.85, .245, .81, .067, .104, -.026},
        {.91, .318, .79, .045, .081, -.003}, {1, .456, .748, .001, .001, 0}};
    for (double side : {-1., 1.})
    {
        using C = detail::corner;
        C prev[3];
        // Relative rotations keep each following segment attached to
        // its parent while the neck rises and the bill folds forward.
        dvec3 spine(0);
        double angle = 0, prior = 0;
        for (int i = 0; i < int(std::size(rows)); ++i)
        {
            auto r = rows[i];
            if (!i)
            {
                spine = glm::mix(dvec3(-1, 0, 0), dvec3(r.x, 0, r.z), body);
            } else
            {
                auto last = rows[i - 1];
                double dx = r.x - last.x, dz = r.z - last.z;
                double target = std::atan2(dz, dx);
                double t = i <= 4 ? body : i <= 7 ? lift : head;
                angle += (target - prior) * t;
                prior  = target;
                double len = glm::mix(r.u - last.u, std::hypot(dx, dz), body);
                spine += len * dvec3(std::cos(angle), 0, std::sin(angle));
            }

            C row[3];
            for (int j = 0; j < 3; ++j)
            {
                double f = j * .5, v = side * (1 - std::abs(r.u)) * f;
                bool wing = i >= 1 && i <= 4;
                double spread = j == 1 && wing ? 1.09 : f;
                double height = j == 1 && wing ? .29 : f;
                dvec3 offset(r.rake * (wing ? f * f : f), side * r.width * spread, r.rise * height);
                if ((i == 0) || (i == 11))
                {
                    offset = dvec3(0);
                }

                double t = i < 5 ? body : lift;
                auto pt  = spine + glm::mix(dvec3(0, v, 0), offset, t);
                // Lift the free edges through an arc as the keel closes.
                pt.z  += std::abs(v) * .33 * std::sin(pi * t);
                row[j] = {dvec3(view * dvec4(pt * dvec3(sx, sy, size), 1)),
                    {.5 + .5 * r.u, .5 + .5 * v}};
            }

            if ((i == 9) && (head > 0))
            {
                // A small ink diamond on each cheek follows the head hinge.
                auto eye = glm::mix(row[1].xyz, row[2].xyz, .22);
                eye.z += side * size * .014 * std::cos(glm::radians(yaw));
                auto dx = dvec3(view * dvec4(.019 * size * head, 0, 0, 0));
                auto dy = dvec3(view * dvec4(0, 0, .019 * size * head, 0));
                auto uv = row[1].uv;
                triangle({eye - dx, uv}, {eye + dy, uv}, {eye + dx, uv}, -2);
                triangle({eye - dx, uv}, {eye - dy, uv}, {eye + dx, uv}, -2);
            }

            if (i)
            {
                double sign = r.u <= 0 ? -1 : 1;
                double fold = ease(side < 0 ? 0 : .028, side < 0 ? .094 : .122);
                auto flap = [&] (C c)
                {
                    auto q = c.uv * 2. - 1.;
                    dvec2 corner(sign * (1 - std::abs(q.y)), side * (1 - std::abs(q.x)));
                    auto hinge =
                        detail::rotate(sign * side * fold * 180, {sign, -side, 0}, {0, side, 0});
                    return C{dvec3(hinge * dvec4(corner, 0, 1)) * dvec3(sx, sy, size), corner* .5 + .5};
                };
                for (int j = 0; j < 2; ++j)
                {
                    auto A = prev[j], B = row[j], D = prev[j + 1], E = row[j + 1];
                    double tint = i == 11 && head > .01 ? -1 : (j ? 1.04 : .89);
                    triangle(A, B, D, tint);
                    triangle(B, E, D, tint < 0 ? tint : tint* .92);
                    if (fold < 1)
                    {
                        triangle(flap(A), flap(B), flap(D), 1);
                        triangle(flap(B), flap(E), flap(D), 1);
                    }
                }
            }

            std::copy(row, row + 3, prev);
        }
    }

    // Tapered arcs trail the hull. Draw behind the paper and exclude
    // the wake from input mapping. The phase is reversible on restore.
    if (p > .49)
    {
        double wet = ease(.49, .55);
        double dir = std::cos(glm::radians(yaw));
        for (int k = 0; k < 3; ++k)
        {
            double t = std::fmod(swim * 4 + k / 3., 1.);
            double r = (.36 + .62 * t) * unit;
            double thick = wet * std::sin(pi * t) * std::max(1.2, unit * .018);
            auto point = [&] (double u, double side)
            {
                double b = pi * u;
                auto pos = out.pivot +
                    dvec2(-unit * (.32 + .27 * t) * dir + r * std::cos(b),
                    unit * .01 + r * .117 * std::sin(b) + side * thick * std::sin(b) * .5);
                return vertex{pos, 1, {0, 0}, -3};
            };
            for (int j = 0; j < 20; ++j)
            {
                double u = j / 20., v = (j + 1) / 20.;
                auto A = point(u, 1), B = point(u, -1), C = point(v, 1), D = point(v, -1);
                out.vertices.insert(out.vertices.end(), {A, B, C, B, C, D});
            }
        }
    }

    detail::paint(std::move(faces), focal, out);
    glm::vec2 lo = out.vertices.front().xy, hi = lo;
    for (auto & v : out.vertices)
    {
        lo = glm::min(lo, v.xy);
        hi = glm::max(hi, v.xy);
    }

    lo = glm::floor(lo) - 1.f;
    hi = glm::ceil(hi) + 1.f;
    out.bounds = {lo.x, lo.y, hi.x - lo.x, hi.y - lo.y};
    return out;
}
} // namespace plane
