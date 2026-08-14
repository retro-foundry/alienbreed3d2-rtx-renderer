#ifndef AB3D2_RENDERER_VULKAN_RTX_SPRITES_H
#define AB3D2_RENDERER_VULKAN_RTX_SPRITES_H

#include <stddef.h>
#include <stdint.h>

#include "renderer_vulkan_rtx_context.h"
#include "scene_frame.h"

enum {
    RENDERER_VULKAN_RTX_SPRITE_FLAG_ADDITIVE = 1u << 0,
    RENDERER_VULKAN_RTX_SPRITE_FLAG_PROJECTILE = 1u << 1
};

/* Five vec4/uvec4 fields: keep the C layout identical to std430. */
typedef struct {
    float center_x;
    float center_y;
    float center_z;
    float half_width;
    float right_x;
    float right_y;
    float right_z;
    float full_top_y;
    float full_bottom_y;
    float clip_top_y;
    float clip_bottom_y;
    float opacity;
    float u0;
    float v0;
    float u1;
    float v1;
    uint32_t flags;
    uint32_t reserved_0;
    uint32_t reserved_1;
    uint32_t reserved_2;
} RendererVulkanRtxSpriteRecord;

typedef struct {
    RendererVulkanImage atlas;
    VkSampler sampler;
    RendererVulkanBuffer records;
    size_t record_capacity;
    uint32_t record_count;
    uint32_t atlas_size;
    uint64_t atlas_signature;
} RendererVulkanRtxSprites;

int renderer_vulkan_rtx_sprites_create(RendererVulkanContext *context,
                                       RendererVulkanRtxSprites *sprites,
                                       char *error, size_t error_size);
int renderer_vulkan_rtx_sprites_prepare(RendererVulkanContext *context,
                                        RendererVulkanRtxSprites *sprites,
                                        const SceneFrame *frame,
                                        const SceneCamera *camera,
                                        char *error, size_t error_size);
void renderer_vulkan_rtx_sprites_destroy(RendererVulkanContext *context,
                                         RendererVulkanRtxSprites *sprites);

#endif
