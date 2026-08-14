#ifndef AB3D2_RENDERER_VULKAN_RTX_TARGETS_H
#define AB3D2_RENDERER_VULKAN_RTX_TARGETS_H

#include "renderer_vulkan_rtx_context.h"

typedef enum {
    RENDERER_VULKAN_RTX_TARGET_ALBEDO = 0,
    RENDERER_VULKAN_RTX_TARGET_NORMAL_ROUGHNESS,
    RENDERER_VULKAN_RTX_TARGET_POSITION_DEPTH,
    RENDERER_VULKAN_RTX_TARGET_PROPERTIES,
    RENDERER_VULKAN_RTX_TARGET_MOTION,
    RENDERER_VULKAN_RTX_TARGET_DIRECT,
    RENDERER_VULKAN_RTX_TARGET_INDIRECT,
    RENDERER_VULKAN_RTX_TARGET_SPECULAR,
    RENDERER_VULKAN_RTX_TARGET_HISTORY_DIRECT,
    RENDERER_VULKAN_RTX_TARGET_HISTORY_INDIRECT,
    RENDERER_VULKAN_RTX_TARGET_HISTORY_SPECULAR,
    RENDERER_VULKAN_RTX_TARGET_HISTORY_MOMENTS,
    RENDERER_VULKAN_RTX_TARGET_FILTERED_DIRECT,
    RENDERER_VULKAN_RTX_TARGET_FILTERED_INDIRECT,
    RENDERER_VULKAN_RTX_TARGET_FILTERED_SPECULAR,
    RENDERER_VULKAN_RTX_TARGET_CURRENT_MOMENTS,
    RENDERER_VULKAN_RTX_TARGET_COUNT
} RendererVulkanRtxTargetIndex;

typedef struct {
    RendererVulkanImage render[RENDERER_VULKAN_RTX_TARGET_COUNT];
    RendererVulkanImage taa_history[2];
    VkExtent2D render_extent;
    VkExtent2D output_extent;
} RendererVulkanRtxTargets;

int renderer_vulkan_rtx_targets_ensure(
    RendererVulkanContext *context, RendererVulkanRtxTargets *targets,
    VkExtent2D render_extent, VkExtent2D output_extent,
    char *error, size_t error_size);
void renderer_vulkan_rtx_targets_destroy(
    RendererVulkanContext *context, RendererVulkanRtxTargets *targets);

#endif
