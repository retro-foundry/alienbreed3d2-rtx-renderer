#ifndef AB3D2_RENDERER_VULKAN_RTX_LIGHTS_H
#define AB3D2_RENDERER_VULKAN_RTX_LIGHTS_H

#include <stddef.h>
#include <stdint.h>

#include "renderer_vulkan_rtx_materials.h"
#include "renderer_vulkan_rtx_scene.h"

enum {
    RENDERER_VULKAN_RTX_LIGHT_HEADER_WORDS = 4,
    RENDERER_VULKAN_RTX_LIGHT_WORDS = 16
};

typedef struct {
    uint32_t *words;
    size_t word_count;
    uint32_t light_count;
    uint32_t list_count;
    uint32_t list_index_count;
} RendererVulkanRtxLightUpload;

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
    RendererVulkanRtxLightUpload *out_upload,
    char *error, size_t error_size);

void renderer_vulkan_rtx_lights_release(
    RendererVulkanRtxLightUpload *upload);

#endif
