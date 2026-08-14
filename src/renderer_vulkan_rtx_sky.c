#include "renderer_vulkan_rtx_sky.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SKY_WIDTH = 648, SKY_HEIGHT = 240 };

static void sky_error(char *error, size_t error_size, const char *message)
{
    if (error && error_size > 0u) {
        (void)snprintf(error, error_size, "%s", message);
    }
}

static uint64_t sky_hash(const uint8_t *bytes, size_t byte_count,
                         uint64_t hash)
{
    for (size_t index = 0u; index < byte_count; ++index) {
        hash ^= bytes[index];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

static int sky_upload(RendererVulkanContext *context,
                      RendererVulkanRtxSky *sky, const uint8_t *pixels,
                      uint32_t width, uint32_t height,
                      char *error, size_t error_size)
{
    RendererVulkanBuffer staging = {0};
    VkImageMemoryBarrier barrier = {
        VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER
    };
    VkBufferImageCopy copy = {0};
    size_t byte_count = (size_t)width * height * 4u;
    int success = 0;

    renderer_vulkan_image_destroy(context, &sky->backdrop);
    if (!renderer_vulkan_image_create(
            context, width, height, 1u, VK_FORMAT_R8G8B8A8_SRGB,
            VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            VK_IMAGE_VIEW_TYPE_2D, &sky->backdrop, error, error_size) ||
        !renderer_vulkan_buffer_create(
            context, byte_count, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            &staging, error, error_size) ||
        !renderer_vulkan_buffer_write(
            context, &staging, pixels, byte_count, error, error_size) ||
        !renderer_vulkan_begin_build_commands(context, error, error_size)) {
        goto done;
    }
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = sky->backdrop.handle;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.levelCount = 1u;
    barrier.subresourceRange.layerCount = 1u;
    vkCmdPipelineBarrier(
        context->build_command_buffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT, 0u, 0u, NULL, 0u, NULL,
        1u, &barrier);
    copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copy.imageSubresource.layerCount = 1u;
    copy.imageExtent.width = width;
    copy.imageExtent.height = height;
    copy.imageExtent.depth = 1u;
    vkCmdCopyBufferToImage(
        context->build_command_buffer, staging.handle, sky->backdrop.handle,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1u, &copy);
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier(
        context->build_command_buffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0u,
        0u, NULL, 0u, NULL, 1u, &barrier);
    if (!renderer_vulkan_submit_build_commands(context, error, error_size)) {
        goto done;
    }
    sky->backdrop.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    success = 1;

done:
    renderer_vulkan_buffer_destroy(context, &staging);
    if (!success) renderer_vulkan_image_destroy(context, &sky->backdrop);
    return success;
}

int renderer_vulkan_rtx_sky_create(
    RendererVulkanContext *context, RendererVulkanRtxSky *sky,
    char *error, size_t error_size)
{
    VkSamplerCreateInfo sampler_info = {
        VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO
    };
    uint8_t black[4] = {0u, 0u, 0u, UINT8_MAX};
    VkResult result;

    if (!context || !sky) {
        sky_error(error, error_size, "Vulkan RTX sky creation is invalid");
        return 0;
    }
    memset(sky, 0, sizeof(*sky));
    sampler_info.magFilter = VK_FILTER_NEAREST;
    sampler_info.minFilter = VK_FILTER_NEAREST;
    sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    result = vkCreateSampler(context->device, &sampler_info, NULL,
                             &sky->sampler);
    if (result != VK_SUCCESS ||
        !sky_upload(context, sky, black, 1u, 1u, error, error_size)) {
        if (result != VK_SUCCESS) {
            sky_error(error, error_size, "Vulkan RTX sky sampler creation failed");
        }
        renderer_vulkan_rtx_sky_destroy(context, sky);
        return 0;
    }
    return 1;
}

int renderer_vulkan_rtx_sky_sync(
    RendererVulkanContext *context, RendererVulkanRtxSky *sky,
    const SceneFrame *frame, char *error, size_t error_size)
{
    const SceneEnvironment *environment = NULL;
    uint8_t *pixels;
    uint64_t signature = UINT64_C(1469598103934665603);

    if (!context || !sky || !frame) {
        sky_error(error, error_size, "Vulkan RTX sky frame is invalid");
        return 0;
    }
    for (size_t index = 0u; index < frame->count; ++index) {
        if (frame->commands[index].type == SCENE_COMMAND_ENVIRONMENT) {
            environment = &frame->commands[index].data.environment;
            break;
        }
    }
    sky->enabled = environment && environment->sky_enabled != 0u;
    if (!sky->enabled) return 1;
    if (!environment->backdrop_bytes ||
        environment->backdrop_byte_count != (size_t)SKY_WIDTH * SKY_HEIGHT ||
        !environment->source_display_palette_bytes ||
        environment->source_display_palette_byte_count < 256u * 6u) {
        sky_error(error, error_size,
                  "Vulkan RTX source sky backdrop is malformed");
        return 0;
    }
    signature = sky_hash(environment->backdrop_bytes,
                         environment->backdrop_byte_count, signature);
    signature = sky_hash(environment->source_display_palette_bytes,
                         environment->source_display_palette_byte_count,
                         signature);
    if (signature == sky->signature) return 1;
    pixels = malloc((size_t)SKY_WIDTH * SKY_HEIGHT * 4u);
    if (!pixels) {
        sky_error(error, error_size, "Vulkan RTX sky conversion failed");
        return 0;
    }
    for (uint32_t y = 0u; y < SKY_HEIGHT; ++y) {
        for (uint32_t x = 0u; x < SKY_WIDTH; ++x) {
            uint8_t colour = environment->backdrop_bytes[
                (size_t)x * SKY_HEIGHT + y];
            size_t palette = (size_t)colour * 6u;
            size_t output = ((size_t)y * SKY_WIDTH + x) * 4u;

            pixels[output] =
                environment->source_display_palette_bytes[palette + 1u];
            pixels[output + 1u] =
                environment->source_display_palette_bytes[palette + 3u];
            pixels[output + 2u] =
                environment->source_display_palette_bytes[palette + 5u];
            pixels[output + 3u] = UINT8_MAX;
        }
    }
    if (!sky_upload(context, sky, pixels, SKY_WIDTH, SKY_HEIGHT,
                    error, error_size)) {
        free(pixels);
        return 0;
    }
    free(pixels);
    sky->signature = signature;
    return 1;
}

void renderer_vulkan_rtx_sky_destroy(
    RendererVulkanContext *context, RendererVulkanRtxSky *sky)
{
    if (!sky) return;
    if (context && context->device != VK_NULL_HANDLE) {
        if (sky->sampler != VK_NULL_HANDLE) {
            vkDestroySampler(context->device, sky->sampler, NULL);
        }
        renderer_vulkan_image_destroy(context, &sky->backdrop);
    }
    memset(sky, 0, sizeof(*sky));
}
