# Onora Engine

[![lint](https://git.element83.org/element83/onora-engine/actions/workflows/lint.yaml/badge.svg?branch=main)](https://git.element83.org/element83/onora-engine/actions)

(Not implemented yet. Just ideas)

A simple 3D engine with physically based rendering, cool image stuff, easy ways to do random things like adding fog etc. Must be performant enough to render complex enough decently on not-so-modern hardware.

Good audio engine.
Good UI toolkit (for in game HUDs etc)

and a lot more.

- Jolt for physics.
- GLFW for windowing.
- Tracy from day 1.
- Assimp for asset importing.
- Miniaudio for audio stuff.
- Volk, VMA and Vulkan-Hpp. and bindless textures?

TODO:
- fix skybox cube issue (top and bottom of cuboid are swapped)
- fix missing textures from sponza scene when hot reloading
- split engine
- add docs after split

## Requirements

- CMake >= 3.28
- Ninja
- Clang
- slangc (required)
- glslc (required for FidelityFX FSR1/CAS/LPM)
- git + git-lfs
- Python 3 (for run.py)
- CCache (optional)
- mold (optional)
- clang-tidy, clang-format (optional, for lint/fmt)
- zip (optional, for exporting game.pak)

Linux (GLFW sysdeps):
- libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl-dev libwayland-dev

Windows:
- VS2022 C++ workload, configure from Developer Prompt
- git config --system core.longpaths true

