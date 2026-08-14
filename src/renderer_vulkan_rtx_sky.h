#ifndef AB3D2_RENDERER_VULKAN_RTX_SKY_H
#define AB3D2_RENDERER_VULKAN_RTX_SKY_H

#include "renderer_vulkan_rtx_context.h"
#include "scene_frame.h"

typedef struct {
    RendererVulkanImage backdrop;
    VkSampler sampler;
    uint64_t signature;
    uint8_t enabled;
} RendererVulkanRtxSky;

int renderer_vulkan_rtx_sky_create(
    RendererVulkanContext *context, RendererVulkanRtxSky *sky,
    char *error, size_t error_size);
int renderer_vulkan_rtx_sky_sync(
    RendererVulkanContext *context, RendererVulkanRtxSky *sky,
    const SceneFrame *frame, char *error, size_t error_size);
void renderer_vulkan_rtx_sky_destroy(
    RendererVulkanContext *context, RendererVulkanRtxSky *sky);

#endif
