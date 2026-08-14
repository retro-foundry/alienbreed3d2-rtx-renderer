#define SDL_MAIN_HANDLED
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "renderer_vulkan_rtx_scene.h"
#include "renderer_vulkan_rtx_lights.h"
#include "renderer_vulkan_rtx_lighting.h"

static int nearly_equal(float left, float right)
{
    return fabsf(left - right) < 0.0001f;
}

static float packed_float(const uint32_t *word)
{
    float value;

    memcpy(&value, word, sizeof(value));
    return value;
}

int main(void)
{
    static uint8_t material_bytes[7680];
    SceneVertex wall_vertices[6] = {
        {{0, 0, 0}, 0, 0, 300, 300, 300},
        {{64, 0, 0}, 64, 0, 310, 310, 310},
        {{64, 128, 0}, 64, 128, 331, 331, 331},
        {{0, 0, 0}, 0, 0, 300, 300, 300},
        {{64, 128, 0}, 64, 128, 331, 331, 331},
        {{0, 128, 0}, 0, 128, 320, 320, 320}
    };
    SceneMeshSurface surface = {0};
    SceneCommand command = {0};
    SceneFrame frame = {0};
    RendererVulkanRtxCpuScene scene = {0};
    char error[256] = {0};
    int found_top = 0;
    int found_bottom = 0;
    int found_bright_corner = 0;
    int found_dark_corner = 0;

    surface.geometry.vertices = wall_vertices;
    surface.geometry.vertex_count = 6u;
    surface.geometry.topology = SCENE_GEOMETRY_TOPOLOGY_TRIANGLE_LIST;
    surface.geometry.primitive = SCENE_GEOMETRY_PRIMITIVE_WALL;
    surface.geometry.texture_window.u_period = 64u;
    surface.geometry.texture_window.v_period = 128u;
    surface.material.source = SCENE_MATERIAL_SOURCE_SHARED_WALL_TEXTURE;
    surface.material.source_asset_id = 0u;
    surface.material.source_bytes = material_bytes;
    surface.material.source_byte_count = sizeof(material_bytes);
    command.type = SCENE_COMMAND_GEOMETRY_INSTANCE;
    command.data.geometry_instance.mesh.source_mesh_id = 1u;
    command.data.geometry_instance.mesh.acceleration_class =
        SCENE_ACCELERATION_CLASS_STATIC;
    command.data.geometry_instance.mesh.surfaces = &surface;
    command.data.geometry_instance.mesh.surface_count = 1u;
    frame.commands = &command;
    frame.count = 1u;
    frame.capacity = 1u;
    if (!renderer_vulkan_rtx_flatten_world(
            &frame, 2u, &scene, error, sizeof(error))) {
        fprintf(stderr, "RTX world flattening failed: %s\n", error);
        return 1;
    }
    if (scene.vertex_count != 24u) {
        fprintf(stderr, "RTX 2x wall produced %u vertices instead of 24\n",
                scene.vertex_count);
        renderer_vulkan_rtx_cpu_scene_destroy(&scene);
        return 1;
    }
    for (uint32_t index = 0u; index < scene.vertex_count; ++index) {
        const RendererVulkanRtxVertex *vertex = &scene.vertices[index];

        if (vertex->secondary_gouraud_irradiance < 0.0f ||
            vertex->secondary_gouraud_irradiance > 1.0f) {
            fprintf(stderr,
                    "RTX world secondary Gouraud value is out of bounds\n");
            renderer_vulkan_rtx_cpu_scene_destroy(&scene);
            return 1;
        }
        found_top |= nearly_equal(vertex->position_y, 0.0f);
        found_bottom |= nearly_equal(vertex->position_y, -1.0f);
        found_bright_corner |=
            nearly_equal(vertex->position_x, 0.0f) &&
            nearly_equal(vertex->position_y, 0.0f) &&
            nearly_equal(vertex->secondary_gouraud_irradiance, 1.0f);
        found_dark_corner |=
            nearly_equal(vertex->position_x, 64.0f) &&
            nearly_equal(vertex->position_y, -1.0f) &&
            nearly_equal(vertex->secondary_gouraud_irradiance, 0.0f);
    }
    if (!found_top || !found_bottom) {
        fprintf(stderr,
                "RTX world conversion did not retain source coordinates\n");
        renderer_vulkan_rtx_cpu_scene_destroy(&scene);
        return 1;
    }
    if (!found_bright_corner || !found_dark_corner) {
        fprintf(stderr,
                "RTX world conversion did not preserve Gouraud endpoints\n");
        renderer_vulkan_rtx_cpu_scene_destroy(&scene);
        return 1;
    }
    {
        RendererVulkanRtxCpuScene animated_scene = {0};
        int saw_changed_gouraud = 0;

        for (uint32_t index = 0u; index < 6u; ++index)
            ++wall_vertices[index].source_light_level;
        if (!renderer_vulkan_rtx_flatten_world(
                &frame, 2u, &animated_scene, error, sizeof(error)) ||
            !renderer_vulkan_rtx_cpu_scene_link_previous(
                &animated_scene, &scene)) {
            fprintf(stderr,
                    "RTX animated Gouraud history linkage failed: %s\n",
                    error);
            renderer_vulkan_rtx_cpu_scene_destroy(&animated_scene);
            renderer_vulkan_rtx_cpu_scene_destroy(&scene);
            return 1;
        }
        for (uint32_t index = 0u; index < scene.vertex_count; ++index) {
            if (!nearly_equal(
                    animated_scene.vertices[index]
                        .previous_secondary_gouraud_irradiance,
                    scene.vertices[index].secondary_gouraud_irradiance)) {
                fprintf(stderr,
                        "RTX animated Gouraud lost its prior presentation value\n");
                renderer_vulkan_rtx_cpu_scene_destroy(&animated_scene);
                renderer_vulkan_rtx_cpu_scene_destroy(&scene);
                return 1;
            }
            saw_changed_gouraud |= !nearly_equal(
                animated_scene.vertices[index].secondary_gouraud_irradiance,
                scene.vertices[index].secondary_gouraud_irradiance);
        }
        renderer_vulkan_rtx_cpu_scene_destroy(&animated_scene);
        if (!saw_changed_gouraud) {
            fprintf(stderr,
                    "RTX animated Gouraud did not reach the next secondary field\n");
            renderer_vulkan_rtx_cpu_scene_destroy(&scene);
            return 1;
        }
    }
    renderer_vulkan_rtx_cpu_scene_destroy(&scene);
    if (!nearly_equal(renderer_vulkan_rtx_world_secondary_irradiance(
                          315.5f, 1), 0.5f) ||
        !nearly_equal(renderer_vulkan_rtx_world_secondary_irradiance(
                          315.0f, 0), 0.5f) ||
        !nearly_equal(renderer_vulkan_rtx_world_secondary_irradiance(
                          299.0f, 1), 1.0f) ||
        !nearly_equal(renderer_vulkan_rtx_world_secondary_irradiance(
                          400.0f, 0), 0.0f) ||
        !nearly_equal(renderer_vulkan_rtx_vector_secondary_irradiance(
                          -0.25f), 0.0f) ||
        !nearly_equal(renderer_vulkan_rtx_vector_secondary_irradiance(
                          1.25f), 1.0f) ||
        !nearly_equal(renderer_vulkan_rtx_authored_secondary_irradiance(
                          1.0f, 1), 0.031f) ||
        !nearly_equal(renderer_vulkan_rtx_authored_secondary_irradiance(
                          0.5f, 0), 0.015f) ||
        !nearly_equal(renderer_vulkan_rtx_secondary_history_alpha(
                          256.0f, 0.0f), 0.01f) ||
        !nearly_equal(renderer_vulkan_rtx_secondary_history_alpha(
                          4.0f, 0.0f), 0.25f) ||
        !nearly_equal(renderer_vulkan_rtx_secondary_history_alpha(
                          256.0f, 0.5f / 31.0f), 0.5f) ||
        !nearly_equal(renderer_vulkan_rtx_secondary_history_alpha(
                          256.0f, 1.0f / 31.0f), 1.0f)) {
        fprintf(stderr, "RTX source Gouraud conversion is inconsistent\n");
        return 1;
    }
    {
        const float albedo[3] = {0.25f, 0.5f, 1.0f};
        const float no_irradiance[3] = {0.0f, 0.0f, 0.0f};
        const float no_emissive[3] = {0.0f, 0.0f, 0.0f};
        const float raw_emissive[3] = {2.0f, 1.0f, 0.5f};
        float secondary[3];
        float primary[3];
        float primary_emissive[3];

        renderer_vulkan_rtx_secondary_surface_radiance(
            albedo, no_irradiance, 1.0f, 1, no_emissive, secondary);
        renderer_vulkan_rtx_compose_channels(
            albedo, no_irradiance, no_irradiance, no_irradiance, primary);
        renderer_vulkan_rtx_authored_emissive_radiance(
            raw_emissive, 0.25f, primary_emissive);
        if (!nearly_equal(secondary[0],
                          0.25f * 0.031f /
                              3.14159265358979323846f) ||
            !nearly_equal(secondary[1],
                          0.5f * 0.031f /
                              3.14159265358979323846f) ||
            !nearly_equal(secondary[2],
                          1.0f * 0.031f /
                              3.14159265358979323846f) ||
            !nearly_equal(primary[0], 0.0f) ||
            !nearly_equal(primary[1], 0.0f) ||
            !nearly_equal(primary[2], 0.0f) ||
            !nearly_equal(primary_emissive[0], 0.5f) ||
            !nearly_equal(primary_emissive[1], 0.25f) ||
            !nearly_equal(primary_emissive[2], 0.125f)) {
            fprintf(stderr,
                    "RTX Gouraud primary-emissive isolation is inconsistent\n");
            return 1;
        }
    }
    {
        const float albedo[3] = {0.25f, 0.5f, 1.0f};
        const float direct[3] = {0.0f, 0.0f, 0.0f};
        const float indirect[3] = {
            3.14159265358979323846f,
            3.14159265358979323846f,
            3.14159265358979323846f
        };
        const float specular[3] = {0.1f, 0.1f, 0.1f};
        float composed[3];

        renderer_vulkan_rtx_compose_channels(
            albedo, direct, indirect, specular, composed);
        if (!nearly_equal(composed[0], 0.35f) ||
            !nearly_equal(composed[1], 0.60f) ||
            !nearly_equal(composed[2], 1.10f)) {
            fprintf(stderr,
                    "RTX PBR channel composition is inconsistent\n");
            return 1;
        }
    }
    {
        uint8_t emissive_pixels[4u * 4u * 4u] = {0};
        RendererVulkanRtxEmissiveInfo info = {0};
        RendererVulkanRtxEmissiveInfo infos[
            RENDERER_VULKAN_RTX_MATERIAL_LAYER_COUNT] = {0};
        RendererVulkanRtxMaterialGpu materials[
            RENDERER_VULKAN_RTX_MATERIAL_LAYER_COUNT] = {0};
        RendererVulkanRtxVertex light_vertices[3] = {
            {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 6u, 0u},
            {1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 6u, 0u},
            {0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 1.0f, 6u, 0u}
        };
        uint32_t light_identities[3] = {42u, 42u, 42u};
        RendererVulkanRtxCpuScene light_scene = {
            .vertices = light_vertices,
            .vertex_count = 3u,
            .vertex_identities = light_identities
        };
        RendererVulkanRtxLightHistory light_history = {0};
        RendererVulkanRtxLightUpload upload = {0};
        float full_light_radiance;
        float full_importance_radiance;
        uint64_t stable_identity_generation;

        emissive_pixels[(1u * 4u + 1u) * 4u] = 255u;
        emissive_pixels[(2u * 4u + 2u) * 4u] = 255u;
        renderer_vulkan_rtx_extract_emissive_info(
            emissive_pixels, 4u, 4u, &info);
        if (!info.valid || !nearly_equal(info.minimum_u, 0.25f) ||
            !nearly_equal(info.minimum_v, 0.25f) ||
            !nearly_equal(info.maximum_u, 0.75f) ||
            !nearly_equal(info.maximum_v, 0.75f) ||
            !(info.average_radiance[0] > 0.49f &&
              info.average_radiance[0] < 0.51f)) {
            fprintf(stderr, "RTX Q2 emissive bounds extraction is inconsistent\n");
            return 1;
        }
        infos[6] = info;
        materials[6].flags = RENDERER_VULKAN_RTX_MATERIAL_FLAG_LIGHT;
        materials[6].emissive_factor = 2.0f;
        for (uint32_t vertex = 0u; vertex < 3u; ++vertex) {
            light_vertices[vertex].previous_secondary_gouraud_irradiance =
                1.0f;
        }
        if (!renderer_vulkan_rtx_lights_build(
                &light_scene, materials, infos, NULL, &light_history, &upload,
                error, sizeof(error)) ||
            upload.light_count != 1u || upload.list_count != 1u ||
            upload.list_index_count != 1u || upload.word_count != 28u ||
            upload.stats_slot_count != 1u || upload.words[2] != 1u ||
            upload.max_partition_count != 1u || upload.words[4] != 1u ||
            upload.words[RENDERER_VULKAN_RTX_LIGHT_HEADER_WORDS + 7u] != 0u ||
            !nearly_equal(packed_float(
                &upload.words[RENDERER_VULKAN_RTX_LIGHT_HEADER_WORDS]),
                0.25f) ||
            !(packed_float(
                &upload.words[RENDERER_VULKAN_RTX_LIGHT_HEADER_WORDS + 12u]) >
              0.99f) ||
            !nearly_equal(packed_float(
                &upload.words[RENDERER_VULKAN_RTX_LIGHT_HEADER_WORDS + 15u]),
                0.0f) ||
            !(packed_float(
                &upload.words[RENDERER_VULKAN_RTX_LIGHT_HEADER_WORDS + 3u]) >
              0.0f)) {
            fprintf(stderr, "RTX emissive polygon clipping/list failed: %s\n",
                    error);
            renderer_vulkan_rtx_lights_release(&upload);
            return 1;
        }
        full_light_radiance = packed_float(
            &upload.words[RENDERER_VULKAN_RTX_LIGHT_HEADER_WORDS + 12u]);
        full_importance_radiance = packed_float(
            &upload.words[RENDERER_VULKAN_RTX_LIGHT_HEADER_WORDS + 3u]);
        stable_identity_generation = upload.identity_generation;
        renderer_vulkan_rtx_lights_release(&upload);
        for (uint32_t vertex = 0u; vertex < 3u; ++vertex) {
            light_vertices[vertex].position_x += 8.0f;
            light_vertices[vertex].position_y -= 3.0f;
        }
        for (uint32_t vertex = 0u; vertex < 3u; ++vertex) {
            light_vertices[vertex].secondary_gouraud_irradiance = 0.25f;
        }
        if (!renderer_vulkan_rtx_lights_build(
                &light_scene, materials, infos, NULL, &light_history, &upload,
                error, sizeof(error)) ||
            upload.identity_generation != stable_identity_generation ||
            upload.stats_slot_count != 1u ||
            upload.words[RENDERER_VULKAN_RTX_LIGHT_HEADER_WORDS + 7u] != 0u ||
            !nearly_equal(packed_float(
                &upload.words[RENDERER_VULKAN_RTX_LIGHT_HEADER_WORDS + 12u]),
                full_light_radiance * 0.25f) ||
            !nearly_equal(packed_float(
                &upload.words[RENDERER_VULKAN_RTX_LIGHT_HEADER_WORDS + 15u]),
                0.75f) ||
            /* Q2RTX light_lists.h scales the selection mass by the current
             * light style, so a dimmed light must also become less likely
             * to be selected. Holding importance at full brightness left
             * radiance/pdf unbounded and produced fireflies. */
            !nearly_equal(packed_float(
                &upload.words[RENDERER_VULKAN_RTX_LIGHT_HEADER_WORDS + 3u]),
                full_importance_radiance * 0.25f)) {
            fprintf(stderr,
                    "RTX animated Gouraud did not modulate polygon light "
                    "(radiance=%f change=%f): %s\n",
                    upload.words ? packed_float(
                        &upload.words[
                            RENDERER_VULKAN_RTX_LIGHT_HEADER_WORDS + 12u]) :
                        -1.0f,
                    upload.words ? packed_float(
                        &upload.words[
                            RENDERER_VULKAN_RTX_LIGHT_HEADER_WORDS + 15u]) :
                        -1.0f,
                    error);
            renderer_vulkan_rtx_lights_release(&upload);
            return 1;
        }
        renderer_vulkan_rtx_lights_release(&upload);
        {
            const uint8_t visibility[2] = {
                UINT8_C(1) << 0u,
                (UINT8_C(1) << 0u) | (UINT8_C(1) << 1u)
            };
            SceneLighting lighting = {0};
            size_t list_base;

            for (uint32_t vertex = 0u; vertex < 3u; ++vertex) {
                light_vertices[vertex].flags =
                    2u << RENDERER_VULKAN_RTX_VERTEX_ZONE_SHIFT;
            }
            lighting.zone_count = 2u;
            lighting.zone_potential_visibility = visibility;
            lighting.zone_potential_visibility_stride = 1u;
            if (!renderer_vulkan_rtx_lights_build(
                    &light_scene, materials, infos, &lighting,
                    &light_history, &upload,
                    error, sizeof(error)) ||
                upload.list_count != 3u || upload.list_index_count != 2u ||
                upload.stats_slot_count != 1u ||
                upload.identity_generation == stable_identity_generation ||
                upload.words[RENDERER_VULKAN_RTX_LIGHT_HEADER_WORDS + 7u] !=
                    0u) {
                fprintf(stderr, "RTX source-PVST light lists failed: %s\n",
                        error);
                renderer_vulkan_rtx_lights_release(&upload);
                return 1;
            }
            list_base = RENDERER_VULKAN_RTX_LIGHT_HEADER_WORDS +
                (size_t)upload.light_count *
                    RENDERER_VULKAN_RTX_LIGHT_WORDS;
            if (upload.words[list_base] != 0u ||
                upload.words[list_base + 1u] != 0u ||
                upload.words[list_base + 2u] != 1u ||
                upload.words[list_base + 3u] != 2u) {
                fprintf(stderr,
                        "RTX source-PVST light offsets are inconsistent\n");
                renderer_vulkan_rtx_lights_release(&upload);
                return 1;
            }
            renderer_vulkan_rtx_lights_release(&upload);
        }
        if (!nearly_equal(
                renderer_vulkan_rtx_light_visibility_factor(0u, 0u), 1.0f) ||
            !nearly_equal(
                renderer_vulkan_rtx_light_visibility_factor(9u, 1u), 0.9f) ||
            !nearly_equal(
                renderer_vulkan_rtx_light_visibility_factor(0u, 10u), 0.1f)) {
            fprintf(stderr, "RTX Q2 light visibility prior is inconsistent\n");
            renderer_vulkan_rtx_light_history_release(&light_history);
            return 1;
        }
        {
            RendererVulkanRtxVertex partition_vertices[17u * 3u];
            uint32_t partition_identities[17u * 3u];
            RendererVulkanRtxCpuScene partition_scene = {
                .vertices = partition_vertices,
                .vertex_count = 17u * 3u,
                .vertex_identities = partition_identities
            };
            RendererVulkanRtxLightHistory partition_history = {0};

            for (uint32_t triangle = 0u; triangle < 17u; ++triangle) {
                for (uint32_t vertex = 0u; vertex < 3u; ++vertex) {
                    partition_vertices[triangle * 3u + vertex] =
                        light_vertices[vertex];
                    partition_vertices[triangle * 3u + vertex].position_x +=
                        (float)triangle * 2.0f;
                    partition_identities[triangle * 3u + vertex] =
                        100u + triangle;
                }
            }
            if (!renderer_vulkan_rtx_lights_build(
                    &partition_scene, materials, infos, NULL,
                    &partition_history, &upload, error, sizeof(error)) ||
                upload.light_count != 17u ||
                upload.stats_slot_count != 17u ||
                upload.max_partition_count != 2u ||
                upload.words[4] != 2u) {
                fprintf(stderr,
                        "RTX large-list partition metadata is inconsistent: %s\n",
                        error);
                renderer_vulkan_rtx_lights_release(&upload);
                renderer_vulkan_rtx_light_history_release(&partition_history);
                renderer_vulkan_rtx_light_history_release(&light_history);
                return 1;
            }
            renderer_vulkan_rtx_lights_release(&upload);
            renderer_vulkan_rtx_light_history_release(&partition_history);
        }
        renderer_vulkan_rtx_light_history_release(&light_history);
    }
    return 0;
}
