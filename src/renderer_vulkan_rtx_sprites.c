#include "renderer_vulkan_rtx_sprites.h"

#include "source_bitmap_sprite.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    RENDERER_VULKAN_RTX_SPRITE_ATLAS_MINIMUM = 256,
    RENDERER_VULKAN_RTX_SPRITE_ATLAS_MAXIMUM = 4096,
    RENDERER_VULKAN_RTX_SPRITE_ATLAS_PADDING = 1
};

typedef struct {
    const SceneSprite *sprite;
    SourceBitmapSpriteImage image;
    uint32_t atlas_x;
    uint32_t atlas_y;
} RendererVulkanRtxDecodedSprite;

static const float renderer_vulkan_rtx_sprite_pi = 3.14159265358979323846f;
static const float renderer_vulkan_rtx_sprite_y_unit = 1.0f / 128.0f;
static const float renderer_vulkan_rtx_sprite_contact_epsilon = 16.0f;

static uint64_t renderer_vulkan_rtx_sprites_hash(const uint8_t *bytes,
                                                 size_t byte_count)
{
    uint64_t hash = UINT64_C(1469598103934665603);
    for (size_t index = 0u; index < byte_count; ++index) {
        hash ^= bytes[index];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

static void renderer_vulkan_rtx_sprites_set_error(
    char *error, size_t error_size, const char *message)
{
    if (error && error_size > 0u) {
        (void)snprintf(error, error_size, "%s", message);
    }
}

static void renderer_vulkan_rtx_sprites_set_result_error(
    char *error, size_t error_size, const char *operation, VkResult result)
{
    if (error && error_size > 0u) {
        (void)snprintf(error, error_size, "%s failed with VkResult %d",
                       operation, (int)result);
    }
}

static int renderer_vulkan_rtx_sprites_pack(
    RendererVulkanRtxDecodedSprite *decoded, size_t count,
    uint32_t atlas_size)
{
    uint32_t x = RENDERER_VULKAN_RTX_SPRITE_ATLAS_PADDING;
    uint32_t y = RENDERER_VULKAN_RTX_SPRITE_ATLAS_PADDING;
    uint32_t row_height = 0u;

    for (size_t index = 0u; index < count; ++index) {
        uint32_t width = decoded[index].image.width;
        uint32_t height = decoded[index].image.height;

        if (width + RENDERER_VULKAN_RTX_SPRITE_ATLAS_PADDING * 2u > atlas_size ||
            height + RENDERER_VULKAN_RTX_SPRITE_ATLAS_PADDING * 2u > atlas_size) {
            return 0;
        }
        if (x + width + RENDERER_VULKAN_RTX_SPRITE_ATLAS_PADDING > atlas_size) {
            x = RENDERER_VULKAN_RTX_SPRITE_ATLAS_PADDING;
            y += row_height + RENDERER_VULKAN_RTX_SPRITE_ATLAS_PADDING;
            row_height = 0u;
        }
        if (y + height + RENDERER_VULKAN_RTX_SPRITE_ATLAS_PADDING > atlas_size) {
            return 0;
        }
        decoded[index].atlas_x = x;
        decoded[index].atlas_y = y;
        x += width + RENDERER_VULKAN_RTX_SPRITE_ATLAS_PADDING;
        if (height > row_height) row_height = height;
    }
    return 1;
}

static void renderer_vulkan_rtx_sprites_release_decoded(
    RendererVulkanRtxDecodedSprite *decoded, size_t count)
{
    if (!decoded) return;
    for (size_t index = 0u; index < count; ++index) {
        source_bitmap_sprite_image_destroy(&decoded[index].image);
    }
    free(decoded);
}

static int renderer_vulkan_rtx_sprites_upload_atlas(
    RendererVulkanContext *context, RendererVulkanRtxSprites *sprites,
    const uint8_t *pixels, uint32_t atlas_size,
    char *error, size_t error_size)
{
    RendererVulkanBuffer staging = {0};
    VkDeviceSize byte_count = (VkDeviceSize)atlas_size * atlas_size * 4u;
    VkImageMemoryBarrier to_transfer = {
        VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER
    };
    VkImageMemoryBarrier to_shader = {
        VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER
    };
    VkBufferImageCopy copy = {0};
    int success = 0;

    renderer_vulkan_image_destroy(context, &sprites->atlas);
    if (!renderer_vulkan_image_create(
            context, atlas_size, atlas_size, 1u, VK_FORMAT_R8G8B8A8_SRGB,
            VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            VK_IMAGE_VIEW_TYPE_2D, &sprites->atlas, error, error_size) ||
        !renderer_vulkan_buffer_create(
            context, byte_count, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            &staging, error, error_size) ||
        !renderer_vulkan_buffer_write(
            context, &staging, pixels, (size_t)byte_count,
            error, error_size) ||
        !renderer_vulkan_begin_build_commands(context, error, error_size)) {
        goto done;
    }
    to_transfer.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    to_transfer.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    to_transfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    to_transfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_transfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_transfer.image = sprites->atlas.handle;
    to_transfer.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    to_transfer.subresourceRange.levelCount = 1u;
    to_transfer.subresourceRange.layerCount = 1u;
    vkCmdPipelineBarrier(
        context->build_command_buffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT, 0u, 0u, NULL, 0u, NULL,
        1u, &to_transfer);
    copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copy.imageSubresource.layerCount = 1u;
    copy.imageExtent.width = atlas_size;
    copy.imageExtent.height = atlas_size;
    copy.imageExtent.depth = 1u;
    vkCmdCopyBufferToImage(
        context->build_command_buffer, staging.handle, sprites->atlas.handle,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1u, &copy);
    to_shader = to_transfer;
    to_shader.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    to_shader.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    to_shader.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    to_shader.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier(
        context->build_command_buffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR, 0u,
        0u, NULL, 0u, NULL, 1u, &to_shader);
    if (!renderer_vulkan_submit_build_commands(context, error, error_size)) {
        goto done;
    }
    sprites->atlas.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    sprites->atlas_size = atlas_size;
    success = 1;

done:
    renderer_vulkan_buffer_destroy(context, &staging);
    if (!success) renderer_vulkan_image_destroy(context, &sprites->atlas);
    return success;
}

int renderer_vulkan_rtx_sprites_create(RendererVulkanContext *context,
                                       RendererVulkanRtxSprites *sprites,
                                       char *error, size_t error_size)
{
    VkSamplerCreateInfo sampler_info = {
        VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO
    };
    uint8_t transparent[4] = {0u, 0u, 0u, 0u};
    VkResult result;

    if (!context || !sprites) {
        renderer_vulkan_rtx_sprites_set_error(
            error, error_size, "Vulkan RTX sprite creation is invalid");
        return 0;
    }
    memset(sprites, 0, sizeof(*sprites));
    sampler_info.magFilter = VK_FILTER_NEAREST;
    sampler_info.minFilter = VK_FILTER_NEAREST;
    sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    result = vkCreateSampler(context->device, &sampler_info, NULL,
                             &sprites->sampler);
    if (result != VK_SUCCESS) {
        renderer_vulkan_rtx_sprites_set_result_error(
            error, error_size, "vkCreateSampler(RTX sprites)", result);
        return 0;
    }
    if (!renderer_vulkan_buffer_create(
            context, sizeof(RendererVulkanRtxSpriteRecord),
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            &sprites->records, error, error_size) ||
        !renderer_vulkan_rtx_sprites_upload_atlas(
            context, sprites, transparent, 1u, error, error_size)) {
        renderer_vulkan_rtx_sprites_destroy(context, sprites);
        return 0;
    }
    sprites->record_capacity = 1u;
    return 1;
}

void renderer_vulkan_rtx_sprites_destroy(RendererVulkanContext *context,
                                         RendererVulkanRtxSprites *sprites)
{
    if (!sprites) return;
    if (context && context->device != VK_NULL_HANDLE) {
        renderer_vulkan_buffer_destroy(context, &sprites->records);
        if (sprites->sampler != VK_NULL_HANDLE) {
            vkDestroySampler(context->device, sprites->sampler, NULL);
        }
        renderer_vulkan_image_destroy(context, &sprites->atlas);
    }
    memset(sprites, 0, sizeof(*sprites));
}

static void renderer_vulkan_rtx_sprite_record(
    const SceneSprite *sprite, const SceneCamera *camera,
    const RendererVulkanRtxDecodedSprite *decoded, uint32_t atlas_size,
    RendererVulkanRtxSpriteRecord *record)
{
    float yaw = (float)camera->yaw *
        (2.0f * renderer_vulkan_rtx_sprite_pi / 8192.0f);
    float right_x = cosf(yaw);
    float right_z = -sinf(yaw);
    float center_x = (float)(int16_t)(uint16_t)sprite->position.x;
    float center_y = -(float)sprite->position.y *
        renderer_vulkan_rtx_sprite_y_unit;
    float center_z = (float)(int16_t)(uint16_t)sprite->position.z;
    float half_height = (float)sprite->source_height;
    float full_top_y;
    float full_bottom_y;

    center_x += right_x * (float)sprite->source_aux_offset_x;
    center_z += right_z * (float)sprite->source_aux_offset_x;
    center_y -= (float)sprite->source_aux_offset_y;
    if ((sprite->flags & SCENE_SPRITE_FLAG_PROJECTILE_CONTACT) != 0u) {
        center_x -= sinf(yaw) * renderer_vulkan_rtx_sprite_contact_epsilon;
        center_z -= cosf(yaw) * renderer_vulkan_rtx_sprite_contact_epsilon;
    }
    if (sprite->surface_attachment == SCENE_SPRITE_SURFACE_FLOOR) {
        full_bottom_y = -(float)sprite->source_clip_bottom_y *
            renderer_vulkan_rtx_sprite_y_unit;
        full_top_y = full_bottom_y + half_height * 2.0f;
    } else if (sprite->surface_attachment == SCENE_SPRITE_SURFACE_CEILING) {
        full_top_y = -(float)sprite->source_clip_top_y *
            renderer_vulkan_rtx_sprite_y_unit;
        full_bottom_y = full_top_y - half_height * 2.0f;
    } else {
        full_top_y = center_y + half_height;
        full_bottom_y = center_y - half_height;
    }
    record->center_x = center_x;
    record->center_y = center_y;
    record->center_z = center_z;
    record->half_width = (float)sprite->source_width;
    record->right_x = right_x;
    record->right_y = 0.0f;
    record->right_z = right_z;
    record->full_top_y = full_top_y;
    record->full_bottom_y = full_bottom_y;
    record->clip_top_y = -(float)sprite->source_clip_top_y *
        renderer_vulkan_rtx_sprite_y_unit;
    record->clip_bottom_y = -(float)sprite->source_clip_bottom_y *
        renderer_vulkan_rtx_sprite_y_unit;
    record->opacity = sprite->source == SCENE_SPRITE_SOURCE_GLARE_BITMAP ?
        0.8f : 1.0f;
    record->u0 = decoded->atlas_x / (float)atlas_size;
    record->v0 = decoded->atlas_y / (float)atlas_size;
    record->u1 = (decoded->atlas_x + decoded->image.width) /
        (float)atlas_size;
    record->v1 = (decoded->atlas_y + decoded->image.height) /
        (float)atlas_size;
    if ((sprite->flags & SCENE_SPRITE_FLAG_FLIP_HORIZONTAL) != 0u) {
        float swap = record->u0;
        record->u0 = record->u1;
        record->u1 = swap;
    }
    record->flags = decoded->image.additive ?
        RENDERER_VULKAN_RTX_SPRITE_FLAG_ADDITIVE : 0u;
    if ((sprite->flags & SCENE_SPRITE_FLAG_PROJECTILE) != 0u) {
        record->flags |= RENDERER_VULKAN_RTX_SPRITE_FLAG_PROJECTILE;
    }
}

int renderer_vulkan_rtx_sprites_prepare(RendererVulkanContext *context,
                                        RendererVulkanRtxSprites *sprites,
                                        const SceneFrame *frame,
                                        const SceneCamera *camera,
                                        char *error, size_t error_size)
{
    RendererVulkanRtxDecodedSprite *decoded = NULL;
    RendererVulkanRtxSpriteRecord *records = NULL;
    size_t count = 0u;
    uint32_t atlas_size = RENDERER_VULKAN_RTX_SPRITE_ATLAS_MINIMUM;
    uint8_t *atlas_pixels = NULL;
    int success = 0;

    if (!context || !sprites || !frame || !camera) {
        renderer_vulkan_rtx_sprites_set_error(
            error, error_size, "Vulkan RTX sprite frame is invalid");
        return 0;
    }
    for (size_t index = 0u; index < frame->count; ++index) {
        if (frame->commands[index].type == SCENE_COMMAND_SPRITE_INSTANCE) {
            const SceneSprite *sprite =
                &frame->commands[index].data.sprite_instance.sprite;
            if (sprite->presentation == SCENE_SPRITE_PRESENTATION_WORLD_OBJECT &&
                (sprite->source == SCENE_SPRITE_SOURCE_OBJECT_BITMAP ||
                 sprite->source == SCENE_SPRITE_SOURCE_GLARE_BITMAP) &&
                sprite->source_width != 0u && sprite->source_height != 0u) {
                ++count;
            }
        }
    }
    sprites->record_count = 0u;
    if (count == 0u) return 1;
    if (count > SIZE_MAX / sizeof(*decoded) ||
        count > SIZE_MAX / sizeof(*records) || count > UINT32_MAX) {
        renderer_vulkan_rtx_sprites_set_error(
            error, error_size, "Vulkan RTX sprite count is too large");
        return 0;
    }
    decoded = calloc(count, sizeof(*decoded));
    records = calloc(count, sizeof(*records));
    if (!decoded || !records) {
        renderer_vulkan_rtx_sprites_set_error(
            error, error_size, "Vulkan RTX sprite allocation failed");
        goto done;
    }
    count = 0u;
    for (size_t index = 0u; index < frame->count; ++index) {
        if (frame->commands[index].type == SCENE_COMMAND_SPRITE_INSTANCE) {
            const SceneSprite *sprite =
                &frame->commands[index].data.sprite_instance.sprite;
            if (sprite->presentation == SCENE_SPRITE_PRESENTATION_WORLD_OBJECT &&
                (sprite->source == SCENE_SPRITE_SOURCE_OBJECT_BITMAP ||
                 sprite->source == SCENE_SPRITE_SOURCE_GLARE_BITMAP) &&
                sprite->source_width != 0u && sprite->source_height != 0u) {
                decoded[count].sprite = sprite;
                if (!source_bitmap_sprite_decode(
                        sprite, camera, &decoded[count].image,
                        error, error_size)) {
                    goto done;
                }
                ++count;
            }
        }
    }
    while (!renderer_vulkan_rtx_sprites_pack(decoded, count, atlas_size)) {
        if (atlas_size >= RENDERER_VULKAN_RTX_SPRITE_ATLAS_MAXIMUM) {
            renderer_vulkan_rtx_sprites_set_error(
                error, error_size,
                "Vulkan RTX sprite atlas exceeds the supported size");
            goto done;
        }
        atlas_size *= 2u;
    }
    if ((size_t)atlas_size > SIZE_MAX / atlas_size / 4u) {
        renderer_vulkan_rtx_sprites_set_error(
            error, error_size, "Vulkan RTX sprite atlas size overflows");
        goto done;
    }
    atlas_pixels = calloc((size_t)atlas_size * atlas_size, 4u);
    if (!atlas_pixels) {
        renderer_vulkan_rtx_sprites_set_error(
            error, error_size, "Vulkan RTX sprite atlas allocation failed");
        goto done;
    }
    for (size_t index = 0u; index < count; ++index) {
        for (uint32_t y = 0u; y < decoded[index].image.height; ++y) {
            memcpy(atlas_pixels +
                       ((size_t)(decoded[index].atlas_y + y) * atlas_size +
                        decoded[index].atlas_x) * 4u,
                   decoded[index].image.rgba +
                       (size_t)y * decoded[index].image.width * 4u,
                   (size_t)decoded[index].image.width * 4u);
        }
        renderer_vulkan_rtx_sprite_record(
            decoded[index].sprite, camera, &decoded[index], atlas_size,
            &records[index]);
    }
    if (count > sprites->record_capacity) {
        renderer_vulkan_buffer_destroy(context, &sprites->records);
        if (!renderer_vulkan_buffer_create(
                context, (VkDeviceSize)count * sizeof(*records),
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                    VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                &sprites->records, error, error_size)) {
            goto done;
        }
        sprites->record_capacity = count;
    }
    if (!renderer_vulkan_buffer_write(
            context, &sprites->records, records,
            count * sizeof(*records), error, error_size)) {
        goto done;
    }
    {
        size_t byte_count = (size_t)atlas_size * atlas_size * 4u;
        uint64_t signature = renderer_vulkan_rtx_sprites_hash(
            atlas_pixels, byte_count);

        if (sprites->atlas_size != atlas_size ||
            sprites->atlas_signature != signature) {
            if (!renderer_vulkan_rtx_sprites_upload_atlas(
                    context, sprites, atlas_pixels, atlas_size,
                    error, error_size)) {
                goto done;
            }
            sprites->atlas_signature = signature;
        }
    }
    sprites->record_count = (uint32_t)count;
    success = 1;

done:
    free(atlas_pixels);
    free(records);
    renderer_vulkan_rtx_sprites_release_decoded(decoded, count);
    return success;
}
