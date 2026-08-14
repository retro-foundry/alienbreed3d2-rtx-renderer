/* Copyright (C) 2019, NVIDIA CORPORATION. All rights reserved.
 * GPLv2-or-later AB3D2 adaptation of Q2RTX shadow miss handling.
 * Upstream commit f2526e9a165949f66e91e82f0d63aa7bb2567b4d. */
#version 460
#extension GL_EXT_ray_tracing : require

layout(location = 1) rayPayloadInEXT uint visible;

void main()
{
    visible = 1u;
}
