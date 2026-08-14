#ifndef AB3D2_RENDERER_VULKAN_RTX_SCENE_H
#define AB3D2_RENDERER_VULKAN_RTX_SCENE_H

#include <stddef.h>
#include <stdint.h>

#include "renderer_vulkan_rtx_context.h"
#include "scene_frame.h"

typedef struct {
    float position_x;
    float position_y;
    float position_z;
    /* Normalized authored response; calibrated only when used as irradiance. */
    float secondary_gouraud_irradiance;
    float texture_u;
    float texture_v;
    uint32_t material_layer;
    uint32_t flags;
    /* Renderer-owned previous presentation position for Q2RTX reprojection. */
    float previous_position_x;
    float previous_position_y;
    float previous_position_z;
    /* Prior presentation Gouraud value for authored-light temporal antilag. */
    float previous_secondary_gouraud_irradiance;
} RendererVulkanRtxVertex;

enum {
    RENDERER_VULKAN_RTX_VERTEX_ZONE_SHIFT = 8,
    RENDERER_VULKAN_RTX_VERTEX_ZONE_MASK = UINT32_C(0x0001ff00),
    RENDERER_VULKAN_RTX_VERTEX_FLAG_VECTOR_MODEL = UINT32_C(1) << 31,
    RENDERER_VULKAN_RTX_VERTEX_FLAG_ADDITIVE = UINT32_C(1) << 30
};

typedef struct {
    RendererVulkanRtxVertex *vertices;
    uint32_t vertex_count;
    /* CPU-only stable source-instance identities; never uploaded to shaders. */
    uint32_t *vertex_identities;
} RendererVulkanRtxCpuScene;

typedef struct {
    VkAccelerationStructureKHR handle;
    RendererVulkanBuffer storage;
} RendererVulkanRtxAccelerationStructure;

typedef struct {
    RendererVulkanRtxCpuScene cpu;
    RendererVulkanBuffer vertices;
    RendererVulkanBuffer instances;
    RendererVulkanBuffer scratch;
    /* Immutable world and mutable world/vector geometry are separate BLASes. */
    RendererVulkanRtxAccelerationStructure bottom_level[2];
    RendererVulkanRtxAccelerationStructure top_level;
    uint64_t geometry_signature[2];
    uint32_t static_vertex_count;
    /* Full renderer vertex-state signature. */
    uint64_t shading_signature;
    uint8_t temporal_history_compatible;
} RendererVulkanRtxScene;

int renderer_vulkan_rtx_flatten_world(const SceneFrame *frame,
                                      uint8_t tessellation_factor,
                                      RendererVulkanRtxCpuScene *out_scene,
                                      char *error, size_t error_size);
void renderer_vulkan_rtx_cpu_scene_destroy(RendererVulkanRtxCpuScene *scene);
int renderer_vulkan_rtx_cpu_scene_link_previous(
    RendererVulkanRtxCpuScene *current,
    const RendererVulkanRtxCpuScene *previous);

int renderer_vulkan_rtx_scene_build(RendererVulkanContext *context,
                                    RendererVulkanRtxScene *scene,
                                    const SceneFrame *frame,
                                    const RendererVulkanRtxCpuScene *additional,
                                    uint8_t tessellation_factor,
                                    char *error, size_t error_size);
void renderer_vulkan_rtx_scene_destroy(RendererVulkanContext *context,
                                       RendererVulkanRtxScene *scene);

#endif
