#include "renderer_vulkan_rtx_overlay.h"

#include "ui_text_layout.h"

#include <SDL.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    RENDERER_VULKAN_RTX_UI_ATLAS_SIZE = 256,
    RENDERER_VULKAN_RTX_HEALTH_ATLAS_Y = 128,
    RENDERER_VULKAN_RTX_AMMO_ATLAS_Y = 144
};

static void renderer_vulkan_rtx_overlay_set_error(
    char *error, size_t error_size, const char *message)
{
    if (error && error_size > 0u) {
        (void)snprintf(error, error_size, "%s", message);
    }
}

static void renderer_vulkan_rtx_overlay_set_result_error(
    char *error, size_t error_size, const char *operation, VkResult result)
{
    if (error && error_size > 0u) {
        (void)snprintf(error, error_size, "%s failed with VkResult %d",
                       operation, (int)result);
    }
}

static int renderer_vulkan_rtx_overlay_read_atlas(
    uint8_t *pixels, size_t byte_count, char *error, size_t error_size)
{
    char *base_path = SDL_GetBasePath();
    char path[1024];
    FILE *file = NULL;
    int written;

    if (!base_path || !*base_path) {
        if (base_path) {
            SDL_free(base_path);
        }
        renderer_vulkan_rtx_overlay_set_error(
            error, error_size, "SDL returned no native RTX UI path");
        return 0;
    }
    written = snprintf(path, sizeof(path),
                       "%srtx_materials/ui_atlas.rgba", base_path);
    SDL_free(base_path);
    if (written < 0 || (size_t)written >= sizeof(path)) {
        renderer_vulkan_rtx_overlay_set_error(
            error, error_size, "native RTX UI atlas path is too long");
        return 0;
    }
    file = fopen(path, "rb");
    if (!file || fread(pixels, 1u, byte_count, file) != byte_count ||
        fgetc(file) != EOF) {
        if (file) {
            fclose(file);
        }
        if (error && error_size > 0u) {
            (void)snprintf(error, error_size,
                           "native RTX UI atlas is missing or malformed: %s",
                           path);
        }
        return 0;
    }
    fclose(file);
    return 1;
}

int renderer_vulkan_rtx_overlay_create(RendererVulkanContext *context,
                                       RendererVulkanRtxOverlay *overlay,
                                       char *error, size_t error_size)
{
    size_t atlas_size = RENDERER_VULKAN_RTX_UI_ATLAS_SIZE *
        RENDERER_VULKAN_RTX_UI_ATLAS_SIZE * 4u;
    uint8_t *pixels = malloc(atlas_size);
    RendererVulkanBuffer staging = {0};
    VkImageMemoryBarrier to_transfer = {
        VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER
    };
    VkImageMemoryBarrier to_shader = {
        VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER
    };
    VkBufferImageCopy copy = {0};
    VkSamplerCreateInfo sampler_info = {
        VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO
    };
    VkResult result;
    int success = 0;

    if (!context || !overlay || !pixels) {
        free(pixels);
        renderer_vulkan_rtx_overlay_set_error(
            error, error_size, "Vulkan RTX UI allocation failed");
        return 0;
    }
    memset(overlay, 0, sizeof(*overlay));
    if (!renderer_vulkan_rtx_overlay_read_atlas(
            pixels, atlas_size, error, error_size) ||
        !renderer_vulkan_image_create(
            context, RENDERER_VULKAN_RTX_UI_ATLAS_SIZE,
            RENDERER_VULKAN_RTX_UI_ATLAS_SIZE, 1u,
            VK_FORMAT_R8G8B8A8_UNORM,
            VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            VK_IMAGE_VIEW_TYPE_2D, &overlay->atlas,
            error, error_size) ||
        !renderer_vulkan_buffer_create(
            context, atlas_size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            &staging, error, error_size) ||
        !renderer_vulkan_buffer_write(
            context, &staging, pixels, atlas_size, error, error_size) ||
        !renderer_vulkan_begin_build_commands(context, error, error_size)) {
        goto done;
    }
    to_transfer.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    to_transfer.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    to_transfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    to_transfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_transfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_transfer.image = overlay->atlas.handle;
    to_transfer.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    to_transfer.subresourceRange.levelCount = 1u;
    to_transfer.subresourceRange.layerCount = 1u;
    vkCmdPipelineBarrier(
        context->build_command_buffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT, 0u, 0u, NULL, 0u, NULL,
        1u, &to_transfer);
    copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copy.imageSubresource.layerCount = 1u;
    copy.imageExtent.width = RENDERER_VULKAN_RTX_UI_ATLAS_SIZE;
    copy.imageExtent.height = RENDERER_VULKAN_RTX_UI_ATLAS_SIZE;
    copy.imageExtent.depth = 1u;
    vkCmdCopyBufferToImage(
        context->build_command_buffer, staging.handle, overlay->atlas.handle,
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
    overlay->atlas.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    sampler_info.magFilter = VK_FILTER_NEAREST;
    sampler_info.minFilter = VK_FILTER_NEAREST;
    sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    result = vkCreateSampler(context->device, &sampler_info, NULL,
                             &overlay->sampler);
    if (result != VK_SUCCESS) {
        renderer_vulkan_rtx_overlay_set_result_error(
            error, error_size, "vkCreateSampler(RTX UI)", result);
        goto done;
    }
    if (!renderer_vulkan_buffer_create(
            context, sizeof(RendererVulkanRtxOverlayGlyph),
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            &overlay->glyphs, error, error_size)) {
        goto done;
    }
    overlay->glyph_capacity = 1u;
    success = 1;

done:
    renderer_vulkan_buffer_destroy(context, &staging);
    free(pixels);
    if (!success) {
        renderer_vulkan_rtx_overlay_destroy(context, overlay);
    }
    return success;
}

void renderer_vulkan_rtx_overlay_destroy(RendererVulkanContext *context,
                                         RendererVulkanRtxOverlay *overlay)
{
    if (!overlay) {
        return;
    }
    if (context && context->device != VK_NULL_HANDLE) {
        renderer_vulkan_buffer_destroy(context, &overlay->glyphs);
        if (overlay->sampler != VK_NULL_HANDLE) {
            vkDestroySampler(context->device, overlay->sampler, NULL);
        }
        renderer_vulkan_image_destroy(context, &overlay->atlas);
    }
    memset(overlay, 0, sizeof(*overlay));
}

static int renderer_vulkan_rtx_overlay_display_color(
    const SceneEnvironment *environment, uint8_t color_index,
    float *out_red, float *out_green, float *out_blue)
{
    size_t offset = (size_t)color_index * 6u;

    if (!environment || !environment->source_display_palette_bytes ||
        offset > environment->source_display_palette_byte_count ||
        6u > environment->source_display_palette_byte_count - offset) {
        return 0;
    }
    *out_red = environment->source_display_palette_bytes[offset + 1u] / 255.0f;
    *out_green = environment->source_display_palette_bytes[offset + 3u] / 255.0f;
    *out_blue = environment->source_display_palette_bytes[offset + 5u] / 255.0f;
    return 1;
}

int renderer_vulkan_rtx_overlay_prepare(
    RendererVulkanContext *context, RendererVulkanRtxOverlay *overlay,
    const SceneFrame *frame, int32_t drawable_width, int32_t drawable_height,
    RendererVulkanRtxOverlayState *out_state,
    char *error, size_t error_size)
{
    static const uint8_t message_tag_pens[4] = {255u, 254u, 125u, 252u};
    const SceneEnvironment *environment = NULL;
    const ScenePresentation *presentation = NULL;
    size_t glyph_capacity;
    size_t glyph_count = 0u;
    UiTextGlyph *source_glyphs = NULL;
    RendererVulkanRtxOverlayGlyph *glyphs = NULL;

    if (!context || !overlay || !frame || !out_state ||
        drawable_width < 1 || drawable_height < 1) {
        renderer_vulkan_rtx_overlay_set_error(
            error, error_size, "Vulkan RTX UI frame input is invalid");
        return 0;
    }
    memset(out_state, 0, sizeof(*out_state));
    out_state->hud_opacity = 1.0f;
    out_state->clear_alpha = 1.0f;
    for (size_t index = 0u; index < frame->count; ++index) {
        if (frame->commands[index].type == SCENE_COMMAND_ENVIRONMENT) {
            environment = &frame->commands[index].data.environment;
        } else if (frame->commands[index].type == SCENE_COMMAND_PRESENTATION) {
            presentation = &frame->commands[index].data.presentation;
        }
    }
    if (presentation) {
        out_state->presentation_mode = 1u;
        out_state->hud_opacity = presentation->hud_opacity / 255.0f;
        out_state->clear_red = presentation->clear_red / 255.0f;
        out_state->clear_green = presentation->clear_green / 255.0f;
        out_state->clear_blue = presentation->clear_blue / 255.0f;
    }
    glyph_capacity = ui_text_layout_glyph_capacity(frame);
    if (glyph_capacity == 0u) {
        return 1;
    }
    if (glyph_capacity > SIZE_MAX / sizeof(*source_glyphs) ||
        glyph_capacity > SIZE_MAX / sizeof(*glyphs)) {
        renderer_vulkan_rtx_overlay_set_error(
            error, error_size, "Vulkan RTX UI glyph count is too large");
        return 0;
    }
    source_glyphs = malloc(glyph_capacity * sizeof(*source_glyphs));
    glyphs = calloc(glyph_capacity, sizeof(*glyphs));
    if (!source_glyphs || !glyphs ||
        !ui_text_layout_frame(
            frame, drawable_width, drawable_height,
            source_glyphs, glyph_capacity, &glyph_count,
            error, error_size)) {
        free(glyphs);
        free(source_glyphs);
        if (!error || !*error) {
            renderer_vulkan_rtx_overlay_set_error(
                error, error_size, "Vulkan RTX UI layout allocation failed");
        }
        return 0;
    }
    for (size_t index = 0u; index < glyph_count; ++index) {
        const UiTextGlyph *source = &source_glyphs[index];
        RendererVulkanRtxOverlayGlyph *destination = &glyphs[index];
        uint16_t atlas_y_offset = 0u;

        destination->x = source->x;
        destination->y = source->y;
        destination->width = source->width;
        destination->height = source->height;
        destination->red = 1.0f;
        destination->green = 1.0f;
        destination->blue = 1.0f;
        destination->alpha = out_state->hud_opacity;
        if (source->font == SCENE_HUD_FONT_FIRST_PORT_HEALTH_DIGITS) {
            atlas_y_offset = RENDERER_VULKAN_RTX_HEALTH_ATLAS_Y;
        } else if (source->font == SCENE_HUD_FONT_FIRST_PORT_AMMO_DIGITS) {
            atlas_y_offset = RENDERER_VULKAN_RTX_AMMO_ATLAS_Y;
        } else if (source->font == SCENE_HUD_FONT_FIRST_PORT_ASCII) {
            if (!environment || source->style_id >= 4u ||
                !renderer_vulkan_rtx_overlay_display_color(
                    environment, message_tag_pens[source->style_id],
                    &destination->red, &destination->green,
                    &destination->blue)) {
                free(glyphs);
                free(source_glyphs);
                renderer_vulkan_rtx_overlay_set_error(
                    error, error_size,
                    "Vulkan RTX message glyph has no source-palette colour");
                return 0;
            }
        } else {
            free(glyphs);
            free(source_glyphs);
            renderer_vulkan_rtx_overlay_set_error(
                error, error_size, "Vulkan RTX UI font is invalid");
            return 0;
        }
        destination->u0 = source->source_x /
            (float)RENDERER_VULKAN_RTX_UI_ATLAS_SIZE;
        destination->v0 = (atlas_y_offset + source->source_y) /
            (float)RENDERER_VULKAN_RTX_UI_ATLAS_SIZE;
        destination->u1 = (source->source_x + source->source_width) /
            (float)RENDERER_VULKAN_RTX_UI_ATLAS_SIZE;
        destination->v1 = (atlas_y_offset + source->source_y +
                           source->source_height) /
            (float)RENDERER_VULKAN_RTX_UI_ATLAS_SIZE;
    }
    if (glyph_count > overlay->glyph_capacity) {
        renderer_vulkan_buffer_destroy(context, &overlay->glyphs);
        if (!renderer_vulkan_buffer_create(
                context, (VkDeviceSize)glyph_count * sizeof(*glyphs),
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                    VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                &overlay->glyphs, error, error_size)) {
            free(glyphs);
            free(source_glyphs);
            return 0;
        }
        overlay->glyph_capacity = glyph_count;
    }
    if (glyph_count != 0u && !renderer_vulkan_buffer_write(
            context, &overlay->glyphs, glyphs,
            glyph_count * sizeof(*glyphs), error, error_size)) {
        free(glyphs);
        free(source_glyphs);
        return 0;
    }
    out_state->glyph_count = (uint32_t)glyph_count;
    free(glyphs);
    free(source_glyphs);
    return 1;
}
