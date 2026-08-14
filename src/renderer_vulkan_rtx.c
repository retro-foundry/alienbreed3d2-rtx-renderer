#include "renderer_vulkan_rtx.h"

#include "renderer_vulkan_rtx_context.h"
#include "renderer_vulkan_rtx_lights.h"
#include "renderer_vulkan_rtx_materials.h"
#include "renderer_vulkan_rtx_overlay.h"
#include "renderer_vulkan_rtx_scene.h"
#include "renderer_vulkan_rtx_sky.h"
#include "renderer_vulkan_rtx_sprites.h"
#include "renderer_vulkan_rtx_targets.h"
#include "renderer_vulkan_rtx_view_weapon.h"
#include "renderer_vulkan_rtx_world_vectors.h"

#include <SDL_vulkan.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    RENDERER_VULKAN_RTX_SHADER_COUNT = 6,
    RENDERER_VULKAN_RTX_RAYGEN_COUNT = 3,
    RENDERER_VULKAN_RTX_COMPUTE_PIPELINE_COUNT = 6,
    RENDERER_VULKAN_RTX_DESCRIPTOR_ACCELERATION_STRUCTURE = 0,
    RENDERER_VULKAN_RTX_DESCRIPTOR_OUTPUT = 1,
    RENDERER_VULKAN_RTX_DESCRIPTOR_VERTICES = 2,
    RENDERER_VULKAN_RTX_DESCRIPTOR_BASE_MATERIALS = 3,
    RENDERER_VULKAN_RTX_DESCRIPTOR_NORMAL_MATERIALS = 4,
    RENDERER_VULKAN_RTX_DESCRIPTOR_EMISSIVE_MATERIALS = 5,
    RENDERER_VULKAN_RTX_DESCRIPTOR_OVERLAY_GLYPHS = 6,
    RENDERER_VULKAN_RTX_DESCRIPTOR_OVERLAY_ATLAS = 7,
    RENDERER_VULKAN_RTX_DESCRIPTOR_SPRITES = 8,
    RENDERER_VULKAN_RTX_DESCRIPTOR_SPRITE_ATLAS = 9,
    RENDERER_VULKAN_RTX_DESCRIPTOR_DIAGNOSTICS = 10,
    RENDERER_VULKAN_RTX_DESCRIPTOR_VIEW_WEAPON_TRIANGLES = 11,
    RENDERER_VULKAN_RTX_DESCRIPTOR_VIEW_WEAPON_ATLAS = 12,
    RENDERER_VULKAN_RTX_DESCRIPTOR_WORLD_VECTOR_ATLAS = 13,
    RENDERER_VULKAN_RTX_DESCRIPTOR_TONE_MAPPING = 14,
    RENDERER_VULKAN_RTX_DESCRIPTOR_EMISSIVE_TRIANGLES = 15,
    RENDERER_VULKAN_RTX_DESCRIPTOR_MATERIAL_FACTORS = 16,
    RENDERER_VULKAN_RTX_DESCRIPTOR_FRAME_STATE = 17,
    RENDERER_VULKAN_RTX_DESCRIPTOR_TARGET_BASE = 18,
    RENDERER_VULKAN_RTX_DESCRIPTOR_TAA_HISTORY_A = 34,
    RENDERER_VULKAN_RTX_DESCRIPTOR_TAA_HISTORY_B = 35,
    RENDERER_VULKAN_RTX_DESCRIPTOR_BLUE_NOISE = 36,
    RENDERER_VULKAN_RTX_DESCRIPTOR_SKY = 37,
    RENDERER_VULKAN_RTX_DESCRIPTOR_LIGHT_STATS = 38,
    RENDERER_VULKAN_RTX_DESCRIPTOR_COUNT = 39,
    RENDERER_VULKAN_RTX_HISTOGRAM_BIN_COUNT = 128,
    RENDERER_VULKAN_RTX_DIAGNOSTIC_WORD_COUNT = 11
};

typedef struct {
    uint32_t accumulator[RENDERER_VULKAN_RTX_HISTOGRAM_BIN_COUNT];
    float curve[RENDERER_VULKAN_RTX_HISTOGRAM_BIN_COUNT];
    float normalized[RENDERER_VULKAN_RTX_HISTOGRAM_BIN_COUNT];
    float adapted_luminance;
    float tonecurve;
} RendererVulkanRtxToneMappingState;

typedef struct {
    float origin[4];
    float forward[4];
    float right[4];
    float up[4];
    float projection[4];
    RendererVulkanRtxOverlayState overlay;
    uint32_t sprite_control[4];
    float previous_origin[4];
    float previous_forward[4];
    float previous_right[4];
    float previous_up[4];
    uint32_t render_control[4];
    uint32_t temporal_control[4];
    float temporal_values[4];
    uint32_t environment_control[4];
} RendererVulkanRtxFrameState;

struct RendererVulkanRtx {
    RendererVulkanContext context;
    RendererVulkanRtxScene scene;
    /* Strict 1x emitter mesh retained solely for prior Gouraud values. */
    RendererVulkanRtxCpuScene emissive_source_scene;
    RendererVulkanRtxMaterials materials;
    RendererVulkanRtxOverlay overlay;
    RendererVulkanRtxSprites sprites;
    RendererVulkanRtxSky sky;
    RendererVulkanRtxViewWeapon view_weapon;
    RendererVulkanRtxWorldVectors world_vectors;
    VkDescriptorSetLayout descriptor_set_layout;
    VkDescriptorPool descriptor_pool;
    VkDescriptorSet descriptor_set;
    VkPipelineLayout pipeline_layout;
    VkPipeline pipeline;
    VkPipeline compute_pipelines[RENDERER_VULKAN_RTX_COMPUTE_PIPELINE_COUNT];
    RendererVulkanBuffer shader_binding_table;
    RendererVulkanBuffer frame_state;
    RendererVulkanBuffer readback;
    RendererVulkanBuffer diagnostics;
    RendererVulkanBuffer tone_mapping;
    RendererVulkanBuffer emissive_triangles;
    RendererVulkanBuffer light_stats[3];
    RendererVulkanRtxLightHistory light_history;
    RendererVulkanRtxTargets targets;
    VkStridedDeviceAddressRegionKHR raygen_regions[
        RENDERER_VULKAN_RTX_RAYGEN_COUNT];
    VkStridedDeviceAddressRegionKHR miss_region;
    VkStridedDeviceAddressRegionKHR hit_region;
    VkStridedDeviceAddressRegionKHR callable_region;
    VkQueryPool timestamp_pool;
    uint8_t world_light_tessellation;
    uint8_t resources_prepared;
    uint8_t measure_output;
    uint8_t history_valid;
    uint8_t previous_camera_valid;
    uint64_t last_tone_mapping_counter;
    uint8_t timestamp_valid;
    uint8_t light_stats_reset_all;
    uint8_t taa_read_index;
    uint32_t sample_sequence;
    uint16_t target_fps;
    RendererRtxDebugView debug_view;
    float render_scale;
    float filtered_gpu_milliseconds;
    uint32_t adaptive_frame_count;
    uint32_t history_vertex_count;
    uint64_t history_material_signature;
    uint64_t history_sky_signature;
    uint64_t light_stats_identity_generation;
    RendererVulkanRtxFrameState previous_frame_state;
    size_t last_ui_coverage;
    size_t last_projectile_coverage;
    size_t last_view_weapon_coverage;
    size_t last_indirect_light_coverage;
    size_t last_indirect_light_energy;
    size_t last_direct_light_energy;
    size_t last_source_gouraud_energy;
    size_t last_light_shadow_samples;
    size_t last_partition_guided_samples;
    size_t last_light_guided_samples;
    uint64_t last_view_weapon_rgb_checksum;
    uint64_t last_frame_rgb_checksum;
};

static const float renderer_vulkan_rtx_pi = 3.14159265358979323846f;
static const float renderer_vulkan_rtx_source_y_unit = 1.0f / 128.0f;
static const float renderer_vulkan_rtx_source_angle_full_turn = 8192.0f;
static const float renderer_vulkan_rtx_source_fullscreen_depth_scale =
    4.0f * (32767.0f / 65536.0f) * (85.0f / 256.0f) * (927.0f / 1024.0f);

static void renderer_vulkan_rtx_tone_mapping_push_constants(
    uint8_t reset_curve, float frame_time, float push[16])
{
    const float slope_blur_sigma = 12.0f;
    float gaussian_sum = 0.0f;

    memset(push, 0, sizeof(float) * 16u);
    push[0] = reset_curve != 0u ? 1.0f : 0.0f;
    push[1] = frame_time;
    for (uint32_t index = 0u; index < 14u; ++index) {
        float offset = (float)index;
        float weight = expf(
            -(offset * offset) /
            (2.0f * slope_blur_sigma * slope_blur_sigma));

        push[index + 2u] = weight;
        gaussian_sum += weight * (index == 0u ? 1.0f : 2.0f);
    }
    for (uint32_t index = 0u; index < 14u; ++index)
        push[index + 2u] /= gaussian_sum;
}

static void renderer_vulkan_rtx_set_error(char *error, size_t error_size,
                                          const char *message)
{
    if (error && error_size > 0u) {
        (void)snprintf(error, error_size, "%s", message);
    }
}

static void renderer_vulkan_rtx_set_result_error(
    char *error, size_t error_size, const char *operation, VkResult result)
{
    if (error && error_size > 0u) {
        (void)snprintf(error, error_size, "%s failed with VkResult %d",
                       operation, (int)result);
    }
}

static VkDeviceSize renderer_vulkan_rtx_align(VkDeviceSize value,
                                              VkDeviceSize alignment)
{
    return alignment == 0u ? value :
        (value + alignment - 1u) & ~(alignment - 1u);
}

static int renderer_vulkan_rtx_read_shader(
    const char *shader_name, uint32_t **out_words, size_t *out_byte_count,
    char *error, size_t error_size)
{
    char *base_path = SDL_GetBasePath();
    char path[1024];
    FILE *file = NULL;
    long file_size;
    uint32_t *words = NULL;
    int written;

    if (!base_path || !*base_path) {
        if (base_path) {
            SDL_free(base_path);
        }
        renderer_vulkan_rtx_set_error(
            error, error_size, "SDL returned no executable path for RTX shaders");
        return 0;
    }
    written = snprintf(path, sizeof(path), "%srtx_shaders/%s.spv",
                       base_path, shader_name);
    SDL_free(base_path);
    if (written < 0 || (size_t)written >= sizeof(path)) {
        renderer_vulkan_rtx_set_error(error, error_size,
                                      "Vulkan RTX shader path is too long");
        return 0;
    }
    file = fopen(path, "rb");
    if (!file || fseek(file, 0, SEEK_END) != 0 ||
        (file_size = ftell(file)) <= 0 || (file_size & 3L) != 0L ||
        fseek(file, 0, SEEK_SET) != 0) {
        if (file) {
            fclose(file);
        }
        if (error && error_size > 0u) {
            (void)snprintf(error, error_size,
                           "Vulkan RTX shader is missing or malformed: %s", path);
        }
        return 0;
    }
    words = malloc((size_t)file_size);
    if (!words || fread(words, 1u, (size_t)file_size, file) != (size_t)file_size) {
        free(words);
        fclose(file);
        renderer_vulkan_rtx_set_error(error, error_size,
                                      "Vulkan RTX shader read failed");
        return 0;
    }
    fclose(file);
    *out_words = words;
    *out_byte_count = (size_t)file_size;
    return 1;
}

static int renderer_vulkan_rtx_create_descriptor_state(
    RendererVulkanRtx *renderer, char *error, size_t error_size)
{
    VkDescriptorSetLayoutBinding bindings[RENDERER_VULKAN_RTX_DESCRIPTOR_COUNT] = {0};
    VkDescriptorSetLayoutCreateInfo layout_info = {
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO
    };
    VkDescriptorPoolSize pool_sizes[4] = {0};
    VkDescriptorPoolCreateInfo pool_info = {
        VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO
    };
    VkDescriptorSetAllocateInfo allocate_info = {
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO
    };
    VkResult result;

    bindings[0].binding = RENDERER_VULKAN_RTX_DESCRIPTOR_ACCELERATION_STRUCTURE;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    bindings[0].descriptorCount = 1u;
    bindings[0].stageFlags = VK_SHADER_STAGE_RAYGEN_BIT_KHR;
    bindings[1].binding = RENDERER_VULKAN_RTX_DESCRIPTOR_OUTPUT;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    bindings[1].descriptorCount = 1u;
    bindings[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    bindings[2].binding = RENDERER_VULKAN_RTX_DESCRIPTOR_VERTICES;
    bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[2].descriptorCount = 1u;
    bindings[2].stageFlags = VK_SHADER_STAGE_RAYGEN_BIT_KHR |
        VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR;
    for (uint32_t index = 3u; index < 6u; ++index) {
        bindings[index].binding = index;
        bindings[index].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        bindings[index].descriptorCount = 1u;
        bindings[index].stageFlags = VK_SHADER_STAGE_RAYGEN_BIT_KHR |
            VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR;
    }
    bindings[6].binding = RENDERER_VULKAN_RTX_DESCRIPTOR_OVERLAY_GLYPHS;
    bindings[6].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[6].descriptorCount = 1u;
    bindings[6].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    bindings[7].binding = RENDERER_VULKAN_RTX_DESCRIPTOR_OVERLAY_ATLAS;
    bindings[7].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[7].descriptorCount = 1u;
    bindings[7].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    bindings[8].binding = RENDERER_VULKAN_RTX_DESCRIPTOR_SPRITES;
    bindings[8].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[8].descriptorCount = 1u;
    bindings[8].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    bindings[9].binding = RENDERER_VULKAN_RTX_DESCRIPTOR_SPRITE_ATLAS;
    bindings[9].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[9].descriptorCount = 1u;
    bindings[9].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    bindings[10].binding = RENDERER_VULKAN_RTX_DESCRIPTOR_DIAGNOSTICS;
    bindings[10].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[10].descriptorCount = 1u;
    bindings[10].stageFlags = VK_SHADER_STAGE_RAYGEN_BIT_KHR |
        VK_SHADER_STAGE_COMPUTE_BIT;
    bindings[11].binding =
        RENDERER_VULKAN_RTX_DESCRIPTOR_VIEW_WEAPON_TRIANGLES;
    bindings[11].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[11].descriptorCount = 1u;
    bindings[11].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    bindings[12].binding = RENDERER_VULKAN_RTX_DESCRIPTOR_VIEW_WEAPON_ATLAS;
    bindings[12].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[12].descriptorCount = 1u;
    bindings[12].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    bindings[13].binding = RENDERER_VULKAN_RTX_DESCRIPTOR_WORLD_VECTOR_ATLAS;
    bindings[13].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[13].descriptorCount = 1u;
    bindings[13].stageFlags = VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR;
    bindings[14].binding = RENDERER_VULKAN_RTX_DESCRIPTOR_TONE_MAPPING;
    bindings[14].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[14].descriptorCount = 1u;
    bindings[14].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    bindings[15].binding = RENDERER_VULKAN_RTX_DESCRIPTOR_EMISSIVE_TRIANGLES;
    bindings[15].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[15].descriptorCount = 1u;
    bindings[15].stageFlags = VK_SHADER_STAGE_RAYGEN_BIT_KHR;
    bindings[16].binding = RENDERER_VULKAN_RTX_DESCRIPTOR_MATERIAL_FACTORS;
    bindings[16].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[16].descriptorCount = 1u;
    bindings[16].stageFlags = VK_SHADER_STAGE_RAYGEN_BIT_KHR |
        VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR | VK_SHADER_STAGE_COMPUTE_BIT;
    bindings[17].binding = RENDERER_VULKAN_RTX_DESCRIPTOR_FRAME_STATE;
    bindings[17].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[17].descriptorCount = 1u;
    bindings[17].stageFlags = VK_SHADER_STAGE_RAYGEN_BIT_KHR |
        VK_SHADER_STAGE_COMPUTE_BIT;
    for (uint32_t index = RENDERER_VULKAN_RTX_DESCRIPTOR_TARGET_BASE;
         index <= RENDERER_VULKAN_RTX_DESCRIPTOR_TAA_HISTORY_B; ++index) {
        bindings[index].binding = index;
        bindings[index].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        bindings[index].descriptorCount = 1u;
        bindings[index].stageFlags = VK_SHADER_STAGE_RAYGEN_BIT_KHR |
            VK_SHADER_STAGE_COMPUTE_BIT;
    }
    bindings[RENDERER_VULKAN_RTX_DESCRIPTOR_BLUE_NOISE].binding =
        RENDERER_VULKAN_RTX_DESCRIPTOR_BLUE_NOISE;
    bindings[RENDERER_VULKAN_RTX_DESCRIPTOR_BLUE_NOISE].descriptorType =
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[RENDERER_VULKAN_RTX_DESCRIPTOR_BLUE_NOISE].descriptorCount = 1u;
    bindings[RENDERER_VULKAN_RTX_DESCRIPTOR_BLUE_NOISE].stageFlags =
        VK_SHADER_STAGE_RAYGEN_BIT_KHR;
    bindings[RENDERER_VULKAN_RTX_DESCRIPTOR_SKY].binding =
        RENDERER_VULKAN_RTX_DESCRIPTOR_SKY;
    bindings[RENDERER_VULKAN_RTX_DESCRIPTOR_SKY].descriptorType =
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[RENDERER_VULKAN_RTX_DESCRIPTOR_SKY].descriptorCount = 1u;
    bindings[RENDERER_VULKAN_RTX_DESCRIPTOR_SKY].stageFlags =
        VK_SHADER_STAGE_COMPUTE_BIT;
    bindings[RENDERER_VULKAN_RTX_DESCRIPTOR_LIGHT_STATS].binding =
        RENDERER_VULKAN_RTX_DESCRIPTOR_LIGHT_STATS;
    bindings[RENDERER_VULKAN_RTX_DESCRIPTOR_LIGHT_STATS].descriptorType =
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[RENDERER_VULKAN_RTX_DESCRIPTOR_LIGHT_STATS].descriptorCount = 3u;
    bindings[RENDERER_VULKAN_RTX_DESCRIPTOR_LIGHT_STATS].stageFlags =
        VK_SHADER_STAGE_RAYGEN_BIT_KHR;
    layout_info.bindingCount = RENDERER_VULKAN_RTX_DESCRIPTOR_COUNT;
    layout_info.pBindings = bindings;
    result = vkCreateDescriptorSetLayout(
        renderer->context.device, &layout_info, NULL,
        &renderer->descriptor_set_layout);
    if (result != VK_SUCCESS) {
        renderer_vulkan_rtx_set_result_error(
            error, error_size, "vkCreateDescriptorSetLayout", result);
        return 0;
    }
    pool_sizes[0].type = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    pool_sizes[0].descriptorCount = 1u;
    pool_sizes[1].type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    pool_sizes[1].descriptorCount = 19u;
    pool_sizes[2].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    pool_sizes[2].descriptorCount = 12u;
    pool_sizes[3].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    pool_sizes[3].descriptorCount = 9u;
    pool_info.maxSets = 1u;
    pool_info.poolSizeCount = 4u;
    pool_info.pPoolSizes = pool_sizes;
    result = vkCreateDescriptorPool(renderer->context.device, &pool_info, NULL,
                                    &renderer->descriptor_pool);
    if (result != VK_SUCCESS) {
        renderer_vulkan_rtx_set_result_error(
            error, error_size, "vkCreateDescriptorPool", result);
        return 0;
    }
    allocate_info.descriptorPool = renderer->descriptor_pool;
    allocate_info.descriptorSetCount = 1u;
    allocate_info.pSetLayouts = &renderer->descriptor_set_layout;
    result = vkAllocateDescriptorSets(renderer->context.device, &allocate_info,
                                      &renderer->descriptor_set);
    if (result != VK_SUCCESS) {
        renderer_vulkan_rtx_set_result_error(
            error, error_size, "vkAllocateDescriptorSets", result);
        return 0;
    }
    return 1;
}

static int renderer_vulkan_rtx_create_pipeline(
    RendererVulkanRtx *renderer, char *error, size_t error_size)
{
    static const char *shader_names[RENDERER_VULKAN_RTX_SHADER_COUNT] = {
        "primary.rgen", "direct.rgen", "indirect.rgen",
        "primary.rmiss", "shadow.rmiss", "primary.rchit"
    };
    const VkShaderStageFlagBits shader_stages[RENDERER_VULKAN_RTX_SHADER_COUNT] = {
        VK_SHADER_STAGE_RAYGEN_BIT_KHR,
        VK_SHADER_STAGE_RAYGEN_BIT_KHR,
        VK_SHADER_STAGE_RAYGEN_BIT_KHR,
        VK_SHADER_STAGE_MISS_BIT_KHR,
        VK_SHADER_STAGE_MISS_BIT_KHR,
        VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR
    };
    VkShaderModule modules[RENDERER_VULKAN_RTX_SHADER_COUNT] = {VK_NULL_HANDLE};
    VkPipelineShaderStageCreateInfo stages[RENDERER_VULKAN_RTX_SHADER_COUNT] = {0};
    VkRayTracingShaderGroupCreateInfoKHR groups[RENDERER_VULKAN_RTX_SHADER_COUNT] = {0};
    VkPushConstantRange push_constant = {0};
    VkPipelineLayoutCreateInfo layout_info = {
        VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO
    };
    VkRayTracingPipelineCreateInfoKHR pipeline_info = {
        VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR
    };
    uint32_t *shader_words = NULL;
    size_t shader_byte_count = 0u;
    VkResult result = VK_SUCCESS;
    int success = 0;

    if (renderer->context.ray_pipeline_properties.maxRayRecursionDepth < 1u) {
        renderer_vulkan_rtx_set_error(
            error, error_size,
            "Vulkan RTX device does not support ray-pipeline recursion");
        return 0;
    }

    for (uint32_t index = 0u; index < RENDERER_VULKAN_RTX_SHADER_COUNT; ++index) {
        VkShaderModuleCreateInfo module_info = {
            VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO
        };

        if (!renderer_vulkan_rtx_read_shader(
                shader_names[index], &shader_words, &shader_byte_count,
                error, error_size)) {
            goto done;
        }
        module_info.codeSize = shader_byte_count;
        module_info.pCode = shader_words;
        result = vkCreateShaderModule(renderer->context.device, &module_info,
                                      NULL, &modules[index]);
        free(shader_words);
        shader_words = NULL;
        if (result != VK_SUCCESS) {
            renderer_vulkan_rtx_set_result_error(
                error, error_size, "vkCreateShaderModule", result);
            goto done;
        }
        stages[index].sType =
            VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[index].stage = shader_stages[index];
        stages[index].module = modules[index];
        stages[index].pName = "main";
        groups[index].sType =
            VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR;
        groups[index].generalShader = VK_SHADER_UNUSED_KHR;
        groups[index].closestHitShader = VK_SHADER_UNUSED_KHR;
        groups[index].anyHitShader = VK_SHADER_UNUSED_KHR;
        groups[index].intersectionShader = VK_SHADER_UNUSED_KHR;
    }
    for (uint32_t index = 0u; index < 5u; ++index) {
        groups[index].type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR;
        groups[index].generalShader = index;
    }
    groups[5].type = VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR;
    groups[5].closestHitShader = 5u;
    push_constant.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    push_constant.offset = 0u;
    /* Atrous uses the first four words. Q2RTX's tone-curve stage uses the
     * complete 16-float block for reset, frame time, and Gaussian weights. */
    push_constant.size = sizeof(float) * 16u;
    layout_info.setLayoutCount = 1u;
    layout_info.pSetLayouts = &renderer->descriptor_set_layout;
    layout_info.pushConstantRangeCount = 1u;
    layout_info.pPushConstantRanges = &push_constant;
    result = vkCreatePipelineLayout(renderer->context.device, &layout_info,
                                    NULL, &renderer->pipeline_layout);
    if (result != VK_SUCCESS) {
        renderer_vulkan_rtx_set_result_error(
            error, error_size, "vkCreatePipelineLayout", result);
        goto done;
    }
    pipeline_info.stageCount = RENDERER_VULKAN_RTX_SHADER_COUNT;
    pipeline_info.pStages = stages;
    pipeline_info.groupCount = RENDERER_VULKAN_RTX_SHADER_COUNT;
    pipeline_info.pGroups = groups;
    pipeline_info.maxPipelineRayRecursionDepth = 1u;
    pipeline_info.layout = renderer->pipeline_layout;
    result = vkCreateRayTracingPipelinesKHR(
        renderer->context.device, VK_NULL_HANDLE, VK_NULL_HANDLE, 1u,
        &pipeline_info, NULL, &renderer->pipeline);
    if (result != VK_SUCCESS) {
        renderer_vulkan_rtx_set_result_error(
            error, error_size, "vkCreateRayTracingPipelinesKHR", result);
        goto done;
    }
    {
        static const char *compute_names[
            RENDERER_VULKAN_RTX_COMPUTE_PIPELINE_COUNT] = {
            "temporal.comp", "atrous.comp", "compose.comp", "taau.comp",
            "tone_mapping_curve.comp", "composite.comp"
        };

        for (uint32_t index = 0u;
             index < RENDERER_VULKAN_RTX_COMPUTE_PIPELINE_COUNT; ++index) {
            VkShaderModuleCreateInfo module_info = {
                VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO
            };
            VkPipelineShaderStageCreateInfo stage = {
                VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO
            };
            VkComputePipelineCreateInfo compute_info = {
                VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO
            };
            VkShaderModule module = VK_NULL_HANDLE;

            if (!renderer_vulkan_rtx_read_shader(
                    compute_names[index], &shader_words, &shader_byte_count,
                    error, error_size)) {
                goto done;
            }
            module_info.codeSize = shader_byte_count;
            module_info.pCode = shader_words;
            result = vkCreateShaderModule(renderer->context.device,
                                          &module_info, NULL, &module);
            free(shader_words);
            shader_words = NULL;
            if (result == VK_SUCCESS) {
                stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
                stage.module = module;
                stage.pName = "main";
                compute_info.stage = stage;
                compute_info.layout = renderer->pipeline_layout;
                result = vkCreateComputePipelines(
                    renderer->context.device, VK_NULL_HANDLE, 1u,
                    &compute_info, NULL, &renderer->compute_pipelines[index]);
            }
            if (module != VK_NULL_HANDLE) {
                vkDestroyShaderModule(renderer->context.device, module, NULL);
            }
            if (result != VK_SUCCESS) {
                renderer_vulkan_rtx_set_result_error(
                    error, error_size, "create Q2RTX compute pipeline", result);
                goto done;
            }
        }
    }
    success = 1;

done:
    free(shader_words);
    for (uint32_t index = 0u; index < RENDERER_VULKAN_RTX_SHADER_COUNT; ++index) {
        if (modules[index] != VK_NULL_HANDLE) {
            vkDestroyShaderModule(renderer->context.device, modules[index], NULL);
        }
    }
    return success;
}

static int renderer_vulkan_rtx_create_shader_binding_table(
    RendererVulkanRtx *renderer, char *error, size_t error_size)
{
    const VkPhysicalDeviceRayTracingPipelinePropertiesKHR *properties =
        &renderer->context.ray_pipeline_properties;
    VkDeviceSize handle_stride = renderer_vulkan_rtx_align(
        properties->shaderGroupHandleSize,
        properties->shaderGroupHandleAlignment);
    VkDeviceSize record_stride = renderer_vulkan_rtx_align(
        handle_stride, properties->shaderGroupBaseAlignment);
    VkDeviceSize table_size = record_stride * RENDERER_VULKAN_RTX_SHADER_COUNT;
    size_t handles_size = (size_t)properties->shaderGroupHandleSize *
        RENDERER_VULKAN_RTX_SHADER_COUNT;
    uint8_t *handles = malloc(handles_size);
    uint8_t *table = calloc(1u, (size_t)table_size);
    VkResult result;
    int success = 0;

    if (!handles || !table) {
        renderer_vulkan_rtx_set_error(
            error, error_size, "Vulkan RTX shader-binding-table allocation failed");
        goto done;
    }
    result = vkGetRayTracingShaderGroupHandlesKHR(
        renderer->context.device, renderer->pipeline, 0u,
        RENDERER_VULKAN_RTX_SHADER_COUNT, handles_size, handles);
    if (result != VK_SUCCESS) {
        renderer_vulkan_rtx_set_result_error(
            error, error_size, "vkGetRayTracingShaderGroupHandlesKHR", result);
        goto done;
    }
    for (uint32_t index = 0u; index < RENDERER_VULKAN_RTX_SHADER_COUNT; ++index) {
        memcpy(table + (size_t)(record_stride * index),
               handles + (size_t)properties->shaderGroupHandleSize * index,
               properties->shaderGroupHandleSize);
    }
    if (!renderer_vulkan_buffer_create(
            &renderer->context, table_size,
            VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR |
                VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            &renderer->shader_binding_table, error, error_size) ||
        !renderer_vulkan_buffer_write(
            &renderer->context, &renderer->shader_binding_table,
            table, (size_t)table_size, error, error_size)) {
        goto done;
    }
    for (uint32_t index = 0u;
         index < RENDERER_VULKAN_RTX_RAYGEN_COUNT; ++index) {
        renderer->raygen_regions[index].deviceAddress =
            renderer->shader_binding_table.address + record_stride * index;
        renderer->raygen_regions[index].stride = record_stride;
        renderer->raygen_regions[index].size = record_stride;
    }
    renderer->miss_region.deviceAddress = renderer->shader_binding_table.address +
        record_stride * RENDERER_VULKAN_RTX_RAYGEN_COUNT;
    renderer->miss_region.stride = record_stride;
    renderer->miss_region.size = record_stride * 2u;
    renderer->hit_region.deviceAddress =
        renderer->shader_binding_table.address + record_stride * 5u;
    renderer->hit_region.stride = record_stride;
    renderer->hit_region.size = record_stride;
    memset(&renderer->callable_region, 0, sizeof(renderer->callable_region));
    success = 1;

done:
    free(table);
    free(handles);
    return success;
}

RendererVulkanRtx *renderer_vulkan_rtx_create(
    int window_width, int window_height, const char *window_title,
    int desktop_window, int hidden_window, uint8_t world_light_tessellation,
    uint16_t target_fps, RendererRtxDebugView debug_view,
    char *error, size_t error_size)
{
    RendererVulkanRtx *renderer;

    renderer = calloc(1u, sizeof(*renderer));
    if (!renderer) {
        renderer_vulkan_rtx_set_error(error, error_size,
                                      "Vulkan RTX renderer allocation failed");
        return NULL;
    }
    renderer->world_light_tessellation = world_light_tessellation;
    renderer->target_fps = target_fps;
    renderer->debug_view = debug_view;
    renderer->render_scale = hidden_window != 0 ? 1.0f : 0.67f;
    renderer->measure_output = hidden_window != 0;
    if (!renderer_vulkan_context_create(
            &renderer->context, window_width, window_height, window_title,
            desktop_window, hidden_window, error, error_size) ||
        !renderer_vulkan_rtx_overlay_create(
            &renderer->context, &renderer->overlay, error, error_size) ||
        !renderer_vulkan_rtx_sprites_create(
            &renderer->context, &renderer->sprites, error, error_size) ||
        !renderer_vulkan_rtx_sky_create(
            &renderer->context, &renderer->sky, error, error_size) ||
        !renderer_vulkan_rtx_view_weapon_create(
            &renderer->context, &renderer->view_weapon, error, error_size) ||
        !renderer_vulkan_rtx_world_vectors_create(
            &renderer->context, &renderer->world_vectors, error, error_size) ||
        !renderer_vulkan_rtx_create_descriptor_state(renderer, error, error_size) ||
        !renderer_vulkan_rtx_create_pipeline(renderer, error, error_size) ||
        !renderer_vulkan_rtx_create_shader_binding_table(renderer, error, error_size) ||
        !renderer_vulkan_buffer_create(
            &renderer->context, sizeof(RendererVulkanRtxFrameState),
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            &renderer->frame_state, error, error_size) ||
        !renderer_vulkan_buffer_create(
            &renderer->context,
            sizeof(uint32_t) * RENDERER_VULKAN_RTX_DIAGNOSTIC_WORD_COUNT,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            &renderer->diagnostics, error, error_size) ||
        !renderer_vulkan_buffer_create(
            &renderer->context, sizeof(RendererVulkanRtxToneMappingState),
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            &renderer->tone_mapping, error, error_size)) {
        renderer_vulkan_rtx_destroy(renderer);
        return NULL;
    }
    {
        RendererVulkanRtxToneMappingState initial_tone_mapping = {0};

        if (!renderer_vulkan_buffer_write(
                &renderer->context, &renderer->tone_mapping,
                &initial_tone_mapping, sizeof(initial_tone_mapping),
                error, error_size)) {
            renderer_vulkan_rtx_destroy(renderer);
            return NULL;
        }
    }
    {
        VkQueryPoolCreateInfo query_info = {
            VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO
        };
        VkResult result;

        query_info.queryType = VK_QUERY_TYPE_TIMESTAMP;
        query_info.queryCount = 2u;
        result = vkCreateQueryPool(renderer->context.device, &query_info,
                                   NULL, &renderer->timestamp_pool);
        if (result != VK_SUCCESS) {
            renderer_vulkan_rtx_set_result_error(
                error, error_size, "vkCreateQueryPool(RTX timestamps)", result);
            renderer_vulkan_rtx_destroy(renderer);
            return NULL;
        }
    }
    return renderer;
}

void renderer_vulkan_rtx_destroy(RendererVulkanRtx *renderer)
{
    if (!renderer) {
        return;
    }
    if (renderer->context.device != VK_NULL_HANDLE) {
        (void)vkDeviceWaitIdle(renderer->context.device);
        renderer_vulkan_rtx_scene_destroy(&renderer->context, &renderer->scene);
        renderer_vulkan_rtx_materials_destroy(
            &renderer->context, &renderer->materials);
        renderer_vulkan_rtx_overlay_destroy(
            &renderer->context, &renderer->overlay);
        renderer_vulkan_rtx_sprites_destroy(
            &renderer->context, &renderer->sprites);
        renderer_vulkan_rtx_sky_destroy(
            &renderer->context, &renderer->sky);
        renderer_vulkan_rtx_view_weapon_destroy(
            &renderer->context, &renderer->view_weapon);
        renderer_vulkan_rtx_world_vectors_destroy(
            &renderer->context, &renderer->world_vectors);
        renderer_vulkan_buffer_destroy(
            &renderer->context, &renderer->shader_binding_table);
        renderer_vulkan_buffer_destroy(&renderer->context, &renderer->frame_state);
        renderer_vulkan_buffer_destroy(&renderer->context, &renderer->readback);
        renderer_vulkan_buffer_destroy(&renderer->context, &renderer->diagnostics);
        renderer_vulkan_buffer_destroy(&renderer->context,
                                       &renderer->tone_mapping);
        renderer_vulkan_buffer_destroy(
            &renderer->context, &renderer->emissive_triangles);
        for (uint32_t index = 0u; index < 3u; ++index) {
            renderer_vulkan_buffer_destroy(
                &renderer->context, &renderer->light_stats[index]);
        }
        renderer_vulkan_rtx_targets_destroy(&renderer->context,
                                             &renderer->targets);
        if (renderer->timestamp_pool != VK_NULL_HANDLE) {
            vkDestroyQueryPool(renderer->context.device,
                               renderer->timestamp_pool, NULL);
        }
        for (uint32_t index = 0u;
             index < RENDERER_VULKAN_RTX_COMPUTE_PIPELINE_COUNT; ++index) {
            if (renderer->compute_pipelines[index] != VK_NULL_HANDLE) {
                vkDestroyPipeline(renderer->context.device,
                                  renderer->compute_pipelines[index], NULL);
            }
        }
        if (renderer->pipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(renderer->context.device, renderer->pipeline, NULL);
        }
        if (renderer->pipeline_layout != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(
                renderer->context.device, renderer->pipeline_layout, NULL);
        }
        if (renderer->descriptor_pool != VK_NULL_HANDLE) {
            vkDestroyDescriptorPool(
                renderer->context.device, renderer->descriptor_pool, NULL);
        }
        if (renderer->descriptor_set_layout != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(
                renderer->context.device, renderer->descriptor_set_layout, NULL);
        }
    }
    renderer_vulkan_rtx_cpu_scene_destroy(&renderer->emissive_source_scene);
    renderer_vulkan_rtx_light_history_release(&renderer->light_history);
    renderer_vulkan_context_destroy(&renderer->context);
    free(renderer);
}

int renderer_vulkan_rtx_prepare_resources(
    RendererVulkanRtx *renderer, const RendererResourceCatalog *catalog,
    size_t *out_prepared_vector_material_count, char *error, size_t error_size)
{
    if (!renderer || !catalog || !out_prepared_vector_material_count ||
        !catalog->source_display_palette_bytes ||
        catalog->source_display_palette_byte_count < 256u * 3u) {
        renderer_vulkan_rtx_set_error(
            error, error_size, "Vulkan RTX resource catalog is invalid");
        return 0;
    }
    /* World resources arrive through retained SceneMaterial descriptors.
     * Vector resources are converted by the dedicated object path added next. */
    *out_prepared_vector_material_count = 0u;
    renderer->resources_prepared = 1u;
    return 1;
}

int renderer_vulkan_rtx_get_presentation_size(
    const RendererVulkanRtx *renderer, int *out_width, int *out_height)
{
    if (!renderer || !out_width || !out_height || !renderer->context.window) {
        return 0;
    }
    SDL_Vulkan_GetDrawableSize(renderer->context.window, out_width, out_height);
    return *out_width > 0 && *out_height > 0;
}

int renderer_vulkan_rtx_set_debug_view(RendererVulkanRtx *renderer,
                                       RendererRtxDebugView debug_view)
{
    if (!renderer || debug_view < RENDERER_RTX_DEBUG_FINAL ||
        debug_view > RENDERER_RTX_DEBUG_VARIANCE) {
        return 0;
    }
    if (renderer->debug_view != debug_view) {
        renderer->debug_view = debug_view;
        renderer->history_valid = 0u;
    }
    return 1;
}

static int renderer_vulkan_rtx_light_stats_ensure(
    RendererVulkanRtx *renderer,
    const RendererVulkanRtxLightUpload *upload,
    char *error, size_t error_size)
{
    uint64_t slot_count = upload->stats_slot_count != 0u ?
        upload->stats_slot_count : 1u;
    uint64_t light_record_count;
    uint64_t partition_record_count;
    uint64_t record_count;
    uint64_t word_count;
    VkDeviceSize required_size;
    int recreate = 0;

    if (upload->list_count == 0u ||
        slot_count > UINT64_MAX / upload->list_count ||
        (upload->max_partition_count != 0u &&
         upload->max_partition_count >
            UINT64_MAX / upload->list_count)) {
        renderer_vulkan_rtx_set_error(
            error, error_size,
            "Vulkan RTX light statistics allocation overflowed");
        return 0;
    }
    light_record_count = (uint64_t)upload->list_count * slot_count;
    partition_record_count = (uint64_t)upload->list_count *
        upload->max_partition_count;
    if (partition_record_count > UINT64_MAX - light_record_count ||
        (record_count = light_record_count + partition_record_count) >
            UINT64_MAX / 12u) {
        renderer_vulkan_rtx_set_error(
            error, error_size,
            "Vulkan RTX light statistics allocation overflowed");
        return 0;
    }
    word_count = record_count * 12u;
    if (word_count > UINT64_MAX / sizeof(uint32_t)) {
        renderer_vulkan_rtx_set_error(
            error, error_size,
            "Vulkan RTX light statistics allocation overflowed");
        return 0;
    }
    required_size = (VkDeviceSize)(word_count * sizeof(uint32_t));
    for (uint32_t index = 0u; index < 3u; ++index) {
        if (renderer->light_stats[index].size != required_size)
            recreate = 1;
    }
    if (recreate) {
        for (uint32_t index = 0u; index < 3u; ++index) {
            renderer_vulkan_buffer_destroy(
                &renderer->context, &renderer->light_stats[index]);
        }
        for (uint32_t index = 0u; index < 3u; ++index) {
            if (!renderer_vulkan_buffer_create(
                    &renderer->context, required_size,
                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                        VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                    VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                    &renderer->light_stats[index], error, error_size)) {
                for (uint32_t destroy_index = 0u;
                     destroy_index < 3u; ++destroy_index) {
                    renderer_vulkan_buffer_destroy(
                        &renderer->context,
                        &renderer->light_stats[destroy_index]);
                }
                return 0;
            }
        }
        renderer->light_stats_reset_all = 1u;
    }
    if (renderer->light_stats_identity_generation !=
        upload->identity_generation) {
        renderer->light_stats_identity_generation =
            upload->identity_generation;
        renderer->light_stats_reset_all = 1u;
    }
    return 1;
}

static int renderer_vulkan_rtx_prepare_emissive_triangles(
    RendererVulkanRtx *renderer, const SceneFrame *frame,
    char *error, size_t error_size)
{
    RendererVulkanRtxCpuScene source_scene = {0};
    RendererVulkanRtxLightUpload upload = {0};
    const SceneLighting *lighting = NULL;
    VkDeviceSize upload_size;

    for (size_t index = 0u; index < frame->count; ++index) {
        if (frame->commands[index].type == SCENE_COMMAND_LIGHTING) {
            lighting = &frame->commands[index].data.lighting;
            break;
        }
    }

    /* Q2RTX bsp_mesh.c:collect_light_polys extracts physical emitters before
     * presentation tessellation.  The strict world mesh preserves that same
     * invariant and prevents a 4x lighting mesh from creating 16x lights. */
    if (!renderer_vulkan_rtx_flatten_world(
            frame, 1u, &source_scene, error, error_size)) {
        return 0;
    }
    if (renderer->emissive_source_scene.vertices) {
        (void)renderer_vulkan_rtx_cpu_scene_link_previous(
            &source_scene, &renderer->emissive_source_scene);
    }
    if (!renderer_vulkan_rtx_lights_build(
            &source_scene, renderer->materials.factor_values,
            renderer->materials.emissive_info, lighting,
            &renderer->light_history, &upload,
            error, error_size)) {
        renderer_vulkan_rtx_cpu_scene_destroy(&source_scene);
        renderer_vulkan_rtx_lights_release(&upload);
        return 0;
    }
    if (!renderer_vulkan_rtx_light_stats_ensure(
            renderer, &upload, error, error_size)) {
        renderer_vulkan_rtx_cpu_scene_destroy(&source_scene);
        renderer_vulkan_rtx_lights_release(&upload);
        return 0;
    }
    upload_size = (VkDeviceSize)(upload.word_count * sizeof(*upload.words));
    if (renderer->emissive_triangles.size != upload_size) {
        renderer_vulkan_buffer_destroy(
            &renderer->context, &renderer->emissive_triangles);
        if (!renderer_vulkan_buffer_create(
                &renderer->context, upload_size,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                    VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                &renderer->emissive_triangles, error, error_size)) {
            renderer_vulkan_rtx_cpu_scene_destroy(&source_scene);
            renderer_vulkan_rtx_lights_release(&upload);
            return 0;
        }
    }
    if (!renderer_vulkan_buffer_write(
            &renderer->context, &renderer->emissive_triangles,
            upload.words, (size_t)upload_size, error, error_size)) {
        renderer_vulkan_rtx_cpu_scene_destroy(&source_scene);
        renderer_vulkan_rtx_lights_release(&upload);
        return 0;
    }
    renderer_vulkan_rtx_cpu_scene_destroy(
        &renderer->emissive_source_scene);
    renderer->emissive_source_scene = source_scene;
    renderer_vulkan_rtx_lights_release(&upload);
    return 1;
}

static void renderer_vulkan_rtx_update_descriptors(RendererVulkanRtx *renderer)
{
    VkWriteDescriptorSetAccelerationStructureKHR acceleration_write = {
        VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR
    };
    VkDescriptorImageInfo image_info = {0};
    VkDescriptorBufferInfo buffer_info = {0};
    VkDescriptorImageInfo material_image_infos[3] = {0};
    VkDescriptorImageInfo overlay_image_info = {0};
    VkDescriptorBufferInfo overlay_buffer_info = {0};
    VkDescriptorBufferInfo sprite_buffer_info = {0};
    VkDescriptorImageInfo sprite_image_info = {0};
    VkDescriptorBufferInfo diagnostics_buffer_info = {0};
    VkDescriptorBufferInfo tone_mapping_buffer_info = {0};
    VkDescriptorBufferInfo view_weapon_buffer_info = {0};
    VkDescriptorImageInfo view_weapon_image_info = {0};
    VkDescriptorImageInfo world_vector_image_info = {0};
    VkDescriptorBufferInfo emissive_triangle_buffer_info = {0};
    VkDescriptorBufferInfo material_factor_buffer_info = {0};
    VkDescriptorBufferInfo frame_state_buffer_info = {0};
    VkDescriptorImageInfo target_image_infos[
        RENDERER_VULKAN_RTX_TARGET_COUNT] = {0};
    VkDescriptorImageInfo taa_image_infos[2] = {0};
    VkDescriptorImageInfo blue_noise_image_info = {0};
    VkDescriptorImageInfo sky_image_info = {0};
    VkDescriptorBufferInfo light_stats_buffer_infos[3] = {0};
    VkWriteDescriptorSet writes[RENDERER_VULKAN_RTX_DESCRIPTOR_COUNT] = {0};

    acceleration_write.accelerationStructureCount = 1u;
    acceleration_write.pAccelerationStructures = &renderer->scene.top_level.handle;
    image_info.imageView = renderer->context.trace_output.view;
    image_info.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    buffer_info.buffer = renderer->scene.vertices.handle;
    buffer_info.range = renderer->scene.vertices.size;
    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].pNext = &acceleration_write;
    writes[0].dstSet = renderer->descriptor_set;
    writes[0].dstBinding = RENDERER_VULKAN_RTX_DESCRIPTOR_ACCELERATION_STRUCTURE;
    writes[0].descriptorCount = 1u;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[1].dstSet = renderer->descriptor_set;
    writes[1].dstBinding = RENDERER_VULKAN_RTX_DESCRIPTOR_OUTPUT;
    writes[1].descriptorCount = 1u;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    writes[1].pImageInfo = &image_info;
    writes[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[2].dstSet = renderer->descriptor_set;
    writes[2].dstBinding = RENDERER_VULKAN_RTX_DESCRIPTOR_VERTICES;
    writes[2].descriptorCount = 1u;
    writes[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[2].pBufferInfo = &buffer_info;
    material_image_infos[0].sampler = renderer->materials.sampler;
    material_image_infos[0].imageView = renderer->materials.base.view;
    material_image_infos[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    material_image_infos[1] = material_image_infos[0];
    material_image_infos[1].imageView = renderer->materials.normal.view;
    material_image_infos[2] = material_image_infos[0];
    material_image_infos[2].imageView = renderer->materials.emissive.view;
    for (uint32_t index = 3u; index < 6u; ++index) {
        writes[index].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[index].dstSet = renderer->descriptor_set;
        writes[index].dstBinding = index;
        writes[index].descriptorCount = 1u;
        writes[index].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[index].pImageInfo = &material_image_infos[index - 3u];
    }
    overlay_buffer_info.buffer = renderer->overlay.glyphs.handle;
    overlay_buffer_info.range = renderer->overlay.glyphs.size;
    writes[6].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[6].dstSet = renderer->descriptor_set;
    writes[6].dstBinding = RENDERER_VULKAN_RTX_DESCRIPTOR_OVERLAY_GLYPHS;
    writes[6].descriptorCount = 1u;
    writes[6].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[6].pBufferInfo = &overlay_buffer_info;
    overlay_image_info.sampler = renderer->overlay.sampler;
    overlay_image_info.imageView = renderer->overlay.atlas.view;
    overlay_image_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    writes[7].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[7].dstSet = renderer->descriptor_set;
    writes[7].dstBinding = RENDERER_VULKAN_RTX_DESCRIPTOR_OVERLAY_ATLAS;
    writes[7].descriptorCount = 1u;
    writes[7].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[7].pImageInfo = &overlay_image_info;
    sprite_buffer_info.buffer = renderer->sprites.records.handle;
    sprite_buffer_info.range = renderer->sprites.records.size;
    writes[8].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[8].dstSet = renderer->descriptor_set;
    writes[8].dstBinding = RENDERER_VULKAN_RTX_DESCRIPTOR_SPRITES;
    writes[8].descriptorCount = 1u;
    writes[8].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[8].pBufferInfo = &sprite_buffer_info;
    sprite_image_info.sampler = renderer->sprites.sampler;
    sprite_image_info.imageView = renderer->sprites.atlas.view;
    sprite_image_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    writes[9].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[9].dstSet = renderer->descriptor_set;
    writes[9].dstBinding = RENDERER_VULKAN_RTX_DESCRIPTOR_SPRITE_ATLAS;
    writes[9].descriptorCount = 1u;
    writes[9].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[9].pImageInfo = &sprite_image_info;
    diagnostics_buffer_info.buffer = renderer->diagnostics.handle;
    diagnostics_buffer_info.range = renderer->diagnostics.size;
    writes[10].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[10].dstSet = renderer->descriptor_set;
    writes[10].dstBinding = RENDERER_VULKAN_RTX_DESCRIPTOR_DIAGNOSTICS;
    writes[10].descriptorCount = 1u;
    writes[10].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[10].pBufferInfo = &diagnostics_buffer_info;
    view_weapon_buffer_info.buffer = renderer->view_weapon.triangles.handle;
    view_weapon_buffer_info.range = renderer->view_weapon.triangles.size;
    writes[11].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[11].dstSet = renderer->descriptor_set;
    writes[11].dstBinding =
        RENDERER_VULKAN_RTX_DESCRIPTOR_VIEW_WEAPON_TRIANGLES;
    writes[11].descriptorCount = 1u;
    writes[11].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[11].pBufferInfo = &view_weapon_buffer_info;
    view_weapon_image_info.sampler = renderer->view_weapon.sampler;
    view_weapon_image_info.imageView = renderer->view_weapon.atlas.view;
    view_weapon_image_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    writes[12].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[12].dstSet = renderer->descriptor_set;
    writes[12].dstBinding = RENDERER_VULKAN_RTX_DESCRIPTOR_VIEW_WEAPON_ATLAS;
    writes[12].descriptorCount = 1u;
    writes[12].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[12].pImageInfo = &view_weapon_image_info;
    world_vector_image_info.sampler = renderer->world_vectors.sampler;
    world_vector_image_info.imageView = renderer->world_vectors.atlas.view;
    world_vector_image_info.imageLayout =
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    writes[13].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[13].dstSet = renderer->descriptor_set;
    writes[13].dstBinding = RENDERER_VULKAN_RTX_DESCRIPTOR_WORLD_VECTOR_ATLAS;
    writes[13].descriptorCount = 1u;
    writes[13].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[13].pImageInfo = &world_vector_image_info;
    tone_mapping_buffer_info.buffer = renderer->tone_mapping.handle;
    tone_mapping_buffer_info.range = renderer->tone_mapping.size;
    writes[14].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[14].dstSet = renderer->descriptor_set;
    writes[14].dstBinding = RENDERER_VULKAN_RTX_DESCRIPTOR_TONE_MAPPING;
    writes[14].descriptorCount = 1u;
    writes[14].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[14].pBufferInfo = &tone_mapping_buffer_info;
    emissive_triangle_buffer_info.buffer =
        renderer->emissive_triangles.handle;
    emissive_triangle_buffer_info.range =
        renderer->emissive_triangles.size;
    writes[15].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[15].dstSet = renderer->descriptor_set;
    writes[15].dstBinding =
        RENDERER_VULKAN_RTX_DESCRIPTOR_EMISSIVE_TRIANGLES;
    writes[15].descriptorCount = 1u;
    writes[15].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[15].pBufferInfo = &emissive_triangle_buffer_info;
    material_factor_buffer_info.buffer = renderer->materials.factors.handle;
    material_factor_buffer_info.range = renderer->materials.factors.size;
    writes[16].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[16].dstSet = renderer->descriptor_set;
    writes[16].dstBinding = RENDERER_VULKAN_RTX_DESCRIPTOR_MATERIAL_FACTORS;
    writes[16].descriptorCount = 1u;
    writes[16].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[16].pBufferInfo = &material_factor_buffer_info;
    frame_state_buffer_info.buffer = renderer->frame_state.handle;
    frame_state_buffer_info.range = renderer->frame_state.size;
    writes[17].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[17].dstSet = renderer->descriptor_set;
    writes[17].dstBinding = RENDERER_VULKAN_RTX_DESCRIPTOR_FRAME_STATE;
    writes[17].descriptorCount = 1u;
    writes[17].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[17].pBufferInfo = &frame_state_buffer_info;
    for (uint32_t index = 0u;
         index < RENDERER_VULKAN_RTX_TARGET_COUNT; ++index) {
        uint32_t write_index = RENDERER_VULKAN_RTX_DESCRIPTOR_TARGET_BASE + index;

        target_image_infos[index].imageView =
            renderer->targets.render[index].view;
        target_image_infos[index].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        writes[write_index].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[write_index].dstSet = renderer->descriptor_set;
        writes[write_index].dstBinding = write_index;
        writes[write_index].descriptorCount = 1u;
        writes[write_index].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writes[write_index].pImageInfo = &target_image_infos[index];
    }
    for (uint32_t index = 0u; index < 2u; ++index) {
        uint32_t write_index = RENDERER_VULKAN_RTX_DESCRIPTOR_TAA_HISTORY_A + index;

        taa_image_infos[index].imageView = renderer->targets.taa_history[index].view;
        taa_image_infos[index].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        writes[write_index].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[write_index].dstSet = renderer->descriptor_set;
        writes[write_index].dstBinding = write_index;
        writes[write_index].descriptorCount = 1u;
        writes[write_index].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writes[write_index].pImageInfo = &taa_image_infos[index];
    }
    blue_noise_image_info.sampler = renderer->materials.sampler;
    blue_noise_image_info.imageView = renderer->materials.blue_noise.view;
    blue_noise_image_info.imageLayout =
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    writes[RENDERER_VULKAN_RTX_DESCRIPTOR_BLUE_NOISE].sType =
        VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[RENDERER_VULKAN_RTX_DESCRIPTOR_BLUE_NOISE].dstSet =
        renderer->descriptor_set;
    writes[RENDERER_VULKAN_RTX_DESCRIPTOR_BLUE_NOISE].dstBinding =
        RENDERER_VULKAN_RTX_DESCRIPTOR_BLUE_NOISE;
    writes[RENDERER_VULKAN_RTX_DESCRIPTOR_BLUE_NOISE].descriptorCount = 1u;
    writes[RENDERER_VULKAN_RTX_DESCRIPTOR_BLUE_NOISE].descriptorType =
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[RENDERER_VULKAN_RTX_DESCRIPTOR_BLUE_NOISE].pImageInfo =
        &blue_noise_image_info;
    sky_image_info.sampler = renderer->sky.sampler;
    sky_image_info.imageView = renderer->sky.backdrop.view;
    sky_image_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    writes[RENDERER_VULKAN_RTX_DESCRIPTOR_SKY].sType =
        VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[RENDERER_VULKAN_RTX_DESCRIPTOR_SKY].dstSet =
        renderer->descriptor_set;
    writes[RENDERER_VULKAN_RTX_DESCRIPTOR_SKY].dstBinding =
        RENDERER_VULKAN_RTX_DESCRIPTOR_SKY;
    writes[RENDERER_VULKAN_RTX_DESCRIPTOR_SKY].descriptorCount = 1u;
    writes[RENDERER_VULKAN_RTX_DESCRIPTOR_SKY].descriptorType =
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[RENDERER_VULKAN_RTX_DESCRIPTOR_SKY].pImageInfo = &sky_image_info;
    for (uint32_t index = 0u; index < 3u; ++index) {
        light_stats_buffer_infos[index].buffer =
            renderer->light_stats[index].handle;
        light_stats_buffer_infos[index].range =
            renderer->light_stats[index].size;
    }
    writes[RENDERER_VULKAN_RTX_DESCRIPTOR_LIGHT_STATS].sType =
        VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[RENDERER_VULKAN_RTX_DESCRIPTOR_LIGHT_STATS].dstSet =
        renderer->descriptor_set;
    writes[RENDERER_VULKAN_RTX_DESCRIPTOR_LIGHT_STATS].dstBinding =
        RENDERER_VULKAN_RTX_DESCRIPTOR_LIGHT_STATS;
    writes[RENDERER_VULKAN_RTX_DESCRIPTOR_LIGHT_STATS].descriptorCount = 3u;
    writes[RENDERER_VULKAN_RTX_DESCRIPTOR_LIGHT_STATS].descriptorType =
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[RENDERER_VULKAN_RTX_DESCRIPTOR_LIGHT_STATS].pBufferInfo =
        light_stats_buffer_infos;
    vkUpdateDescriptorSets(renderer->context.device,
                           RENDERER_VULKAN_RTX_DESCRIPTOR_COUNT,
                           writes, 0u, NULL);
}

static void renderer_vulkan_rtx_frame_state_build(
    const RendererVulkanRtx *renderer, const SceneCamera *camera,
    const RenderView *view, float aspect,
    const RendererVulkanRtxOverlayState *overlay,
    RendererVulkanRtxFrameState *push)
{
    float yaw = (float)camera->yaw *
        (2.0f * renderer_vulkan_rtx_pi /
         renderer_vulkan_rtx_source_angle_full_turn);
    float pitch = view->pitch_degrees * (renderer_vulkan_rtx_pi / 180.0f);
    float cos_pitch = cosf(pitch);
    float right_x = cosf(yaw);
    float right_z = -sinf(yaw);
    float focal_length = 16.0f /
        (15.0f * renderer_vulkan_rtx_source_fullscreen_depth_scale);

    static const float jitter[8][2] = {
        {0.0f, -0.1666667f}, {-0.25f, 0.1666667f},
        {0.25f, -0.3888889f}, {-0.375f, -0.0555556f},
        {0.125f, 0.2777778f}, {-0.125f, -0.2777778f},
        {0.375f, 0.0555556f}, {-0.4375f, 0.3888889f}
    };

    memset(push, 0, sizeof(*push));
    push->origin[0] = (float)(int16_t)(uint16_t)camera->position.x;
    push->origin[1] = -(float)camera->position.y * renderer_vulkan_rtx_source_y_unit;
    push->origin[2] = (float)(int16_t)(uint16_t)camera->position.z;
    if (camera->has_source_position_16_16 != 0u) {
        push->origin[0] =
            (float)((double)camera->source_position_x_16_16 / 65536.0);
        push->origin[2] =
            (float)((double)camera->source_position_z_16_16 / 65536.0);
    }
    push->origin[3] = 0.0f;
    push->forward[0] = sinf(yaw) * cos_pitch;
    push->forward[1] = sinf(pitch);
    push->forward[2] = cosf(yaw) * cos_pitch;
    push->forward[3] = 0.0f;
    push->right[0] = right_x;
    push->right[1] = 0.0f;
    push->right[2] = right_z;
    push->right[3] = 0.0f;
    push->up[0] = right_z * push->forward[1];
    push->up[1] = push->forward[2] * right_x -
        push->forward[0] * right_z;
    push->up[2] = -right_x * push->forward[1];
    push->up[3] = 0.0f;
    push->projection[0] = aspect / focal_length;
    push->projection[1] = 1.0f / focal_length;
    push->projection[2] = 0.05f;
    push->projection[3] = 8192.0f;
    push->overlay = *overlay;
    push->sprite_control[0] = 0u;
    push->sprite_control[1] = 0u;
    push->sprite_control[2] = 0u;
    push->sprite_control[3] = 0u;
    if (renderer->previous_camera_valid != 0u) {
        memcpy(push->previous_origin,
               renderer->previous_frame_state.origin,
               sizeof(push->previous_origin));
        memcpy(push->previous_forward,
               renderer->previous_frame_state.forward,
               sizeof(push->previous_forward));
        memcpy(push->previous_right,
               renderer->previous_frame_state.right,
               sizeof(push->previous_right));
        memcpy(push->previous_up,
               renderer->previous_frame_state.up,
               sizeof(push->previous_up));
    } else {
        memcpy(push->previous_origin, push->origin,
               sizeof(push->previous_origin));
        memcpy(push->previous_forward, push->forward,
               sizeof(push->previous_forward));
        memcpy(push->previous_right, push->right,
               sizeof(push->previous_right));
        memcpy(push->previous_up, push->up,
               sizeof(push->previous_up));
    }
    push->render_control[0] = renderer->targets.render_extent.width;
    push->render_control[1] = renderer->targets.render_extent.height;
    push->render_control[2] = renderer->targets.output_extent.width;
    push->render_control[3] = renderer->targets.output_extent.height;
    push->temporal_control[0] = renderer->sample_sequence;
    push->temporal_control[1] = renderer->history_valid != 0u ? 0u : 1u;
    push->temporal_control[2] = (uint32_t)renderer->debug_view;
    push->temporal_control[3] = renderer->taa_read_index;
    push->temporal_values[0] = jitter[renderer->sample_sequence & 7u][0];
    push->temporal_values[1] = jitter[renderer->sample_sequence & 7u][1];
    if (renderer->previous_camera_valid != 0u) {
        push->temporal_values[2] =
            renderer->previous_frame_state.temporal_values[0];
        push->temporal_values[3] =
            renderer->previous_frame_state.temporal_values[1];
    } else {
        push->temporal_values[2] = push->temporal_values[0];
        push->temporal_values[3] = push->temporal_values[1];
    }
    push->environment_control[0] = renderer->sky.enabled;
    push->environment_control[1] = renderer->measure_output;
}

static int renderer_vulkan_rtx_record_frame(
    RendererVulkanRtx *renderer, uint32_t swapchain_image_index,
    float tone_mapping_frame_time,
    char *error, size_t error_size)
{
    RendererVulkanContext *context = &renderer->context;
    VkCommandBufferBeginInfo begin_info = {
        VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO
    };
    VkImageMemoryBarrier output_to_general = {
        VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER
    };
    VkImageMemoryBarrier output_to_transfer = {
        VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER
    };
    VkImageMemoryBarrier swapchain_to_transfer = {
        VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER
    };
    VkImageMemoryBarrier swapchain_to_present = {
        VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER
    };
    VkImageBlit blit = {0};
    VkImageMemoryBarrier target_barriers[
        RENDERER_VULKAN_RTX_TARGET_COUNT + 2u] = {0};
    float tone_mapping_push[16];
    VkResult result;

    renderer_vulkan_rtx_tone_mapping_push_constants(
        renderer->history_valid == 0u, tone_mapping_frame_time,
        tone_mapping_push);

    result = vkResetCommandBuffer(context->frame_command_buffer, 0u);
    if (result == VK_SUCCESS) {
        result = vkBeginCommandBuffer(context->frame_command_buffer,
                                      &begin_info);
    }
    if (result != VK_SUCCESS) {
        renderer_vulkan_rtx_set_result_error(
            error, error_size, "begin Vulkan RTX frame commands", result);
        return 0;
    }
    vkCmdResetQueryPool(context->frame_command_buffer,
                        renderer->timestamp_pool, 0u, 2u);
    vkCmdWriteTimestamp(context->frame_command_buffer,
                        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                        renderer->timestamp_pool, 0u);
    vkCmdFillBuffer(context->frame_command_buffer,
                    renderer->diagnostics.handle, 0u,
                    renderer->diagnostics.size, 0u);
    {
        VkBufferMemoryBarrier diagnostic_barrier = {
            VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER
        };

        diagnostic_barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        diagnostic_barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT |
            VK_ACCESS_SHADER_WRITE_BIT;
        diagnostic_barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        diagnostic_barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        diagnostic_barrier.buffer = renderer->diagnostics.handle;
        diagnostic_barrier.size = renderer->diagnostics.size;
        vkCmdPipelineBarrier(
            context->frame_command_buffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR |
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0u,
            0u, NULL, 1u, &diagnostic_barrier, 0u, NULL);
    }
    {
        VkBufferMemoryBarrier barriers[3] = {0};
        uint32_t current = renderer->sample_sequence % 3u;

        for (uint32_t index = 0u; index < 3u; ++index) {
            int clear = renderer->light_stats_reset_all != 0u ||
                index == current;

            if (clear) {
                vkCmdFillBuffer(
                    context->frame_command_buffer,
                    renderer->light_stats[index].handle, 0u,
                    renderer->light_stats[index].size, 0u);
            }
            barriers[index].sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
            barriers[index].srcAccessMask = clear ?
                VK_ACCESS_TRANSFER_WRITE_BIT : VK_ACCESS_SHADER_WRITE_BIT;
            barriers[index].dstAccessMask = VK_ACCESS_SHADER_READ_BIT |
                VK_ACCESS_SHADER_WRITE_BIT;
            barriers[index].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barriers[index].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barriers[index].buffer = renderer->light_stats[index].handle;
            barriers[index].size = renderer->light_stats[index].size;
        }
        vkCmdPipelineBarrier(
            context->frame_command_buffer,
            VK_PIPELINE_STAGE_TRANSFER_BIT |
                VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR,
            VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR, 0u,
            0u, NULL, 3u, barriers, 0u, NULL);
    }
    output_to_general.srcAccessMask = context->trace_output.layout ==
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL ? VK_ACCESS_TRANSFER_READ_BIT : 0u;
    output_to_general.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    output_to_general.oldLayout = context->trace_output.layout;
    output_to_general.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    output_to_general.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    output_to_general.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    output_to_general.image = context->trace_output.handle;
    output_to_general.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    output_to_general.subresourceRange.levelCount = 1u;
    output_to_general.subresourceRange.layerCount = 1u;
    vkCmdPipelineBarrier(
        context->frame_command_buffer,
        context->trace_output.layout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL ?
            VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        0u, 0u, NULL, 0u, NULL, 1u, &output_to_general);
    for (uint32_t index = 0u;
         index < RENDERER_VULKAN_RTX_TARGET_COUNT; ++index) {
        target_barriers[index].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        target_barriers[index].srcAccessMask =
            renderer->targets.render[index].layout == VK_IMAGE_LAYOUT_GENERAL ?
                VK_ACCESS_SHADER_WRITE_BIT : 0u;
        target_barriers[index].dstAccessMask = VK_ACCESS_SHADER_READ_BIT |
            VK_ACCESS_SHADER_WRITE_BIT;
        target_barriers[index].oldLayout =
            renderer->targets.render[index].layout;
        target_barriers[index].newLayout = VK_IMAGE_LAYOUT_GENERAL;
        target_barriers[index].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        target_barriers[index].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        target_barriers[index].image = renderer->targets.render[index].handle;
        target_barriers[index].subresourceRange.aspectMask =
            VK_IMAGE_ASPECT_COLOR_BIT;
        target_barriers[index].subresourceRange.levelCount = 1u;
        target_barriers[index].subresourceRange.layerCount = 1u;
    }
    for (uint32_t index = 0u; index < 2u; ++index) {
        uint32_t barrier_index = RENDERER_VULKAN_RTX_TARGET_COUNT + index;
        target_barriers[barrier_index] = target_barriers[0];
        target_barriers[barrier_index].srcAccessMask =
            renderer->targets.taa_history[index].layout ==
                VK_IMAGE_LAYOUT_GENERAL ? VK_ACCESS_SHADER_WRITE_BIT : 0u;
        target_barriers[barrier_index].oldLayout =
            renderer->targets.taa_history[index].layout;
        target_barriers[barrier_index].image =
            renderer->targets.taa_history[index].handle;
    }
    vkCmdPipelineBarrier(
        context->frame_command_buffer,
        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT |
            VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR |
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR |
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        0u, 0u, NULL, 0u, NULL,
        RENDERER_VULKAN_RTX_TARGET_COUNT + 2u, target_barriers);
    for (uint32_t index = 0u;
         index < RENDERER_VULKAN_RTX_TARGET_COUNT + 2u; ++index) {
        target_barriers[index].srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        target_barriers[index].dstAccessMask = VK_ACCESS_SHADER_READ_BIT |
            VK_ACCESS_SHADER_WRITE_BIT;
        target_barriers[index].oldLayout = VK_IMAGE_LAYOUT_GENERAL;
        target_barriers[index].newLayout = VK_IMAGE_LAYOUT_GENERAL;
    }
    vkCmdBindPipeline(context->frame_command_buffer,
                      VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR,
                      renderer->pipeline);
    vkCmdBindDescriptorSets(context->frame_command_buffer,
                            VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR,
                            renderer->pipeline_layout, 0u, 1u,
                            &renderer->descriptor_set, 0u, NULL);
    for (uint32_t stage = 0u;
         stage < RENDERER_VULKAN_RTX_RAYGEN_COUNT; ++stage) {
        vkCmdTraceRaysKHR(context->frame_command_buffer,
                          &renderer->raygen_regions[stage],
                          &renderer->miss_region, &renderer->hit_region,
                          &renderer->callable_region,
                          renderer->targets.render_extent.width,
                          renderer->targets.render_extent.height, 1u);
        vkCmdPipelineBarrier(
            context->frame_command_buffer,
            VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR,
            VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR,
            0u, 0u, NULL, 0u, NULL,
            RENDERER_VULKAN_RTX_TARGET_COUNT, target_barriers);
    }
    vkCmdBindPipeline(context->frame_command_buffer,
                      VK_PIPELINE_BIND_POINT_COMPUTE,
                      renderer->compute_pipelines[0]);
    vkCmdBindDescriptorSets(context->frame_command_buffer,
                            VK_PIPELINE_BIND_POINT_COMPUTE,
                            renderer->pipeline_layout, 0u, 1u,
                            &renderer->descriptor_set, 0u, NULL);
    vkCmdDispatch(context->frame_command_buffer,
                  (renderer->targets.render_extent.width + 7u) / 8u,
                  (renderer->targets.render_extent.height + 7u) / 8u, 1u);
    vkCmdPipelineBarrier(
        context->frame_command_buffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0u,
        0u, NULL, 0u, NULL,
        RENDERER_VULKAN_RTX_TARGET_COUNT, target_barriers);
    vkCmdBindPipeline(context->frame_command_buffer,
                      VK_PIPELINE_BIND_POINT_COMPUTE,
                      renderer->compute_pipelines[1]);
    for (uint32_t iteration = 0u; iteration < 4u; ++iteration) {
        uint32_t control[4] = {iteration, 0u, 0u, 0u};
        vkCmdPushConstants(context->frame_command_buffer,
                           renderer->pipeline_layout,
                           VK_SHADER_STAGE_COMPUTE_BIT, 0u,
                           sizeof(control), control);
        vkCmdDispatch(context->frame_command_buffer,
                      (renderer->targets.render_extent.width + 7u) / 8u,
                      (renderer->targets.render_extent.height + 7u) / 8u, 1u);
        vkCmdPipelineBarrier(
            context->frame_command_buffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0u,
            0u, NULL, 0u, NULL,
            RENDERER_VULKAN_RTX_TARGET_COUNT, target_barriers);
    }
    vkCmdBindPipeline(context->frame_command_buffer,
                      VK_PIPELINE_BIND_POINT_COMPUTE,
                      renderer->compute_pipelines[2]);
    vkCmdDispatch(context->frame_command_buffer,
                  (renderer->targets.render_extent.width + 7u) / 8u,
                  (renderer->targets.render_extent.height + 7u) / 8u, 1u);
    vkCmdPipelineBarrier(
        context->frame_command_buffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0u,
        0u, NULL, 0u, NULL,
        RENDERER_VULKAN_RTX_TARGET_COUNT, target_barriers);
    vkCmdBindPipeline(context->frame_command_buffer,
                      VK_PIPELINE_BIND_POINT_COMPUTE,
                      renderer->compute_pipelines[3]);
    vkCmdDispatch(context->frame_command_buffer,
                  (context->swapchain_extent.width + 15u) / 16u,
                  (context->swapchain_extent.height + 15u) / 16u, 1u);
    {
        VkBufferMemoryBarrier tone_mapping_barrier = {
            VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER
        };

        tone_mapping_barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        tone_mapping_barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT |
            VK_ACCESS_SHADER_WRITE_BIT;
        tone_mapping_barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        tone_mapping_barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        tone_mapping_barrier.buffer = renderer->tone_mapping.handle;
        tone_mapping_barrier.size = renderer->tone_mapping.size;
        vkCmdPipelineBarrier(
            context->frame_command_buffer,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0u,
            0u, NULL, 1u, &tone_mapping_barrier,
            RENDERER_VULKAN_RTX_TARGET_COUNT + 2u, target_barriers);
    }
    vkCmdBindPipeline(context->frame_command_buffer,
                      VK_PIPELINE_BIND_POINT_COMPUTE,
                      renderer->compute_pipelines[4]);
    vkCmdPushConstants(context->frame_command_buffer,
                       renderer->pipeline_layout,
                       VK_SHADER_STAGE_COMPUTE_BIT, 0u,
                       sizeof(tone_mapping_push), tone_mapping_push);
    vkCmdDispatch(context->frame_command_buffer, 1u, 1u, 1u);
    {
        VkBufferMemoryBarrier tone_mapping_barrier = {
            VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER
        };

        tone_mapping_barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        tone_mapping_barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        tone_mapping_barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        tone_mapping_barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        tone_mapping_barrier.buffer = renderer->tone_mapping.handle;
        tone_mapping_barrier.size = renderer->tone_mapping.size;
        vkCmdPipelineBarrier(
            context->frame_command_buffer,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0u,
            0u, NULL, 1u, &tone_mapping_barrier, 0u, NULL);
    }
    vkCmdBindPipeline(context->frame_command_buffer,
                      VK_PIPELINE_BIND_POINT_COMPUTE,
                      renderer->compute_pipelines[5]);
    vkCmdDispatch(context->frame_command_buffer,
                  (context->swapchain_extent.width + 7u) / 8u,
                  (context->swapchain_extent.height + 7u) / 8u, 1u);
    vkCmdWriteTimestamp(context->frame_command_buffer,
                        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                        renderer->timestamp_pool, 1u);
    output_to_transfer.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    output_to_transfer.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    output_to_transfer.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    output_to_transfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    output_to_transfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    output_to_transfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    output_to_transfer.image = context->trace_output.handle;
    output_to_transfer.subresourceRange = output_to_general.subresourceRange;
    swapchain_to_transfer.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    swapchain_to_transfer.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    swapchain_to_transfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    swapchain_to_transfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    swapchain_to_transfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    swapchain_to_transfer.image = context->swapchain_images[swapchain_image_index];
    swapchain_to_transfer.subresourceRange = output_to_general.subresourceRange;
    {
        VkImageMemoryBarrier barriers[2] = {
            output_to_transfer, swapchain_to_transfer
        };
        vkCmdPipelineBarrier(
            context->frame_command_buffer,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, 0u, 0u, NULL, 0u, NULL,
            2u, barriers);
    }
    blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    blit.srcSubresource.layerCount = 1u;
    blit.srcOffsets[1].x = (int32_t)context->swapchain_extent.width;
    blit.srcOffsets[1].y = (int32_t)context->swapchain_extent.height;
    blit.srcOffsets[1].z = 1;
    blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    blit.dstSubresource.layerCount = 1u;
    blit.dstOffsets[1] = blit.srcOffsets[1];
    vkCmdBlitImage(
        context->frame_command_buffer,
        context->trace_output.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        context->swapchain_images[swapchain_image_index],
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1u, &blit, VK_FILTER_NEAREST);
    if (renderer->measure_output != 0u) {
        VkBufferImageCopy readback_copy = {0};

        readback_copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        readback_copy.imageSubresource.layerCount = 1u;
        readback_copy.imageExtent.width = context->swapchain_extent.width;
        readback_copy.imageExtent.height = context->swapchain_extent.height;
        readback_copy.imageExtent.depth = 1u;
        vkCmdCopyImageToBuffer(
            context->frame_command_buffer, context->trace_output.handle,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, renderer->readback.handle,
            1u, &readback_copy);
    }
    {
        VkBufferMemoryBarrier diagnostic_to_host = {
            VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER
        };

        diagnostic_to_host.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        diagnostic_to_host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        diagnostic_to_host.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        diagnostic_to_host.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        diagnostic_to_host.buffer = renderer->diagnostics.handle;
        diagnostic_to_host.size = renderer->diagnostics.size;
        vkCmdPipelineBarrier(
            context->frame_command_buffer,
            VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR |
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_HOST_BIT, 0u,
            0u, NULL, 1u, &diagnostic_to_host, 0u, NULL);
    }
    swapchain_to_present.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    swapchain_to_present.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    swapchain_to_present.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    swapchain_to_present.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    swapchain_to_present.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    swapchain_to_present.image = context->swapchain_images[swapchain_image_index];
    swapchain_to_present.subresourceRange = output_to_general.subresourceRange;
    vkCmdPipelineBarrier(context->frame_command_buffer,
                         VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                         0u, 0u, NULL, 0u, NULL, 1u,
                         &swapchain_to_present);
    result = vkEndCommandBuffer(context->frame_command_buffer);
    if (result != VK_SUCCESS) {
        renderer_vulkan_rtx_set_result_error(
            error, error_size, "vkEndCommandBuffer(RTX frame)", result);
        return 0;
    }
    context->trace_output.layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    for (uint32_t index = 0u;
         index < RENDERER_VULKAN_RTX_TARGET_COUNT; ++index)
        renderer->targets.render[index].layout = VK_IMAGE_LAYOUT_GENERAL;
    renderer->targets.taa_history[0].layout = VK_IMAGE_LAYOUT_GENERAL;
    renderer->targets.taa_history[1].layout = VK_IMAGE_LAYOUT_GENERAL;
    return 1;
}

int renderer_vulkan_rtx_present(RendererVulkanRtx *renderer,
                                const SceneFrame *frame,
                                const RenderView *view,
                                char *error, size_t error_size)
{
    const SceneCamera *camera = NULL;
    RendererVulkanRtxFrameState frame_state;
    RendererVulkanRtxOverlayState overlay_state;
    RendererVulkanContext *context;
    uint32_t image_index = 0u;
    VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo submit_info = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    VkPresentInfoKHR present_info = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    float tone_mapping_frame_time;
    VkResult result;

    if (!renderer || !frame || !view || !renderer->resources_prepared) {
        renderer_vulkan_rtx_set_error(
            error, error_size, "Vulkan RTX presenter resources are not prepared");
        return 0;
    }
    for (size_t index = 0u; index < frame->count; ++index) {
        if (frame->commands[index].type == SCENE_COMMAND_CAMERA) {
            camera = &frame->commands[index].data.camera;
            break;
        }
    }
    if (!camera) {
        renderer_vulkan_rtx_set_error(
            error, error_size, "Vulkan RTX scene frame has no camera command");
        return 0;
    }
    context = &renderer->context;
    renderer->last_ui_coverage = 0u;
    renderer->last_projectile_coverage = 0u;
    renderer->last_view_weapon_coverage = 0u;
    renderer->last_indirect_light_coverage = 0u;
    renderer->last_indirect_light_energy = 0u;
    renderer->last_direct_light_energy = 0u;
    renderer->last_source_gouraud_energy = 0u;
    renderer->last_light_shadow_samples = 0u;
    renderer->last_partition_guided_samples = 0u;
    renderer->last_light_guided_samples = 0u;
    renderer->last_view_weapon_rgb_checksum = UINT64_C(0);
    renderer->last_frame_rgb_checksum = UINT64_C(0);
    result = vkWaitForFences(context->device, 1u, &context->frame_fence,
                             VK_TRUE, UINT64_MAX);
    if (result == VK_SUCCESS && renderer->timestamp_valid != 0u &&
        renderer->measure_output == 0u) {
        uint64_t timestamps[2] = {0u, 0u};
        VkPhysicalDeviceProperties properties;

        if (vkGetQueryPoolResults(
                context->device, renderer->timestamp_pool, 0u, 2u,
                sizeof(timestamps), timestamps, sizeof(uint64_t),
                VK_QUERY_RESULT_64_BIT) == VK_SUCCESS &&
            timestamps[1] >= timestamps[0]) {
            float milliseconds;
            float target = 1000.0f / (float)renderer->target_fps;

            vkGetPhysicalDeviceProperties(context->physical_device, &properties);
            milliseconds = (float)((double)(timestamps[1] - timestamps[0]) *
                (double)properties.limits.timestampPeriod / 1000000.0);
            renderer->filtered_gpu_milliseconds =
                renderer->filtered_gpu_milliseconds == 0.0f ? milliseconds :
                renderer->filtered_gpu_milliseconds * 0.9f + milliseconds * 0.1f;
            if (++renderer->adaptive_frame_count >= 15u) {
                float next_scale = renderer->render_scale;

                renderer->adaptive_frame_count = 0u;
                if (renderer->filtered_gpu_milliseconds > target * 1.06f)
                    next_scale = fmaxf(0.5f, next_scale - 0.05f);
                else if (renderer->filtered_gpu_milliseconds < target * 0.82f)
                    next_scale = fminf(1.0f, next_scale + 0.05f);
                if (fabsf(next_scale - renderer->render_scale) > 0.001f) {
                    renderer->render_scale = next_scale;
                    renderer->history_valid = 0u;
                }
            }
        }
    }
    {
        VkExtent2D render_extent;
        VkExtent2D previous_render_extent = renderer->targets.render_extent;
        VkExtent2D previous_output_extent = renderer->targets.output_extent;

        render_extent.width = (uint32_t)ceilf(
            (float)context->swapchain_extent.width * renderer->render_scale);
        render_extent.height = (uint32_t)ceilf(
            (float)context->swapchain_extent.height * renderer->render_scale);
        render_extent.width = (render_extent.width + 7u) & ~7u;
        render_extent.height = (render_extent.height + 7u) & ~7u;
        if (!renderer_vulkan_rtx_targets_ensure(
                context, &renderer->targets, render_extent,
                context->swapchain_extent, error, error_size)) {
            return 0;
        }
        if (previous_render_extent.width != render_extent.width ||
            previous_render_extent.height != render_extent.height ||
            previous_output_extent.width != context->swapchain_extent.width ||
            previous_output_extent.height != context->swapchain_extent.height)
            renderer->history_valid = 0u;
    }
    if (result != VK_SUCCESS ||
        !renderer_vulkan_rtx_overlay_prepare(
            context, &renderer->overlay, frame,
            (int32_t)context->swapchain_extent.width,
            (int32_t)context->swapchain_extent.height,
            &overlay_state, error, error_size) ||
        !renderer_vulkan_rtx_sky_sync(
            context, &renderer->sky, frame, error, error_size) ||
        !renderer_vulkan_rtx_materials_sync(
            context, &renderer->materials, frame, error, error_size) ||
        !renderer_vulkan_rtx_sprites_prepare(
            context, &renderer->sprites, frame, camera, error, error_size) ||
        !renderer_vulkan_rtx_view_weapon_prepare(
            context, &renderer->view_weapon, frame,
            (float)context->swapchain_extent.width /
                (float)context->swapchain_extent.height,
            error, error_size) ||
        !renderer_vulkan_rtx_world_vectors_prepare(
            context, &renderer->world_vectors, frame, camera, view,
            (float)context->swapchain_extent.width /
                (float)context->swapchain_extent.height,
            error, error_size) ||
        !renderer_vulkan_rtx_scene_build(
            context, &renderer->scene, frame, &renderer->world_vectors.cpu,
            renderer->world_light_tessellation, error, error_size) ||
        !renderer_vulkan_rtx_prepare_emissive_triangles(
            renderer, frame, error, error_size)) {
        if (result != VK_SUCCESS) {
            renderer_vulkan_rtx_set_result_error(
                error, error_size, "vkWaitForFences(RTX frame)", result);
        }
        return 0;
    }
    if (renderer->scene.temporal_history_compatible == 0u) {
        renderer->history_valid = 0u;
    }
    if (renderer->measure_output != 0u) {
        VkDeviceSize required_size =
            (VkDeviceSize)context->swapchain_extent.width *
            context->swapchain_extent.height * 4u;

        if (renderer->readback.size != required_size) {
            renderer_vulkan_buffer_destroy(context, &renderer->readback);
            if (!renderer_vulkan_buffer_create(
                    context, required_size, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                        VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    &renderer->readback, error, error_size)) {
                return 0;
            }
        }
    }
    if ((renderer->history_vertex_count != 0u &&
         renderer->history_vertex_count != renderer->scene.cpu.vertex_count) ||
        (renderer->history_material_signature != 0u &&
         renderer->history_material_signature !=
            renderer->materials.scene_signature) ||
        (renderer->history_sky_signature != 0u &&
         renderer->history_sky_signature !=
            (renderer->sky.signature ^
             (renderer->sky.enabled != 0u ? UINT64_C(0x8000000000000000) :
                                            UINT64_C(0x4000000000000000)))) ||
        overlay_state.presentation_mode != 0u) {
        renderer->history_valid = 0u;
    }
    result = vkAcquireNextImageKHR(
        context->device, context->swapchain, UINT64_MAX,
        context->image_available, VK_NULL_HANDLE, &image_index);
    if (result == VK_ERROR_OUT_OF_DATE_KHR) {
        return renderer_vulkan_context_recreate_swapchain(
            context, error, error_size);
    }
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
        renderer_vulkan_rtx_set_result_error(
            error, error_size, "vkAcquireNextImageKHR", result);
        return 0;
    }
    renderer_vulkan_rtx_frame_state_build(
        renderer, camera, view,
        (float)context->swapchain_extent.width /
            (float)context->swapchain_extent.height, &overlay_state,
        &frame_state);
    frame_state.sprite_control[0] = renderer->sprites.record_count;
    frame_state.sprite_control[1] = renderer->view_weapon.triangle_count;
    if (renderer->previous_camera_valid != 0u) {
        float origin_delta = fabsf(frame_state.origin[0] -
            renderer->previous_frame_state.origin[0]) +
            fabsf(frame_state.origin[1] -
            renderer->previous_frame_state.origin[1]) +
            fabsf(frame_state.origin[2] -
            renderer->previous_frame_state.origin[2]);
        float facing_dot = frame_state.forward[0] *
            renderer->previous_frame_state.forward[0] +
            frame_state.forward[1] *
            renderer->previous_frame_state.forward[1] +
            frame_state.forward[2] *
            renderer->previous_frame_state.forward[2];

        if (origin_delta > 512.0f || facing_dot < 0.75f) {
            renderer->history_valid = 0u;
            frame_state.temporal_control[1] = 1u;
        }
    }
    if (!renderer_vulkan_buffer_write(
            context, &renderer->frame_state, &frame_state,
            sizeof(frame_state), error, error_size)) {
        return 0;
    }
    {
        uint64_t counter = SDL_GetPerformanceCounter();

        tone_mapping_frame_time =
            renderer->last_tone_mapping_counter != 0u ?
            (float)((double)(counter -
                renderer->last_tone_mapping_counter) /
                (double)SDL_GetPerformanceFrequency()) : 0.0f;
        renderer->last_tone_mapping_counter = counter;
    }
    renderer_vulkan_rtx_update_descriptors(renderer);
    if (!renderer_vulkan_rtx_record_frame(
            renderer, image_index, tone_mapping_frame_time,
            error, error_size)) {
        return 0;
    }
    result = vkResetFences(context->device, 1u, &context->frame_fence);
    if (result != VK_SUCCESS) {
        renderer_vulkan_rtx_set_result_error(
            error, error_size, "vkResetFences(RTX frame)", result);
        return 0;
    }
    submit_info.waitSemaphoreCount = 1u;
    submit_info.pWaitSemaphores = &context->image_available;
    submit_info.pWaitDstStageMask = &wait_stage;
    submit_info.commandBufferCount = 1u;
    submit_info.pCommandBuffers = &context->frame_command_buffer;
    submit_info.signalSemaphoreCount = 1u;
    submit_info.pSignalSemaphores = &context->rendering_finished;
    result = vkQueueSubmit(context->queue, 1u, &submit_info,
                           context->frame_fence);
    if (result != VK_SUCCESS) {
        renderer_vulkan_rtx_set_result_error(
            error, error_size, "vkQueueSubmit(RTX frame)", result);
        return 0;
    }
    renderer->light_stats_reset_all = 0u;
    renderer->timestamp_valid = 1u;
    renderer->history_valid = overlay_state.presentation_mode == 0u;
    renderer->history_vertex_count = renderer->scene.cpu.vertex_count;
    renderer->history_material_signature = renderer->materials.scene_signature;
    renderer->history_sky_signature = renderer->sky.signature ^
        (renderer->sky.enabled != 0u ? UINT64_C(0x8000000000000000) :
                                      UINT64_C(0x4000000000000000));
    renderer->previous_frame_state = frame_state;
    renderer->previous_camera_valid = 1u;
    renderer->taa_read_index ^= 1u;
    ++renderer->sample_sequence;
    present_info.waitSemaphoreCount = 1u;
    present_info.pWaitSemaphores = &context->rendering_finished;
    present_info.swapchainCount = 1u;
    present_info.pSwapchains = &context->swapchain;
    present_info.pImageIndices = &image_index;
    result = vkQueuePresentKHR(context->queue, &present_info);
    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) {
        return renderer_vulkan_context_recreate_swapchain(
            context, error, error_size);
    }
    if (result != VK_SUCCESS) {
        renderer_vulkan_rtx_set_result_error(
            error, error_size, "vkQueuePresentKHR", result);
        return 0;
    }
    if (renderer->measure_output != 0u) {
        void *mapped = NULL;
        size_t pixel_count = (size_t)context->swapchain_extent.width *
            context->swapchain_extent.height;

        result = vkWaitForFences(context->device, 1u, &context->frame_fence,
                                 VK_TRUE, UINT64_MAX);
        if (result == VK_SUCCESS) {
            result = vkMapMemory(context->device, renderer->readback.memory,
                                 0u, renderer->readback.size, 0u, &mapped);
        }
        if (result != VK_SUCCESS || !mapped) {
            renderer_vulkan_rtx_set_result_error(
                error, error_size, "map Vulkan RTX diagnostic output", result);
            return 0;
        }
        renderer->last_frame_rgb_checksum = UINT64_C(1469598103934665603);
        for (size_t pixel = 0u; pixel < pixel_count; ++pixel) {
            const uint8_t *color = (const uint8_t *)mapped + pixel * 4u;

            for (size_t component = 0u; component < 3u; ++component) {
                renderer->last_frame_rgb_checksum ^= color[component];
                renderer->last_frame_rgb_checksum *= UINT64_C(1099511628211);
            }
        }
        vkUnmapMemory(context->device, renderer->readback.memory);
        mapped = NULL;
        result = vkMapMemory(context->device, renderer->diagnostics.memory,
                             0u, renderer->diagnostics.size, 0u, &mapped);
        if (result != VK_SUCCESS || !mapped) {
            renderer_vulkan_rtx_set_result_error(
                error, error_size,
                "map Vulkan RTX diagnostic counters", result);
            return 0;
        }
        renderer->last_projectile_coverage = ((const uint32_t *)mapped)[0u];
        renderer->last_view_weapon_coverage = ((const uint32_t *)mapped)[1u];
        renderer->last_view_weapon_rgb_checksum = ((const uint32_t *)mapped)[2u];
        renderer->last_indirect_light_coverage = ((const uint32_t *)mapped)[3u];
        renderer->last_indirect_light_energy = ((const uint32_t *)mapped)[4u];
        renderer->last_direct_light_energy = ((const uint32_t *)mapped)[6u];
        renderer->last_source_gouraud_energy =
            ((const uint32_t *)mapped)[7u];
        renderer->last_light_shadow_samples =
            ((const uint32_t *)mapped)[8u];
        renderer->last_partition_guided_samples =
            ((const uint32_t *)mapped)[9u];
        renderer->last_light_guided_samples =
            ((const uint32_t *)mapped)[10u];
        vkUnmapMemory(context->device, renderer->diagnostics.memory);
        renderer->last_ui_coverage = overlay_state.glyph_count;
    }
    return 1;
}

size_t renderer_vulkan_rtx_last_ui_coverage(const RendererVulkanRtx *renderer)
{
    return renderer ? renderer->last_ui_coverage : 0u;
}

size_t renderer_vulkan_rtx_last_projectile_coverage(
    const RendererVulkanRtx *renderer)
{
    return renderer ? renderer->last_projectile_coverage : 0u;
}

size_t renderer_vulkan_rtx_last_view_weapon_coverage(
    const RendererVulkanRtx *renderer)
{
    return renderer ? renderer->last_view_weapon_coverage : 0u;
}

size_t renderer_vulkan_rtx_last_indirect_light_coverage(
    const RendererVulkanRtx *renderer)
{
    return renderer ? renderer->last_indirect_light_coverage : 0u;
}

size_t renderer_vulkan_rtx_last_indirect_light_energy(
    const RendererVulkanRtx *renderer)
{
    return renderer ? renderer->last_indirect_light_energy : 0u;
}

size_t renderer_vulkan_rtx_last_direct_light_energy(
    const RendererVulkanRtx *renderer)
{
    return renderer ? renderer->last_direct_light_energy : 0u;
}

size_t renderer_vulkan_rtx_last_source_gouraud_energy(
    const RendererVulkanRtx *renderer)
{
    return renderer ? renderer->last_source_gouraud_energy : 0u;
}

size_t renderer_vulkan_rtx_last_light_shadow_samples(
    const RendererVulkanRtx *renderer)
{
    return renderer ? renderer->last_light_shadow_samples : 0u;
}

size_t renderer_vulkan_rtx_last_partition_guided_samples(
    const RendererVulkanRtx *renderer)
{
    return renderer ? renderer->last_partition_guided_samples : 0u;
}

size_t renderer_vulkan_rtx_last_light_guided_samples(
    const RendererVulkanRtx *renderer)
{
    return renderer ? renderer->last_light_guided_samples : 0u;
}

uint64_t renderer_vulkan_rtx_last_view_weapon_rgb_checksum(
    const RendererVulkanRtx *renderer)
{
    return renderer ? renderer->last_view_weapon_rgb_checksum : UINT64_C(0);
}

uint64_t renderer_vulkan_rtx_last_frame_rgb_checksum(
    const RendererVulkanRtx *renderer)
{
    return renderer ? renderer->last_frame_rgb_checksum : UINT64_C(0);
}
