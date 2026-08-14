#include "renderer_vulkan_rtx_world_vectors.h"

#include "renderer_vulkan_rtx_lighting.h"
#include "source_vector_model_scene.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    WORLD_VECTOR_ATLAS_MINIMUM = 256,
    WORLD_VECTOR_ATLAS_MAXIMUM = 4096,
    WORLD_VECTOR_ATLAS_PADDING = 1
};

typedef struct {
    uint32_t x;
    uint32_t y;
} RendererVulkanRtxWorldVectorAtlasPosition;

static uint64_t renderer_vulkan_rtx_world_vectors_hash(
    const uint8_t *bytes, size_t byte_count)
{
    uint64_t hash = UINT64_C(1469598103934665603);
    for (size_t index = 0u; index < byte_count; ++index) {
        hash ^= bytes[index];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

static void renderer_vulkan_rtx_world_vectors_set_error(
    char *error, size_t error_size, const char *message)
{
    if (error && error_size > 0u) {
        (void)snprintf(error, error_size, "%s", message);
    }
}

static uint32_t renderer_vulkan_rtx_world_vector_identity(
    uint32_t source_record_id)
{
    return UINT32_C(0x80000000) |
        (source_record_id & UINT32_C(0x7fffffff));
}

static void renderer_vulkan_rtx_world_vectors_set_result_error(
    char *error, size_t error_size, const char *operation, VkResult result)
{
    if (error && error_size > 0u) {
        (void)snprintf(error, error_size, "%s failed with VkResult %d",
                       operation, (int)result);
    }
}

static int renderer_vulkan_rtx_world_vectors_upload_atlas(
    RendererVulkanContext *context, RendererVulkanRtxWorldVectors *vectors,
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

    renderer_vulkan_image_destroy(context, &vectors->atlas);
    if (!renderer_vulkan_image_create(
            context, atlas_size, atlas_size, 1u, VK_FORMAT_R8G8B8A8_SRGB,
            VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            VK_IMAGE_VIEW_TYPE_2D, &vectors->atlas, error, error_size) ||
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
    to_transfer.image = vectors->atlas.handle;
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
        context->build_command_buffer, staging.handle, vectors->atlas.handle,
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
    vectors->atlas.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vectors->atlas_size = atlas_size;
    success = 1;

done:
    renderer_vulkan_buffer_destroy(context, &staging);
    if (!success) renderer_vulkan_image_destroy(context, &vectors->atlas);
    return success;
}

int renderer_vulkan_rtx_world_vectors_create(
    RendererVulkanContext *context, RendererVulkanRtxWorldVectors *vectors,
    char *error, size_t error_size)
{
    VkSamplerCreateInfo sampler_info = {
        VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO
    };
    uint8_t transparent[4] = {0u, 0u, 0u, 0u};
    VkResult result;

    if (!context || !vectors) {
        renderer_vulkan_rtx_world_vectors_set_error(
            error, error_size, "Vulkan RTX world vector creation is invalid");
        return 0;
    }
    memset(vectors, 0, sizeof(*vectors));
    sampler_info.magFilter = VK_FILTER_LINEAR;
    sampler_info.minFilter = VK_FILTER_LINEAR;
    sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    result = vkCreateSampler(context->device, &sampler_info, NULL,
                             &vectors->sampler);
    if (result != VK_SUCCESS) {
        renderer_vulkan_rtx_world_vectors_set_result_error(
            error, error_size, "vkCreateSampler(RTX world vectors)", result);
        return 0;
    }
    if (!renderer_vulkan_rtx_world_vectors_upload_atlas(
            context, vectors, transparent, 1u, error, error_size)) {
        renderer_vulkan_rtx_world_vectors_destroy(context, vectors);
        return 0;
    }
    return 1;
}

void renderer_vulkan_rtx_world_vectors_destroy(
    RendererVulkanContext *context, RendererVulkanRtxWorldVectors *vectors)
{
    if (!vectors) return;
    renderer_vulkan_rtx_cpu_scene_destroy(&vectors->cpu);
    if (context && context->device != VK_NULL_HANDLE) {
        if (vectors->sampler != VK_NULL_HANDLE) {
            vkDestroySampler(context->device, vectors->sampler, NULL);
        }
        renderer_vulkan_image_destroy(context, &vectors->atlas);
    }
    memset(vectors, 0, sizeof(*vectors));
}

static int renderer_vulkan_rtx_world_vectors_pack(
    SourceVectorSceneMesh *meshes, size_t mesh_count,
    RendererVulkanRtxWorldVectorAtlasPosition *positions,
    uint32_t atlas_size)
{
    uint32_t x = WORLD_VECTOR_ATLAS_PADDING;
    uint32_t y = WORLD_VECTOR_ATLAS_PADDING;
    uint32_t row_height = 0u;
    size_t position_index = 0u;

    for (size_t mesh_index = 0u; mesh_index < mesh_count; ++mesh_index) {
        for (size_t material_index = 0u;
             material_index < meshes[mesh_index].material_count;
             ++material_index, ++position_index) {
            const SourceVectorSceneMaterial *material =
                &meshes[mesh_index].materials[material_index];
            if (material->width + WORLD_VECTOR_ATLAS_PADDING * 2u > atlas_size ||
                material->height + WORLD_VECTOR_ATLAS_PADDING * 2u > atlas_size) {
                return 0;
            }
            if (x + material->width + WORLD_VECTOR_ATLAS_PADDING > atlas_size) {
                x = WORLD_VECTOR_ATLAS_PADDING;
                y += row_height + WORLD_VECTOR_ATLAS_PADDING;
                row_height = 0u;
            }
            if (y + material->height + WORLD_VECTOR_ATLAS_PADDING > atlas_size) {
                return 0;
            }
            positions[position_index].x = x;
            positions[position_index].y = y;
            x += material->width + WORLD_VECTOR_ATLAS_PADDING;
            if (material->height > row_height) row_height = material->height;
        }
    }
    return 1;
}

int renderer_vulkan_rtx_world_vectors_prepare(
    RendererVulkanContext *context, RendererVulkanRtxWorldVectors *vectors,
    const SceneFrame *frame, const SceneCamera *camera, const RenderView *view,
    float drawable_aspect, char *error, size_t error_size)
{
    SourceVectorSceneMesh *meshes = NULL;
    uint32_t *instance_ids = NULL;
    uint16_t *instance_zones = NULL;
    RendererVulkanRtxWorldVectorAtlasPosition *positions = NULL;
    uint8_t *atlas_pixels = NULL;
    size_t mesh_count = 0u, total_materials = 0u, total_triangles = 0u;
    uint32_t atlas_size = WORLD_VECTOR_ATLAS_MINIMUM;
    int success = 0;

    if (!context || !vectors || !frame || !camera || !view ||
        drawable_aspect <= 0.0f) {
        renderer_vulkan_rtx_world_vectors_set_error(
            error, error_size, "Vulkan RTX world vector frame is invalid");
        return 0;
    }
    renderer_vulkan_rtx_cpu_scene_destroy(&vectors->cpu);
    for (size_t index = 0u; index < frame->count; ++index) {
        if (frame->commands[index].type == SCENE_COMMAND_SPRITE_INSTANCE) {
            const SceneSprite *sprite =
                &frame->commands[index].data.sprite_instance.sprite;
            if (sprite->presentation == SCENE_SPRITE_PRESENTATION_WORLD_OBJECT &&
                sprite->source == SCENE_SPRITE_SOURCE_VECTOR_MODEL) ++mesh_count;
        }
    }
    if (mesh_count == 0u) return 1;
    meshes = calloc(mesh_count, sizeof(*meshes));
    instance_ids = calloc(mesh_count, sizeof(*instance_ids));
    instance_zones = calloc(mesh_count, sizeof(*instance_zones));
    if (!meshes || !instance_ids || !instance_zones) {
        renderer_vulkan_rtx_world_vectors_set_error(
            error, error_size, "Vulkan RTX world vector allocation failed");
        goto done;
    }
    mesh_count = 0u;
    for (size_t index = 0u; index < frame->count; ++index) {
        if (frame->commands[index].type == SCENE_COMMAND_SPRITE_INSTANCE) {
            const SceneSprite *sprite =
                &frame->commands[index].data.sprite_instance.sprite;
            if (sprite->presentation == SCENE_SPRITE_PRESENTATION_WORLD_OBJECT &&
                sprite->source == SCENE_SPRITE_SOURCE_VECTOR_MODEL) {
                if (!source_vector_scene_compile_world(
                        sprite, camera, view, drawable_aspect,
                        &meshes[mesh_count], error, error_size)) goto done;
                instance_ids[mesh_count] = sprite->source_record_id;
                instance_zones[mesh_count] = sprite->source_zone_index;
                if (total_materials > SIZE_MAX - meshes[mesh_count].material_count ||
                    total_triangles > SIZE_MAX - meshes[mesh_count].triangle_count) {
                    renderer_vulkan_rtx_world_vectors_set_error(
                        error, error_size,
                        "Vulkan RTX world vector scene is too large");
                    goto done;
                }
                total_materials += meshes[mesh_count].material_count;
                total_triangles += meshes[mesh_count].triangle_count;
                ++mesh_count;
            }
        }
    }
    if (total_triangles == 0u) {
        success = 1;
        goto done;
    }
    if (total_materials > SIZE_MAX / sizeof(*positions) ||
        total_triangles > UINT32_MAX / 3u ||
        total_triangles > SIZE_MAX / 3u / sizeof(*vectors->cpu.vertices)) {
        renderer_vulkan_rtx_world_vectors_set_error(
            error, error_size, "Vulkan RTX world vector output is too large");
        goto done;
    }
    positions = calloc(total_materials, sizeof(*positions));
    if (!positions) {
        renderer_vulkan_rtx_world_vectors_set_error(
            error, error_size,
            "Vulkan RTX world vector atlas allocation failed");
        goto done;
    }
    while (!renderer_vulkan_rtx_world_vectors_pack(
               meshes, mesh_count, positions, atlas_size)) {
        if (atlas_size >= WORLD_VECTOR_ATLAS_MAXIMUM) {
            renderer_vulkan_rtx_world_vectors_set_error(
                error, error_size,
                "Vulkan RTX world vector atlas exceeds the supported size");
            goto done;
        }
        atlas_size *= 2u;
    }
    atlas_pixels = calloc((size_t)atlas_size * atlas_size, 4u);
    vectors->cpu.vertices = malloc(
        total_triangles * 3u * sizeof(*vectors->cpu.vertices));
    vectors->cpu.vertex_identities = malloc(
        total_triangles * 3u * sizeof(*vectors->cpu.vertex_identities));
    if (!atlas_pixels || !vectors->cpu.vertices ||
        !vectors->cpu.vertex_identities) {
        renderer_vulkan_rtx_world_vectors_set_error(
            error, error_size, "Vulkan RTX world vector output allocation failed");
        goto done;
    }
    {
        size_t material_base = 0u;
        size_t vertex_index = 0u;
        for (size_t mesh_index = 0u; mesh_index < mesh_count; ++mesh_index) {
            const SourceVectorSceneMesh *mesh = &meshes[mesh_index];
            for (size_t material_index = 0u;
                 material_index < mesh->material_count; ++material_index) {
                const SourceVectorSceneMaterial *material =
                    &mesh->materials[material_index];
                const RendererVulkanRtxWorldVectorAtlasPosition *position =
                    &positions[material_base + material_index];
                for (uint32_t y = 0u; y < material->height; ++y) {
                    memcpy(atlas_pixels +
                               ((size_t)(position->y + y) * atlas_size +
                                position->x) * 4u,
                           material->rgba + (size_t)y * material->width * 4u,
                           (size_t)material->width * 4u);
                }
            }
            for (size_t triangle_index = 0u;
                 triangle_index < mesh->triangle_count; ++triangle_index) {
                const SourceVectorSceneTriangle *triangle =
                    &mesh->triangles[triangle_index];
                const SourceVectorSceneMaterial *material =
                    &mesh->materials[triangle->material_index];
                const RendererVulkanRtxWorldVectorAtlasPosition *position =
                    &positions[material_base + triangle->material_index];
                for (uint32_t corner = 0u; corner < 3u; ++corner) {
                    const SourceVectorSceneVertex *source =
                        &triangle->vertices[corner];
                    RendererVulkanRtxVertex *destination =
                        &vectors->cpu.vertices[vertex_index++];
                    destination->position_x = source->x;
                    destination->position_y = source->y;
                    destination->position_z = source->z;
                    destination->secondary_gouraud_irradiance =
                        renderer_vulkan_rtx_vector_secondary_irradiance(
                            source->source_light);
                    destination->texture_u =
                        (position->x + source->u * material->width) /
                        (float)atlas_size;
                    destination->texture_v =
                        (position->y + source->v * material->height) /
                        (float)atlas_size;
                    destination->material_layer = 0u;
                    destination->flags =
                        RENDERER_VULKAN_RTX_VERTEX_FLAG_VECTOR_MODEL |
                        (((uint32_t)instance_zones[mesh_index] + 1u) <<
                         RENDERER_VULKAN_RTX_VERTEX_ZONE_SHIFT) |
                        (triangle->additive ?
                            RENDERER_VULKAN_RTX_VERTEX_FLAG_ADDITIVE : 0u);
                    destination->previous_position_x = destination->position_x;
                    destination->previous_position_y = destination->position_y;
                    destination->previous_position_z = destination->position_z;
                    destination->previous_secondary_gouraud_irradiance =
                        destination->secondary_gouraud_irradiance;
                    vectors->cpu.vertex_identities[vertex_index - 1u] =
                        renderer_vulkan_rtx_world_vector_identity(
                            instance_ids[mesh_index]);
                }
            }
            material_base += mesh->material_count;
        }
        vectors->cpu.vertex_count = (uint32_t)vertex_index;
    }
    {
        size_t byte_count = (size_t)atlas_size * atlas_size * 4u;
        uint64_t signature = renderer_vulkan_rtx_world_vectors_hash(
            atlas_pixels, byte_count);
        if (vectors->atlas_size != atlas_size ||
            vectors->atlas_signature != signature) {
            if (!renderer_vulkan_rtx_world_vectors_upload_atlas(
                    context, vectors, atlas_pixels, atlas_size,
                    error, error_size)) {
                goto done;
            }
            vectors->atlas_signature = signature;
        }
    }
    success = 1;

done:
    free(atlas_pixels);
    free(positions);
    if (meshes) {
        for (size_t index = 0u; index < mesh_count; ++index) {
            source_vector_scene_mesh_destroy(&meshes[index]);
        }
    }
    free(meshes);
    free(instance_zones);
    free(instance_ids);
    if (!success) renderer_vulkan_rtx_cpu_scene_destroy(&vectors->cpu);
    return success;
}
