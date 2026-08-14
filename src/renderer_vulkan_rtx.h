#ifndef AB3D2_RENDERER_VULKAN_RTX_H
#define AB3D2_RENDERER_VULKAN_RTX_H

#include <stddef.h>
#include <stdint.h>

#include "render_view.h"
#include "renderer_backend.h"
#include "renderer_resources.h"
#include "scene_frame.h"

typedef struct RendererVulkanRtx RendererVulkanRtx;

RendererVulkanRtx *renderer_vulkan_rtx_create(
    int window_width, int window_height, const char *window_title,
    int desktop_window, int hidden_window, uint8_t world_light_tessellation,
    uint16_t target_fps, RendererRtxDebugView debug_view,
    char *error, size_t error_size);
void renderer_vulkan_rtx_destroy(RendererVulkanRtx *renderer);
int renderer_vulkan_rtx_prepare_resources(
    RendererVulkanRtx *renderer, const RendererResourceCatalog *catalog,
    size_t *out_prepared_vector_material_count, char *error, size_t error_size);
int renderer_vulkan_rtx_get_presentation_size(
    const RendererVulkanRtx *renderer, int *out_width, int *out_height);
int renderer_vulkan_rtx_set_debug_view(RendererVulkanRtx *renderer,
                                       RendererRtxDebugView debug_view);
int renderer_vulkan_rtx_present(RendererVulkanRtx *renderer,
                                const SceneFrame *frame,
                                const RenderView *view,
                                char *error, size_t error_size);
size_t renderer_vulkan_rtx_last_ui_coverage(const RendererVulkanRtx *renderer);
size_t renderer_vulkan_rtx_last_projectile_coverage(
    const RendererVulkanRtx *renderer);
size_t renderer_vulkan_rtx_last_view_weapon_coverage(
    const RendererVulkanRtx *renderer);
size_t renderer_vulkan_rtx_last_indirect_light_coverage(
    const RendererVulkanRtx *renderer);
size_t renderer_vulkan_rtx_last_indirect_light_energy(
    const RendererVulkanRtx *renderer);
size_t renderer_vulkan_rtx_last_direct_light_energy(
    const RendererVulkanRtx *renderer);
size_t renderer_vulkan_rtx_last_source_gouraud_energy(
    const RendererVulkanRtx *renderer);
size_t renderer_vulkan_rtx_last_light_shadow_samples(
    const RendererVulkanRtx *renderer);
size_t renderer_vulkan_rtx_last_partition_guided_samples(
    const RendererVulkanRtx *renderer);
size_t renderer_vulkan_rtx_last_light_guided_samples(
    const RendererVulkanRtx *renderer);
uint64_t renderer_vulkan_rtx_last_view_weapon_rgb_checksum(
    const RendererVulkanRtx *renderer);
uint64_t renderer_vulkan_rtx_last_frame_rgb_checksum(
    const RendererVulkanRtx *renderer);

#endif
