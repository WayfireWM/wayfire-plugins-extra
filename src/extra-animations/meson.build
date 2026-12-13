deps = [wayfire, dependency('boost')]
origami = get_option('origami').require(wayfire.version().version_compare('>=0.12.0'),
    error_message: 'Origami requires Wayfire 0.12 or newer')

cpp = meson.get_compiler('cpp')
origami_deps = [wayfire]
if not origami.disabled() and cpp.get_define('WF_HAS_VULKANFX',
        prefix: '#include <wayfire/config.h>', dependencies: wayfire) == '1'
    glslang = dependency('glslang', method: 'cmake', required: origami,
        modules: ['glslang::SPIRV', 'glslang::glslang', 'glslang::glslang-default-resource-limits'])
    origami = origami.require(glslang.found())
    origami_deps += glslang
endif

summary('Origami', not origami.disabled(), bool_yn: true)
if not origami.disabled()
    # Only Origami needs C++20.
    origami_lib = static_library('origami', 'origami/origami.cpp',
        dependencies: origami_deps, pic: true, override_options: ['cpp_std=c++20'])
    deps += declare_dependency(link_with: origami_lib,
        compile_args: ['-DHAVE_ORIGAMI'], link_args: ['-Wl,-z,nodelete'])
endif

extra_animations = shared_module('extra-animations', 'plugin.cpp',
    dependencies: deps,
    install: true, install_dir: join_paths(get_option('libdir'), 'wayfire'))
