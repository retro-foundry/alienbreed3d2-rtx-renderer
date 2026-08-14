/*
Copyright (C) 2019, NVIDIA CORPORATION. All rights reserved.

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

Q2RTX tone-mapping buffer and SDR application adapted for AB3D2.
Upstream commit f2526e9a165949f66e91e82f0d63aa7bb2567b4d.
*/
#ifndef AB3D2_Q2RTX_TONE_MAPPING_GLSL
#define AB3D2_Q2RTX_TONE_MAPPING_GLSL

const uint Q2RTX_HISTOGRAM_BINS = 128u;
const uint Q2RTX_FIXED_POINT_FRAC_MULTIPLIER = 128u;
const float Q2RTX_MIN_LOG_LUMINANCE = -24.0;
const float Q2RTX_MAX_LOG_LUMINANCE = 8.0;
const float Q2RTX_LOG_LUMINANCE_SCALE = 1.0 / 32.0;
const float Q2RTX_LOG_LUMINANCE_BIAS = 0.75;

layout(set = 0, binding = 14, std430) buffer ToneMappingBuffer {
    uint accumulator[128];
    float curve[128];
    float normalized[128];
    float adapted_luminance;
    float tonecurve;
} tone_mapping;

vec3 q2rtx_linear_to_srgb(vec3 color)
{
    bvec3 low = lessThanEqual(color, vec3(0.0031308));
    vec3 linear_part = color * 12.92;
    vec3 power_part = 1.055 * pow(max(color, vec3(0.0)), vec3(1.0 / 2.4)) -
        vec3(0.055);
    return mix(power_part, linear_part, low);
}

/* Q2RTX tone_mapping_apply.comp with the pinned default controls: seven-stop
 * display range, -1 EV exposure bias, 0.6 knee, 10.0 white point, and an
 * equal blend of the noise-aware and Reinhard auto-exposure results. */
vec3 q2rtx_tone_map(vec3 input_color)
{
    float lum = max(luminance(input_color), exp2(Q2RTX_MIN_LOG_LUMINANCE));
    float biased_log_luminance =
        log2(lum) * Q2RTX_LOG_LUMINANCE_SCALE +
        Q2RTX_LOG_LUMINANCE_BIAS;
    float histogram_bin = clamp(
        biased_log_luminance * float(Q2RTX_HISTOGRAM_BINS),
        0.0, float(Q2RTX_HISTOGRAM_BINS - 1u));
    uint left_bin = uint(histogram_bin);
    uint right_bin = min(left_bin + 1u, Q2RTX_HISTOGRAM_BINS - 1u);
    float right_weight = fract(histogram_bin);
    float out_log_luminance = mix(
        tone_mapping.curve[left_bin], tone_mapping.curve[right_bin],
        right_weight);
    float out_luminance = exp2(out_log_luminance - 1.0);
    vec3 mapped_color = input_color * out_luminance / lum;

    const float knee_start = 0.6;
    const float knee_white_point = 10.0;
    const float knee_w =
        (knee_start * (knee_start - 2.0) + knee_white_point) /
        (knee_white_point - 1.0);
    const float knee_a = -knee_start * knee_start;
    const float knee_b = knee_w - 2.0 * knee_start;
    vec3 step_value = step(vec3(knee_start), mapped_color);
    mapped_color = mix(
        mapped_color,
        (knee_w * mapped_color + knee_a) /
            max(vec3(1e-6), mapped_color + knee_b),
        step_value);

    float adapted_luminance = max(
        tone_mapping.adapted_luminance, exp2(Q2RTX_MIN_LOG_LUMINANCE));
    float scaled_luminance = exp2(-3.0) * lum / adapted_luminance;
    const float white_point_squared = 100.0;
    float mapped_luminance =
        (scaled_luminance *
         (1.0 + scaled_luminance / white_point_squared)) /
        (1.0 + scaled_luminance);
    vec3 auto_exposure_color =
        input_color * mapped_luminance / lum;

    return clamp(mix(mapped_color, auto_exposure_color, 0.5),
                 vec3(0.0), vec3(1.0));
}

#endif
