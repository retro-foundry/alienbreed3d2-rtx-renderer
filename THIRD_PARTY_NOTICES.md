# Third-party notices

## Q2RTX

The native Vulkan ray-tracing renderer contains adapted renderer and shader
work from [NVIDIA Q2RTX](https://github.com/NVIDIA/Q2RTX), pinned to commit
`f2526e9a165949f66e91e82f0d63aa7bb2567b4d`.

Copyright (C) 2018 Christoph Schied
Copyright (C) 2019–2025 NVIDIA Corporation. All rights reserved.

The adapted work is distributed under GNU General Public License version 2;
see [COPYING](COPYING). The Q2RTX-derived portions retain their original
copyright notices and identify the adaptation. No Quake BSP, gameplay code,
Quake assets, physical-sky code, or Quake sun-lighting data is included.

The Q2RTX blue-noise sampling sequence is included in channel-separated R16
form under Christoph Peters' CC0 1.0 Universal dedication. Its local license
and pinned provenance are recorded in
`third_party/q2rtx_blue_noise/LICENSE.txt`.

Q2RTX itself incorporates work from Q2VKPT, Q2PRO, Yamagi Quake II, and the
original Quake II source. Their upstream notices are available in Q2RTX's
[`notice.txt`](https://github.com/NVIDIA/Q2RTX/blob/f2526e9a165949f66e91e82f0d63aa7bb2567b4d/notice.txt).

## Runtime/build dependencies

- SDL 2.30.11 — zlib license.
- Vulkan-Headers `d4a196d8c84e032d27f999adcea3075517c1c97f` — Apache-2.0.
- volk `466085407d5d2f50583fd663c1d65f93a7709d3e` — MIT.
- glslang `99ee11b0106b48f06fb9e2a324ba928b8316cc33` — BSD-3-Clause and
  third-party terms recorded by that project.

These dependencies are fetched from their upstream repositories by CMake and
are not copied into this source tree.
