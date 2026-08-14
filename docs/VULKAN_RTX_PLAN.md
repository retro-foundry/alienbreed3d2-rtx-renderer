# Q2RTX-derived Vulkan renderer

## Authority and selection

The native RTX backend adapts the staged renderer architecture from NVIDIA
Q2RTX commit `f2526e9a165949f66e91e82f0d63aa7bb2567b4d`. Original copyright
headers are retained in adapted shaders. The combined native renderer is
distributed under GPLv2; see `COPYING` and `THIRD_PARTY_NOTICES.md`.

AB3D2's maintained Amiga source, assets, 50 Hz simulation, and interpolated
renderer-neutral `SceneFrame` remain authoritative. No Quake BSP, gameplay,
sun, physical-sky, or entity plumbing is used. `renderer=opengl` remains the
desktop default and WebGL is unchanged. Explicit `renderer=rtx` either creates
the Vulkan KHR ray-tracing backend or reports an initialization error; it never
silently substitutes OpenGL.

## Frame graph

Each RTX presentation executes these ordered stages:

1. Full-resolution primary visibility writes albedo, shading normal,
   roughness, metalness, emissive, scene position/depth, motion, material and
   primitive data.
2. Like Q2RTX's single-GPU two-field dispatch, every output pixel receives a
   fresh lighting sample each frame. Up to sixteen exact solid-angle candidates
   are selected from the current source ZoneT PVST light list. Q2RTX's
   `pt_light_stats` visibility prior reshapes their mass from the preceding
   frame's shadow hit/miss counts. Because AB3D2's lists are much longer than
   Q2RTX's, the same prior first selects a sixteen-light partition and then a
   light within it. Both probabilities enter the PDF before the chosen emissive
   polygon is sampled in solid angle and traced for direct diffuse/specular
   lighting.
3. A diffuse bounce plus GGX-VNDF reflection ray produces low-frequency
   indirect and specular channels. Every secondary surface performs the same
   PVST-constrained emissive next-event estimate; emissive hits remain visible
   directly. The interpolated Amiga Gouraud field contributes through a
   secondary hit surface's diffuse BRDF and scales emissive radiance at both
   primary and secondary hits.
   Water uses the same reflection/refraction path while retaining source
   geometry, animation, and scroll.
4. Temporal reprojection and four edge-aware a-trous passes filter direct,
   indirect, and specular channels independently. Reprojection uses prior
   depth and packed prior normals; direct filtering uses temporal luminance
   moments, while sparse indirect uses Q2RTX's deflicker and wider
   depth/normal-guided low-frequency weights. The exact current/prior Gouraud
   values at a secondary hit and emissive polygon supply local authored-light
   antilag to the direct, indirect, reflection, and visible-emissive histories.
5. PBR composition applies diffuse irradiance to albedo once and adds
   demodulated specular/emissive response. TAAU is followed by Q2RTX's
   centre-weighted 128-bin log-luminance histogram and GPU tone-curve stage.
   The pinned defaults use the 70th--90th luminance percentiles, asymmetric
   2x/1x eye adaptation, a seven-stop noise-aware curve, and an equal blend
   with Reinhard auto-exposure. Depth-aware bitmap sprites, additive effects,
   and the companion weapon are then tone mapped with the world; HUD, flavour
   text, and transition text remain display-space overlays.

Camera cuts, output resizes, level/material changes, incompatible geometry,
or internal-resolution changes invalidate temporal history. Timestamp-query
feedback adjusts the internal extent between 50% and 100% toward
`rtx_target_fps` (60 by default) while the output remains at desktop size.
`rtx_debug_view` exposes every material and lighting channel plus variance.

## Secondary and emissive Gouraud lighting contract

RTX world upload retains the completed-frame, tessellated
`SceneVertex.source_light_level` field. It converts the Amiga 300-centred
palette-row coordinate to a bounded response with the original 32-row wall and
31-row floor/ceiling ranges. It deliberately omits the camera-depth shade term:
a secondary hit has no valid primary-camera depth. World vector models retain
the 0--1 Gouraud response already decoded from `objdrawhires.s:doapoly` and
`gotlurvelyshading`.

That response occupies the unused `SceneVertex.position.w` transport slot and
is barycentrically interpolated into the ray payload. At a diffuse, reflection,
or refraction secondary hit, each of the 31 wall (30 flat) shade intervals is
converted with Q2RTX's default `pt_bsp_radiance_scale=0.001`, then applied once
as low-frequency irradiance through the hit surface's diffuse BRDF; it is not
pre-multiplied into material albedo. This fixed source-unit conversion prevents
the normalized response from becoming full-strength ambient irradiance.
Primary non-emissive albedo, direct BRDF response, roughness, and metalness
cannot read it. On an emissive texel only, the unscaled normalized response
multiplies the emitted radiance, so an authored light animation remains visible
on its source surface without becoming a general primary ambient term.

Emissive PBR polygons remain the only physical direct lights and retain traced
visibility. Their radiance is multiplied by the triangle-average interpolated
Gouraud scalar, so the same authored animation changes the illumination they
emit. Candidate importance tracks that animated radiance, matching Q2RTX
`light_lists.h`, which scales each candidate's selection mass by the current
light style. Animation is then expressed as selection frequency while the
per-sample radiance/PDF ratio stays bounded; holding importance at the
unmodulated radiance instead left a brightening light's contribution divided by
a stale, too-small probability and produced fireflies around animated lights in
dark rooms. The Gouraud field is not converted into a
second analytic light, does not cast an additional shadow, and is never
normalized per frame. The authoritative 50 Hz light controls, completed-frame
interpolation, and presentation tessellation therefore govern the secondary
irradiance field and emissive output. The AB3D2 sky remains a backdrop and does
not illuminate the scene.

Each uploaded vertex retains the preceding presentation's Gouraud value in
the otherwise unused W component of its previous-position record. Stable
source-instance identities remain CPU-only and link that history without
changing the shader vertex stride. Secondary hits and the strict 1x emitter
mesh compare both values; their difference raises the affected direct,
indirect, reflected, and visible-emissive current-frame temporal weights in the
original 31-step wall shade scale. Animated authored light therefore responds
over its interpolated source interval without a whole-frame history reset or
any non-emissive primary-surface ambient term.

## Materials and scene data

`tools/build_native_rtx_materials.py` maps every supplied PBR sheet to its
source wall/flat/override layer and emits a strict v7 manifest. Base RGB and
emissive RGB are sRGB; base alpha is linear roughness; normal RGB and normal
alpha/metalness are linear. Base, specular, normal-scale, emissive intensity,
and material kind are explicit manifest values. Declared missing, malformed,
or inconsistently packed files fail RTX initialization. Unauthored source
materials receive decoded source albedo and neutral dielectric defaults.

The three 2568x512 texture arrays cover the widest 4x Q2 override without the
old 256x256/1024x512 downsample. Each material records the exact Q2 conversion
extent (source width and height times four), has a complete mip chain and uses
anisotropic filtering. Base and normal layers repeat that exact logical image.
Emissive masks instead fill a complete normalized layer, so Vulkan mip
generation cannot filter across fractional non-power-of-two repeats. The
source-authored `floor_0101` light panel is decoded from the authoritative
`floortile`, `newtexturemaps.pal`, and `256pal` assets into a complete-layer
emissive mask. Other source materials without a declared emissive map remain
non-emissive. Polygon lights retain Q2RTX's one-sided emission, preventing
floor and ceiling lights from illuminating the sealed space behind them. Base
and normal shader UVs and gradients address their logical tiles. Emissive shader
UVs address the normalized full-layer mask, so its conventional Vulkan mip
chain stays complete without changing the image's proportions on geometry.
Primary and secondary hits therefore retain a Q2RTX-style ray-cone footprint
without an artificially low mip or a distorted normal map. The renderer
includes the exact CC0 256x256x512 R16 sequence loaded by Q2RTX
`textures.c:load_blue_noise`, with its original pixel/frame/dimension
addressing and without hashing it back into white noise.

The Q2 comparison export is not uniformly scaled: its X/Z conversion is
`7/24` of native renderer space, while its converted vertical axis is `7/12`
of native renderer space. The exported map is consequently twice as tall
relative to its width. The native RTX backend deliberately retains AB3D2's
renderer/gameplay coordinate contract instead of applying a misleading global
Q2 scale; only ray-origin and endpoint tolerances are calibrated to the native
units. Uniform scene scale would not change an area emitter's solid angle in
any case.

Physical emitter polygons are extracted before presentation tessellation,
clipped in repeating UV space to Q2RTX's nonblack emissive bounds, and assigned
the scene-linear rectangle-average radiance. Source geometry carries its ZoneT
zone through the G-buffer; per-zone light lists come from the authored PVST,
with sixteen-candidate partitioned solid-angle selection. Each clipped emitter
also receives a persistent CPU slot derived from source-instance identity,
source triangle, UV repeat, and clipped fan triangle. Three rotating GPU buffers
record Q2RTX's six normal-direction buckets per PVST list and emitter slot,
plus corresponding buckets for every sixteen-light partition: offset zero is a
visible shadow ray and offset one is blocked. Q2RTX can select its normally
short light-list partition uniformly; Level A's global AB3D2 list instead has
88 partitions, so doing that first left its full multiplier untouched even
when every candidate inside the chosen partition received the same blocked
factor. The port now selects partitions from their preceding-frame hit ratio,
then applies the original per-light prior inside the selected partition. Both
selection probabilities are divided out by the estimator. Q2RTX's exact 0.1
floor remains at both levels, and an unobserved entry retains full mass.
Position and animated-light changes do not disturb identity, while incompatible
geometry, UV, material, or PVST layout changes reset all three buffers rather
than attaching history to another light.
This replaces the old camera-distance CDF, whole-wall emitters, and sealed-room
light leakage without biasing the radiance/PDF estimator.
The AB3D2 sky is a backdrop, not a physical environment light.

World and source vector vertices retain current and previous presentation
positions for motion vectors. Topology-compatible scenes update the existing
BLAS and retain the TLAS; material/light-only changes update buffers without
rebuilding acceleration structures. Doors, lifts, water, 3D enemies and
objects therefore receive and cast ray-traced light. Bitmap sprites, additive
particles, the view weapon and UI intentionally remain in their existing
depth-aware parity composition paths.

## Validation

Native tests cover settings, PBR sheet extraction/channel packing/factors,
required-file metadata, tessellation endpoints/bounds/shared edges,
secondary authored-light conversion, primary-emissive isolation, and PBR
composition; emissive clipping/source-PVST lists; emitter importance tracking
proportional animated radiance; persistent emitter identity across position and
brightness animation; the Q2RTX unseen/hit/miss visibility factor and its 0.1
floor; large-list partition metadata; GPU proof that direct and secondary
shadow rays consume both partition and per-light history; animated current/prior surface and polygon-light linkage; temporal
response; and PBR channel
composition. The hidden RTX smoke
runs all Levels A-P with freshly rebuilt Vulkan shaders and checks
secondary-ray intersections, nonzero diffuse radiance from authored Gouraud
secondary hits, plus delivered, occludable emissive direct-light radiance in a
PVST-visible fixture.
Allocation/topology coverage is also exercised at 1x and 8x world
tessellation. The Vulkan context probe verifies actual KHR
support. The normal OpenGL all-level smoke and a fresh Emscripten build remain
the compatibility gates for the default and Web renderers.
