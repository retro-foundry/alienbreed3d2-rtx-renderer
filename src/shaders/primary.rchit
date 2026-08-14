/*
Copyright (C) 2018 Christoph Schied
Copyright (C) 2019, NVIDIA CORPORATION. All rights reserved.

GPLv2-or-later AB3D2 adaptation of Q2RTX material hit shading.
Upstream commit f2526e9a165949f66e91e82f0d63aa7bb2567b4d.
*/
#version 460
#extension GL_EXT_ray_tracing : require
#extension GL_EXT_scalar_block_layout : require
#extension GL_GOOGLE_include_directive : require

#include "q2rtx_common.glsl"

layout(set = 0, binding = 2, scalar) readonly buffer SceneVertices {
    SceneVertex vertices[];
};
layout(set = 0, binding = 3) uniform sampler2DArray base_materials;
layout(set = 0, binding = 4) uniform sampler2DArray normal_materials;
layout(set = 0, binding = 5) uniform sampler2DArray emissive_materials;
layout(set = 0, binding = 13) uniform sampler2D world_vector_atlas;
layout(set = 0, binding = 16, std430) readonly buffer MaterialTable {
    MaterialFactors materials[];
};

layout(location = 0) rayPayloadInEXT SurfacePayload payload;
hitAttributeEXT vec2 hit_barycentric;

vec3 tangent_normal(vec3 p0, vec3 p1, vec3 p2, vec2 uv0, vec2 uv1,
                    vec2 uv2, vec3 geometric_normal, vec3 sampled_normal)
{
    vec3 edge1 = p1 - p0;
    vec3 edge2 = p2 - p0;
    vec2 delta1 = uv1 - uv0;
    vec2 delta2 = uv2 - uv0;
    float determinant = delta1.x * delta2.y - delta1.y * delta2.x;
    if (abs(determinant) < 1e-8) return geometric_normal;
    vec3 tangent = safe_normalize(
        (edge1 * delta2.y - edge2 * delta1.y) / determinant);
    vec3 bitangent = safe_normalize(cross(geometric_normal, tangent));
    tangent = safe_normalize(cross(bitangent, geometric_normal));
    return safe_normalize(mat3(tangent, bitangent, geometric_normal) *
                          sampled_normal);
}

void main()
{
    uint base = gl_InstanceCustomIndexEXT + gl_PrimitiveID * 3u;
    vec3 barycentric = vec3(1.0 - hit_barycentric.x - hit_barycentric.y,
                            hit_barycentric.x, hit_barycentric.y);
    vec3 p0 = vertices[base].position.xyz;
    vec3 p1 = vertices[base + 1u].position.xyz;
    vec3 p2 = vertices[base + 2u].position.xyz;
    vec2 uv = vertices[base].texture_coordinate * barycentric.x +
              vertices[base + 1u].texture_coordinate * barycentric.y +
              vertices[base + 2u].texture_coordinate * barycentric.z;
    uint layer = vertices[base].material_layer;
    uint primitive_flags = vertices[base].flags;
    bool vector_model = (primitive_flags & VERTEX_FLAG_VECTOR_MODEL) != 0u;
    MaterialFactors factors = materials[layer];
    vec3 flat_normal = safe_normalize(cross(p1 - p0, p2 - p0));
    vec3 hit_position = gl_WorldRayOriginEXT +
        gl_WorldRayDirectionEXT * gl_HitTEXT;
    vec2 texture_gradient_1;
    vec2 texture_gradient_2;
    ray_cone_texture_gradients(
        hit_position, flat_normal, gl_WorldRayDirectionEXT,
        (payload.ray_cone_distance + gl_HitTEXT) * payload.ray_cone_width,
        p0, p1, p2, vertices[base].texture_coordinate,
        vertices[base + 1u].texture_coordinate,
        vertices[base + 2u].texture_coordinate, uv,
        texture_gradient_1, texture_gradient_2);
    vec2 stored_extent = vec2(textureSize(base_materials, 0).xy);
    vec2 logical_extent = max(factors.texture_extent, vec2(1.0));
    vec2 gradient_scale = logical_extent / stored_extent;
    vec2 material_uv = fract(uv) * gradient_scale;
    vec2 material_gradient_1 = texture_gradient_1 * gradient_scale;
    vec2 material_gradient_2 = texture_gradient_2 * gradient_scale;
    vec4 base_sample = vector_model ? textureLod(world_vector_atlas, uv, 0.0) :
        textureGrad(base_materials, vec3(material_uv, float(layer)),
                    material_gradient_1, material_gradient_2);
    vec4 normal_sample = vector_model ? vec4(0.5, 0.5, 1.0, 0.0) :
        textureGrad(normal_materials, vec3(material_uv, float(layer)),
                    material_gradient_1, material_gradient_2);
    vec3 geometric_normal = flat_normal;
    if (dot(geometric_normal, gl_WorldRayDirectionEXT) > 0.0)
        geometric_normal = -geometric_normal;
    /* Q2RTX path_tracer_rgen.h:rgbToNormal stores Z directly.  Remapping Z
     * into [-1,1] made the supplied maps much steeper and produced the wet,
     * over-glossy appearance seen in the native comparison. */
    vec3 packed_normal = vec3(
        normal_sample.xy * 2.0 - 1.0, normal_sample.z);
    float normal_map_length = length(packed_normal);
    vec3 sampled_normal = safe_normalize(packed_normal);
    vec3 mapped_normal = tangent_normal(
        p0, p1, p2, vertices[base].texture_coordinate,
        vertices[base + 1u].texture_coordinate,
        vertices[base + 2u].texture_coordinate,
        geometric_normal, sampled_normal);
    vec3 normal = vector_model ? geometric_normal : safe_normalize(
        mix(geometric_normal, mapped_normal, factors.factors.z));
    if (dot(normal, geometric_normal) < 0.0) normal = -normal;

    payload.position = hit_position;
    payload.distance = gl_HitTEXT;
    payload.previous_position =
        vertices[base].previous_position.xyz * barycentric.x +
        vertices[base + 1u].previous_position.xyz * barycentric.y +
        vertices[base + 2u].previous_position.xyz * barycentric.z;
    payload.secondary_gouraud_irradiance = clamp(
        vertices[base].position.w * barycentric.x +
        vertices[base + 1u].position.w * barycentric.y +
        vertices[base + 2u].position.w * barycentric.z,
        0.0, 1.0);
    payload.previous_secondary_gouraud_irradiance = clamp(
        vertices[base].previous_position.w * barycentric.x +
        vertices[base + 1u].previous_position.w * barycentric.y +
        vertices[base + 2u].previous_position.w * barycentric.z,
        0.0, 1.0);
    payload.normal = normal;
    payload.roughness = vector_model ? 0.72 :
        clamp(base_sample.a, 0.04, 1.0);
    if (!vector_model && normal_map_length > 0.0) {
        vec2 texel_gradient_1 = texture_gradient_1 * logical_extent;
        vec2 texel_gradient_2 = texture_gradient_2 * logical_extent;
        float footprint = max(dot(texel_gradient_1, texel_gradient_1),
                              dot(texel_gradient_2, texel_gradient_2));
        float effective_mip = 0.5 * log2(max(footprint, 1.0));

        if (effective_mip > 0.0)
            payload.roughness = adjust_roughness_toksvig(
                payload.roughness, normal_map_length, effective_mip);
    }
    payload.albedo = clamp(base_sample.rgb * factors.factors.x,
                           vec3(0.0), vec3(4.0));
    payload.metalness = vector_model ? 0.0 : clamp(normal_sample.a, 0.0, 1.0);
    vec3 raw_emissive = vector_model ?
        (((primitive_flags & VERTEX_FLAG_ADDITIVE) != 0u) ?
            base_sample.rgb : vec3(0.0)) :
        textureGrad(emissive_materials,
                    vec3(fract(uv), float(layer)),
                    texture_gradient_1, texture_gradient_2).rgb *
            factors.factors.w;
    payload.emissive = raw_emissive *
        payload.secondary_gouraud_irradiance;
    payload.emissive_source_change = luminance(raw_emissive) > 0.0 ?
        abs(payload.secondary_gouraud_irradiance -
            payload.previous_secondary_gouraud_irradiance) : 0.0;
    payload.specular_factor = vector_model ? 0.35 : factors.factors.y;
    payload.primitive_flags = primitive_flags;
    payload.material_flags = vector_model ? 0u : factors.control.x;
    payload.material_layer = layer;
    payload.hit = 1u;
}
