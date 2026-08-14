#ifndef AB3D2_RENDERER_VULKAN_RTX_OVERLAY_H
#define AB3D2_RENDERER_VULKAN_RTX_OVERLAY_H

#include <stddef.h>
#include <stdint.h>

#include "renderer_vulkan_rtx_context.h"
#include "scene_frame.h"

typedef struct {
    int32_t x;
    int32_t y;
    int32_t width;
    int32_t height;
    float u0;
    float v0;
    float u1;
    float v1;
    float red;
    float green;
    float blue;
    float alpha;
} RendererVulkanRtxOverlayGlyph;

typedef struct {
    uint32_t glyph_count;
    uint32_t presentation_mode;
    float hud_opacity;
    uint32_t reserved;
    float clear_red;
    float clear_green;
    float clear_blue;
    float clear_alpha;
} RendererVulkanRtxOverlayState;

typedef struct {
    RendererVulkanImage atlas;
    VkSampler sampler;
    RendererVulkanBuffer glyphs;
    size_t glyph_capacity;
} RendererVulkanRtxOverlay;

int renderer_vulkan_rtx_overlay_create(RendererVulkanContext *context,
                                       RendererVulkanRtxOverlay *overlay,
                                       char *error, size_t error_size);
void renderer_vulkan_rtx_overlay_destroy(RendererVulkanContext *context,
                                         RendererVulkanRtxOverlay *overlay);
int renderer_vulkan_rtx_overlay_prepare(
    RendererVulkanContext *context, RendererVulkanRtxOverlay *overlay,
    const SceneFrame *frame, int32_t drawable_width, int32_t drawable_height,
    RendererVulkanRtxOverlayState *out_state,
    char *error, size_t error_size);

#endif
