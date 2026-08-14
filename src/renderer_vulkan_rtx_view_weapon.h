#ifndef AB3D2_RENDERER_VULKAN_RTX_VIEW_WEAPON_H
#define AB3D2_RENDERER_VULKAN_RTX_VIEW_WEAPON_H

#include <stddef.h>
#include <stdint.h>

#include "renderer_vulkan_rtx_context.h"
#include "scene_frame.h"

typedef struct {
    float p0_x, p0_y, p0_z, p0_light;
    float p1_x, p1_y, p1_z, p1_light;
    float p2_x, p2_y, p2_z, p2_light;
    float uv0_x, uv0_y, uv1_x, uv1_y;
    float uv2_x, uv2_y, reserved_f0, reserved_f1;
    uint32_t additive, reserved_u0, reserved_u1, reserved_u2;
} RendererVulkanRtxViewWeaponTriangle;

typedef struct {
    RendererVulkanImage atlas;
    VkSampler sampler;
    RendererVulkanBuffer triangles;
    size_t triangle_capacity;
    uint32_t triangle_count;
    uint32_t atlas_size;
    uint64_t atlas_signature;
} RendererVulkanRtxViewWeapon;

int renderer_vulkan_rtx_view_weapon_create(
    RendererVulkanContext *context, RendererVulkanRtxViewWeapon *weapon,
    char *error, size_t error_size);
int renderer_vulkan_rtx_view_weapon_prepare(
    RendererVulkanContext *context, RendererVulkanRtxViewWeapon *weapon,
    const SceneFrame *frame, float drawable_aspect,
    char *error, size_t error_size);
void renderer_vulkan_rtx_view_weapon_destroy(
    RendererVulkanContext *context, RendererVulkanRtxViewWeapon *weapon);

#endif
