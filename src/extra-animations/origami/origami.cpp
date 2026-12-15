// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Andrew Pliatsikas <futurebytestore@gmail.com>
// Swan 3D and Wayfire port contributions, 2026-12-12
#include <wayfire/config.h>
#if WF_HAS_VULKANFX
    #include <wayfire/vulkan.hpp>
    #include <glslang/Include/glslang_c_interface.h>
    #include <glslang/Public/resource_limits_c.h>
#endif

#include "origami.hpp"
#include <wayfire/config/config-manager.hpp>
#include <wayfire/plugins/animate/animate.hpp>
#include <wayfire/plugins/common/shared-core-data.hpp>
#include <wayfire/opengl.hpp>
#include <wayfire/output.hpp>
#include <wayfire/workarea.hpp>
#include <wayfire/toplevel-view.hpp>
#include <wayfire/view-transform.hpp>
#include <drm_fourcc.h>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>
#include "software.hpp"
#include "swan.hpp"
#include "dart.hpp"

namespace plane
{
// Each backend supplies get_pixel() and paper_color() in its working color space.
static const std::string paper_shader =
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

static constexpr char gl_vertex[] =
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

static const std::string gl_fragment =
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
)glsl" +
    paper_shader +
    R"glsl(
void main() {
    gl_FragColor = shade_paper(uv, shade, crease, paper, opacity);
}
)glsl";

#if WF_HAS_VULKANFX
static constexpr char vk_vertex[] =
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

static const std::string vk_fragment =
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
)glsl" +
    paper_shader +
    R"glsl(
void main() {
    color = shade_paper(sample_data.xy, sample_data.z, crease, paper, sample_data.w);
}
)glsl";
#endif

using instruction = wf::scene::render_instruction_t;
using texture     = std::shared_ptr<wf::texture_t>;

static wf::geometry_t geometry(box b)
{
    return {b.x, b.y, b.width, b.height};
}

#if WF_HAS_VULKANFX
static std::vector<uint32_t> compile_shader(glslang_stage_t stage, const char *source)
{
    const char *name = stage == GLSLANG_STAGE_VERTEX ? "vertex" : "fragment";
    glslang_input_t input{};
    input.language = GLSLANG_SOURCE_GLSL;
    input.stage    = stage;
    input.client   = GLSLANG_CLIENT_VULKAN;
    input.client_version  = GLSLANG_TARGET_VULKAN_1_0;
    input.target_language = GLSLANG_TARGET_SPV;
    input.target_language_version = GLSLANG_TARGET_SPV_1_0;
    input.code = source;
    input.default_version = 450;
    input.default_profile = GLSLANG_NO_PROFILE;
    input.messages = glslang_messages_t(GLSLANG_MSG_SPV_RULES_BIT | GLSLANG_MSG_VULKAN_RULES_BIT);
    input.resource = glslang_default_resource();

    std::unique_ptr<glslang_shader_t, decltype(glslang_shader_delete) *> shader(
        glslang_shader_create(&input), glslang_shader_delete);
    if (!shader || !glslang_shader_preprocess(shader.get(), &input) ||
        !glslang_shader_parse(shader.get(), &input))
    {
        LOGE("Origami ", name, " shader compilation failed: ",
            shader ? glslang_shader_get_info_log(shader.get()) : "cannot create shader");
        return {};
    }

    std::unique_ptr<glslang_program_t, decltype(glslang_program_delete) *> program(
        glslang_program_create(), glslang_program_delete);
    if (!program)
    {
        LOGE("Origami failed to create a glslang program");
        return {};
    }

    glslang_program_add_shader(program.get(), shader.get());
    if (!glslang_program_link(program.get(), input.messages))
    {
        LOGE("Origami ", name, " shader link failed: ", glslang_program_get_info_log(program.get()));
        return {};
    }

    glslang_program_SPIRV_generate(program.get(), stage);
    std::vector<uint32_t> words(glslang_program_SPIRV_get_size(program.get()));
    if (words.empty())
    {
        LOGE("Origami failed to generate SPIR-V for the ", name, " shader");
        return {};
    }

    glslang_program_SPIRV_get(program.get(), words.data());
    return words;
}

#endif

struct gpu
{
    OpenGL::program_t prog;
    bool compiled = false;

    ~gpu()
    {
        if (compiled)
        {
            wf::gles::run_in_context_if_gles([&] { prog.free_resources(); });
        }
    }

    bool gles(const instruction& data, const mesh& frame, const texture& tex)
    {
        const auto& v = frame.vertices;
        wf::gles_texture_t src(tex);
        if (!compiled)
        {
            prog.compile(gl_vertex, gl_fragment);
            compiled = true;
        }

        if (prog.get_program_id(src.type) <= 0)
        {
            return false;
        }

        static_assert(offsetof(vertex, w) == 2 * sizeof(float));
        GLint old_buffer, unit, bound;
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &old_buffer);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &unit);
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(src.target == GL_TEXTURE_2D ? GL_TEXTURE_BINDING_2D :
            0x8D67 /* GL_TEXTURE_BINDING_EXTERNAL_OES */, &bound);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        prog.use(src.type);
        prog.set_active_texture(src);
        prog.uniformMatrix4f("projection", wf::gles::render_target_orthographic_projection(data.target));
        prog.uniform1f("opacity", frame.alpha);
        prog.uniform1f("paper", frame.paper);
        prog.attrib_pointer("position", 3, sizeof(vertex), &v[0].xy);
        prog.attrib_pointer("coord", 2, sizeof(vertex), &v[0].uv);
        prog.attrib_pointer("light", 1, sizeof(vertex), &v[0].light);
        prog.attrib_pointer("creaseData", 4, sizeof(vertex), &v[0].crease);
        wf::gles::for_each_scissor_rect(data.target, data.damage, [&]
        {
            glDrawArrays(GL_TRIANGLES, 0, GLsizei(v.size()));
        });
        prog.deactivate();
        glBindBuffer(GL_ARRAY_BUFFER, old_buffer);
        glBindTexture(src.target, bound);
        glActiveTexture(unit);
        return true;
    }

#if WF_HAS_VULKANFX
    std::weak_ptr<wf::vk::context_t> pipeline_context;
    std::shared_ptr<wf::vk::graphics_pipeline_t> pipeline;
    struct triangle
    {
        glm::vec4 p[3], attr[3];
        glm::vec4 material, crease;
    };

    static_assert(sizeof(triangle) <= 128);

    static std::shared_ptr<wf::vk::graphics_pipeline_t> create_pipeline(
        const std::shared_ptr<wf::vk::context_t>& ctx)
    {
        if (!glslang_initialize_process())
        {
            LOGE("Origami failed to initialize glslang");
            return nullptr;
        }

        auto vert = compile_shader(GLSLANG_STAGE_VERTEX, vk_vertex);
        auto frag = compile_shader(GLSLANG_STAGE_FRAGMENT, vk_fragment.c_str());
        glslang_finalize_process();
        if (vert.empty() || frag.empty())
        {
            return nullptr;
        }

        auto vs = ctx->load_shader_module(vert.data(), vert.size() * sizeof(uint32_t));
        auto fs = ctx->load_shader_module(frag.data(), frag.size() * sizeof(uint32_t));
        if (!vs || !fs)
        {
            vkDestroyShaderModule(ctx->get_device(), vs, nullptr);
            vkDestroyShaderModule(ctx->get_device(), fs, nullptr);
            return nullptr;
        }

        // Wayfire takes ownership of both modules and caches render-pass specializations.
        wf::vk::pipeline_params_t params{};
        params.shaders = {{VK_SHADER_STAGE_VERTEX_BIT, vs}, {VK_SHADER_STAGE_FRAGMENT_BIT, fs}};
        params.descriptor_set_layouts = {wf::vk::pipeline_params_t::texture_descriptor_set_t{}};
        params.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        params.push_constants = {{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(triangle)}};
        return std::make_shared<wf::vk::graphics_pipeline_t>(ctx, params);
    }

    bool vulkan(wf::vulkan_render_state_t& state, wf::vk::command_buffer_t& cmd,
        const instruction& data, const mesh& frame, const texture& tex)
    {
        // Remember failed attempts too, so a broken shader never recompiles every frame.
        auto ctx = state.get_context();
        if (pipeline_context.lock() != ctx)
        {
            pipeline_context = ctx;
            pipeline = create_pipeline(ctx);
        }

        if (!pipeline)
        {
            return false;
        }

        auto sampler = state.get_descriptor_pool()->get_descriptor_set(cmd, tex);
        if (!sampler)
        {
            return false;
        }

        wf::vk::pipeline_specialization_t spec;
        spec.add_specialization_for_texture(tex);
        auto [layout, handle] = cmd.bind_pipeline(pipeline, data.target, spec);
        if (!layout || !handle)
        {
            return false;
        }

        cmd.set_full_viewport(data.target);
        cmd.bind_texture(tex);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &sampler, 0, nullptr);
        wf::vk::texture_sampling_params_t sampling(tex);
        // Wayfire's framebuffer matrix maps logical top-left to buffer top-left
        // (-1,-1) and accounts for rotated outputs and subbuffers. It uses no GL calls.
        auto projection = wf::gles::render_target_orthographic_projection(data.target);
        const auto& v   = frame.vertices;
        cmd.for_each_scissor_rect(data.target, data.damage & data.target.geometry, [&]
        {
            for (std::size_t i = 0; i < v.size(); i += 3)
            {
                triangle t{};
                t.material.x = frame.paper;
                t.crease     = {v[i + 2].crease.x, v[i + 1].crease.y, v[i].crease.z, v[i].crease.w};
                for (int k = 0; k < 3; ++k)
                {
                    auto& s   = v[i + k];
                    t.p[k]    = (projection * glm::vec4(s.xy, 0, 1)) * s.w;
                    t.attr[k] = glm::vec4(s.uv * sampling.get_uv_scale() +
                        sampling.get_uv_offset(), s.light, float(frame.alpha));
                }

                vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(t), &t);
                vkCmdDraw(cmd, 3, 1, 0, 0);
            }
        });
        return true;
    }

#endif
};

static bool software(const instruction& data, const mesh& frame, const texture& tex)
{
    auto bounds = wf::geometry_intersection(geometry(frame.bounds), data.target.geometry);
    if ((bounds.width <= 0) || (bounds.height <= 0))
    {
        return true;
    }

    int tw = tex->get_width(), th = tex->get_height();
    if ((tw <= 0) || (th <= 0) || (int64_t(tw) * th > 16777216))
    {
        return false;
    }

    // Keep software-rendered intermediates bounded even on HiDPI outputs.
    double scale = std::min({double(data.target.scale), 4096. / bounds.width, 4096. / bounds.height});
    int width  = std::max(1, int(std::ceil(bounds.width * scale)));
    int height = std::max(1, int(std::ceil(bounds.height * scale)));
    std::vector<uint32_t> source(tw * th), dest(width * height);
    const wlr_texture_read_pixels_options read{
        .data  = source.data(), .format = DRM_FORMAT_ARGB8888, .stride = uint32_t(tw * 4),
        .dst_x = 0, .dst_y = 0, .src_box = {0, 0, tw, th},
    };
    if (!wlr_texture_read_pixels(tex->get_wlr_texture(), &read))
    {
        return false;
    }

    auto src = tex->get_source_box().value_or(wlr_fbox{0, 0, double(tw), double(th)});
    raster(frame, {bounds.x, bounds.y, bounds.width, bounds.height}, width, height, dest.data(),
        source.data(), tw, th, {src.x, src.y, src.width, src.height});
    auto result = wlr_texture_from_pixels(data.pass->get_wlr_renderer(), DRM_FORMAT_ARGB8888,
        width * 4, width, height, dest.data());
    if (!result)
    {
        return false;
    }

    data.pass->add_texture(wf::texture_t::from_texture(result), data.target, bounds, data.damage);
    return true;
}

class transform final : public wf::scene::transformer_base_node_t
{
    struct instance final : public wf::scene::transformer_render_instance_t<transform>
    {
        using transformer_render_instance_t::transformer_render_instance_t;
        void transform_damage_region(wf::regionf_t& region) override
        {
            region = wf::regionf_t(self->get_bounding_box());
        }

        void render(const instruction& data) override
        {
            if (data.damage.empty())
            {
                return;
            }

            auto& frame = self->current();
            if (frame.vertices.empty() || (frame.alpha <= 0))
            {
                return;
            }

            auto bbox = self->get_children_bounding_box();
            if ((bbox.width < 1) || (bbox.height < 1))
            {
                return;
            }

            auto tex = get_texture(data.target.scale);
            // Let Wayfire normalize rotated client buffers before folding.
            if (tex && (tex->get_transform() != WL_OUTPUT_TRANSFORM_NORMAL))
            {
                self->cached_damage |= bbox;
                tex = self->get_updated_contents(bbox, data.target.scale, children, _shown_on);
            }

            if (!tex)
            {
                return;
            }

            bool drawn = false;
            if (wf::get_core().is_gles2())
            {
                data.pass->custom_gles_subpass([&]
                {
                    drawn = self->renderer->gles(data, frame, tex);
                });
            }

#if WF_HAS_VULKANFX
            else if (wf::get_core().is_vulkan())
            {
                data.pass->custom_vulkan_subpass([&] (auto& state, auto& cmd)
                {
                    drawn = self->renderer->vulkan(state, cmd, data, frame, tex);
                });
            }
#endif
            else if (wf::get_core().is_pixman())
            {
                drawn = software(data, frame, tex);
            }

            if (!drawn)
            {
                data.pass->add_texture(tex, data.target, geometry(frame.bounds), data.damage, frame.alpha);
            }
        }
    };
    std::shared_ptr<gpu> renderer;
    std::optional<box> last;
    mesh frame;
    motion state;
    const mesh& current()
    {
        auto bbox = get_children_bounding_box();
        box win{bbox.x, bbox.y, bbox.width, bbox.height};
        if (!last || (*last != win))
        {
            last  = win;
            frame = state.swan ? swan_mesh(win, state) : build(win, state);
        }

        return frame;
    }

  public:
    explicit transform(std::shared_ptr<gpu> r) : transformer_base_node_t(false), renderer(std::move(r))
    {}
    void set(const motion& next)
    {
        state = next;
        last.reset();
    }

    wf::geometry_t get_bounding_box() override
    {
        return geometry(current().bounds);
    }

    std::string stringify() const override
    {
        return "wf-origami";
    }

    void gen_render_instances(std::vector<wf::scene::render_instance_uptr>& instances,
        wf::scene::damage_callback push, wf::output_t *output) override
    {
        auto r = std::make_unique<instance>(this, push, output);
        if (r->has_instances())
        {
            instances.push_back(std::move(r));
        }
    }

    wf::pointf_t to_local(const wf::pointf_t& p) override
    {
        auto uv = map_point(current(), {p.x, p.y}, true);
        if (!uv || (frame.alpha < .01))
        {
            return {last->x - 1, last->y - 1};
        }

        return {last->x + uv->x * last->width, last->y + uv->y * last->height};
    }

    wf::pointf_t to_global(const wf::pointf_t& p) override
    {
        auto& data = current();
        if (data.vertices.empty())
        {
            return p;
        }

        auto pt = map_point(data, {(p.x - last->x) / last->width, (p.y - last->y) / last->height}, false);
        return pt ? wf::pointf_t{pt->x, pt->y} : p;
    }
};

template<class T>
static T option(const std::string& key, T fallback)
{
    auto opt = wf::get_core().config->get_option<T>("extra-animations/" + key);
    return opt ? opt->get_value() : fallback;
}

class animation final : public wf::animate::animation_base_t
{
    wf::animation::duration_t clock;
    std::shared_ptr<transform> node;
    wayfire_view view;
    motion state;
    bool minimize = false, taskbar = false;
    void update_target(bool initial)
    {
        auto output = view->get_output();
        if (!output)
        {
            return;
        }

        auto geo = output->get_relative_geometry();
        state.output = {geo.width, geo.height};
        if (state.swan)
        {
            auto area = output->workarea->get_workarea();
            state.bottom = area.y + area.height;
            return;
        }

        if (state.opening)
        {
            return; // Enter from the left regardless of the pointer.
        }

        if (minimize)
        {
            if (taskbar)
            {
                if (auto top = wf::toplevel_cast(view))
                {
                    auto hint = top->get_minimize_hint();
                    if ((hint.width > 0) && (hint.height > 0))
                    {
                        state.target = {hint.x + .5 * hint.width, hint.y + .5 * hint.height};
                    }
                }
            }
        } else if (initial || (!state.incoming && clock.get_direction()))
        {
            auto pos = output->get_cursor_position();
            if (std::isfinite(pos.x) && std::isfinite(pos.y))
            {
                state.target = {std::clamp(pos.x, 0., geo.width), std::clamp(pos.y, 0., geo.height)};
            }
        }
    }

  public:
    explicit animation(std::shared_ptr<gpu> r,
        bool swan = false) : node(std::make_shared<transform>(std::move(r)))
    {
        state.swan = swan;
    }

    void init(wayfire_view v, wf::animation_description_t dur, wf::animate::animation_type type) override
    {
        view     = v;
        minimize = type & WF_ANIMATE_MINIMIZE_STATE_ANIMATION;
        state.incoming = type & WF_ANIMATE_SHOWING_ANIMATION;
        state.opening  = type == wf::animate::ANIMATION_TYPE_MAP;
        if (!state.swan)
        {
            taskbar    = option("airplane_fly_to_taskbar", true);
            state.path = option("airplane_path_length", 1.);
        }

        if (!state.swan && (dur.length_ms > 0))
        {
            int folds  = option("airplane_fold_ms", 0);
            int flight = option("airplane_flight_ms", 0);
            int lap    = option("airplane_extra_loop", false) ? option("airplane_loop_ms", 1350) : 0;
            int total  = dart::set_timing(state, dur.length_ms, folds, flight, lap);
            // Explicit millisecond settings require a linear clock. The mesh
            // already applies separate easing to every fold and flight segment.
            if (folds || flight || lap)
            {
                dur = wf::animation_description_t{total, wf::animation::smoothing::linear, "linear"};
            }
        }

        if (state.swan && state.opening && (dur.length_ms > 0))
        {
            dur = option("swan_open_duration", wf::animation_description_t{1800,
                wf::animation::smoothing::linear, "linear"});
        }

        state.progress = state.incoming ? 1. : 0.;
        clock = wf::animation::duration_t(wf::create_option(dur));
        if (state.incoming)
        {
            clock.reverse();
        }

        clock.start();
        update_target(true);
        node->set(state);
        view->get_transformed_node()->add_transformer(node, wf::TRANSFORMER_HIGHLEVEL + 1,
            state.swan ? (minimize ? "swan3d-minimize" : "swan3d") : (minimize ? "airplane3d-minimize" :
                "airplane3d"));
        LOGD((state.swan ? "swan3d: " : "airplane3d: "), int(type), " duration ", dur.length_ms, "ms");
    }

    bool step() override
    {
        state.progress = clock.progress();
        update_target(false);
        node->set(state);
        return clock.running();
    }

    void reverse() override
    {
        clock.reverse();
    }

    ~animation() override
    {
        if (view)
        {
            view->get_transformed_node()->rem_transformer(node);
        }
    }
};
} // namespace plane

void wf::origami::effects::init(animate::animate_effects_registry_t& registry)
{
    auto renderer = std::make_shared<plane::gpu>();
    auto add = [&] (std::string id, bool bird, std::string key, int ms)
    {
        if (registry.has_effect(id))
        {
            LOGW("extra-animations: another plugin already provides ", id);
            return false;
        }

        registry.register_effect(id, {
            .generator = [renderer, bird]
            {
                return std::make_unique<plane::animation>(renderer, bird);
            },
            .default_duration = [key, ms]
            {
                return plane::option(key, animation_description_t{
                    ms, animation::smoothing::linear, "linear"});
            },
        });
        return true;
    };

    airplane = add("airplane3d", false, "airplane_duration", 1500);
    swan     = add("swan3d", true, "swan_duration", 6400);
}

void wf::origami::effects::fini(animate::animate_effects_registry_t& registry)
{
    auto remove = [&] (const std::string& name, bool& owned)
    {
        if (!owned)
        {
            return;
        }

        registry.unregister_effect(name);
        const auto hook = "animation-hook-" + name;
        for (auto& view : get_core().get_all_views())
        {
            for (const auto& key : {hook, hook + "-minimize"})
            {
                if (view->has_data(key))
                {
                    view->erase_data(key);
                }
            }
        }

        owned = false;
    };

    remove("airplane3d", airplane);
    remove("swan3d", swan);
}
