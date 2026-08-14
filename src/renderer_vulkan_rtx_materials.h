#ifndef AB3D2_RENDERER_VULKAN_RTX_MATERIALS_H
#define AB3D2_RENDERER_VULKAN_RTX_MATERIALS_H

#include <stddef.h>
#include <stdint.h>

#include "renderer_vulkan_rtx_context.h"
#include "scene_frame.h"

enum {
    /* Q2 conversion's widest 4x PBR override is gieger: 642 * 4. */
    RENDERER_VULKAN_RTX_MATERIAL_TEXTURE_WIDTH = 2568,
    RENDERER_VULKAN_RTX_MATERIAL_TEXTURE_HEIGHT = 512,
    RENDERER_VULKAN_RTX_MATERIAL_LAYER_COUNT = 37
};

enum {
    RENDERER_VULKAN_RTX_MATERIAL_FLAG_PBR = UINT32_C(1) << 0,
    RENDERER_VULKAN_RTX_MATERIAL_FLAG_LIGHT = UINT32_C(1) << 1
};

/* std430-compatible Q2RTX material factors, indexed by native material layer. */
typedef struct {
    float base_factor;
    float specular_factor;
    float normal_scale;
    float emissive_factor;
    float texture_width;
    float texture_height;
    uint32_t flags;
    uint32_t reserved;
} RendererVulkanRtxMaterialGpu;

/*
 * CPU copy of Q2RTX textures.c:vkpt_extract_emissive_texture_info.  Light
 * geometry is clipped to this normalized texture rectangle and carries the
 * rectangle-average scene-linear radiance.  Direct-light sampling therefore
 * never turns a complete wall into a light and then lands on a black texel.
 */
typedef struct {
    float minimum_u;
    float minimum_v;
    float maximum_u;
    float maximum_v;
    float average_radiance[3];
    uint8_t valid;
} RendererVulkanRtxEmissiveInfo;

typedef struct {
    RendererVulkanImage base;
    RendererVulkanImage normal;
    RendererVulkanImage emissive;
    RendererVulkanImage blue_noise;
    RendererVulkanBuffer factors;
    RendererVulkanRtxMaterialGpu factor_values[
        RENDERER_VULKAN_RTX_MATERIAL_LAYER_COUNT];
    RendererVulkanRtxEmissiveInfo emissive_info[
        RENDERER_VULKAN_RTX_MATERIAL_LAYER_COUNT];
    VkSampler sampler;
    uint64_t scene_signature;
    uint8_t initialized;
} RendererVulkanRtxMaterials;

void renderer_vulkan_rtx_extract_emissive_info(
    const uint8_t *rgba, uint32_t width, uint32_t height,
    RendererVulkanRtxEmissiveInfo *out_info);

int renderer_vulkan_rtx_material_layer(const SceneMaterial *material,
                                       const SceneGeometry *geometry,
                                       uint32_t *out_layer,
                                       char *error, size_t error_size);

int renderer_vulkan_rtx_materials_sync(RendererVulkanContext *context,
                                       RendererVulkanRtxMaterials *materials,
                                       const SceneFrame *frame,
                                       char *error, size_t error_size);
void renderer_vulkan_rtx_materials_destroy(
    RendererVulkanContext *context, RendererVulkanRtxMaterials *materials);

#endif
