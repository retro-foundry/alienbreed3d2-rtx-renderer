/*
Copyright (C) 2019, NVIDIA CORPORATION. All rights reserved.

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

AB3D2 adaptation of Q2RTX bsp_mesh.c emissive polygons and
light_lists.h projected-triangle sampling. Authored ZoneT PVST rows replace
Quake PVS cluster lists; each selected polygon is still sampled uniformly in
solid angle exactly as Q2RTX does.
Upstream commit f2526e9a165949f66e91e82f0d63aa7bb2567b4d.
*/

#ifndef AB3D2_Q2RTX_LIGHTS_GLSL
#define AB3D2_Q2RTX_LIGHTS_GLSL

/* Candidates evaluated per light sample. Tuning dial: 8 is Q2RTX's
 * MAX_BRUTEFORCE_SAMPLING, 16 halves the partition multiplier described on
 * sample_emissive_light below, 32 quarters it for four times the mass work. */
#define LIGHT_CANDIDATE_COUNT 16u
#define LIGHT_STATS_BUFFER_COUNT 3u

layout(set = 0, binding = 15, std430) readonly buffer EmissiveLights {
    /* light count, list count, persistent stats slots, source-PVS lists */
    uvec4 light_control;
    /* maximum partition count, reserved */
    uvec4 light_partition_control;
    vec4 light_data[];
};

layout(set = 0, binding = 38, std430) buffer LightStatsBuffer {
    uint stats[];
} light_stats_buffers[LIGHT_STATS_BUFFER_COUNT];

struct EmissiveLight {
    vec3 positions[3];
    vec3 radiance;
    float importance_radiance;
    float source_change;
    uint stats_slot;
};

struct EmissiveLightSample {
    vec3 position;
    vec3 direction;
    vec3 weighted_radiance;
    float distance_to_light;
    float pdfw;
    float source_change;
    uint light_index;
    uint list_index;
    uint stats_slot;
    uint partition_index;
    float light_visibility_factor;
    float partition_visibility_factor;
};

EmissiveLight get_emissive_light(uint index)
{
    uint base = index * 4u;
    EmissiveLight light;

    light.positions[0] = light_data[base].xyz;
    light.positions[1] = light_data[base + 1u].xyz;
    light.positions[2] = light_data[base + 2u].xyz;
    light.radiance = light_data[base + 3u].xyz;
    light.importance_radiance = light_data[base].w;
    light.stats_slot = floatBitsToUint(light_data[base + 1u].w);
    light.source_change = light_data[base + 3u].w;
    return light;
}

uint get_emissive_packed_word(uint relative_word)
{
    return floatBitsToUint(
        light_data[relative_word >> 2u][relative_word & 3u]);
}

uint get_emissive_list_offset(uint list_index)
{
    return get_emissive_packed_word(
        light_control.x * 16u + list_index);
}

uint get_emissive_list_light(uint list_entry)
{
    return get_emissive_packed_word(
        light_control.x * 16u + light_control.y + 1u + list_entry);
}

/* Exact Q2RTX utils.glsl direction bucketing. Each light/list pair keeps
 * independent visibility history for the six dominant surface-normal axes.
 * Q2RTX path_tracer_rgen.h attributes this adaptive-shadow technique to
 * Ward, 1994, "Adaptive Shadow Testing for Ray Tracing". */
uint get_light_primary_direction(vec3 direction)
{
    vec3 absolute_direction = abs(direction);

    if (absolute_direction.x > absolute_direction.y &&
        absolute_direction.x > absolute_direction.z)
        return direction.x < 0.0 ? 1u : 0u;
    if (absolute_direction.y > absolute_direction.z)
        return direction.y < 0.0 ? 3u : 2u;
    return direction.z < 0.0 ? 5u : 4u;
}

uint get_light_stats_address(uint list_index, uint stats_slot, uint side)
{
    return (((list_index * light_control.z + stats_slot) * 6u + side) * 2u);
}

uint get_partition_stats_address(uint list_index, uint partition_index,
                                 uint side)
{
    uint light_stats_words = light_control.y * light_control.z * 6u * 2u;

    return light_stats_words +
        (((list_index * light_partition_control.x + partition_index) * 6u +
           side) * 2u);
}

float get_visibility_factor_at(uint address, uint frame_index)
{
    uint buffer_index = (frame_index + LIGHT_STATS_BUFFER_COUNT - 1u) %
        LIGHT_STATS_BUFFER_COUNT;
    uint hits = light_stats_buffers[buffer_index].stats[address];
    uint misses = light_stats_buffers[buffer_index].stats[address + 1u];
    uint total = hits + misses;

    return total > 0u ? max(float(hits) / float(total), 0.1) : 1.0;
}

float get_light_visibility_factor(uint list_index, uint stats_slot,
                                  vec3 normal, uint frame_index)
{
    if (stats_slot >= light_control.z) return 1.0;
    uint address = get_light_stats_address(
        list_index, stats_slot, get_light_primary_direction(normal));

    return get_visibility_factor_at(address, frame_index);
}

float get_partition_visibility_factor(uint list_index, uint partition_index,
                                      vec3 normal, uint frame_index)
{
    if (partition_index >= light_partition_control.x) return 1.0;
    uint address = get_partition_stats_address(
        list_index, partition_index, get_light_primary_direction(normal));

    return get_visibility_factor_at(address, frame_index);
}

void record_emissive_light_visibility(EmissiveLightSample light_sample,
                                      vec3 normal, uint frame_index,
                                      bool visible)
{
    if (light_sample.light_index == 0xffffffffu ||
        light_sample.list_index >= light_control.y ||
        light_sample.stats_slot >= light_control.z) return;
    uint side = get_light_primary_direction(normal);
    uint address = get_light_stats_address(
        light_sample.list_index, light_sample.stats_slot,
        side);
    uint partition_address = get_partition_stats_address(
        light_sample.list_index, light_sample.partition_index, side);

    /* Q2RTX path_tracer_rgen.h: offset zero is an unshadowed ray and offset
     * one is a blocked ray. Current-frame atomics are sampled next frame. */
    if (!visible) ++address;
    atomicAdd(light_stats_buffers[
        frame_index % LIGHT_STATS_BUFFER_COUNT].stats[address], 1u);
    if (!visible) ++partition_address;
    atomicAdd(light_stats_buffers[
        frame_index % LIGHT_STATS_BUFFER_COUNT].stats[partition_address], 1u);
}

/* Q2RTX light_lists.h evaluates at most eight polygon candidates from the
 * current BSP/PVS list, partitioning longer lists without bias. AB3D2's
 * authored ZoneT PVST rows are the corresponding visibility authority.
 *
 * Eight is right for Quake, whose PVS clusters usually hold that many lights,
 * leaving a single partition. AB3D2's zones are far coarser - Level A averages
 * 133 emitters per zone and peaks at 510 - so eight candidates left 17 to 64
 * partitions, and the 1/partitions term in the selection probability scales
 * the chosen light up by that factor. The estimator stays unbiased, but any
 * one pixel renders its light several times too bright while its neighbours
 * sample other partitions and see nothing, which reads as noise in shadowed
 * areas. Sixteen halves that multiplier for twice the candidate mass work and
 * no extra rays. Q2RTX's pt_light_stats supplies the visibility signal, backed
 * by persistent CPU emitter slots so a rebuilt AB3D2 geometry list cannot
 * alias statistics from a different light. AB3D2 additionally applies the
 * same prior to partition selection. Choosing a partition uniformly first,
 * as Q2RTX can for its short lists, made a common blocked partition retain the
 * complete 9-88x multiplier regardless of its per-light statistics. */
bool sample_emissive_light(vec3 position, vec3 normal, uint zone_index,
                           vec3 view_direction, float phong_exponent,
                           float phong_scale, float phong_weight, vec3 rng,
                           uint frame_index,
                           out EmissiveLightSample light_sample)
{
    const uint maximum_candidates = LIGHT_CANDIDATE_COUNT;
    float candidate_masses[LIGHT_CANDIDATE_COUNT];
    float candidate_visibility_factors[LIGHT_CANDIDATE_COUNT];
    uint candidate_indices[LIGHT_CANDIDATE_COUNT];
    uint list_index;
    uint list_start;
    uint list_end;
    uint light_count;
    uint partitions;
    uint partition_index;
    uint stride;
    uint candidate_count = 0u;
    float total_mass = 0.0;
    float selection_probability = 0.0;
    float partition_probability = 0.0;
    uint selected_light = 0xffffffffu;

    light_sample.position = vec3(0.0);
    light_sample.direction = vec3(0.0);
    light_sample.weighted_radiance = vec3(0.0);
    light_sample.distance_to_light = 0.0;
    light_sample.pdfw = 0.0;
    light_sample.source_change = 0.0;
    light_sample.light_index = 0xffffffffu;
    light_sample.list_index = 0xffffffffu;
    light_sample.stats_slot = 0xffffffffu;
    light_sample.partition_index = 0xffffffffu;
    light_sample.light_visibility_factor = 1.0;
    light_sample.partition_visibility_factor = 1.0;
    if (light_control.x == 0u || light_control.y == 0u) return false;
    list_index = zone_index < light_control.w ?
        zone_index : light_control.y - 1u;
    list_start = get_emissive_list_offset(list_index);
    list_end = get_emissive_list_offset(list_index + 1u);
    if (list_end <= list_start) return false;
    light_count = list_end - list_start;
    partitions = (light_count + maximum_candidates - 1u) /
        maximum_candidates;
    {
        float total_partition_mass = 0.0;
        float partition_selection;

        for (uint partition_candidate = 0u;
             partition_candidate < partitions; ++partition_candidate) {
            total_partition_mass += get_partition_visibility_factor(
                list_index, partition_candidate, normal, frame_index);
        }
        if (total_partition_mass <= 0.0) return false;
        partition_selection = rng.x * total_partition_mass;
        partition_index = partitions - 1u;
        for (uint partition_candidate = 0u;
             partition_candidate < partitions; ++partition_candidate) {
            float mass = get_partition_visibility_factor(
                list_index, partition_candidate, normal, frame_index);

            if (partition_selection <= mass) {
                partition_index = partition_candidate;
                partition_probability = mass / total_partition_mass;
                light_sample.partition_visibility_factor = mass;
                rng.x = clamp(
                    partition_selection / mass, 0.0, 0.99999994);
                break;
            }
            partition_selection -= mass;
        }
    }
    if (partition_probability <= 0.0) return false;
    stride = partitions;
    for (uint entry = list_start + partition_index;
         entry < list_end && candidate_count < maximum_candidates;
         entry += stride) {
        uint light_index = get_emissive_list_light(entry);
        EmissiveLight candidate = get_emissive_light(light_index);
        float mass = triangle_solid_angle_mass(
            candidate.positions[0], candidate.positions[1],
            candidate.positions[2], position, normal, view_direction,
            phong_exponent, phong_scale, phong_weight) *
            candidate.importance_radiance;
        float visibility_factor = 1.0;

        if (mass > 0.0) {
            visibility_factor = get_light_visibility_factor(
                list_index, candidate.stats_slot, normal, frame_index);
            mass *= visibility_factor;
        }

        candidate_indices[candidate_count] = light_index;
        candidate_masses[candidate_count] = mass;
        candidate_visibility_factors[candidate_count] = visibility_factor;
        total_mass += mass;
        ++candidate_count;
    }
    if (total_mass <= 0.0 || candidate_count == 0u) return false;
    {
        float selection = rng.x * total_mass;

        for (uint candidate_index = 0u;
             candidate_index < candidate_count; ++candidate_index) {
            selected_light = candidate_indices[candidate_index];
            selection_probability = candidate_masses[candidate_index] /
                total_mass * partition_probability;
            light_sample.light_visibility_factor =
                candidate_visibility_factors[candidate_index];
            selection -= candidate_masses[candidate_index];
            if (selection <= 0.0) break;
        }
    }
    if (selected_light == 0xffffffffu || selection_probability <= 0.0)
        return false;
    {
        EmissiveLight light = get_emissive_light(selected_light);
        vec3 light_normal;
        float projected_pdf;
        vec3 light_position = sample_projected_triangle(
            position, light.positions[0], light.positions[1],
            light.positions[2], rng.yz,
            light_normal, projected_pdf);
        vec3 to_light = light_position - position;
        float distance_to_light = length(to_light);
        vec3 direction = distance_to_light > 1e-6 ?
            to_light / distance_to_light : vec3(0.0);
        /* Q2RTX light_lists.h:LdotNL: polygon lights emit only through their
         * authored front face. abs() made floor/ceiling lights illuminate the
         * sealed space behind them and raised otherwise black rooms. */
        float light_cosine = max(0.0, -dot(light_normal, direction));
        float total_pdf = projected_pdf * selection_probability;

        if (total_pdf <= 0.0 || light_cosine <= 0.0 ||
            distance_to_light <= RAY_ENDPOINT_MARGIN) return false;
        light_sample.position = light_position;
        light_sample.direction = direction;
        light_sample.distance_to_light = distance_to_light;
        light_sample.pdfw = total_pdf;
        light_sample.light_index = selected_light;
        light_sample.list_index = list_index;
        light_sample.stats_slot = light.stats_slot;
        light_sample.partition_index = partition_index;
        light_sample.source_change = light.source_change;
        light_sample.weighted_radiance = light.radiance * sqrt(light_cosine) /
            total_pdf;
    }
    return true;
}

#endif
