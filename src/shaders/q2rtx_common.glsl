/*
Copyright (C) 2019, NVIDIA CORPORATION. All rights reserved.

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

AB3D2 adaptation of Q2RTX's BRDF, VNDF, channel-composition, and random
sampling conventions. Upstream: NVIDIA/Q2RTX commit
f2526e9a165949f66e91e82f0d63aa7bb2567b4d.
*/

#ifndef AB3D2_Q2RTX_COMMON_GLSL
#define AB3D2_Q2RTX_COMMON_GLSL

#define M_PI 3.14159265358979323846
/* Q2RTX path_tracer_rgen.h clamps every lighting output to MAX_OUTPUT_VALUE
 * and kills NaN/Inf so a single bad sample can never enter the filter chain
 * or poison the temporal history. */
#define MAX_OUTPUT_VALUE 1000.0
/* Q2RTX path_tracer_rgen.h:get_shadow_ray uses a 0.01 endpoint margin.  The
 * native world is roughly 1.7--3.4 times larger than the comparison export,
 * so 0.03 is the coherent native equivalent.  A normal offset plus a second
 * non-zero tmin previously moved ray starts by 1.5 world units and erased
 * nearby contact lighting. */
#define RAY_ORIGIN_OFFSET 0.03
#define RAY_TMIN 0.0
#define RAY_ENDPOINT_MARGIN 0.03
#define MATERIAL_FLAG_PBR 1u
#define MATERIAL_FLAG_LIGHT 2u
#define VERTEX_FLAG_VECTOR_MODEL 0x80000000u
#define VERTEX_FLAG_ADDITIVE 0x40000000u
#define VERTEX_ZONE_SHIFT 8u
#define VERTEX_ZONE_MASK 0x0001ff00u
#define VERTEX_PRIMITIVE_MASK 0x000000ffu
#define PRIMITIVE_WALL 0u
#define PRIMITIVE_WATER 3u
#define Q2_BSP_RADIANCE_SCALE 0.001

struct SceneVertex {
    vec4 position;
    vec2 texture_coordinate;
    uint material_layer;
    uint flags;
    vec4 previous_position;
};

struct MaterialFactors {
    vec4 factors; /* base, specular, normal scale, emissive */
    vec2 texture_extent;
    uvec2 control;
};

struct SurfacePayload {
    vec3 position;
    float distance;
    vec3 previous_position;
    vec3 normal;
    float roughness;
    vec3 albedo;
    float metalness;
    vec3 emissive;
    float specular_factor;
    uint primitive_flags;
    uint material_flags;
    uint hit;
    uint material_layer;
    float ray_cone_width;
    float ray_cone_distance;
    float secondary_gouraud_irradiance;
    float previous_secondary_gouraud_irradiance;
    float emissive_source_change;
};

struct FrameState {
    vec4 origin;
    vec4 forward;
    vec4 right;
    vec4 up;
    vec4 projection;
    uvec4 overlay_control;
    vec4 clear_color;
    uvec4 sprite_control;
    vec4 previous_origin;
    vec4 previous_forward;
    vec4 previous_right;
    vec4 previous_up;
    uvec4 render_control;   /* render width/height, output width/height */
    uvec4 temporal_control; /* frame, reset, debug view, TAA read index */
    vec4 temporal_values;   /* current jitter x/y, previous jitter x/y */
    uvec4 environment_control; /* source backdrop enabled */
};

uint source_zone_from_flags(uint flags)
{
    uint encoded = (flags & VERTEX_ZONE_MASK) >> VERTEX_ZONE_SHIFT;
    return encoded > 0u ? encoded - 1u : 0xffffffffu;
}

/* Q2RTX main.c:pt_bsp_radiance_scale converts each authored source unit to
 * 0.001 scene-linear radiance. AB3D2 walls/vector models have 31 shade
 * intervals; Gouraud flats have 30. Keep the stored response normalized for
 * emissive animation, and calibrate it only when it becomes bounce light. */
float authored_secondary_irradiance(float source_response, uint flags)
{
    bool wall_or_vector =
        (flags & VERTEX_FLAG_VECTOR_MODEL) != 0u ||
        (flags & VERTEX_PRIMITIVE_MASK) == PRIMITIVE_WALL;
    float source_intervals = wall_or_vector ? 31.0 : 30.0;

    return clamp(source_response, 0.0, 1.0) * source_intervals *
        Q2_BSP_RADIANCE_SCALE;
}

float square(float value)
{
    return value * value;
}

/* Q2RTX brdf.glsl / path_tracer_rgen.h Toksvig filtering. */
float roughness_square_to_specular_power(float alpha)
{
    return max(0.01, 2.0 / (square(alpha) + 1e-4) - 2.0);
}

float specular_power_to_roughness_square(float power)
{
    return clamp(sqrt(max(0.0, 2.0 / (power + 2.0))), 0.0, 1.0);
}

float adjust_roughness_toksvig(float roughness, float normal_length,
                               float mip_level)
{
    float effect = clamp(mip_level, 0.0, 1.0);
    float shininess = roughness_square_to_specular_power(roughness) * effect;
    float ft = normal_length / mix(shininess, 1.0, normal_length);

    ft = max(ft, 0.01);
    return specular_power_to_roughness_square(ft * shininess / effect);
}

vec3 safe_normalize(vec3 value)
{
    float magnitude = dot(value, value);
    return magnitude > 1e-12 ? value * inversesqrt(magnitude) :
        vec3(0.0, 1.0, 0.0);
}

vec3 frame_primary_ray_direction(FrameState state, vec2 sample_pixel)
{
    vec2 size = vec2(state.render_control.xy);
    vec2 screen = (sample_pixel / size) * 2.0 - 1.0;
    screen.y = -screen.y;
    return normalize(state.forward.xyz +
        state.right.xyz * screen.x * state.projection.x +
        state.up.xyz * screen.y * state.projection.y);
}

/* Q2RTX primary_rays.rgen measures the angular radius of one pixel from the
 * centre, horizontal-neighbour, and vertical-neighbour primary rays. */
float frame_primary_half_cone_angle(FrameState state, vec2 sample_pixel)
{
    vec3 ray_0 = frame_primary_ray_direction(state, sample_pixel);
    vec3 ray_x = frame_primary_ray_direction(state, sample_pixel + vec2(1.0, 0.0));
    vec3 ray_y = frame_primary_ray_direction(state, sample_pixel + vec2(0.0, 1.0));
    float minimum_cosine = clamp(min(dot(ray_0, ray_x), dot(ray_0, ray_y)),
                                 -1.0, 1.0);
    return sqrt(max(0.0, 1.0 - square(minimum_cosine)));
}

/* Q2RTX path_tracer_rgen.h's anisotropic lookup from "Improved Shader and
 * Texture Level of Detail Using Ray Cones" (Akenine-Moller et al., 2021).
 * The returned normalized-UV axes let the Vulkan sampler select mip level and
 * anisotropy from the actual projected texel footprint rather than distance. */
void ray_cone_texture_gradients(
    vec3 intersection, vec3 flat_normal, vec3 ray_direction,
    float cone_radius, vec3 p0, vec3 p1, vec3 p2,
    vec2 uv0, vec2 uv1, vec2 uv2, vec2 uv,
    out vec2 gradient_1, out vec2 gradient_2)
{
    vec3 axis_1 = ray_direction -
        dot(flat_normal, ray_direction) * flat_normal;
    if (dot(axis_1, axis_1) < 1e-12) {
        vec3 helper = abs(flat_normal.y) < 0.99 ?
            vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
        axis_1 = safe_normalize(cross(flat_normal, helper));
    }
    vec3 projected_1 = axis_1 -
        dot(ray_direction, axis_1) * ray_direction;
    axis_1 *= cone_radius / max(0.0001, length(projected_1));

    vec3 axis_2 = cross(flat_normal, axis_1);
    vec3 projected_2 = axis_2 -
        dot(ray_direction, axis_2) * ray_direction;
    axis_2 *= cone_radius / max(0.0001, length(projected_2));

    vec3 edge_1 = p1 - p0;
    vec3 edge_2 = p2 - p0;
    float signed_area = dot(flat_normal, cross(edge_1, edge_2));
    if (abs(signed_area) < 1e-12) {
        gradient_1 = vec2(0.0);
        gradient_2 = vec2(0.0);
        return;
    }
    float inverse_area = 1.0 / signed_area;
    vec3 delta = intersection - p0;

    vec3 sample_position = delta + axis_1;
    float u = dot(flat_normal, cross(sample_position, edge_2)) * inverse_area;
    float v = dot(flat_normal, cross(edge_1, sample_position)) * inverse_area;
    gradient_1 = (1.0 - u - v) * uv0 + u * uv1 + v * uv2 - uv;

    sample_position = delta + axis_2;
    u = dot(flat_normal, cross(sample_position, edge_2)) * inverse_area;
    v = dot(flat_normal, cross(edge_1, sample_position)) * inverse_area;
    gradient_2 = (1.0 - u - v) * uv0 + u * uv1 + v * uv2 - uv;
}

/* Q2RTX path_tracer_rgen.h:generate_rng_seed/get_rng, using the exact CC0
 * 256x256x512 R16 sequence uploaded by textures.c:load_blue_noise. The
 * checkerboard fields are logically reconstructed only for RNG addressing;
 * both fields are traced every frame on a single GPU. */
float blue_noise_float(sampler2DArray blue_noise, ivec2 pixel,
                       uint render_width, uint frame_index, uint dimension)
{
    /* With the denoiser enabled Q2RTX traces both checkerboard fields on a
     * single GPU every frame and does not swap them. The field bit is purely
     * spatial; folding frame parity into it would make every pixel jump
     * between the two independent blue-noise sequences each frame. */
    uint swapped_field = uint((pixel.x & 1) != (pixel.y & 1));
    uint checker_x = uint(pixel.x / 2) +
        (swapped_field != 0u ? render_width / 2u : 0u);
    uint frame_offset = frame_index / 512u;
    ivec3 coordinate = ivec3(
        int((checker_x + frame_offset) & 255u),
        int((uint(pixel.y) + (frame_offset << 4u)) & 255u),
        int((frame_index + swapped_field + dimension) & 511u));
    return min(texelFetch(blue_noise, coordinate, 0).r, 0.9999999999999);
}

/* Q2RTX asvgf_atrous.comp addresses the same sequence directly, using the
 * current frame and next layer for its spatial-kernel jitter. */
float blue_noise_filter_float(sampler2DArray blue_noise, ivec2 pixel,
                              uint render_width, uint frame_index,
                              uint layer_offset)
{
    uint swapped_field = uint((pixel.x & 1) != (pixel.y & 1));
    uint checker_x = uint(pixel.x / 2) +
        (swapped_field != 0u ? render_width / 2u : 0u);
    ivec3 coordinate = ivec3(
        int(checker_x & 255u), int(uint(pixel.y) & 255u),
        int((frame_index + layer_offset) & 511u));
    return texelFetch(blue_noise, coordinate, 0).r;
}

vec3 clamp_output(vec3 color)
{
    if (any(isnan(color)) || any(isinf(color))) {
        return vec3(0.0);
    }
    return clamp(color, vec3(0.0), vec3(MAX_OUTPUT_VALUE));
}

/* Octahedral history-normal packing. Q2RTX keeps both prior shading and
 * geometric normals for ASVGF rejection. AB3D2 has one world normal, packed
 * across the otherwise unused alpha channels of the diffuse histories. */
vec2 encode_history_normal(vec3 normal)
{
    normal /= max(abs(normal.x) + abs(normal.y) + abs(normal.z), 1e-6);
    vec2 encoded = normal.xy;
    if (normal.z < 0.0)
        encoded = (vec2(1.0) - abs(encoded.yx)) * sign(encoded.xy);
    return encoded * 0.5 + 0.5;
}

vec3 decode_history_normal(vec2 encoded)
{
    vec2 octahedral = encoded * 2.0 - 1.0;
    vec3 normal = vec3(
        octahedral, 1.0 - abs(octahedral.x) - abs(octahedral.y));
    if (normal.z < 0.0)
        normal.xy = (vec2(1.0) - abs(normal.yx)) * sign(normal.xy);
    return safe_normalize(normal);
}

mat3 tangent_basis(vec3 normal)
{
    vec3 helper = abs(normal.y) < 0.99 ? vec3(0.0, 1.0, 0.0) :
                                        vec3(1.0, 0.0, 0.0);
    vec3 tangent = safe_normalize(cross(helper, normal));
    return mat3(tangent, cross(normal, tangent), normal);
}

vec3 cosine_hemisphere(vec3 normal, vec2 sample_value)
{
    float radius = sqrt(sample_value.x);
    float angle = 2.0 * M_PI * sample_value.y;
    vec3 local = vec3(radius * cos(angle), radius * sin(angle),
                      sqrt(max(0.0, 1.0 - sample_value.x)));
    return safe_normalize(tangent_basis(normal) * local);
}

float g_smith_over_4_ndotv(float roughness, float ndotv, float ndotl)
{
    float alpha = square(roughness);
    float g1 = ndotl / (ndotl + sqrt(square(alpha) +
        (1.0 - square(alpha)) * square(ndotl)));
    float g2 = 1.0 / (ndotv + sqrt(square(alpha) +
        (1.0 - square(alpha)) * square(ndotv)));
    return g1 * g2;
}

vec3 schlick_fresnel(vec3 f0, float hdotv, float specular_factor)
{
    return clamp((f0 + (vec3(1.0) - f0) * pow(1.0 - hdotv, 5.0)) *
                 specular_factor, vec3(0.0), vec3(1.0));
}

vec3 ggx_times_ndotl(vec3 view_ray, vec3 light, vec3 normal,
                     float roughness, vec3 f0, float specular_factor)
{
    vec3 half_vector = safe_normalize(light - view_ray);
    float ndotl = max(0.0, dot(normal, light));
    float vdoth = max(0.0, -dot(view_ray, half_vector));
    float ndotv = max(0.0, -dot(normal, view_ray));
    float ndoth = clamp(dot(normal, half_vector), 0.0, 1.0);
    if (ndotl <= 0.0 || vdoth <= 0.0 || ndotv <= 0.0) {
        return vec3(0.0);
    }
    float alpha = square(max(roughness, 0.02));
    float distribution = square(alpha) /
        (M_PI * square(square(ndoth) * square(alpha) +
                       (1.0 - square(ndoth))));
    return schlick_fresnel(f0, vdoth, specular_factor) *
        distribution * g_smith_over_4_ndotv(roughness, ndotv, ndotl);
}

vec3 importance_sample_ggx_vndf(vec2 sample_value, float roughness,
                                vec3 view, vec3 normal)
{
    float alpha = square(max(roughness, 0.02));
    mat3 basis = tangent_basis(normal);
    vec3 local_view = vec3(dot(view, basis[0]), dot(view, basis[1]),
                           dot(view, basis[2]));
    vec3 stretched = normalize(vec3(alpha * local_view.xy,
                                    max(local_view.z, 1e-4)));
    float lensq = dot(stretched.xy, stretched.xy);
    vec3 tangent1 = lensq > 0.0 ?
        vec3(-stretched.y, stretched.x, 0.0) * inversesqrt(lensq) :
        vec3(1.0, 0.0, 0.0);
    vec3 tangent2 = cross(stretched, tangent1);
    float radius = sqrt(sample_value.x);
    float phi = 2.0 * M_PI * sample_value.y;
    float t1 = radius * cos(phi);
    float t2 = radius * sin(phi);
    float blend = 0.5 * (1.0 + stretched.z);
    t2 = mix(sqrt(max(0.0, 1.0 - square(t1))), t2, blend);
    vec3 halfway = t1 * tangent1 + t2 * tangent2 +
        sqrt(max(0.0, 1.0 - square(t1) - square(t2))) * stretched;
    vec3 local_normal = normalize(vec3(alpha * halfway.xy,
                                       max(0.0, halfway.z)));
    vec3 half_vector = safe_normalize(basis * local_normal);
    return safe_normalize(reflect(-view, half_vector));
}

/* Q2RTX pt_direct_roughness_threshold (0.18): below it, specular comes from
 * the BRDF ray; above it, from light sampling. The two estimators blend over
 * a narrow smoothstep so neither is double counted. */
float direct_specular_weight_for_roughness(float roughness)
{
    return smoothstep(0.16, 0.20, roughness);
}

/* Q2RTX pt_fake_roughness_threshold (0.20): a real specular bounce ray is
 * traced only for near-mirror surfaces. Rough surfaces scatter the ray across
 * a wide lobe, so a single sample that lands on a bright surface becomes a
 * lone very bright pixel - "We could do real specular for all materials, but
 * that's just too noisy" (asvgf_atrous.comp). Above the threshold Q2RTX
 * substitutes specular reconstructed from the already-denoised low-frequency
 * irradiance, which this port approximates in compose.comp from the filtered
 * indirect channel. The two weights are complementary, so no energy is lost
 * across the transition. */
float fake_specular_weight_for_roughness(float roughness)
{
    return smoothstep(0.20, 0.30, roughness);
}

/* Q2RTX light_lists.h spherical_tri_area, diffuse guidance form (the phong
 * weight is zero for the candidate pass we transplant): the sampling mass of
 * an emissive triangle is its solid angle from the shading point, with
 * triangles fully below the shading plane or facing away culled to zero. */
float triangle_solid_angle_mass(vec3 p0, vec3 p1, vec3 p2, vec3 p, vec3 n,
                                vec3 view_direction, float phong_exponent,
                                float phong_scale, float phong_weight)
{
    vec3 r0 = p0 - p;
    vec3 r1 = p1 - p;
    vec3 r2 = p2 - p;
    if (dot(n, r0) <= 0.0 && dot(n, r1) <= 0.0 && dot(n, r2) <= 0.0) {
        return 0.0;
    }
    /* Q2RTX also culls lights facing away from the shading point, but that
     * relies on Quake's consistent triangle winding. AB3D2 source geometry
     * has mixed winding, so emissive polygons stay two-sided here (the
     * original abs() convention of this port). */
    vec3 a = safe_normalize(r0);
    vec3 b = safe_normalize(r1);
    vec3 c = safe_normalize(r2);
    float area = 2.0 * atan(abs(dot(a, cross(b, c))),
                            1.0 + dot(a, b) + dot(b, c) + dot(a, c));
    vec3 light_direction = safe_normalize((r0 + r1 + r2) / 3.0);
    vec3 halfway = safe_normalize(light_direction - view_direction);
    float phong = pow(max(0.0, dot(halfway, n)), phong_exponent) *
        phong_scale;
    return max(area - 1e-5, 0.0) * mix(1.0, phong, phong_weight);
}

/* Q2RTX light_lists.h sample_projected_triangle: Arvo's stratified sampling
 * of spherical triangles. Samples the triangle uniformly in solid angle from
 * point `pt`; pdfw is the constant solid-angle pdf 1/area. */
vec3 sample_projected_triangle(vec3 pt, vec3 p0, vec3 p1, vec3 p2, vec2 rnd,
                               out vec3 light_normal, out float pdfw)
{
    light_normal = safe_normalize(cross(p1 - p0, p2 - p0));
    vec3 r0 = p0 - pt;
    vec3 r1 = p1 - pt;
    vec3 r2 = p2 - pt;
    float o = dot(light_normal, r0);
    vec3 A = safe_normalize(r0);
    vec3 B = safe_normalize(r1);
    vec3 C = safe_normalize(r2);
    vec3 cross_BC = cross(B, C);
    vec3 norm_AB = safe_normalize(cross(A, B));
    vec3 norm_CA = safe_normalize(cross(C, A));
    float cos_c = dot(A, B);
    float cos_alpha = dot(norm_AB, -norm_CA);
    float area = 2.0 * atan(abs(dot(A, cross_BC)),
        1.0 + cos_c + dot(B, C) + dot(A, C));
    pdfw = 0.0;
    if (area <= 1e-7) {
        return pt;
    }
    float new_area = rnd.x * area;
    float sin_alpha = sqrt(max(0.0, 1.0 - cos_alpha * cos_alpha));
    float sin_new_area = sin(new_area);
    float cos_new_area = cos(new_area);
    float p = sin_new_area * cos_alpha - cos_new_area * sin_alpha;
    float q = cos_new_area * cos_alpha + sin_new_area * sin_alpha;
    float u = q - cos_alpha;
    float v = p + sin_alpha * cos_c;
    float denominator = (v * p + u * q) * sin_alpha;
    float cos_b = clamp(
        ((v * q - u * p) * cos_alpha - v) / (abs(denominator) > 1e-8 ?
            denominator : 1e-8), -1.0, 1.0);
    vec3 new_C = cos_b * A +
        sqrt(max(0.0, 1.0 - cos_b * cos_b)) *
            safe_normalize(C - dot(C, A) * A);
    float z = 1.0 - rnd.y * (1.0 - dot(new_C, B));
    vec3 direction = z * B + sqrt(max(0.0, 1.0 - z * z)) *
        safe_normalize(new_C - dot(new_C, B) * B);
    float direction_dot = dot(light_normal, direction);
    if (abs(direction_dot) < 1e-8) {
        return pt;
    }
    pdfw = 1.0 / area;
    return pt + direction * (o / direction_dot);
}

void get_reflectivity(vec3 base_color, float metallic,
                      out vec3 diffuse_albedo, out vec3 base_reflectivity)
{
    const float dielectric_specular = 0.04;
    diffuse_albedo = mix(base_color * (1.0 - dielectric_specular),
                         vec3(0.0), metallic);
    base_reflectivity = mix(vec3(dielectric_specular), base_color, metallic);
}

/* Q2RTX's TAAU filters in perceptual-quantizer space so high-radiance
 * emissive detail does not make the temporal clipping window excessively
 * broad in ordinary scene tones. */
vec3 q2rtx_pq_encode(vec3 value)
{
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    vec3 lm = pow(max(value / 10000.0, vec3(0.0)), vec3(m1));
    return clamp(pow((c1 + c2 * lm) / (1.0 + c3 * lm), vec3(m2)),
                 vec3(0.0), vec3(1.0));
}

vec3 q2rtx_pq_decode(vec3 value)
{
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    vec3 np = pow(max(value, vec3(0.0)), vec3(1.0 / m2));
    vec3 linear = pow(max((np - c1) / (c2 - c3 * np), vec3(0.0)),
                      vec3(1.0 / m1));
    return linear * 10000.0;
}

float luminance(vec3 color)
{
    return dot(color, vec3(0.2126, 0.7152, 0.0722));
}

#endif
