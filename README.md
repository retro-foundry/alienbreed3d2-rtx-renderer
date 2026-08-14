# Alien Breed 3D II RTX renderer

This repository contains the optional Vulkan ray-tracing renderer used by the
Alien Breed 3D II PC port. It is maintained separately because its staged
path-tracing implementation adapts GPLv2-licensed work from NVIDIA Q2RTX.

The implementation is derived from Q2RTX commit
`f2526e9a165949f66e91e82f0d63aa7bb2567b4d`. See
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for complete provenance and
[COPYING](COPYING) for the GNU General Public License version 2.

## Host integration

The renderer is intentionally a host-integrated module, not a copy of the game
engine. The private host supplies renderer-neutral `SceneFrame`, resource,
view, material, sprite, vector-model, text-layout, and world-tessellation
interfaces. It also supplies paths to its PBR sheets, bitmap fonts, and original
floor/palette data when configuring the material package. No AB3D2 game assets
are stored here.

The host's interpolated Amiga Gouraud field is carried as a normalized source
response. Secondary hits convert each of its 31 wall (30 flat) shade intervals
with Q2RTX's fixed `0.001` BSP-radiance scale before applying it as
low-frequency irradiance. This prevents a normalized control value from being
misread as full scene-linear irradiance. Primary non-emissive material response
remains entirely PBR/emissive driven, while an emissive surface uses the
unscaled normalized response to animate both its visible emission and physical
polygon-light radiance. Current and prior presentation values travel with the
surface and emitter, so `newanims.s:brightanim`, flash, torch, and projectile
changes relax the affected direct, indirect, reflection, and emissive temporal
history instead of being held behind converged static-light history.

Emissive next-event selection includes Q2RTX's `pt_light_stats` visibility
prior. Stable source-derived emitter slots feed three rotating GPU hit/miss
buffers with six surface-normal buckets per PVST list. AB3D2's much longer
lists also retain hit/miss history for each sixteen-light partition; applying
the prior before partition selection prevents a mostly blocked partition from
keeping its former 9--88x uniform-selection multiplier. Blocked candidates and
partitions are therefore sampled less often on later frames, including at
secondary hits beyond a light's line of sight. Both probabilities enter the
sample PDF, while Q2RTX's 0.1 floor preserves recovery when visibility changes.

Add this repository as a subdirectory and call `ab3d2_attach_rtx_renderer`:

```cmake
add_subdirectory(external/alienbreed3d2-rtx-renderer)
ab3d2_attach_rtx_renderer(
  HOST_TARGET ab3d2
  HOST_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src"
  MATERIAL_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/textures_pbr"
  FONTS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/fonts"
  FLOOR_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/amiga/media/includes/floortile"
  FLOOR_REMAP "${CMAKE_CURRENT_SOURCE_DIR}/amiga/media/includes/newtexturemaps.pal"
  DISPLAY_PALETTE "${CMAKE_CURRENT_SOURCE_DIR}/amiga/media/includes/256pal"
  OUTPUT_ROOT "${CMAKE_CURRENT_BINARY_DIR}"
)
```

The host must define `SDL2-static` first. The function adds the backend to the
host executable, builds the pinned Vulkan/glslang dependencies, compiles the
SPIR-V stages, generates the RTX material package from the supplied private
inputs, and stages both beside the executable. An installed Vulkan SDK is not
required.

The twelve runtime shader stages are intentionally recompiled and staged on every
RTX host build. This keeps the SPIR-V ray-payload ABI synchronized with the C
scene upload even when a multi-configuration generator retains stale custom-
command outputs.

Configure the host with `AB3D2_ENABLE_RTX=OFF` to omit the submodule renderer.
The OpenGL/WebGL backend is independent of this repository.

## Tests

The renderer-independent material tests can be run against an AB3D2 host tree:

```powershell
$env:AB3D2_HOST_ROOT = 'C:\path\to\alienbreed3d2'
python tools/test_rtx_material_builders.py
```

The host project also builds the Vulkan probe, context smoke test, and scene
test from this repository.
