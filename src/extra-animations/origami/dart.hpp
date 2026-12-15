// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Andrew Pliatsikas
//
// Airplane 3D was inspired by the Compiz Animation Add-On effect.
// Carlo Palma created the Airplane animation based on work by Mark J. Kilgard.
// The Compiz animation code (copyright 2006 Erkin Bahceci) drew on David
// Reveman's Wobbly and Minimize effects.
// https://gitlab.com/compiz/compiz-plugins-extra/-/blob/master/src/animationaddon/airplane3d.c
//
// The MIT licence covers this Wayfire implementation. The original Compiz
// source remains under GPL-2.0-or-later.
#pragma once
#include "paper.hpp"

namespace plane
{
namespace dart
{
// Zero overrides inherit the original split of the Animate duration.
inline int set_timing(motion& a, int base, int folding, int flying, int loop)
{
    if (base <= 0)
    {
        return 0;
    }

    base = std::clamp(base, 2, 3600000);
    int split = std::clamp(int(std::lround(base * .56)), 1, base - 1);
    int f     = folding > 0 ? std::clamp(folding, 1, 60000) : split;
    int travel = flying > 0 ? std::clamp(flying, 1, 60000) : base - split;
    int lap    = std::clamp(loop, 0, 60000);
    a.fold_ratio = double(f) / (f + travel);
    a.loop_ratio = double(lap) / (f + travel);
    return f + travel + lap;
}

struct pose
{
    dvec2 pivot;
    double yaw, bank, scale, opacity, fold;
};

// Parameterise the route from the window outwards. The model's positive X
// axis follows the derivative in playback order, including on fresh restores.
inline pose flight(box win, const motion& a)
{
    const dvec2 screen = glm::max(a.output, dvec2(1));
    const dvec2 center(win.x + .5 * win.width, win.y + .5 * win.height);
    const double extra = std::max(0., a.loop_ratio);
    const double clock = std::clamp(a.progress, 0., 1.) * (1. + extra);
    const double split = a.fold_ratio;
    const double fold  = phase(clock, 0., split);
    const double lap   = extra > 0 ? phase(clock, (1. + split) * .5, extra) : 0.;
    double s = phase(clock - extra * lap, split, 1. - split);
    // Ease only at the ends so the airplane carries speed into the loop.
    double u = glm::smoothstep(0., 1., s);
    const double span = std::clamp(a.path, .1, 4.);
    dvec2 end = a.target.value_or(dvec2(screen.x * 1.15, screen.y * .22));
    if (a.opening)
    {
        end = {-.16 * screen.x, center.y};
    }

    const auto delta = end - center;
    const double distance = glm::length(delta);
    const dvec2 along     = distance > 1e-6 ? delta / distance : dvec2(1, 0);
    const dvec2 across(-along.y, along.x);
    const double room = std::min(screen.x, screen.y);
    const double side = glm::dot(.5 * screen - center, across) > 0 ? 1. : -1.;
    const double arc  = side * std::min(.22 * room, .27 * distance) * std::sqrt(span);
    const double wave = std::sin(pi * u);
    auto pos = center + u * delta + across * (arc * wave * wave);
    auto velocity = along * std::max(distance, .001) + across * (pi * arc * std::sin(2 * pi * u));
    double bank   = .46 * std::sin(2 * pi * u);
    if ((lap > 0) && (lap < 1))
    {
        const double angle  = 2 * pi * lap;
        const double radius = std::clamp(.17 * std::sqrt(span), .12, .22) * room;
        const double turn   = glm::dot(.5 * screen - pos, across) > 0 ? 1. : -1.;
        pos += radius * (std::sin(angle) * along + turn * (1. - std::cos(angle)) * across);
        velocity = std::cos(angle) * along + turn * std::sin(angle) * across;
        bank     = turn * .83 * std::sin(pi * lap);
    }

    if (a.incoming)
    {
        velocity = -velocity;
        bank     = -bank;
    }

    const double yaw = std::atan2(velocity.y, velocity.x) * glm::smoothstep(.80, 1., fold);
    return {pos, yaw, bank, 1. - .79 * u, 1. - glm::smoothstep(.91, 1., s), fold};
}

// Radial creases all meet at the nose. The mirrored rays subdivide the
// folded-over layers so that later hinges carry every layer along together.
inline constexpr double aspect = 1.55;
inline const std::array<double, 10> rays = {
    0., 5., glm::degrees(std::atan(.5 / aspect)), 22.5, 40., 45., 50., 67.5, 85., 90.};
inline dvec2 boundary(double degrees, double side)
{
    const double angle = glm::radians(degrees);
    double run = std::min(aspect, .5 / std::max(1e-12, std::tan(angle)));
    return {1. - run / aspect, .5 + side * std::min(.5, aspect * std::tan(angle))};
}

inline glm::dmat3 hinge(double degrees, double side, double angle)
{
    double r = glm::radians(degrees);
    return glm::dmat3(detail::rotate(-side * angle, {-std::cos(r), side * std::sin(r), 0}));
}

// The front starts at the nose and sweeps to the outer edge as each
// hinge turns. Mirrored tucks and wing creases share the same timing.
struct bends
{
    double corner, tuck, keel, wing;
    double front(size_t edge) const
    {
        if ((edge == 2) || (edge == 9))
        {
            return 0.; // Sheet corner and outside edge.
        }

        double bend = edge == 0 ? keel : edge == 5 ? corner :
            (edge == 3 || edge == 7) ? tuck : wing;
        return 1.55 * std::sqrt(bend);
    }
};

inline bends stages(double t, double side)
{
    auto ease = [t] (double start, double end) {return glm::smoothstep(start, end, t);};
    const double delay = side > 0 ? .12 : 0.;
    return {ease(.115 + delay, .31 + delay), ease(.435 + delay * .5, .625 + delay * .5),
        ease(.69, .835), ease(.835 + delay * .35, .955 + delay * .35)};
}

inline std::array<glm::dmat3, 9> hinges(double t, double side)
{
    auto angles = stages(t, side);
    auto corner = hinge(45, side, 180 * angles.corner);
    auto tuck   = hinge(22.5, side, 180 * angles.tuck);
    auto keel   = glm::dmat3(detail::rotate(side * 76 * angles.keel, {1, 0, 0}));
    auto wing   = hinge(5, side, 70 * angles.wing);
    std::array<glm::dmat3, 9> result;
    for (size_t i = 0; i < result.size(); ++i)
    {
        double mid = (rays[i] + rays[i + 1]) * .5;
        glm::dmat3 m(1.);
        if (mid > 45)
        {
            m   = corner;
            mid = 90 - mid;
        }

        if (mid > 22.5)
        {
            m   = tuck * m;
            mid = 45 - mid;
        }

        if (mid > 5)
        {
            m = wing * m;
        }

        result[i] = keel * m;
    }

    return result;
}
} // namespace dart

inline mesh build(box win, const motion& a)
{
    mesh result;
    if (!((win.width > 0) && (win.height > 0)))
    {
        return result;
    }

    const auto pose = dart::flight(win, a);
    result.pivot = pose.pivot;
    result.alpha = pose.opacity;
    // Press the centre line before the corners turn. Keep both halves
    // attached to that line and preserve the score when they settle.
    constexpr double press_end = .22;
    double press = phase(pose.fold, 0., press_end);
    double t     = .115 * press + .885 * phase(pose.fold, press_end, 1. - press_end);
    double flex  = std::pow(std::sin(pi * press), 2.);
    double score = 1.22 * glm::smoothstep(0., .45, press) + .33 * glm::smoothstep(.45, 1., press);
    // Fit the folded sheet while the two halves tilt away from the viewer.
    double length = std::min({win.width, win.height * dart::aspect,
        std::max(1., a.output.x * .8), std::max(1., a.output.y * 1.15)});
    auto size = glm::mix(dvec2(win.width, win.height), dvec2(length, length / dart::aspect),
        glm::smoothstep(.12, 1., press));
    const double scale = pose.scale * (1. - .57 * glm::smoothstep(.68, 1., t));
    const glm::dmat3 attitude(detail::rotate(glm::degrees(pose.yaw), {0, 0, 1}) *
        detail::rotate(glm::degrees(pose.bank), {1, 0, 0}));
    const dvec3 nose(size.x * .5, 0, 0);
    std::vector<detail::panel> faces;
    faces.reserve(18);
    for (double side : {-1., 1.})
    {
        auto transforms     = dart::hinges(t, side);
        auto press_rotation = glm::dmat3(detail::rotate(-side * 32. * flex, {1, 0, 0}));
        auto bends = dart::stages(t, side);
        for (size_t i = 0; i < transforms.size(); ++i)
        {
            auto m = press_rotation * transforms[i];
            auto point = [&] (dvec2 uv)
            {
                dvec3 local((uv - .5) * size, 0.);
                return detail::corner{attitude*(scale * (nose + m * (local - nose))), uv};
            };
            auto n = attitude * m * dvec3(0, 0, 1);
            if (n.z < 0)
            {
                n = -n;
            }

            float shade = glm::mix(1., .65 + .39 * glm::dot(n, dvec3(-.25, -.46, .84)),
                glm::smoothstep(.115, .32, t));
            // Light the two sides differently from the first moving frame.
            shade *= float(1. - flex * (side < 0 ? .22 : .035));
            double inner = i == 0 ? score : bends.front(i);
            faces.push_back({{point({1, .5}), point(dart::boundary(dart::rays[i], side)),
                point(dart::boundary(dart::rays[i + 1], side))}, n, shade, {inner, bends.front(i + 1)}});
        }
    }

    detail::paint(std::move(faces), 2.8 * std::max(win.width, win.height), result);
    glm::vec2 lo = result.vertices[0].xy, hi = lo;
    for (const auto& v : result.vertices)
    {
        lo = glm::min(lo, v.xy);
        hi = glm::max(hi, v.xy);
    }

    lo = glm::floor(lo) - 1.f;
    hi = glm::ceil(hi) + 1.f;
    result.bounds = {lo.x, lo.y, hi.x - lo.x, hi.y - lo.y};
    return result;
}
} // namespace plane
