/*
Copyright (C) 2019, NVIDIA CORPORATION. All rights reserved.

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

AB3D2 adaptation of Q2RTX bsp_mesh.c emissive-polygon extraction and
light-list packing. Upstream commit
f2526e9a165949f66e91e82f0d63aa7bb2567b4d.
*/

#include "renderer_vulkan_rtx_lights.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    float position[3];
    float texture[2];
    float current_emissive_scale;
    float previous_emissive_scale;
} RendererVulkanRtxLightVertex;

typedef struct {
    float position[3][3];
    float radiance[3];
    float importance_radiance;
    float source_change;
    uint16_t zone_index;
    uint32_t stats_slot;
} RendererVulkanRtxLight;

typedef struct {
    RendererVulkanRtxLight *lights;
    uint32_t light_count;
    uint32_t light_capacity;
    RendererVulkanRtxLightHistory *history;
} RendererVulkanRtxLightBuild;

struct RendererVulkanRtxLightIdentityEntry {
    uint64_t identity;
    uint64_t last_seen_serial;
    uint32_t slot;
    uint8_t used;
};

static void renderer_vulkan_rtx_lights_set_error(
    char *error, size_t error_size, const char *message)
{
    if (error && error_size > 0u) {
        (void)snprintf(error, error_size, "%s", message);
    }
}

static uint64_t renderer_vulkan_rtx_light_hash_word(
    uint64_t hash, uint32_t word)
{
    for (uint32_t byte = 0u; byte < 4u; ++byte) {
        hash ^= (uint8_t)(word >> (byte * 8u));
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

static uint32_t renderer_vulkan_rtx_light_float_word(float value)
{
    uint32_t word;

    memcpy(&word, &value, sizeof(word));
    return word;
}

static uint64_t renderer_vulkan_rtx_light_layout_signature(
    const RendererVulkanRtxCpuScene *scene,
    const RendererVulkanRtxMaterialGpu *materials,
    const RendererVulkanRtxEmissiveInfo *emissive_info,
    const SceneLighting *lighting)
{
    uint64_t hash = UINT64_C(1469598103934665603);

    hash = renderer_vulkan_rtx_light_hash_word(hash, scene->vertex_count);
    for (uint32_t base = 0u; base + 2u < scene->vertex_count; base += 3u) {
        const RendererVulkanRtxVertex *vertices = &scene->vertices[base];
        uint32_t layer = vertices[0].material_layer;

        hash = renderer_vulkan_rtx_light_hash_word(hash, base / 3u);
        hash = renderer_vulkan_rtx_light_hash_word(hash, layer);
        hash = renderer_vulkan_rtx_light_hash_word(hash, vertices[0].flags);
        for (uint32_t vertex = 0u; vertex < 3u; ++vertex) {
            hash = renderer_vulkan_rtx_light_hash_word(
                hash, scene->vertex_identities[base + vertex]);
            hash = renderer_vulkan_rtx_light_hash_word(
                hash, renderer_vulkan_rtx_light_float_word(
                    vertices[vertex].texture_u));
            hash = renderer_vulkan_rtx_light_hash_word(
                hash, renderer_vulkan_rtx_light_float_word(
                    vertices[vertex].texture_v));
        }
        if (layer < RENDERER_VULKAN_RTX_MATERIAL_LAYER_COUNT) {
            hash = renderer_vulkan_rtx_light_hash_word(
                hash, materials[layer].flags);
            hash = renderer_vulkan_rtx_light_hash_word(
                hash, renderer_vulkan_rtx_light_float_word(
                    materials[layer].emissive_factor));
            hash = renderer_vulkan_rtx_light_hash_word(
                hash, emissive_info[layer].valid);
            hash = renderer_vulkan_rtx_light_hash_word(
                hash, renderer_vulkan_rtx_light_float_word(
                    emissive_info[layer].minimum_u));
            hash = renderer_vulkan_rtx_light_hash_word(
                hash, renderer_vulkan_rtx_light_float_word(
                    emissive_info[layer].maximum_u));
            hash = renderer_vulkan_rtx_light_hash_word(
                hash, renderer_vulkan_rtx_light_float_word(
                    emissive_info[layer].minimum_v));
            hash = renderer_vulkan_rtx_light_hash_word(
                hash, renderer_vulkan_rtx_light_float_word(
                    emissive_info[layer].maximum_v));
        }
    }
    if (lighting && lighting->zone_count > 0u &&
        lighting->zone_potential_visibility &&
        lighting->zone_potential_visibility_stride > 0u) {
        size_t byte_count = (size_t)lighting->zone_count *
            lighting->zone_potential_visibility_stride;

        hash = renderer_vulkan_rtx_light_hash_word(hash, lighting->zone_count);
        hash = renderer_vulkan_rtx_light_hash_word(
            hash, lighting->zone_potential_visibility_stride);
        for (size_t index = 0u; index < byte_count; ++index) {
            hash ^= lighting->zone_potential_visibility[index];
            hash *= UINT64_C(1099511628211);
        }
    }
    return hash;
}

static void renderer_vulkan_rtx_light_history_reset(
    RendererVulkanRtxLightHistory *history, uint64_t layout_signature,
    uint32_t list_count)
{
    uint64_t generation = history->generation + 1u;

    free(history->entries);
    memset(history, 0, sizeof(*history));
    history->layout_signature = layout_signature;
    history->list_count = list_count;
    history->generation = generation != 0u ? generation : 1u;
}

static uint32_t renderer_vulkan_rtx_light_identity_bucket(
    uint64_t identity, uint32_t capacity)
{
    identity ^= identity >> 33u;
    identity *= UINT64_C(0xff51afd7ed558ccd);
    identity ^= identity >> 33u;
    identity *= UINT64_C(0xc4ceb9fe1a85ec53);
    identity ^= identity >> 33u;
    return (uint32_t)identity & (capacity - 1u);
}

static int renderer_vulkan_rtx_light_history_grow(
    RendererVulkanRtxLightHistory *history, char *error, size_t error_size)
{
    uint32_t next_capacity = history->entry_capacity == 0u ? 256u :
        history->entry_capacity * 2u;
    RendererVulkanRtxLightIdentityEntry *next;

    if (next_capacity < history->entry_capacity ||
        (size_t)next_capacity > SIZE_MAX / sizeof(*next)) {
        renderer_vulkan_rtx_lights_set_error(
            error, error_size, "Vulkan RTX light identity table overflowed");
        return 0;
    }
    next = calloc(next_capacity, sizeof(*next));
    if (!next) {
        renderer_vulkan_rtx_lights_set_error(
            error, error_size, "Vulkan RTX light identity allocation failed");
        return 0;
    }
    for (uint32_t index = 0u; index < history->entry_capacity; ++index) {
        RendererVulkanRtxLightIdentityEntry entry = history->entries[index];

        if (entry.used != 0u) {
            uint32_t bucket = renderer_vulkan_rtx_light_identity_bucket(
                entry.identity, next_capacity);

            while (next[bucket].used != 0u)
                bucket = (bucket + 1u) & (next_capacity - 1u);
            next[bucket] = entry;
        }
    }
    free(history->entries);
    history->entries = next;
    history->entry_capacity = next_capacity;
    return 1;
}

static int renderer_vulkan_rtx_light_history_assign(
    RendererVulkanRtxLightHistory *history, uint64_t identity,
    uint32_t *out_slot, char *error, size_t error_size)
{
    uint32_t bucket;

    if (history->entry_capacity == 0u ||
        ((uint64_t)history->entry_count + 1u) * 10u >=
            (uint64_t)history->entry_capacity * 7u) {
        if (!renderer_vulkan_rtx_light_history_grow(
                history, error, error_size)) return 0;
    }
    bucket = renderer_vulkan_rtx_light_identity_bucket(
        identity, history->entry_capacity);
    while (history->entries[bucket].used != 0u) {
        RendererVulkanRtxLightIdentityEntry *entry = &history->entries[bucket];

        if (entry->identity == identity) {
            if (entry->last_seen_serial == history->build_serial) {
                renderer_vulkan_rtx_lights_set_error(
                    error, error_size,
                    "Vulkan RTX clipped light identity collided");
                return 0;
            }
            entry->last_seen_serial = history->build_serial;
            *out_slot = entry->slot;
            return 1;
        }
        bucket = (bucket + 1u) & (history->entry_capacity - 1u);
    }
    if (history->next_slot == UINT32_MAX) {
        renderer_vulkan_rtx_lights_set_error(
            error, error_size, "Vulkan RTX light statistics slots overflowed");
        return 0;
    }
    history->entries[bucket].used = 1u;
    history->entries[bucket].identity = identity;
    history->entries[bucket].last_seen_serial = history->build_serial;
    history->entries[bucket].slot = history->next_slot++;
    ++history->entry_count;
    ++history->generation;
    *out_slot = history->entries[bucket].slot;
    return 1;
}

static float renderer_vulkan_rtx_light_area(
    const float a[3], const float b[3], const float c[3])
{
    float ab[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    float ac[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    float cross[3] = {
        ab[1] * ac[2] - ab[2] * ac[1],
        ab[2] * ac[0] - ab[0] * ac[2],
        ab[0] * ac[1] - ab[1] * ac[0]
    };

    return 0.5f * sqrtf(cross[0] * cross[0] + cross[1] * cross[1] +
                        cross[2] * cross[2]);
}

static int renderer_vulkan_rtx_light_append(
    RendererVulkanRtxLightBuild *build,
    const RendererVulkanRtxLightVertex *a,
    const RendererVulkanRtxLightVertex *b,
    const RendererVulkanRtxLightVertex *c,
    const float base_radiance[3], uint16_t zone_index,
    uint64_t identity,
    char *error, size_t error_size)
{
    RendererVulkanRtxLight *light;
    float area = renderer_vulkan_rtx_light_area(
        a->position, b->position, c->position);
    float current_scale = (a->current_emissive_scale +
        b->current_emissive_scale + c->current_emissive_scale) / 3.0f;
    float previous_scale = (a->previous_emissive_scale +
        b->previous_emissive_scale + c->previous_emissive_scale) / 3.0f;

    if (area <= 1e-6f) {
        return 1;
    }
    if (build->light_count == build->light_capacity) {
        uint32_t next_capacity = build->light_capacity == 0u ? 128u :
            build->light_capacity * 2u;
        RendererVulkanRtxLight *next;

        if (next_capacity < build->light_capacity ||
            (size_t)next_capacity > SIZE_MAX / sizeof(*next)) {
            renderer_vulkan_rtx_lights_set_error(
                error, error_size, "Vulkan RTX light polygon count overflowed");
            return 0;
        }
        next = realloc(build->lights, (size_t)next_capacity * sizeof(*next));
        if (!next) {
            renderer_vulkan_rtx_lights_set_error(
                error, error_size, "Vulkan RTX light polygon allocation failed");
            return 0;
        }
        build->lights = next;
        build->light_capacity = next_capacity;
    }
    light = &build->lights[build->light_count++];
    memset(light, 0, sizeof(*light));
    if (!renderer_vulkan_rtx_light_history_assign(
            build->history, identity, &light->stats_slot,
            error, error_size)) {
        --build->light_count;
        return 0;
    }
    for (uint32_t axis = 0u; axis < 3u; ++axis) {
        light->position[0][axis] = a->position[axis];
        light->position[1][axis] = b->position[axis];
        light->position[2][axis] = c->position[axis];
        light->radiance[axis] = base_radiance[axis] * current_scale;
    }
    /* Q2RTX light_lists.h scales the selection mass by the CURRENT light
     * style (`light_lum *= light.light_style_scale`), so the per-sample
     * contribution radiance/pdf stays bounded while animation expresses
     * itself through selection frequency. Keeping the PDF at the unscaled
     * base radiance instead meant a light pulsing N times brighter kept its
     * old selection probability and multiplied each rare pick by N -
     * exactly the fireflies seen around bright animated lights in dark
     * rooms. The single-light-per-zone case keeps instant animation
     * response either way because its selection probability is 1. */
    light->importance_radiance =
        (base_radiance[0] * 0.2126f +
         base_radiance[1] * 0.7152f +
         base_radiance[2] * 0.0722f) * current_scale;
    light->source_change = fabsf(current_scale - previous_scale);
    light->zone_index = zone_index;
    return 1;
}

static RendererVulkanRtxLightVertex renderer_vulkan_rtx_light_intersection(
    const RendererVulkanRtxLightVertex *a,
    const RendererVulkanRtxLightVertex *b,
    uint32_t texture_axis, float boundary)
{
    RendererVulkanRtxLightVertex result;
    float denominator = b->texture[texture_axis] - a->texture[texture_axis];
    float alpha = fabsf(denominator) > 1e-12f ?
        (boundary - a->texture[texture_axis]) / denominator : 0.0f;

    alpha = fminf(fmaxf(alpha, 0.0f), 1.0f);
    for (uint32_t axis = 0u; axis < 3u; ++axis) {
        result.position[axis] = a->position[axis] +
            (b->position[axis] - a->position[axis]) * alpha;
    }
    for (uint32_t axis = 0u; axis < 2u; ++axis) {
        result.texture[axis] = a->texture[axis] +
            (b->texture[axis] - a->texture[axis]) * alpha;
    }
    result.current_emissive_scale = a->current_emissive_scale +
        (b->current_emissive_scale - a->current_emissive_scale) * alpha;
    result.previous_emissive_scale = a->previous_emissive_scale +
        (b->previous_emissive_scale - a->previous_emissive_scale) * alpha;
    return result;
}

static uint32_t renderer_vulkan_rtx_light_clip_edge(
    const RendererVulkanRtxLightVertex *input, uint32_t input_count,
    RendererVulkanRtxLightVertex *output, uint32_t texture_axis,
    float boundary, int keep_greater)
{
    uint32_t output_count = 0u;

    for (uint32_t index = 0u; index < input_count; ++index) {
        const RendererVulkanRtxLightVertex *current = &input[index];
        const RendererVulkanRtxLightVertex *previous =
            &input[(index + input_count - 1u) % input_count];
        int current_inside = keep_greater ?
            current->texture[texture_axis] >= boundary :
            current->texture[texture_axis] <= boundary;
        int previous_inside = keep_greater ?
            previous->texture[texture_axis] >= boundary :
            previous->texture[texture_axis] <= boundary;

        if (current_inside != previous_inside) {
            output[output_count++] = renderer_vulkan_rtx_light_intersection(
                previous, current, texture_axis, boundary);
        }
        if (current_inside) {
            output[output_count++] = *current;
        }
    }
    return output_count;
}

static int renderer_vulkan_rtx_light_clip_triangle(
    RendererVulkanRtxLightBuild *build,
    const RendererVulkanRtxVertex *vertices,
    const RendererVulkanRtxEmissiveInfo *info, float emissive_factor,
    uint16_t zone_index, uint64_t source_identity,
    char *error, size_t error_size)
{
    RendererVulkanRtxLightVertex original[3];
    float uv_minimum[2] = {FLT_MAX, FLT_MAX};
    float uv_maximum[2] = {-FLT_MAX, -FLT_MAX};
    float radiance[3];
    int tile_minimum[2];
    int tile_maximum[2];

    for (uint32_t index = 0u; index < 3u; ++index) {
        original[index].position[0] = vertices[index].position_x;
        original[index].position[1] = vertices[index].position_y;
        original[index].position[2] = vertices[index].position_z;
        original[index].texture[0] = vertices[index].texture_u;
        original[index].texture[1] = vertices[index].texture_v;
        original[index].current_emissive_scale =
            vertices[index].secondary_gouraud_irradiance;
        original[index].previous_emissive_scale =
            vertices[index].previous_secondary_gouraud_irradiance;
        for (uint32_t axis = 0u; axis < 2u; ++axis) {
            uv_minimum[axis] = fminf(
                uv_minimum[axis], original[index].texture[axis]);
            uv_maximum[axis] = fmaxf(
                uv_maximum[axis], original[index].texture[axis]);
        }
    }
    tile_minimum[0] = (int)floorf(uv_minimum[0] - info->maximum_u);
    tile_minimum[1] = (int)floorf(uv_minimum[1] - info->maximum_v);
    tile_maximum[0] = (int)floorf(uv_maximum[0] - info->minimum_u);
    tile_maximum[1] = (int)floorf(uv_maximum[1] - info->minimum_v);
    if ((int64_t)tile_maximum[0] - tile_minimum[0] > 4096 ||
        (int64_t)tile_maximum[1] - tile_minimum[1] > 4096) {
        renderer_vulkan_rtx_lights_set_error(
            error, error_size, "Vulkan RTX emissive texture repetition is invalid");
        return 0;
    }
    for (uint32_t axis = 0u; axis < 3u; ++axis) {
        radiance[axis] = info->average_radiance[axis] * emissive_factor;
    }
    for (int tile_y = tile_minimum[1]; tile_y <= tile_maximum[1]; ++tile_y) {
        for (int tile_x = tile_minimum[0]; tile_x <= tile_maximum[0]; ++tile_x) {
            RendererVulkanRtxLightVertex buffers[2][8];
            RendererVulkanRtxLightVertex *input = buffers[0];
            RendererVulkanRtxLightVertex *output = buffers[1];
            uint32_t count = 3u;
            float boundaries[4] = {
                (float)tile_x + info->minimum_u,
                (float)tile_x + info->maximum_u,
                (float)tile_y + info->minimum_v,
                (float)tile_y + info->maximum_v
            };

            memcpy(input, original, sizeof(original));
            for (uint32_t edge = 0u; edge < 4u && count >= 3u; ++edge) {
                uint32_t axis = edge >= 2u ? 1u : 0u;
                int keep_greater = (edge & 1u) == 0u;
                RendererVulkanRtxLightVertex *swap;

                count = renderer_vulkan_rtx_light_clip_edge(
                    input, count, output, axis, boundaries[edge], keep_greater);
                swap = input;
                input = output;
                output = swap;
            }
            for (uint32_t index = 1u; index + 1u < count; ++index) {
                uint64_t identity = renderer_vulkan_rtx_light_hash_word(
                    source_identity, (uint32_t)tile_x);

                identity = renderer_vulkan_rtx_light_hash_word(
                    identity, (uint32_t)tile_y);
                identity = renderer_vulkan_rtx_light_hash_word(
                    identity, index - 1u);
                if (!renderer_vulkan_rtx_light_append(
                        build, &input[0], &input[index], &input[index + 1u],
                        radiance, zone_index, identity, error, error_size)) {
                    return 0;
                }
            }
        }
    }
    return 1;
}

static void renderer_vulkan_rtx_light_store_float(uint32_t *word, float value)
{
    memcpy(word, &value, sizeof(value));
}

void renderer_vulkan_rtx_lights_release(RendererVulkanRtxLightUpload *upload)
{
    if (!upload) return;
    free(upload->words);
    memset(upload, 0, sizeof(*upload));
}

void renderer_vulkan_rtx_light_history_release(
    RendererVulkanRtxLightHistory *history)
{
    if (!history) return;
    free(history->entries);
    memset(history, 0, sizeof(*history));
}

float renderer_vulkan_rtx_light_visibility_factor(
    uint32_t hits, uint32_t misses)
{
    uint64_t total = (uint64_t)hits + misses;
    float factor;

    if (total == 0u) return 1.0f;
    factor = (float)((double)hits / (double)total);
    return fmaxf(factor, 0.1f);
}

int renderer_vulkan_rtx_lights_build(
    const RendererVulkanRtxCpuScene *source_scene,
    const RendererVulkanRtxMaterialGpu *materials,
    const RendererVulkanRtxEmissiveInfo *emissive_info,
    const SceneLighting *lighting,
    RendererVulkanRtxLightHistory *history,
    RendererVulkanRtxLightUpload *out_upload,
    char *error, size_t error_size)
{
    RendererVulkanRtxLightBuild build = {0};
    uint32_t *list_offsets = NULL;
    uint32_t *list_indices = NULL;
    uint32_t list_count = 1u;
    uint32_t pvs_list_count = 0u;
    uint32_t list_index_count = 0u;
    uint32_t max_partition_count = 0u;
    size_t raw_word_count;
    size_t word_count;
    uint32_t *words = NULL;
    int success = 0;

    if (!source_scene || !source_scene->vertices ||
        !source_scene->vertex_identities || !materials || !emissive_info ||
        !history || !out_upload) {
        renderer_vulkan_rtx_lights_set_error(
            error, error_size, "Vulkan RTX light builder input is invalid");
        return 0;
    }
    memset(out_upload, 0, sizeof(*out_upload));
    if (lighting && lighting->zone_count > 0u &&
        lighting->zone_potential_visibility &&
        lighting->zone_potential_visibility_stride > 0u) {
        if (lighting->zone_potential_visibility_stride <
            (lighting->zone_count + 7u) / 8u) {
            renderer_vulkan_rtx_lights_set_error(
                error, error_size,
                "Vulkan RTX source-zone visibility stride is invalid");
            goto done;
        }
        pvs_list_count = lighting->zone_count;
        list_count = pvs_list_count + 1u; /* final list is the global fallback */
    }
    {
        uint64_t layout_signature = renderer_vulkan_rtx_light_layout_signature(
            source_scene, materials, emissive_info, lighting);

        if (history->layout_signature != layout_signature ||
            history->list_count != list_count) {
            renderer_vulkan_rtx_light_history_reset(
                history, layout_signature, list_count);
        }
        if (++history->build_serial == 0u) {
            history->build_serial = 1u;
            for (uint32_t index = 0u; index < history->entry_capacity; ++index)
                history->entries[index].last_seen_serial = 0u;
        }
    }
    build.history = history;
    for (uint32_t base = 0u; base + 2u < source_scene->vertex_count;
         base += 3u) {
        const RendererVulkanRtxVertex *vertices = &source_scene->vertices[base];
        uint32_t layer = vertices[0].material_layer;
        uint64_t source_identity = UINT64_C(1469598103934665603);
        uint32_t encoded_zone =
            (vertices[0].flags & RENDERER_VULKAN_RTX_VERTEX_ZONE_MASK) >>
            RENDERER_VULKAN_RTX_VERTEX_ZONE_SHIFT;
        uint16_t zone_index = encoded_zone > 0u ?
            (uint16_t)(encoded_zone - 1u) : UINT16_MAX;

        if (layer >= RENDERER_VULKAN_RTX_MATERIAL_LAYER_COUNT ||
            (vertices[0].flags & RENDERER_VULKAN_RTX_VERTEX_FLAG_VECTOR_MODEL) != 0u ||
            (materials[layer].flags & RENDERER_VULKAN_RTX_MATERIAL_FLAG_LIGHT) == 0u ||
            !emissive_info[layer].valid) {
            continue;
        }
        source_identity = renderer_vulkan_rtx_light_hash_word(
            source_identity, base / 3u);
        source_identity = renderer_vulkan_rtx_light_hash_word(
            source_identity, layer);
        source_identity = renderer_vulkan_rtx_light_hash_word(
            source_identity, vertices[0].flags);
        for (uint32_t vertex = 0u; vertex < 3u; ++vertex) {
            source_identity = renderer_vulkan_rtx_light_hash_word(
                source_identity, source_scene->vertex_identities[base + vertex]);
        }
        if (!renderer_vulkan_rtx_light_clip_triangle(
                &build, vertices, &emissive_info[layer],
                materials[layer].emissive_factor, zone_index, source_identity,
                error, error_size)) {
            goto done;
        }
    }
    list_offsets = calloc((size_t)list_count + 1u, sizeof(*list_offsets));
    if (!list_offsets) {
        renderer_vulkan_rtx_lights_set_error(
            error, error_size, "Vulkan RTX light-list allocation failed");
        goto done;
    }
    for (uint32_t list = 0u; list < list_count; ++list) {
        uint32_t count = 0u;

        list_offsets[list] = list_index_count;
        for (uint32_t light_index = 0u;
             light_index < build.light_count; ++light_index) {
            uint16_t light_zone = build.lights[light_index].zone_index;
            int include = list >= pvs_list_count;

            if (!include && light_zone < lighting->zone_count) {
                const uint8_t *row = lighting->zone_potential_visibility +
                    (size_t)list *
                        lighting->zone_potential_visibility_stride;
                include = (row[light_zone >> 3u] &
                           (uint8_t)(1u << (light_zone & 7u))) != 0u;
            }
            if (include) ++count;
        }
        if (count > UINT32_MAX - list_index_count) {
            renderer_vulkan_rtx_lights_set_error(
                error, error_size, "Vulkan RTX light-list count overflowed");
            goto done;
        }
        {
            uint32_t partition_count =
                count / RENDERER_VULKAN_RTX_LIGHT_CANDIDATE_COUNT +
                (count % RENDERER_VULKAN_RTX_LIGHT_CANDIDATE_COUNT != 0u);

            if (partition_count > max_partition_count)
                max_partition_count = partition_count;
        }
        list_index_count += count;
    }
    list_offsets[list_count] = list_index_count;
    if (list_index_count != 0u) {
        list_indices = malloc(
            (size_t)list_index_count * sizeof(*list_indices));
        if (!list_indices) {
            renderer_vulkan_rtx_lights_set_error(
                error, error_size, "Vulkan RTX light-index allocation failed");
            goto done;
        }
        for (uint32_t list = 0u; list < list_count; ++list) {
            uint32_t write_index = list_offsets[list];

            for (uint32_t light_index = 0u;
                 light_index < build.light_count; ++light_index) {
                uint16_t light_zone = build.lights[light_index].zone_index;
                int include = list >= pvs_list_count;

                if (!include && light_zone < lighting->zone_count) {
                    const uint8_t *row =
                        lighting->zone_potential_visibility +
                        (size_t)list *
                            lighting->zone_potential_visibility_stride;
                    include = (row[light_zone >> 3u] &
                               (uint8_t)(1u << (light_zone & 7u))) != 0u;
                }
                if (include) list_indices[write_index++] = light_index;
            }
        }
    }
    if ((size_t)build.light_count >
            (SIZE_MAX - RENDERER_VULKAN_RTX_LIGHT_HEADER_WORDS) /
                RENDERER_VULKAN_RTX_LIGHT_WORDS) {
        renderer_vulkan_rtx_lights_set_error(
            error, error_size, "Vulkan RTX packed light list overflowed");
        goto done;
    }
    raw_word_count = RENDERER_VULKAN_RTX_LIGHT_HEADER_WORDS +
        (size_t)build.light_count * RENDERER_VULKAN_RTX_LIGHT_WORDS;
    if ((size_t)list_count + 1u > SIZE_MAX - raw_word_count ||
        (size_t)list_index_count >
            SIZE_MAX - raw_word_count - ((size_t)list_count + 1u)) {
        renderer_vulkan_rtx_lights_set_error(
            error, error_size, "Vulkan RTX packed light list overflowed");
        goto done;
    }
    raw_word_count += (size_t)list_count + 1u + list_index_count;
    word_count = (raw_word_count + 3u) & ~(size_t)3u;
    words = calloc(word_count, sizeof(*words));
    if (!words) {
        renderer_vulkan_rtx_lights_set_error(
            error, error_size, "Vulkan RTX packed light allocation failed");
        goto done;
    }
    words[0] = build.light_count;
    words[1] = list_count;
    /* Header z is the persistent slot stride used by Q2RTX light statistics.
     * CPU callers retain list_index_count in RendererVulkanRtxLightUpload. */
    words[2] = history->next_slot;
    words[3] = pvs_list_count;
    words[4] = max_partition_count;
    for (uint32_t index = 0u; index < build.light_count; ++index) {
        const RendererVulkanRtxLight *light = &build.lights[index];
        size_t base = RENDERER_VULKAN_RTX_LIGHT_HEADER_WORDS +
            (size_t)index * RENDERER_VULKAN_RTX_LIGHT_WORDS;

        for (uint32_t vertex = 0u; vertex < 3u; ++vertex) {
            for (uint32_t axis = 0u; axis < 3u; ++axis) {
                renderer_vulkan_rtx_light_store_float(
                    &words[base + vertex * 4u + axis],
                    light->position[vertex][axis]);
            }
        }
        renderer_vulkan_rtx_light_store_float(
            &words[base + 3u], light->importance_radiance);
        words[base + 7u] = light->stats_slot;
        for (uint32_t axis = 0u; axis < 3u; ++axis) {
            renderer_vulkan_rtx_light_store_float(
                &words[base + 12u + axis], light->radiance[axis]);
        }
        renderer_vulkan_rtx_light_store_float(
            &words[base + 15u], light->source_change);
    }
    {
        size_t list_base = RENDERER_VULKAN_RTX_LIGHT_HEADER_WORDS +
            (size_t)build.light_count * RENDERER_VULKAN_RTX_LIGHT_WORDS;

        memcpy(words + list_base, list_offsets,
               ((size_t)list_count + 1u) * sizeof(*list_offsets));
        if (list_index_count != 0u) {
            memcpy(words + list_base + list_count + 1u, list_indices,
                   (size_t)list_index_count * sizeof(*list_indices));
        }
    }
    out_upload->words = words;
    out_upload->word_count = word_count;
    out_upload->light_count = build.light_count;
    out_upload->list_count = list_count;
    out_upload->list_index_count = list_index_count;
    out_upload->stats_slot_count = history->next_slot;
    out_upload->max_partition_count = max_partition_count;
    out_upload->identity_generation = history->generation;
    words = NULL;
    success = 1;

done:
    free(words);
    free(list_indices);
    free(list_offsets);
    free(build.lights);
    return success;
}
