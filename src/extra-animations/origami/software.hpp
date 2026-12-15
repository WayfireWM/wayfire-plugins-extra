// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Andrew Pliatsikas <futurebytestore@gmail.com>
// Swan 3D and Wayfire port contributions, 2026-12-12
#pragma once
#include "paper.hpp"
#include <cstdint>

namespace plane
{
// The Pixman backend lacks a triangle primitive. Draw into a premultiplied
// ARGB buffer, reusing the same projected geometry and layer order as the GPU.
inline void raster(const mesh& m, box area, int width, int height, uint32_t *dest,
    const uint32_t *source, int tw, int th, box crop)
{
    if ((width <= 0) || (height <= 0) || (tw <= 0) || (th <= 0))
    {
        return;
    }

    const dvec2 scale(width / area.width, height / area.height);
    for (std::size_t i = 0; i < m.vertices.size(); i += 3)
    {
        const vertex *v = m.vertices.data() + i;
        auto pos = [&] (int k) { return (dvec2(v[k].xy) - dvec2(area.x, area.y)) * scale; };
        dvec2 a = pos(0), b = pos(1), c = pos(2);
        dvec2 lo = glm::max(dvec2(0), glm::floor(glm::min(a, glm::min(b, c))));
        dvec2 hi = glm::min(dvec2(width, height), glm::ceil(glm::max(a, glm::max(b, c))));
        double det = cross(b - a, c - a);
        if (std::abs(det) < 1e-9)
        {
            continue;
        }

        const auto vary = [&] (int k)
        {
            return dvec3(v[k].uv, 1.) / double(v[k].w);
        };
        auto s0 = vary(0), s1 = vary(1) - s0, s2 = vary(2) - s0;
        bool folded = v[0].crease.z > 0 || v[0].crease.w > 0;
        for (int y = int(lo.y); y < hi.y; ++y)
        {
            for (int x = int(lo.x); x < hi.x; ++x)
            {
                auto d = dvec2(x + .5, y + .5) - a;
                double k1 = cross(d, c - a) / det, k2 = cross(b - a, d) / det;
                if ((k1 < -1e-8) || (k2 < -1e-8) || (k1 + k2 > 1.00000001))
                {
                    continue;
                }

                auto st = s0 + k1 * s1 + k2 * s2;
                int tx  = std::clamp(int(crop.x + crop.width * st.x / st.z), 0, tw - 1);
                int ty  = std::clamp(int(crop.y + crop.height * st.y / st.z), 0, th - 1);
                uint32_t src = source[ty * tw + tx];
                uint32_t& dst = dest[y * width + x];
                float opacity = float(m.alpha), light = v[0].light;
                float paper = m.paper;
                float dark = 0, bright = 0;
                if (folded)
                {
                    auto crease = (v[0].crease * float((1 - k1 - k2) / v[0].w) +
                        v[1].crease * float(k1 / v[1].w) + v[2].crease * float(k2 / v[2].w)) / float(st.z);
                    for (int edge = 0; edge < 2; ++edge)
                    {
                        float d = crease[edge], front = crease[2 + edge];
                        if ((d >= 4.9f) || (front <= 0))
                        {
                            continue;
                        }

                        float strength = glm::smoothstep(0.f, .15f, front) *
                            (1 - .63f * glm::smoothstep(.2f, .85f, front));
                        dark   = std::max(dark, strength * (1 - glm::smoothstep(0.f, 2.6f, d)));
                        bright =
                            std::max(bright, strength * (1 - glm::smoothstep(0.f, 1.9f, std::abs(d - 3))));
                    }
                }

                float alpha = ((src >> 24) * (1 - paper) + 255 * paper) * opacity;
                float inv   = 1.f - alpha / 255.f;
                uint32_t value = std::min(255u, uint32_t(alpha + inv * (dst >> 24) + .5f)) << 24;
                for (int shift : {0, 8, 16})
                {
                    float ink = light < -2.5 ? ((0x5eb8d9 >> shift) & 255) : light <
                        -1.5 ? ((0x0d1729 >> shift) & 255) : light <
                        0 ? ((0xff781f >> shift) & 255) : ((0xf0f7ff >> shift) & 255) * light;
                    float chan =
                        (((src >> shift) & 255) *
                            std::max(0.f, light) * (1 - paper) + ink * paper) * opacity +
                        ((dst >> shift) & 255) * inv;
                    if (folded)
                    {
                        float background = inv * ((dst >> shift) & 255);
                        chan = background + glm::mix((chan - background) * (1 - .64f * dark), alpha,
                            .42f * bright);
                    }

                    value |= std::min(255u, uint32_t(chan + .5f)) << shift;
                }

                dst = value;
            }
        }
    }
}
} // namespace plane
