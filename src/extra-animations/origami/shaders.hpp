// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Andrew Pliatsikas <futurebytestore@gmail.com>
// Swan 3D and Wayfire port contributions, 2026-12-12
#pragma once
#include <wayfire/config.h>
#include <string>

namespace plane
{
// Each backend supplies get_pixel() and paper_color() in its working color space.
inline const std::string paper_shader =
    R"glsl(
vec4 shade_paper(vec2 uv, float shade, vec4 crease, float paper, float opacity) {
    vec4 pixel = get_pixel(uv);
    vec3 ink = shade < -2.5 ? vec3(.37, .72, .85) :
               shade < -1.5 ? vec3(.05, .09, .16) :
               shade <  0.0 ? vec3(1., .47, .12) : vec3(.94, .97, 1.) * shade;

    // A narrow valley with a lit shoulder, strongest at the advancing fold.
    vec2 strength = smoothstep(vec2(0.), vec2(.15), crease.zw) *
        (1. - .63 * smoothstep(vec2(.2), vec2(.85), crease.zw));
    vec2 valley = 1. - smoothstep(vec2(0.), vec2(2.6), crease.xy);
    vec2 lip = 1. - smoothstep(vec2(0.), vec2(1.9), abs(crease.xy - 3.));
    float dark = max(strength.x * valley.x, strength.y * valley.y);
    float bright = max(strength.x * lip.x, strength.y * lip.y);

    pixel.rgb *= max(shade, 0.);
    vec4 result = mix(pixel, vec4(paper_color(ink), 1.), paper) * opacity;
    result.rgb = mix(result.rgb * (1. - .64 * dark), vec3(result.a), .42 * bright);
    return result;
}
)glsl";

inline constexpr char gl_vertex[] =
    R"glsl(#version 100
precision highp float;
uniform mat4 projection;
attribute vec3 position;
attribute vec2 coord;
attribute float light;
attribute vec4 creaseData;
varying highp vec2 uv;
varying highp float shade;
varying highp vec4 crease;
void main() {
    gl_Position = (projection * vec4(position.xy, 0.0, 1.0)) * position.z;
    uv = vec2(coord.x, 1.0 - coord.y);
    shade = light;
    crease = creaseData;
}
)glsl";

inline const std::string gl_fragment =
    R"glsl(#version 100
@builtin_ext@
precision highp float;
@builtin@
varying highp vec2 uv;
varying highp float shade;
varying highp vec4 crease;
uniform float opacity;
uniform float paper;
vec3 paper_color(vec3 ink) {
    return ink;
}
)glsl"
    + paper_shader +
    R"glsl(
void main() {
    gl_FragColor = shade_paper(uv, shade, crease, paper, opacity);
}
)glsl";

#if WF_HAS_VULKANFX
inline constexpr char vk_vertex[] =
    R"glsl(#version 450
layout(push_constant) uniform Triangle {
    vec4 pos[3];
    vec4 uv_light_alpha[3];
    vec4 material;
    vec4 crease;
} data;
layout(location=0) out vec4 sample_data;
layout(location=1) flat out float paper;
layout(location=2) out vec4 crease;
void main() {
    crease = vec4(gl_VertexIndex == 2 ? data.crease.x : 0.,
                  gl_VertexIndex == 1 ? data.crease.y : 0.,
                  data.crease.zw - (gl_VertexIndex == 0 ? 0. : 1.));
    gl_Position = data.pos[gl_VertexIndex];
    sample_data = data.uv_light_alpha[gl_VertexIndex];
    paper = data.material.x;
}
)glsl";

inline const std::string vk_fragment =
    R"glsl(#version 450
layout(constant_id=0) const int transfer = 4;
layout(set=0, binding=0) uniform sampler2D image;
layout(location=0) in vec4 sample_data;
layout(location=1) flat in float paper;
layout(location=2) in vec4 crease;
layout(location=0) out vec4 color;

// wlroots may provide either a linear view of an image or encoded samples.
vec3 linearize(vec3 x) {
    if (transfer == 4) return x;
    x = max(x, vec3(0.0));
    if (transfer == 1)
        return mix(x/12.92, pow((x+0.055)/1.055, vec3(2.4)), greaterThan(x,vec3(0.04045)));
    if (transfer == 8) return pow(x,vec3(2.2));
    if (transfer == 16) {
        float black = pow(0.0001, 1.0/2.4);
        return (pow(mix(vec3(black), vec3(1), x),vec3(2.4))-0.0001)/0.9999;
    }
    if (transfer == 2) {
        vec3 p = pow(x,vec3(32.0/2523.0));
        return pow(max(p-3424.0/4096.0,0.0)/(2413.0/128.0-2392.0/128.0*p),vec3(16384.0/2610.0));
    }
    return x;
}

vec4 get_pixel(vec2 uv) {
    vec4 pixel = texture(image, uv);
    return vec4(linearize(pixel.rgb), pixel.a);
}
vec3 paper_color(vec3 ink) {
    return pow(ink, vec3(2.2));
}
)glsl"
    + paper_shader +
    R"glsl(
void main() {
    color = shade_paper(sample_data.xy, sample_data.z, crease, paper, sample_data.w);
}
)glsl";
#endif
} // namespace plane
