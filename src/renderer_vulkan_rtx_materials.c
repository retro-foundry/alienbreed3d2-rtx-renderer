#include "renderer_vulkan_rtx_materials.h"

#include "source_world_material.h"

#include <SDL.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    RENDERER_VULKAN_RTX_WALL_LAYER_COUNT = 16,
    RENDERER_VULKAN_RTX_FLOOR_LAYER_COUNT = 20,
    RENDERER_VULKAN_RTX_SOURCE_EMISSIVE_LAYER = 21,
    RENDERER_VULKAN_RTX_OVERRIDE_LAYER = 36,
    RENDERER_VULKAN_RTX_PBR_LAYER_COUNT = 13,
    RENDERER_VULKAN_RTX_MATERIAL_MIP_COUNT = 12,
    RENDERER_VULKAN_RTX_BLUE_NOISE_SIZE = 256,
    RENDERER_VULKAN_RTX_BLUE_NOISE_LAYERS = 512,
    RENDERER_VULKAN_RTX_BLUE_NOISE_BYTES_PER_SAMPLE = 2
};

static const uint32_t renderer_vulkan_rtx_pbr_layers[
    RENDERER_VULKAN_RTX_PBR_LAYER_COUNT] = {
    1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u, 25u, 36u
};

static void renderer_vulkan_rtx_materials_set_error(
    char *error, size_t error_size, const char *message)
{
    if (error && error_size > 0u) {
        (void)snprintf(error, error_size, "%s", message);
    }
}

static void renderer_vulkan_rtx_materials_set_result_error(
    char *error, size_t error_size, const char *operation, VkResult result)
{
    if (error && error_size > 0u) {
        (void)snprintf(error, error_size, "%s failed with VkResult %d",
                       operation, (int)result);
    }
}

static uint64_t renderer_vulkan_rtx_fnv1a(const uint8_t *bytes, size_t size)
{
    uint64_t hash = UINT64_C(1469598103934665603);

    for (size_t index = 0u; index < size; ++index) {
        hash ^= bytes[index];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

static float renderer_vulkan_rtx_decode_srgb(uint8_t component)
{
    float value = (float)component / 255.0f;

    return value <= 0.04045f ? value / 12.92f :
        powf((value + 0.055f) / 1.055f, 2.4f);
}

static void renderer_vulkan_rtx_extract_emissive_info_strided(
    const uint8_t *rgba, uint32_t width, uint32_t height,
    uint32_t row_stride,
    RendererVulkanRtxEmissiveInfo *out_info)
{
    uint32_t minimum_x = width;
    uint32_t minimum_y = height;
    uint32_t maximum_x = 0u;
    uint32_t maximum_y = 0u;
    float sum[3] = {0.0f, 0.0f, 0.0f};
    int found = 0;

    if (!out_info) return;
    memset(out_info, 0, sizeof(*out_info));
    if (!rgba || width == 0u || height == 0u || row_stride < width) return;
    for (uint32_t y = 0u; y < height; ++y) {
        for (uint32_t x = 0u; x < width; ++x) {
            const uint8_t *pixel = rgba +
                ((size_t)y * row_stride + x) * 4u;

            if ((uint32_t)pixel[0] + pixel[1] + pixel[2] == 0u) continue;
            found = 1;
            if (x < minimum_x) minimum_x = x;
            if (y < minimum_y) minimum_y = y;
            if (x > maximum_x) maximum_x = x;
            if (y > maximum_y) maximum_y = y;
            for (uint32_t component = 0u; component < 3u; ++component) {
                sum[component] += fmaxf(
                    0.0f,
                    renderer_vulkan_rtx_decode_srgb(pixel[component]) - 0.001f);
            }
        }
    }
    if (!found) return;
    {
        float normalization = 1.0f /
            (float)((maximum_x - minimum_x + 1u) *
                    (maximum_y - minimum_y + 1u));

        out_info->minimum_u = (float)minimum_x / (float)width;
        out_info->minimum_v = (float)minimum_y / (float)height;
        out_info->maximum_u = (float)(maximum_x + 1u) / (float)width;
        out_info->maximum_v = (float)(maximum_y + 1u) / (float)height;
        for (uint32_t component = 0u; component < 3u; ++component)
            out_info->average_radiance[component] = sum[component] * normalization;
        out_info->valid = 1u;
    }
}

void renderer_vulkan_rtx_extract_emissive_info(
    const uint8_t *rgba, uint32_t width, uint32_t height,
    RendererVulkanRtxEmissiveInfo *out_info)
{
    renderer_vulkan_rtx_extract_emissive_info_strided(
        rgba, width, height, width, out_info);
}

int renderer_vulkan_rtx_material_layer(const SceneMaterial *material,
                                       const SceneGeometry *geometry,
                                       uint32_t *out_layer,
                                       char *error, size_t error_size)
{
    if (!material || !geometry || !out_layer) {
        renderer_vulkan_rtx_materials_set_error(
            error, error_size, "Vulkan RTX material mapping input is invalid");
        return 0;
    }
    if (geometry->primitive == SCENE_GEOMETRY_PRIMITIVE_WALL) {
        if (material->source ==
                SCENE_MATERIAL_SOURCE_LEVEL_WALL_TEXTURE_OVERRIDE &&
            material->source_bytes &&
            renderer_vulkan_rtx_fnv1a(
                material->source_bytes, material->source_byte_count) ==
                UINT64_C(0xb5018ef8d87fa57b)) {
            *out_layer = RENDERER_VULKAN_RTX_OVERRIDE_LAYER;
            return 1;
        }
        if (material->source_asset_id >=
            RENDERER_VULKAN_RTX_WALL_LAYER_COUNT) {
            renderer_vulkan_rtx_materials_set_error(
                error, error_size,
                "Vulkan RTX wall material index exceeds the source table");
            return 0;
        }
        *out_layer = material->source_asset_id;
        return 1;
    }
    {
        uint32_t row = (material->source_asset_id >> 8u) & 0xffu;
        uint32_t column = material->source_asset_id & 0xffu;

        if (row >= 5u || column >= 4u) {
            renderer_vulkan_rtx_materials_set_error(
                error, error_size,
                "Vulkan RTX flat material offset exceeds the source atlas");
            return 0;
        }
        *out_layer = RENDERER_VULKAN_RTX_WALL_LAYER_COUNT + row * 4u + column;
        return 1;
    }
}

static uint64_t renderer_vulkan_rtx_material_scene_signature(
    const SceneFrame *frame)
{
    uint64_t hash = UINT64_C(1469598103934665603);

    for (size_t command_index = 0u; command_index < frame->count; ++command_index) {
        const SceneCommand *command = &frame->commands[command_index];

        if (command->type == SCENE_COMMAND_GEOMETRY_INSTANCE) {
            const SceneMesh *mesh = &command->data.geometry_instance.mesh;

            for (uint32_t surface_index = 0u;
                 surface_index < mesh->surface_count; ++surface_index) {
                const SceneMeshSurface *surface = &mesh->surfaces[surface_index];
                const uintptr_t pointer_value =
                    (uintptr_t)surface->material.source_bytes;
                uint64_t values[5] = {
                    (uint64_t)pointer_value,
                    (uint64_t)surface->material.source_byte_count,
                    surface->material.source_asset_id,
                    surface->geometry.texture_window.v_period,
                    surface->geometry.primitive
                };

                for (size_t value_index = 0u; value_index < 5u; ++value_index) {
                    hash ^= values[value_index];
                    hash *= UINT64_C(1099511628211);
                }
            }
        }
    }
    return hash;
}

static void renderer_vulkan_rtx_tile_nearest(
    const SourceWorldMaterialImage *source, uint8_t *destination)
{
    for (uint32_t y = 0u;
         y < RENDERER_VULKAN_RTX_MATERIAL_TEXTURE_HEIGHT; ++y) {
        uint32_t source_y = y % source->height;

        for (uint32_t x = 0u;
             x < RENDERER_VULKAN_RTX_MATERIAL_TEXTURE_WIDTH; ++x) {
            uint32_t source_x = x % source->width;
            memcpy(destination + ((size_t)y *
                       RENDERER_VULKAN_RTX_MATERIAL_TEXTURE_WIDTH + x) * 4u,
                   source->rgba + ((size_t)source_y * source->width +
                       source_x) * 4u, 4u);
        }
    }
}

static int renderer_vulkan_rtx_load_exact_file(
    const char *path, uint8_t *destination, size_t byte_count,
    char *error, size_t error_size)
{
    FILE *file = fopen(path, "rb");

    if (!file || fread(destination, 1u, byte_count, file) != byte_count ||
        fgetc(file) != EOF) {
        if (file) {
            fclose(file);
        }
        if (error && error_size > 0u) {
            (void)snprintf(error, error_size,
                           "native RTX material file is missing or malformed: %s",
                           path);
        }
        return 0;
    }
    fclose(file);
    return 1;
}

static int renderer_vulkan_rtx_load_pbr_layers(
    uint8_t *base_pixels, uint8_t *normal_pixels, uint8_t *emissive_pixels,
    size_t layer_size, char *error, size_t error_size)
{
    char *base_path = SDL_GetBasePath();
    char path[1024];
    int success = 0;

    if (!base_path || !*base_path) {
        if (base_path) {
            SDL_free(base_path);
        }
        renderer_vulkan_rtx_materials_set_error(
            error, error_size, "SDL returned no native RTX material path");
        return 0;
    }
    for (uint32_t index = 0u;
         index < RENDERER_VULKAN_RTX_PBR_LAYER_COUNT; ++index) {
        uint32_t layer = renderer_vulkan_rtx_pbr_layers[index];
        static const char *suffixes[3] = {
            "base", "normal", "emissive"
        };
        uint8_t *destinations[3] = {
            base_pixels + (size_t)layer * layer_size,
            normal_pixels + (size_t)layer * layer_size,
            emissive_pixels + (size_t)layer * layer_size
        };

        for (uint32_t map = 0u; map < 3u; ++map) {
            int written = snprintf(
                path, sizeof(path), "%srtx_materials/%02u_%s.rgba",
                base_path, layer, suffixes[map]);

            if (written < 0 || (size_t)written >= sizeof(path) ||
                !renderer_vulkan_rtx_load_exact_file(
                    path, destinations[map], layer_size,
                    error, error_size)) {
                goto done;
            }
        }
    }
    {
        int written = snprintf(
            path, sizeof(path), "%srtx_materials/%02u_emissive.rgba",
            base_path, RENDERER_VULKAN_RTX_SOURCE_EMISSIVE_LAYER);

        if (written < 0 || (size_t)written >= sizeof(path) ||
            !renderer_vulkan_rtx_load_exact_file(
                path,
                emissive_pixels +
                    (size_t)RENDERER_VULKAN_RTX_SOURCE_EMISSIVE_LAYER *
                        layer_size,
                layer_size, error, error_size)) {
            goto done;
        }
    }
    success = 1;

done:
    SDL_free(base_path);
    return success;
}

static int renderer_vulkan_rtx_load_material_manifest(
    RendererVulkanContext *context, RendererVulkanRtxMaterials *materials,
    char *error, size_t error_size)
{
    char *base_path = SDL_GetBasePath();
    char path[1024];
    char line[512];
    uint8_t found[RENDERER_VULKAN_RTX_MATERIAL_LAYER_COUNT] = {0};
    FILE *file = NULL;
    unsigned declared_count = 0u;
    int blue_noise_declared = 0;
    int source_emissive_declared = 0;
    int written;

    if (!base_path || !*base_path) {
        if (base_path) SDL_free(base_path);
        renderer_vulkan_rtx_materials_set_error(
            error, error_size, "SDL returned no native RTX material path");
        return 0;
    }
    written = snprintf(path, sizeof(path), "%srtx_materials/manifest.txt",
                       base_path);
    SDL_free(base_path);
    if (written < 0 || (size_t)written >= sizeof(path) ||
        !(file = fopen(path, "rb"))) {
        if (error && error_size > 0u) {
            (void)snprintf(error, error_size,
                           "native RTX material manifest is missing: %s", path);
        }
        return 0;
    }
    for (uint32_t layer = 0u;
         layer < RENDERER_VULKAN_RTX_MATERIAL_LAYER_COUNT; ++layer) {
        materials->factor_values[layer].base_factor = 1.0f;
        materials->factor_values[layer].specular_factor = 0.35f;
        materials->factor_values[layer].normal_scale = 0.0f;
        materials->factor_values[layer].emissive_factor = 0.0f;
        if (materials->factor_values[layer].texture_width <= 0.0f)
            materials->factor_values[layer].texture_width =
                (float)RENDERER_VULKAN_RTX_MATERIAL_TEXTURE_WIDTH;
        if (materials->factor_values[layer].texture_height <= 0.0f)
            materials->factor_values[layer].texture_height =
                (float)RENDERER_VULKAN_RTX_MATERIAL_TEXTURE_HEIGHT;
    }
    while (fgets(line, sizeof(line), file)) {
        unsigned layer;
        char name[96];
        char kind[32];
        char base_map[32];
        char base_space[16];
        char roughness_map[32];
        char roughness_channel[8];
        char normal_map[32];
        char normal_space[16];
        char metalness_map[32];
        char metalness_channel[8];
        char emissive_map[32];
        char emissive_space[16];
        char expected_base[32];
        char expected_normal[32];
        char expected_emissive[32];
        float base_factor;
        float specular_factor;
        float normal_scale;
        float emissive_factor;
        unsigned logical_width;
        unsigned logical_height;
        int emissive;

        if (strncmp(line, "source_emissive=", 16u) == 0) {
            unsigned source_layer;
            char source_name[96];
            char source_map[32];
            char source_space[16];
            float source_factor;
            unsigned source_logical_width;
            unsigned source_logical_height;
            char expected_map[32];

            (void)snprintf(expected_map, sizeof(expected_map),
                           "%02u_emissive.rgba",
                           RENDERER_VULKAN_RTX_SOURCE_EMISSIVE_LAYER);
            if (sscanf(line + 16u, "%u,%95[^,],%31[^,],%15[^,],%f,%u,%u",
                       &source_layer, source_name, source_map, source_space,
                       &source_factor, &source_logical_width,
                       &source_logical_height) != 7 ||
                source_layer != RENDERER_VULKAN_RTX_SOURCE_EMISSIVE_LAYER ||
                strcmp(source_name, "floor_0101") != 0 ||
                strcmp(source_map, expected_map) != 0 ||
                strcmp(source_space, "srgb") != 0 ||
                source_factor <= 0.0f || source_logical_width != 64u ||
                source_logical_height != 64u || source_emissive_declared) {
                fclose(file);
                renderer_vulkan_rtx_materials_set_error(
                    error, error_size,
                    "native RTX material manifest has invalid source emissive metadata");
                return 0;
            }
            materials->factor_values[source_layer].emissive_factor =
                source_factor;
            materials->factor_values[source_layer].texture_width =
                (float)source_logical_width;
            materials->factor_values[source_layer].texture_height =
                (float)source_logical_height;
            materials->factor_values[source_layer].flags |=
                RENDERER_VULKAN_RTX_MATERIAL_FLAG_LIGHT;
            source_emissive_declared = 1;
            continue;
        }

        if (strncmp(line, "blue_noise=", 11u) == 0) {
            char filename[64];
            char colour_space[16];
            unsigned width;
            unsigned height;
            unsigned layers;

            if (sscanf(line + 11u, "%63[^,],%u,%u,%u,%15s",
                       filename, &width, &height, &layers, colour_space) != 5 ||
                strcmp(filename, "blue_noise.r16") != 0 ||
                width != RENDERER_VULKAN_RTX_BLUE_NOISE_SIZE ||
                height != RENDERER_VULKAN_RTX_BLUE_NOISE_SIZE ||
                layers != RENDERER_VULKAN_RTX_BLUE_NOISE_LAYERS ||
                strcmp(colour_space, "linear") != 0) {
                fclose(file);
                renderer_vulkan_rtx_materials_set_error(
                    error, error_size,
                    "native RTX material manifest has invalid blue noise metadata");
                return 0;
            }
            blue_noise_declared = 1;
            continue;
        }
        if (strncmp(line, "material=", 9u) != 0) {
            continue;
        }
        if (sscanf(line + 9u,
                   "%u,%95[^,],%31[^,],%15[^,],%31[^,],%7[^,],"
                   "%31[^,],%15[^,],%f,%31[^,],%7[^,],%31[^,],%15[^,],"
                   "%f,%f,%f,%31[^,],%u,%u",
                   &layer, name, base_map, base_space, roughness_map,
                   roughness_channel, normal_map, normal_space, &normal_scale,
                   metalness_map, metalness_channel, emissive_map,
                   emissive_space, &emissive_factor, &base_factor,
                   &specular_factor, kind, &logical_width,
                   &logical_height) != 19 ||
            layer >= RENDERER_VULKAN_RTX_MATERIAL_LAYER_COUNT ||
            found[layer] ||
            base_factor <= 0.0f || specular_factor < 0.0f ||
            normal_scale < 0.0f || emissive_factor < 0.0f ||
            logical_width == 0u || logical_height == 0u ||
            logical_width > RENDERER_VULKAN_RTX_MATERIAL_TEXTURE_WIDTH ||
            logical_height > RENDERER_VULKAN_RTX_MATERIAL_TEXTURE_HEIGHT ||
            (strcmp(kind, "regular") != 0 && strcmp(kind, "light") != 0) ||
            strcmp(base_space, "srgb") != 0 ||
            strcmp(normal_space, "linear") != 0 ||
            strcmp(emissive_space, "srgb") != 0 ||
            strcmp(roughness_channel, "a") != 0 ||
            strcmp(metalness_channel, "a") != 0) {
            fclose(file);
            if (error && error_size > 0u) {
                (void)snprintf(error, error_size,
                               "native RTX material manifest has an invalid entry: %.160s",
                               line);
            }
            return 0;
        }
        (void)snprintf(expected_base, sizeof(expected_base),
                       "%02u_base.rgba", layer);
        (void)snprintf(expected_normal, sizeof(expected_normal),
                       "%02u_normal.rgba", layer);
        (void)snprintf(expected_emissive, sizeof(expected_emissive),
                       "%02u_emissive.rgba", layer);
        emissive = strcmp(kind, "light") == 0;
        if (strcmp(base_map, expected_base) != 0 ||
            strcmp(roughness_map, expected_base) != 0 ||
            strcmp(normal_map, expected_normal) != 0 ||
            strcmp(metalness_map, expected_normal) != 0 ||
            strcmp(emissive_map, expected_emissive) != 0 ||
            ((emissive_factor > 0.0f) != emissive)) {
            fclose(file);
            renderer_vulkan_rtx_materials_set_error(
                error, error_size,
                "native RTX material manifest has inconsistent map metadata");
            return 0;
        }
        materials->factor_values[layer].base_factor = base_factor;
        materials->factor_values[layer].specular_factor = specular_factor;
        materials->factor_values[layer].normal_scale = normal_scale;
        materials->factor_values[layer].emissive_factor = emissive_factor;
        materials->factor_values[layer].texture_width = (float)logical_width;
        materials->factor_values[layer].texture_height = (float)logical_height;
        materials->factor_values[layer].flags =
            RENDERER_VULKAN_RTX_MATERIAL_FLAG_PBR |
            (emissive ? RENDERER_VULKAN_RTX_MATERIAL_FLAG_LIGHT : 0u);
        found[layer] = 1u;
        ++declared_count;
    }
    if (ferror(file) || fclose(file) != 0 ||
        declared_count != RENDERER_VULKAN_RTX_PBR_LAYER_COUNT ||
        !blue_noise_declared || !source_emissive_declared) {
        renderer_vulkan_rtx_materials_set_error(
            error, error_size,
            "native RTX material manifest does not declare the complete material set");
        return 0;
    }
    for (uint32_t index = 0u;
         index < RENDERER_VULKAN_RTX_PBR_LAYER_COUNT; ++index) {
        if (!found[renderer_vulkan_rtx_pbr_layers[index]]) {
            renderer_vulkan_rtx_materials_set_error(
                error, error_size,
                "native RTX material manifest omits a required source layer");
            return 0;
        }
    }
    if (!renderer_vulkan_buffer_create(
            context, sizeof(materials->factor_values),
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            &materials->factors, error, error_size) ||
        !renderer_vulkan_buffer_write(
            context, &materials->factors, materials->factor_values,
            sizeof(materials->factor_values), error, error_size)) {
        return 0;
    }
    return 1;
}

static int renderer_vulkan_rtx_build_material_pixels(
    const SceneFrame *frame, RendererVulkanRtxMaterials *materials,
    uint8_t *base_pixels,
    uint8_t *normal_pixels, uint8_t *emissive_pixels,
    size_t layer_size, char *error, size_t error_size)
{
    uint8_t populated[RENDERER_VULKAN_RTX_MATERIAL_LAYER_COUNT] = {0};
    size_t total_size = layer_size * RENDERER_VULKAN_RTX_MATERIAL_LAYER_COUNT;

    memset(base_pixels, 0, total_size);
    memset(emissive_pixels, 0, total_size);
    for (size_t pixel = 0u; pixel < total_size / 4u; ++pixel) {
        base_pixels[pixel * 4u + 3u] = 224u;
        normal_pixels[pixel * 4u] = 128u;
        normal_pixels[pixel * 4u + 1u] = 128u;
        normal_pixels[pixel * 4u + 2u] = 255u;
        normal_pixels[pixel * 4u + 3u] = 0u;
    }
    for (size_t command_index = 0u; command_index < frame->count; ++command_index) {
        const SceneCommand *command = &frame->commands[command_index];

        if (command->type == SCENE_COMMAND_GEOMETRY_INSTANCE) {
            const SceneMesh *mesh = &command->data.geometry_instance.mesh;

            for (uint32_t surface_index = 0u;
                 surface_index < mesh->surface_count; ++surface_index) {
                const SceneMeshSurface *surface = &mesh->surfaces[surface_index];
                SceneGeometry decode_geometry = surface->geometry;
                SourceWorldMaterialImage source_image = {0};
                uint32_t layer;

                if (!renderer_vulkan_rtx_material_layer(
                        &surface->material, &surface->geometry, &layer,
                        error, error_size)) {
                    return 0;
                }
                if (populated[layer]) {
                    continue;
                }
                if (decode_geometry.primitive == SCENE_GEOMETRY_PRIMITIVE_WALL) {
                    size_t packed_size;
                    size_t strip_count;
                    size_t width;

                    if (decode_geometry.texture_window.v_period == 0u ||
                        surface->material.source_byte_count <= 2048u) {
                        renderer_vulkan_rtx_materials_set_error(
                            error, error_size,
                            "Vulkan RTX wall material has no full source texture span");
                        return 0;
                    }
                    packed_size = surface->material.source_byte_count - 2048u;
                    strip_count = packed_size /
                        ((size_t)decode_geometry.texture_window.v_period * 2u);
                    width = strip_count * 3u;
                    if (width == 0u || width > UINT16_MAX) {
                        renderer_vulkan_rtx_materials_set_error(
                            error, error_size,
                            "Vulkan RTX wall material full width is invalid");
                        return 0;
                    }
                    decode_geometry.texture_window.u_offset = 0u;
                    decode_geometry.texture_window.u_period = (uint16_t)width;
                }
                if (!source_world_material_decode(
                        &surface->material, &decode_geometry, &source_image,
                        error, error_size)) {
                    return 0;
                }
                renderer_vulkan_rtx_tile_nearest(
                    &source_image, base_pixels + (size_t)layer * layer_size);
                materials->factor_values[layer].texture_width =
                    (float)source_image.width;
                materials->factor_values[layer].texture_height =
                    (float)source_image.height;
                source_world_material_image_destroy(&source_image);
                populated[layer] = 1u;
            }
        }
    }
    return renderer_vulkan_rtx_load_pbr_layers(
        base_pixels, normal_pixels, emissive_pixels, layer_size,
        error, error_size);
}

static int renderer_vulkan_rtx_upload_material_images(
    RendererVulkanContext *context, RendererVulkanRtxMaterials *materials,
    const uint8_t *base_pixels, const uint8_t *normal_pixels,
    const uint8_t *emissive_pixels, size_t layer_size,
    char *error, size_t error_size)
{
    RendererVulkanBuffer staging = {0};
    const uint8_t *sources[3] = {base_pixels, normal_pixels, emissive_pixels};
    RendererVulkanImage *images[3] = {
        &materials->base, &materials->normal, &materials->emissive
    };
    size_t image_size = layer_size * RENDERER_VULKAN_RTX_MATERIAL_LAYER_COUNT;
    VkDeviceSize staging_size = (VkDeviceSize)image_size * 3u;
    uint8_t *combined = malloc((size_t)staging_size);
    VkImageMemoryBarrier to_transfer[3] = {0};
    VkImageMemoryBarrier to_shader[6] = {0};
    int success = 0;

    if (!combined) {
        renderer_vulkan_rtx_materials_set_error(
            error, error_size, "Vulkan RTX material staging allocation failed");
        return 0;
    }
    for (uint32_t image_index = 0u; image_index < 3u; ++image_index) {
        memcpy(combined + image_size * image_index,
               sources[image_index], image_size);
        if (!renderer_vulkan_image_create_mipped(
                context, RENDERER_VULKAN_RTX_MATERIAL_TEXTURE_WIDTH,
                RENDERER_VULKAN_RTX_MATERIAL_TEXTURE_HEIGHT,
                RENDERER_VULKAN_RTX_MATERIAL_LAYER_COUNT,
                RENDERER_VULKAN_RTX_MATERIAL_MIP_COUNT,
                image_index == 1u ? VK_FORMAT_R8G8B8A8_UNORM :
                                    VK_FORMAT_R8G8B8A8_SRGB,
                VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                    VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                    VK_IMAGE_USAGE_SAMPLED_BIT,
                VK_IMAGE_VIEW_TYPE_2D_ARRAY, images[image_index],
                error, error_size)) {
            goto done;
        }
    }
    if (!renderer_vulkan_buffer_create(
            context, staging_size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            &staging, error, error_size) ||
        !renderer_vulkan_buffer_write(
            context, &staging, combined, (size_t)staging_size,
            error, error_size) ||
        !renderer_vulkan_begin_build_commands(context, error, error_size)) {
        goto done;
    }
    for (uint32_t image_index = 0u; image_index < 3u; ++image_index) {
        to_transfer[image_index].sType =
            VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        to_transfer[image_index].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        to_transfer[image_index].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        to_transfer[image_index].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        to_transfer[image_index].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        to_transfer[image_index].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        to_transfer[image_index].image = images[image_index]->handle;
        to_transfer[image_index].subresourceRange.aspectMask =
            VK_IMAGE_ASPECT_COLOR_BIT;
        to_transfer[image_index].subresourceRange.levelCount =
            RENDERER_VULKAN_RTX_MATERIAL_MIP_COUNT;
        to_transfer[image_index].subresourceRange.layerCount =
            RENDERER_VULKAN_RTX_MATERIAL_LAYER_COUNT;
    }
    vkCmdPipelineBarrier(
        context->build_command_buffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT, 0u, 0u, NULL, 0u, NULL,
        3u, to_transfer);
    for (uint32_t image_index = 0u; image_index < 3u; ++image_index) {
        VkBufferImageCopy copy = {0};

        copy.bufferOffset = (VkDeviceSize)image_size * image_index;
        copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        copy.imageSubresource.layerCount =
            RENDERER_VULKAN_RTX_MATERIAL_LAYER_COUNT;
        copy.imageExtent.width = RENDERER_VULKAN_RTX_MATERIAL_TEXTURE_WIDTH;
        copy.imageExtent.height = RENDERER_VULKAN_RTX_MATERIAL_TEXTURE_HEIGHT;
        copy.imageExtent.depth = 1u;
        vkCmdCopyBufferToImage(
            context->build_command_buffer, staging.handle,
            images[image_index]->handle,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1u, &copy);
        for (uint32_t mip = 1u;
             mip < RENDERER_VULKAN_RTX_MATERIAL_MIP_COUNT; ++mip) {
            VkImageMemoryBarrier promote = {
                VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER
            };
            VkImageBlit blit = {0};
            uint32_t source_width =
                RENDERER_VULKAN_RTX_MATERIAL_TEXTURE_WIDTH >> (mip - 1u);
            uint32_t source_height =
                RENDERER_VULKAN_RTX_MATERIAL_TEXTURE_HEIGHT >> (mip - 1u);
            uint32_t target_width =
                RENDERER_VULKAN_RTX_MATERIAL_TEXTURE_WIDTH >> mip;
            uint32_t target_height =
                RENDERER_VULKAN_RTX_MATERIAL_TEXTURE_HEIGHT >> mip;

            if (source_width == 0u) source_width = 1u;
            if (source_height == 0u) source_height = 1u;
            if (target_width == 0u) target_width = 1u;
            if (target_height == 0u) target_height = 1u;
            promote.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            promote.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            promote.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            promote.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            promote.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            promote.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            promote.image = images[image_index]->handle;
            promote.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            promote.subresourceRange.baseMipLevel = mip - 1u;
            promote.subresourceRange.levelCount = 1u;
            promote.subresourceRange.layerCount =
                RENDERER_VULKAN_RTX_MATERIAL_LAYER_COUNT;
            vkCmdPipelineBarrier(
                context->build_command_buffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, 0u, 0u, NULL, 0u, NULL,
                1u, &promote);
            blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            blit.srcSubresource.mipLevel = mip - 1u;
            blit.srcSubresource.layerCount =
                RENDERER_VULKAN_RTX_MATERIAL_LAYER_COUNT;
            blit.srcOffsets[1].x = (int32_t)source_width;
            blit.srcOffsets[1].y = (int32_t)source_height;
            blit.srcOffsets[1].z = 1;
            blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            blit.dstSubresource.mipLevel = mip;
            blit.dstSubresource.layerCount =
                RENDERER_VULKAN_RTX_MATERIAL_LAYER_COUNT;
            blit.dstOffsets[1].x = (int32_t)target_width;
            blit.dstOffsets[1].y = (int32_t)target_height;
            blit.dstOffsets[1].z = 1;
            vkCmdBlitImage(
                context->build_command_buffer, images[image_index]->handle,
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                images[image_index]->handle,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1u, &blit,
                VK_FILTER_LINEAR);
        }
        to_shader[image_index * 2u] = to_transfer[image_index];
        to_shader[image_index * 2u].srcAccessMask =
            VK_ACCESS_TRANSFER_READ_BIT;
        to_shader[image_index * 2u].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        to_shader[image_index * 2u].oldLayout =
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        to_shader[image_index * 2u].newLayout =
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        to_shader[image_index * 2u].subresourceRange.levelCount =
            RENDERER_VULKAN_RTX_MATERIAL_MIP_COUNT - 1u;
        to_shader[image_index * 2u + 1u] = to_transfer[image_index];
        to_shader[image_index * 2u + 1u].srcAccessMask =
            VK_ACCESS_TRANSFER_WRITE_BIT;
        to_shader[image_index * 2u + 1u].dstAccessMask =
            VK_ACCESS_SHADER_READ_BIT;
        to_shader[image_index * 2u + 1u].oldLayout =
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        to_shader[image_index * 2u + 1u].newLayout =
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        to_shader[image_index * 2u + 1u].subresourceRange.baseMipLevel =
            RENDERER_VULKAN_RTX_MATERIAL_MIP_COUNT - 1u;
        to_shader[image_index * 2u + 1u].subresourceRange.levelCount = 1u;
    }
    vkCmdPipelineBarrier(
        context->build_command_buffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR, 0u,
        0u, NULL, 0u, NULL, 6u, to_shader);
    if (!renderer_vulkan_submit_build_commands(context, error, error_size)) {
        goto done;
    }
    for (uint32_t image_index = 0u; image_index < 3u; ++image_index) {
        images[image_index]->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    success = 1;

done:
    renderer_vulkan_buffer_destroy(context, &staging);
    free(combined);
    return success;
}

static int renderer_vulkan_rtx_upload_blue_noise(
    RendererVulkanContext *context, RendererVulkanRtxMaterials *materials,
    char *error, size_t error_size)
{
    enum {
        BYTE_COUNT = RENDERER_VULKAN_RTX_BLUE_NOISE_SIZE *
            RENDERER_VULKAN_RTX_BLUE_NOISE_SIZE *
            RENDERER_VULKAN_RTX_BLUE_NOISE_LAYERS *
            RENDERER_VULKAN_RTX_BLUE_NOISE_BYTES_PER_SAMPLE
    };
    RendererVulkanBuffer staging = {0};
    VkImageMemoryBarrier barrier = {
        VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER
    };
    VkBufferImageCopy copy = {0};
    char *base_path = SDL_GetBasePath();
    char path[1024];
    uint8_t *pixels = NULL;
    int written;
    int success = 0;

    if (!base_path || !*base_path) {
        if (base_path) SDL_free(base_path);
        renderer_vulkan_rtx_materials_set_error(
            error, error_size, "SDL returned no blue-noise material path");
        return 0;
    }
    written = snprintf(path, sizeof(path),
                       "%srtx_materials/blue_noise.r16", base_path);
    SDL_free(base_path);
    pixels = malloc(BYTE_COUNT);
    if (written < 0 || (size_t)written >= sizeof(path) || !pixels ||
        !renderer_vulkan_rtx_load_exact_file(
            path, pixels, BYTE_COUNT, error, error_size) ||
        !renderer_vulkan_image_create(
            context, RENDERER_VULKAN_RTX_BLUE_NOISE_SIZE,
            RENDERER_VULKAN_RTX_BLUE_NOISE_SIZE,
            RENDERER_VULKAN_RTX_BLUE_NOISE_LAYERS, VK_FORMAT_R16_UNORM,
            VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            VK_IMAGE_VIEW_TYPE_2D_ARRAY, &materials->blue_noise,
            error, error_size) ||
        !renderer_vulkan_buffer_create(
            context, BYTE_COUNT, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            &staging, error, error_size) ||
        !renderer_vulkan_buffer_write(
            context, &staging, pixels, BYTE_COUNT, error, error_size) ||
        !renderer_vulkan_begin_build_commands(context, error, error_size)) {
        goto done;
    }
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = materials->blue_noise.handle;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.levelCount = 1u;
    barrier.subresourceRange.layerCount =
        RENDERER_VULKAN_RTX_BLUE_NOISE_LAYERS;
    vkCmdPipelineBarrier(
        context->build_command_buffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT, 0u, 0u, NULL, 0u, NULL,
        1u, &barrier);
    copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copy.imageSubresource.layerCount = RENDERER_VULKAN_RTX_BLUE_NOISE_LAYERS;
    copy.imageExtent.width = RENDERER_VULKAN_RTX_BLUE_NOISE_SIZE;
    copy.imageExtent.height = RENDERER_VULKAN_RTX_BLUE_NOISE_SIZE;
    copy.imageExtent.depth = 1u;
    vkCmdCopyBufferToImage(
        context->build_command_buffer, staging.handle,
        materials->blue_noise.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        1u, &copy);
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier(
        context->build_command_buffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR |
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0u,
        0u, NULL, 0u, NULL, 1u, &barrier);
    if (!renderer_vulkan_submit_build_commands(context, error, error_size)) {
        goto done;
    }
    materials->blue_noise.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    success = 1;

done:
    renderer_vulkan_buffer_destroy(context, &staging);
    free(pixels);
    return success;
}

void renderer_vulkan_rtx_materials_destroy(
    RendererVulkanContext *context, RendererVulkanRtxMaterials *materials)
{
    if (!materials) {
        return;
    }
    if (context && context->device != VK_NULL_HANDLE) {
        if (materials->sampler != VK_NULL_HANDLE) {
            vkDestroySampler(context->device, materials->sampler, NULL);
        }
        renderer_vulkan_image_destroy(context, &materials->emissive);
        renderer_vulkan_image_destroy(context, &materials->normal);
        renderer_vulkan_image_destroy(context, &materials->base);
        renderer_vulkan_image_destroy(context, &materials->blue_noise);
        renderer_vulkan_buffer_destroy(context, &materials->factors);
    }
    memset(materials, 0, sizeof(*materials));
}

int renderer_vulkan_rtx_materials_sync(RendererVulkanContext *context,
                                       RendererVulkanRtxMaterials *materials,
                                       const SceneFrame *frame,
                                       char *error, size_t error_size)
{
    size_t layer_size =
        RENDERER_VULKAN_RTX_MATERIAL_TEXTURE_WIDTH *
        RENDERER_VULKAN_RTX_MATERIAL_TEXTURE_HEIGHT * 4u;
    size_t total_size =
        layer_size * RENDERER_VULKAN_RTX_MATERIAL_LAYER_COUNT;
    uint8_t *base_pixels = NULL;
    uint8_t *normal_pixels = NULL;
    uint8_t *emissive_pixels = NULL;
    uint64_t signature;
    VkSamplerCreateInfo sampler_info = {
        VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO
    };
    VkResult result;
    int success = 0;

    if (!context || !materials || !frame) {
        renderer_vulkan_rtx_materials_set_error(
            error, error_size, "Vulkan RTX material synchronization is invalid");
        return 0;
    }
    signature = renderer_vulkan_rtx_material_scene_signature(frame);
    if (materials->initialized && materials->scene_signature == signature) {
        return 1;
    }
    renderer_vulkan_rtx_materials_destroy(context, materials);
    base_pixels = malloc(total_size);
    normal_pixels = malloc(total_size);
    emissive_pixels = malloc(total_size);
    if (!base_pixels || !normal_pixels || !emissive_pixels) {
        renderer_vulkan_rtx_materials_set_error(
            error, error_size, "Vulkan RTX material-array allocation failed");
        goto done;
    }
    if (!renderer_vulkan_rtx_build_material_pixels(
            frame, materials, base_pixels, normal_pixels, emissive_pixels,
            layer_size, error, error_size) ||
        !renderer_vulkan_rtx_upload_material_images(
            context, materials, base_pixels, normal_pixels, emissive_pixels,
            layer_size, error, error_size) ||
        !renderer_vulkan_rtx_upload_blue_noise(
            context, materials, error, error_size) ||
        !renderer_vulkan_rtx_load_material_manifest(
            context, materials, error, error_size)) {
        goto done;
    }
    for (uint32_t layer = 0u;
         layer < RENDERER_VULKAN_RTX_MATERIAL_LAYER_COUNT; ++layer) {
        renderer_vulkan_rtx_extract_emissive_info_strided(
            emissive_pixels + (size_t)layer * layer_size,
            RENDERER_VULKAN_RTX_MATERIAL_TEXTURE_WIDTH,
            RENDERER_VULKAN_RTX_MATERIAL_TEXTURE_HEIGHT,
            RENDERER_VULKAN_RTX_MATERIAL_TEXTURE_WIDTH,
            &materials->emissive_info[layer]);
    }
    sampler_info.magFilter = VK_FILTER_LINEAR;
    sampler_info.minFilter = VK_FILTER_LINEAR;
    sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler_info.anisotropyEnable = VK_TRUE;
    sampler_info.maxAnisotropy = context->max_sampler_anisotropy < 8.0f ?
        context->max_sampler_anisotropy : 8.0f;
    sampler_info.minLod = 0.0f;
    sampler_info.maxLod =
        (float)(RENDERER_VULKAN_RTX_MATERIAL_MIP_COUNT - 1u);
    result = vkCreateSampler(context->device, &sampler_info, NULL,
                             &materials->sampler);
    if (result != VK_SUCCESS) {
        renderer_vulkan_rtx_materials_set_result_error(
            error, error_size, "vkCreateSampler(RTX materials)", result);
        goto done;
    }
    materials->scene_signature = signature;
    materials->initialized = 1u;
    success = 1;

done:
    free(emissive_pixels);
    free(normal_pixels);
    free(base_pixels);
    if (!success) {
        renderer_vulkan_rtx_materials_destroy(context, materials);
    }
    return success;
}
