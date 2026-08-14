#include "renderer_vulkan_rtx_view_weapon.h"

#include "source_vector_model_scene.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    VIEW_WEAPON_ATLAS_MINIMUM = 256,
    VIEW_WEAPON_ATLAS_MAXIMUM = 4096,
    VIEW_WEAPON_ATLAS_PADDING = 1
};

typedef struct {
    uint32_t x;
    uint32_t y;
} RendererVulkanRtxViewWeaponAtlasPosition;

static uint64_t renderer_vulkan_rtx_view_weapon_hash(
    const uint8_t *bytes, size_t byte_count)
{
    uint64_t hash = UINT64_C(1469598103934665603);
    for (size_t index = 0u; index < byte_count; ++index) {
        hash ^= bytes[index];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

static void renderer_vulkan_rtx_view_weapon_set_error(
    char *error, size_t error_size, const char *message)
{
    if (error && error_size > 0u) {
        (void)snprintf(error, error_size, "%s", message);
    }
}

static void renderer_vulkan_rtx_view_weapon_set_result_error(
    char *error, size_t error_size, const char *operation, VkResult result)
{
    if (error && error_size > 0u) {
        (void)snprintf(error, error_size, "%s failed with VkResult %d",
                       operation, (int)result);
    }
}

static int renderer_vulkan_rtx_view_weapon_pack(
    const SourceVectorSceneMesh *mesh,
    RendererVulkanRtxViewWeaponAtlasPosition *positions,
    uint32_t atlas_size)
{
    uint32_t x = VIEW_WEAPON_ATLAS_PADDING;
    uint32_t y = VIEW_WEAPON_ATLAS_PADDING;
    uint32_t row_height = 0u;

    for (size_t index = 0u; index < mesh->material_count; ++index) {
        uint32_t width = mesh->materials[index].width;
        uint32_t height = mesh->materials[index].height;

        if (width + VIEW_WEAPON_ATLAS_PADDING * 2u > atlas_size ||
            height + VIEW_WEAPON_ATLAS_PADDING * 2u > atlas_size) return 0;
        if (x + width + VIEW_WEAPON_ATLAS_PADDING > atlas_size) {
            x = VIEW_WEAPON_ATLAS_PADDING;
            y += row_height + VIEW_WEAPON_ATLAS_PADDING;
            row_height = 0u;
        }
        if (y + height + VIEW_WEAPON_ATLAS_PADDING > atlas_size) return 0;
        positions[index].x = x;
        positions[index].y = y;
        x += width + VIEW_WEAPON_ATLAS_PADDING;
        if (height > row_height) row_height = height;
    }
    return 1;
}

static int renderer_vulkan_rtx_view_weapon_upload_atlas(
    RendererVulkanContext *context, RendererVulkanRtxViewWeapon *weapon,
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

    renderer_vulkan_image_destroy(context, &weapon->atlas);
    if (!renderer_vulkan_image_create(
            context, atlas_size, atlas_size, 1u, VK_FORMAT_R8G8B8A8_SRGB,
            VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            VK_IMAGE_VIEW_TYPE_2D, &weapon->atlas, error, error_size) ||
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
    to_transfer.image = weapon->atlas.handle;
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
        context->build_command_buffer, staging.handle, weapon->atlas.handle,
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
    weapon->atlas.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    weapon->atlas_size = atlas_size;
    success = 1;

done:
    renderer_vulkan_buffer_destroy(context, &staging);
    if (!success) renderer_vulkan_image_destroy(context, &weapon->atlas);
    return success;
}

int renderer_vulkan_rtx_view_weapon_create(
    RendererVulkanContext *context, RendererVulkanRtxViewWeapon *weapon,
    char *error, size_t error_size)
{
    VkSamplerCreateInfo sampler_info = {
        VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO
    };
    uint8_t transparent[4] = {0u, 0u, 0u, 0u};
    VkResult result;

    if (!context || !weapon) {
        renderer_vulkan_rtx_view_weapon_set_error(
            error, error_size, "Vulkan RTX view weapon creation is invalid");
        return 0;
    }
    memset(weapon, 0, sizeof(*weapon));
    sampler_info.magFilter = VK_FILTER_LINEAR;
    sampler_info.minFilter = VK_FILTER_LINEAR;
    sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    result = vkCreateSampler(context->device, &sampler_info, NULL,
                             &weapon->sampler);
    if (result != VK_SUCCESS) {
        renderer_vulkan_rtx_view_weapon_set_result_error(
            error, error_size, "vkCreateSampler(RTX view weapon)", result);
        return 0;
    }
    if (!renderer_vulkan_buffer_create(
            context, sizeof(RendererVulkanRtxViewWeaponTriangle),
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            &weapon->triangles, error, error_size) ||
        !renderer_vulkan_rtx_view_weapon_upload_atlas(
            context, weapon, transparent, 1u, error, error_size)) {
        renderer_vulkan_rtx_view_weapon_destroy(context, weapon);
        return 0;
    }
    weapon->triangle_capacity = 1u;
    return 1;
}

void renderer_vulkan_rtx_view_weapon_destroy(
    RendererVulkanContext *context, RendererVulkanRtxViewWeapon *weapon)
{
    if (!weapon) return;
    if (context && context->device != VK_NULL_HANDLE) {
        renderer_vulkan_buffer_destroy(context, &weapon->triangles);
        if (weapon->sampler != VK_NULL_HANDLE) {
            vkDestroySampler(context->device, weapon->sampler, NULL);
        }
        renderer_vulkan_image_destroy(context, &weapon->atlas);
    }
    memset(weapon, 0, sizeof(*weapon));
}

int renderer_vulkan_rtx_view_weapon_prepare(
    RendererVulkanContext *context, RendererVulkanRtxViewWeapon *weapon,
    const SceneFrame *frame, float drawable_aspect,
    char *error, size_t error_size)
{
    const SceneSprite *source_weapon = NULL;
    SourceVectorSceneMesh mesh = {0};
    RendererVulkanRtxViewWeaponAtlasPosition *positions = NULL;
    RendererVulkanRtxViewWeaponTriangle *triangles = NULL;
    uint8_t *atlas_pixels = NULL;
    uint32_t atlas_size = VIEW_WEAPON_ATLAS_MINIMUM;
    int success = 0;

    if (!context || !weapon || !frame || drawable_aspect <= 0.0f) {
        renderer_vulkan_rtx_view_weapon_set_error(
            error, error_size, "Vulkan RTX view weapon frame is invalid");
        return 0;
    }
    weapon->triangle_count = 0u;
    for (size_t index = 0u; index < frame->count; ++index) {
        if (frame->commands[index].type == SCENE_COMMAND_SPRITE_INSTANCE &&
            frame->commands[index].data.sprite_instance.sprite.presentation ==
                SCENE_SPRITE_PRESENTATION_PLAYER1_VIEW_WEAPON) {
            if (source_weapon) {
                renderer_vulkan_rtx_view_weapon_set_error(
                    error, error_size,
                    "Vulkan RTX scene has multiple player view weapons");
                return 0;
            }
            source_weapon = &frame->commands[index].data.sprite_instance.sprite;
        }
    }
    if (!source_weapon) return 1;
    if (!source_vector_scene_compile_view_weapon(
            source_weapon, drawable_aspect, &mesh, error, error_size)) {
        return 0;
    }
    if (mesh.triangle_count == 0u || mesh.material_count == 0u ||
        mesh.material_count > SIZE_MAX / sizeof(*positions) ||
        mesh.triangle_count > SIZE_MAX / sizeof(*triangles) ||
        mesh.triangle_count > UINT32_MAX) {
        renderer_vulkan_rtx_view_weapon_set_error(
            error, error_size,
            "source view weapon compiled no drawable vector faces");
        goto done;
    }
    positions = calloc(mesh.material_count, sizeof(*positions));
    triangles = calloc(mesh.triangle_count, sizeof(*triangles));
    if (!positions || !triangles) {
        renderer_vulkan_rtx_view_weapon_set_error(
            error, error_size,
            "Vulkan RTX view weapon allocation failed");
        goto done;
    }
    while (!renderer_vulkan_rtx_view_weapon_pack(
               &mesh, positions, atlas_size)) {
        if (atlas_size >= VIEW_WEAPON_ATLAS_MAXIMUM) {
            renderer_vulkan_rtx_view_weapon_set_error(
                error, error_size,
                "Vulkan RTX view weapon atlas exceeds the supported size");
            goto done;
        }
        atlas_size *= 2u;
    }
    atlas_pixels = calloc((size_t)atlas_size * atlas_size, 4u);
    if (!atlas_pixels) {
        renderer_vulkan_rtx_view_weapon_set_error(
            error, error_size,
            "Vulkan RTX view weapon atlas allocation failed");
        goto done;
    }
    for (size_t index = 0u; index < mesh.material_count; ++index) {
        const SourceVectorSceneMaterial *material = &mesh.materials[index];
        for (uint32_t y = 0u; y < material->height; ++y) {
            memcpy(atlas_pixels +
                       ((size_t)(positions[index].y + y) * atlas_size +
                        positions[index].x) * 4u,
                   material->rgba + (size_t)y * material->width * 4u,
                   (size_t)material->width * 4u);
        }
    }
    for (size_t index = 0u; index < mesh.triangle_count; ++index) {
        const SourceVectorSceneTriangle *source = &mesh.triangles[index];
        const SourceVectorSceneMaterial *material =
            &mesh.materials[source->material_index];
        const RendererVulkanRtxViewWeaponAtlasPosition *position =
            &positions[source->material_index];
        RendererVulkanRtxViewWeaponTriangle *destination = &triangles[index];
        float atlas_u0 = position->x / (float)atlas_size;
        float atlas_v0 = position->y / (float)atlas_size;
        float atlas_us = material->width / (float)atlas_size;
        float atlas_vs = material->height / (float)atlas_size;

#define COPY_POINT(N) \
        destination->p##N##_x = source->vertices[N].x; \
        destination->p##N##_y = source->vertices[N].y; \
        destination->p##N##_z = source->vertices[N].z; \
        destination->p##N##_light = source->vertices[N].source_light
        COPY_POINT(0);
        COPY_POINT(1);
        COPY_POINT(2);
#undef COPY_POINT
        destination->uv0_x = atlas_u0 + source->vertices[0].u * atlas_us;
        destination->uv0_y = atlas_v0 + source->vertices[0].v * atlas_vs;
        destination->uv1_x = atlas_u0 + source->vertices[1].u * atlas_us;
        destination->uv1_y = atlas_v0 + source->vertices[1].v * atlas_vs;
        destination->uv2_x = atlas_u0 + source->vertices[2].u * atlas_us;
        destination->uv2_y = atlas_v0 + source->vertices[2].v * atlas_vs;
        destination->additive = source->additive;
    }
    if (mesh.triangle_count > weapon->triangle_capacity) {
        renderer_vulkan_buffer_destroy(context, &weapon->triangles);
        if (!renderer_vulkan_buffer_create(
                context,
                (VkDeviceSize)mesh.triangle_count * sizeof(*triangles),
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                    VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                &weapon->triangles, error, error_size)) {
            goto done;
        }
        weapon->triangle_capacity = mesh.triangle_count;
    }
    if (!renderer_vulkan_buffer_write(
            context, &weapon->triangles, triangles,
            mesh.triangle_count * sizeof(*triangles), error, error_size)) {
        goto done;
    }
    {
        size_t byte_count = (size_t)atlas_size * atlas_size * 4u;
        uint64_t signature = renderer_vulkan_rtx_view_weapon_hash(
            atlas_pixels, byte_count);
        if (weapon->atlas_size != atlas_size ||
            weapon->atlas_signature != signature) {
            if (!renderer_vulkan_rtx_view_weapon_upload_atlas(
                    context, weapon, atlas_pixels, atlas_size,
                    error, error_size)) {
                goto done;
            }
            weapon->atlas_signature = signature;
        }
    }
    weapon->triangle_count = (uint32_t)mesh.triangle_count;
    success = 1;

done:
    free(atlas_pixels);
    free(triangles);
    free(positions);
    source_vector_scene_mesh_destroy(&mesh);
    return success;
}
