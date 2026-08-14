#include "renderer_vulkan_rtx_targets.h"

#include <string.h>

static VkFormat renderer_vulkan_rtx_target_format(uint32_t index)
{
    return index == RENDERER_VULKAN_RTX_TARGET_POSITION_DEPTH ?
        VK_FORMAT_R32G32B32A32_SFLOAT : VK_FORMAT_R16G16B16A16_SFLOAT;
}

void renderer_vulkan_rtx_targets_destroy(
    RendererVulkanContext *context, RendererVulkanRtxTargets *targets)
{
    if (!targets) {
        return;
    }
    for (uint32_t index = 0u;
         index < RENDERER_VULKAN_RTX_TARGET_COUNT; ++index) {
        renderer_vulkan_image_destroy(context, &targets->render[index]);
    }
    renderer_vulkan_image_destroy(context, &targets->taa_history[0]);
    renderer_vulkan_image_destroy(context, &targets->taa_history[1]);
    memset(targets, 0, sizeof(*targets));
}

int renderer_vulkan_rtx_targets_ensure(
    RendererVulkanContext *context, RendererVulkanRtxTargets *targets,
    VkExtent2D render_extent, VkExtent2D output_extent,
    char *error, size_t error_size)
{
    if (!context || !targets || render_extent.width == 0u ||
        render_extent.height == 0u || output_extent.width == 0u ||
        output_extent.height == 0u) {
        return 0;
    }
    if (targets->render[0].handle != VK_NULL_HANDLE &&
        targets->render_extent.width == render_extent.width &&
        targets->render_extent.height == render_extent.height &&
        targets->output_extent.width == output_extent.width &&
        targets->output_extent.height == output_extent.height) {
        return 1;
    }
    renderer_vulkan_rtx_targets_destroy(context, targets);
    for (uint32_t index = 0u;
         index < RENDERER_VULKAN_RTX_TARGET_COUNT; ++index) {
        if (!renderer_vulkan_image_create(
                context, render_extent.width, render_extent.height, 1u,
                renderer_vulkan_rtx_target_format(index),
                VK_IMAGE_USAGE_STORAGE_BIT, VK_IMAGE_VIEW_TYPE_2D,
                &targets->render[index], error, error_size)) {
            renderer_vulkan_rtx_targets_destroy(context, targets);
            return 0;
        }
    }
    for (uint32_t index = 0u; index < 2u; ++index) {
        if (!renderer_vulkan_image_create(
                context, output_extent.width, output_extent.height, 1u,
                VK_FORMAT_R16G16B16A16_SFLOAT,
                VK_IMAGE_USAGE_STORAGE_BIT, VK_IMAGE_VIEW_TYPE_2D,
                &targets->taa_history[index], error, error_size)) {
            renderer_vulkan_rtx_targets_destroy(context, targets);
            return 0;
        }
    }
    targets->render_extent = render_extent;
    targets->output_extent = output_extent;
    return 1;
}
