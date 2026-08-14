#ifndef AB3D2_RENDERER_VULKAN_RTX_LIGHTS_H
#define AB3D2_RENDERER_VULKAN_RTX_LIGHTS_H

#include <stddef.h>
#include <stdint.h>

#include "renderer_vulkan_rtx_materials.h"
#include "renderer_vulkan_rtx_scene.h"

enum {
    RENDERER_VULKAN_RTX_LIGHT_HEADER_WORDS = 8,
    RENDERER_VULKAN_RTX_LIGHT_WORDS = 16,
    RENDERER_VULKAN_RTX_LIGHT_CANDIDATE_COUNT = 16
};

typedef struct {
    uint32_t *words;
    size_t word_count;
    uint32_t light_count;
    uint32_t list_count;
    uint32_t list_index_count;
    uint32_t stats_slot_count;
    uint32_t max_partition_count;
    uint64_t identity_generation;
} RendererVulkanRtxLightUpload;

typedef struct RendererVulkanRtxLightIdentityEntry
    RendererVulkanRtxLightIdentityEntry;

typedef struct {
    RendererVulkanRtxLightIdentityEntry *entries;
    uint32_t entry_count;
    uint32_t entry_capacity;
    uint32_t next_slot;
    uint32_t list_count;
    uint64_t layout_signature;
    uint64_t generation;
    uint64_t build_serial;
} RendererVulkanRtxLightHistory;

/*
 * Builds Q2RTX-style emissive polygons from the strict (1x) world mesh, then
 * packs one Q2RTX-style candidate list per authored PVST viewer zone plus a
 * global fallback list. Render tessellation must not multiply the physical
 * light count.
 */
int renderer_vulkan_rtx_lights_build(
    const RendererVulkanRtxCpuScene *source_scene,
    const RendererVulkanRtxMaterialGpu *materials,
    const RendererVulkanRtxEmissiveInfo *emissive_info,
    const SceneLighting *lighting,
    RendererVulkanRtxLightHistory *history,
    RendererVulkanRtxLightUpload *out_upload,
    char *error, size_t error_size);

void renderer_vulkan_rtx_lights_release(
    RendererVulkanRtxLightUpload *upload);

void renderer_vulkan_rtx_light_history_release(
    RendererVulkanRtxLightHistory *history);

/* Q2RTX light_lists.h visibility prior: unseen candidates retain full mass;
 * observed candidates use hit/(hit+miss), with a 0.1 floor so the estimator
 * remains able to discover visibility changes. */
float renderer_vulkan_rtx_light_visibility_factor(
    uint32_t hits, uint32_t misses);

#endif
