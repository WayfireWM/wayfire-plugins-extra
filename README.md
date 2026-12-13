# wayfire-plugins-extra
Additional plugins for Wayfire

This is a place for plugins that have external dependencies, debugging purposes or otherwise will not be included with wayfire core plugins.

# Building

Dependencies:
`wayfire`, `wlroots`, `wf-config`, `cairo`, `giomm`

Airplane 3D and Swan 3D require Wayfire 0.12 or newer and a C++20 compiler.
When Wayfire has VulkanFX enabled, install CMake and the glslang development
libraries for runtime shader compilation. Meson builds both effects when
their dependencies are available. Use `-Dorigami=enabled` to require them
or `-Dorigami=disabled` to skip them.

```
git clone https://github.com/WayfireWM/wayfire-plugins-extra && cd wayfire-plugins-extra
meson build --prefix=/usr --buildtype=release
ninja -C build && sudo ninja -C build install
```

Then add the plugins you want to enable in [`~/.config/wayfire.ini`](https://github.com/WayfireWM/wayfire/blob/master/wayfire.ini)
