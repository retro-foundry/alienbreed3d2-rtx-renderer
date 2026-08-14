/* Copyright (C) 2019, NVIDIA CORPORATION. All rights reserved.
 * GPLv2-or-later AB3D2 adaptation of Q2RTX primary miss handling.
 * Upstream commit f2526e9a165949f66e91e82f0d63aa7bb2567b4d. */
#version 460
#extension GL_EXT_ray_tracing : require
#extension GL_GOOGLE_include_directive : require

#include "q2rtx_common.glsl"

layout(location = 0) rayPayloadInEXT SurfacePayload payload;

void main()
{
    payload.hit = 0u;
    payload.distance = gl_RayTmaxEXT;
    payload.emissive = vec3(0.0);
    payload.emissive_source_change = 0.0;
}
