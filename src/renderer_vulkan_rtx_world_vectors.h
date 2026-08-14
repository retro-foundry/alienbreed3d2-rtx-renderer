#ifndef AB3D2_RENDERER_VULKAN_RTX_WORLD_VECTORS_H
#define AB3D2_RENDERER_VULKAN_RTX_WORLD_VECTORS_H

#include <stddef.h>

#include "render_view.h"
#include "renderer_vulkan_rtx_context.h"
#include "renderer_vulkan_rtx_scene.h"
#include "scene_frame.h"

typedef struct {
    RendererVulkanImage atlas;
    VkSampler sampler;
    RendererVulkanRtxCpuScene cpu;
    uint32_t atlas_size;
    uint64_t atlas_signature;
} RendererVulkanRtxWorldVectors;

int renderer_vulkan_rtx_world_vectors_create(
    RendererVulkanContext *context, RendererVulkanRtxWorldVectors *vectors,
    char *error, size_t error_size);
int renderer_vulkan_rtx_world_vectors_prepare(
    RendererVulkanContext *context, RendererVulkanRtxWorldVectors *vectors,
    const SceneFrame *frame, const SceneCamera *camera, const RenderView *view,
    float drawable_aspect, char *error, size_t error_size);
void renderer_vulkan_rtx_world_vectors_destroy(
    RendererVulkanContext *context, RendererVulkanRtxWorldVectors *vectors);

#endif
