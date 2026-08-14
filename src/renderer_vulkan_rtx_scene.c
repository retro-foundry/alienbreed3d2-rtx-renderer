#include "renderer_vulkan_rtx_scene.h"

#include "renderer_vulkan_rtx_lighting.h"
#include "renderer_vulkan_rtx_materials.h"
#include "world_light_tessellation.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(sizeof(RendererVulkanRtxVertex) == 48u,
               "RTX shader SceneVertex stride must remain 48 bytes");
_Static_assert(offsetof(RendererVulkanRtxVertex,
                        previous_secondary_gouraud_irradiance) == 44u,
               "RTX previous Gouraud value must occupy previous_position.w");

static void renderer_vulkan_rtx_scene_set_error(char *error, size_t error_size,
                                                const char *message)
{
    if (error && error_size > 0u) {
        (void)snprintf(error, error_size, "%s", message);
    }
}

static void renderer_vulkan_rtx_scene_set_result_error(
    char *error, size_t error_size, const char *operation, VkResult result)
{
    if (error && error_size > 0u) {
        (void)snprintf(error, error_size, "%s failed with VkResult %d",
                       operation, (int)result);
    }
}

static uint64_t renderer_vulkan_rtx_scene_geometry_signature(
    const RendererVulkanRtxCpuScene *scene)
{
    uint64_t hash = UINT64_C(1469598103934665603);

    hash ^= scene->vertex_count;
    hash *= UINT64_C(1099511628211);
    for (uint32_t index = 0u; index < scene->vertex_count; ++index) {
        uint32_t position[3];

        memcpy(&position[0], &scene->vertices[index].position_x, sizeof(uint32_t));
        memcpy(&position[1], &scene->vertices[index].position_y, sizeof(uint32_t));
        memcpy(&position[2], &scene->vertices[index].position_z, sizeof(uint32_t));
        for (uint32_t component = 0u; component < 3u; ++component) {
            hash ^= position[component];
            hash *= UINT64_C(1099511628211);
        }
    }
    return hash;
}

static uint64_t renderer_vulkan_rtx_scene_shading_signature(
    const RendererVulkanRtxCpuScene *scene)
{
    const uint8_t *bytes = (const uint8_t *)scene->vertices;
    size_t byte_count = (size_t)scene->vertex_count * sizeof(*scene->vertices);
    uint64_t hash = UINT64_C(1469598103934665603);

    hash ^= scene->vertex_count;
    hash *= UINT64_C(1099511628211);
    for (size_t index = 0u; index < byte_count; ++index) {
        hash ^= bytes[index];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

void renderer_vulkan_rtx_cpu_scene_destroy(RendererVulkanRtxCpuScene *scene)
{
    if (!scene) {
        return;
    }
    free(scene->vertices);
    free(scene->vertex_identities);
    memset(scene, 0, sizeof(*scene));
}

int renderer_vulkan_rtx_cpu_scene_link_previous(
    RendererVulkanRtxCpuScene *current,
    const RendererVulkanRtxCpuScene *previous)
{
    int compatible = 1;

    if (!current || !previous || !current->vertices || !previous->vertices ||
        !current->vertex_identities || !previous->vertex_identities ||
        current->vertex_count != previous->vertex_count) {
        return 0;
    }
    for (uint32_t index = 0u; index < current->vertex_count; ++index) {
        if (current->vertex_identities[index] ==
            previous->vertex_identities[index]) {
            current->vertices[index].previous_position_x =
                previous->vertices[index].position_x;
            current->vertices[index].previous_position_y =
                previous->vertices[index].position_y;
            current->vertices[index].previous_position_z =
                previous->vertices[index].position_z;
            current->vertices[index].previous_secondary_gouraud_irradiance =
                previous->vertices[index].secondary_gouraud_irradiance;
        } else {
            compatible = 0;
        }
    }
    return compatible;
}

static int renderer_vulkan_rtx_flatten_world_filtered(
    const SceneFrame *frame, uint8_t tessellation_factor,
    int acceleration_class, RendererVulkanRtxCpuScene *out_scene,
    char *error, size_t error_size)
{
    RendererVulkanRtxCpuScene result = {0};
    size_t total_vertex_count = 0u;
    size_t output_index = 0u;
    int empty_scene = 0;

    if (!frame || !out_scene ||
        !world_light_tessellation_factor_valid(tessellation_factor)) {
        renderer_vulkan_rtx_scene_set_error(
            error, error_size, "Vulkan RTX world flattening input is invalid");
        return 0;
    }
    for (size_t command_index = 0u; command_index < frame->count; ++command_index) {
        const SceneCommand *command = &frame->commands[command_index];

        if (command->type == SCENE_COMMAND_GEOMETRY_INSTANCE) {
            const SceneMesh *mesh = &command->data.geometry_instance.mesh;

            if (acceleration_class >= 0 &&
                mesh->acceleration_class !=
                    (SceneAccelerationClass)acceleration_class) {
                continue;
            }

            if (!mesh->surfaces || mesh->surface_count == 0u) {
                renderer_vulkan_rtx_scene_set_error(
                    error, error_size, "Vulkan RTX scene contains an invalid world mesh");
                return 0;
            }
            for (uint32_t surface_index = 0u;
                 surface_index < mesh->surface_count; ++surface_index) {
                WorldLightTessellationMesh tessellated = {0};

                if (!world_light_tessellate(
                        &mesh->surfaces[surface_index].geometry,
                        tessellation_factor, &tessellated, error, error_size)) {
                    return 0;
                }
                if (tessellated.vertex_count % 3u != 0u ||
                    total_vertex_count > UINT32_MAX - tessellated.vertex_count) {
                    world_light_tessellation_mesh_release(&tessellated);
                    renderer_vulkan_rtx_scene_set_error(
                        error, error_size, "Vulkan RTX world triangle count is invalid");
                    return 0;
                }
                total_vertex_count += tessellated.vertex_count;
                world_light_tessellation_mesh_release(&tessellated);
            }
        }
    }
    if (total_vertex_count > SIZE_MAX / sizeof(*result.vertices) ||
        total_vertex_count > SIZE_MAX / sizeof(*result.vertex_identities)) {
        renderer_vulkan_rtx_scene_set_error(
            error, error_size, "Vulkan RTX scene vertex count is too large");
        return 0;
    }
    /* A source story transition deliberately omits world commands. Keep a
     * non-visible BLAS valid so the shared ray pipeline can draw its retained
     * UI without inventing or retaining gameplay geometry. */
    if (total_vertex_count == 0u) {
        total_vertex_count = 3u;
        empty_scene = 1;
    }
    result.vertices = malloc(total_vertex_count * sizeof(*result.vertices));
    result.vertex_identities = malloc(
        total_vertex_count * sizeof(*result.vertex_identities));
    if (!result.vertices || !result.vertex_identities) {
        renderer_vulkan_rtx_cpu_scene_destroy(&result);
        renderer_vulkan_rtx_scene_set_error(
            error, error_size, "Vulkan RTX world vertex allocation failed");
        return 0;
    }
    memset(result.vertices, 0,
           total_vertex_count * sizeof(*result.vertices));
    memset(result.vertex_identities, 0,
           total_vertex_count * sizeof(*result.vertex_identities));
    result.vertex_count = (uint32_t)total_vertex_count;
    if (empty_scene) {
        result.vertices[0].position_x = -1.0f;
        result.vertices[0].position_y = -100000.0f;
        result.vertices[0].position_z = -1.0f;
        result.vertices[1].position_x = 1.0f;
        result.vertices[1].position_y = -100000.0f;
        result.vertices[1].position_z = -1.0f;
        result.vertices[2].position_x = 0.0f;
        result.vertices[2].position_y = -100000.0f;
        result.vertices[2].position_z = 1.0f;
    }
    for (size_t command_index = 0u; command_index < frame->count; ++command_index) {
        const SceneCommand *command = &frame->commands[command_index];

        if (command->type == SCENE_COMMAND_GEOMETRY_INSTANCE) {
            const SceneMesh *mesh = &command->data.geometry_instance.mesh;

            if (acceleration_class >= 0 &&
                mesh->acceleration_class !=
                    (SceneAccelerationClass)acceleration_class) {
                continue;
            }

            for (uint32_t surface_index = 0u;
                 surface_index < mesh->surface_count; ++surface_index) {
                const SceneMeshSurface *surface = &mesh->surfaces[surface_index];
                const SceneGeometry *geometry = &surface->geometry;
                WorldLightTessellationMesh tessellated = {0};
                uint32_t material_layer;
                float texture_u_scale;
                float texture_v_scale;
                float texture_u_offset = 0.0f;

                if (!renderer_vulkan_rtx_material_layer(
                        &surface->material, geometry, &material_layer,
                        error, error_size) ||
                    !world_light_tessellate(geometry, tessellation_factor,
                                            &tessellated, error, error_size)) {
                    renderer_vulkan_rtx_cpu_scene_destroy(&result);
                    return 0;
                }
                if (geometry->primitive == SCENE_GEOMETRY_PRIMITIVE_WALL) {
                    size_t packed_size;
                    size_t full_width;

                    if (geometry->texture_window.v_period == 0u ||
                        surface->material.source_byte_count <= 2048u) {
                        world_light_tessellation_mesh_release(&tessellated);
                        renderer_vulkan_rtx_cpu_scene_destroy(&result);
                        renderer_vulkan_rtx_scene_set_error(
                            error, error_size,
                            "Vulkan RTX wall has no full material coordinate span");
                        return 0;
                    }
                    packed_size = surface->material.source_byte_count - 2048u;
                    full_width = packed_size /
                        ((size_t)geometry->texture_window.v_period * 2u) * 3u;
                    if (full_width == 0u) {
                        world_light_tessellation_mesh_release(&tessellated);
                        renderer_vulkan_rtx_cpu_scene_destroy(&result);
                        renderer_vulkan_rtx_scene_set_error(
                            error, error_size,
                            "Vulkan RTX wall material width is zero");
                        return 0;
                    }
                    texture_u_scale = 1.0f / (float)full_width;
                    texture_u_offset =
                        (float)geometry->texture_window.u_offset;
                    texture_v_scale =
                        1.0f / (float)geometry->texture_window.v_period;
                } else {
                    texture_u_scale = 1.0f / 64.0f;
                    texture_v_scale = 1.0f / 64.0f;
                }
                for (uint32_t vertex_index = 0u;
                     vertex_index < tessellated.vertex_count; ++vertex_index) {
                    const WorldLightTessellationVertex *source =
                        &tessellated.vertices[vertex_index];
                    RendererVulkanRtxVertex *destination =
                        &result.vertices[output_index++];

                    destination->position_x = source->position_x;
                    destination->position_y = -source->position_y / 128.0f;
                    destination->position_z = source->position_z;
                    destination->secondary_gouraud_irradiance =
                        renderer_vulkan_rtx_world_secondary_irradiance(
                            source->source_light_level,
                            geometry->primitive ==
                                SCENE_GEOMETRY_PRIMITIVE_WALL);
                    destination->texture_u =
                        (texture_u_offset + source->texture_u) * texture_u_scale;
                    destination->texture_v = source->texture_v * texture_v_scale;
                    destination->material_layer = material_layer;
                    destination->flags = (uint32_t)geometry->primitive |
                        (((uint32_t)geometry->source_zone_index + 1u) <<
                         RENDERER_VULKAN_RTX_VERTEX_ZONE_SHIFT);
                    destination->previous_position_x = destination->position_x;
                    destination->previous_position_y = destination->position_y;
                    destination->previous_position_z = destination->position_z;
                    destination->previous_secondary_gouraud_irradiance =
                        destination->secondary_gouraud_irradiance;
                    result.vertex_identities[output_index - 1u] =
                        (command->data.geometry_instance.mesh.acceleration_class ==
                             SCENE_ACCELERATION_CLASS_DYNAMIC ?
                             UINT32_C(0x40000000) : 0u) |
                        (command->data.geometry_instance.source_instance_id &
                         UINT32_C(0x3fffffff));
                }
                world_light_tessellation_mesh_release(&tessellated);
            }
        }
    }
    *out_scene = result;
    return 1;
}

int renderer_vulkan_rtx_flatten_world(const SceneFrame *frame,
                                      uint8_t tessellation_factor,
                                      RendererVulkanRtxCpuScene *out_scene,
                                      char *error, size_t error_size)
{
    return renderer_vulkan_rtx_flatten_world_filtered(
        frame, tessellation_factor, -1, out_scene, error, error_size);
}

static void renderer_vulkan_rtx_acceleration_structure_destroy(
    RendererVulkanContext *context,
    RendererVulkanRtxAccelerationStructure *acceleration_structure)
{
    if (!context || !acceleration_structure) {
        return;
    }
    if (acceleration_structure->handle != VK_NULL_HANDLE) {
        vkDestroyAccelerationStructureKHR(
            context->device, acceleration_structure->handle, NULL);
    }
    renderer_vulkan_buffer_destroy(context, &acceleration_structure->storage);
    memset(acceleration_structure, 0, sizeof(*acceleration_structure));
}

void renderer_vulkan_rtx_scene_destroy(RendererVulkanContext *context,
                                       RendererVulkanRtxScene *scene)
{
    if (!scene) {
        return;
    }
    if (context) {
        renderer_vulkan_rtx_acceleration_structure_destroy(
            context, &scene->top_level);
        renderer_vulkan_rtx_acceleration_structure_destroy(
            context, &scene->bottom_level[1]);
        renderer_vulkan_rtx_acceleration_structure_destroy(
            context, &scene->bottom_level[0]);
        renderer_vulkan_buffer_destroy(context, &scene->scratch);
        renderer_vulkan_buffer_destroy(context, &scene->instances);
        renderer_vulkan_buffer_destroy(context, &scene->vertices);
    }
    renderer_vulkan_rtx_cpu_scene_destroy(&scene->cpu);
    memset(scene, 0, sizeof(*scene));
}

static int renderer_vulkan_rtx_acceleration_structure_create(
    RendererVulkanContext *context, VkAccelerationStructureTypeKHR type,
    VkDeviceSize size,
    RendererVulkanRtxAccelerationStructure *out_acceleration_structure,
    char *error, size_t error_size)
{
    VkAccelerationStructureCreateInfoKHR create_info = {
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR
    };
    VkResult result;

    if (!renderer_vulkan_buffer_create(
            context, size,
            VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR |
                VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
            &out_acceleration_structure->storage, error, error_size)) {
        return 0;
    }
    create_info.type = type;
    create_info.size = size;
    create_info.buffer = out_acceleration_structure->storage.handle;
    result = vkCreateAccelerationStructureKHR(
        context->device, &create_info, NULL,
        &out_acceleration_structure->handle);
    if (result != VK_SUCCESS) {
        renderer_vulkan_rtx_scene_set_result_error(
            error, error_size, "vkCreateAccelerationStructureKHR", result);
        renderer_vulkan_rtx_acceleration_structure_destroy(
            context, out_acceleration_structure);
        return 0;
    }
    return 1;
}

int renderer_vulkan_rtx_scene_build(RendererVulkanContext *context,
                                    RendererVulkanRtxScene *scene,
                                    const SceneFrame *frame,
                                    const RendererVulkanRtxCpuScene *additional,
                                    uint8_t tessellation_factor,
                                    char *error, size_t error_size)
{
    enum { STATIC_PART = 0, DYNAMIC_PART = 1, PART_COUNT = 2 };
    RendererVulkanRtxCpuScene parts[PART_COUNT] = {0};
    RendererVulkanRtxCpuScene next_cpu = {0};
    RendererVulkanRtxCpuScene signature_views[PART_COUNT] = {0};
    VkAccelerationStructureGeometryTrianglesDataKHR triangles[PART_COUNT] = {0};
    VkAccelerationStructureGeometryKHR geometries[PART_COUNT] = {0};
    VkAccelerationStructureBuildGeometryInfoKHR builds[PART_COUNT] = {0};
    VkAccelerationStructureBuildSizesInfoKHR sizes[PART_COUNT] = {0};
    VkAccelerationStructureBuildRangeInfoKHR ranges[PART_COUNT] = {0};
    VkAccelerationStructureInstanceKHR vk_instances[PART_COUNT] = {0};
    VkAccelerationStructureGeometryInstancesDataKHR instance_data = {
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR
    };
    VkAccelerationStructureGeometryKHR top_geometry = {
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR
    };
    VkAccelerationStructureBuildGeometryInfoKHR top_build = {
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR
    };
    VkAccelerationStructureBuildSizesInfoKHR top_size = {
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR
    };
    VkAccelerationStructureBuildRangeInfoKHR top_range = {0};
    VkMemoryBarrier memory_barrier = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    uint64_t geometry_signatures[PART_COUNT];
    uint64_t shading_signature;
    uint32_t part_offsets[PART_COUNT];
    uint32_t total_vertex_count;
    VkDeviceSize scratch_size = 0u;
    int reuse;
    int temporal_compatible = 0;

    if (!context || !scene || !frame) {
        renderer_vulkan_rtx_scene_set_error(
            error, error_size, "Vulkan RTX scene build input is invalid");
        return 0;
    }
    if (!renderer_vulkan_rtx_flatten_world_filtered(
            frame, tessellation_factor, SCENE_ACCELERATION_CLASS_STATIC,
            &parts[STATIC_PART], error, error_size) ||
        !renderer_vulkan_rtx_flatten_world_filtered(
            frame, tessellation_factor, SCENE_ACCELERATION_CLASS_DYNAMIC,
            &parts[DYNAMIC_PART], error, error_size)) {
        goto fail_parts;
    }
    if (additional && additional->vertex_count != 0u) {
        RendererVulkanRtxVertex *grown;
        uint32_t *grown_identities;
        uint32_t old_count = parts[DYNAMIC_PART].vertex_count;

        if (!additional->vertices || !additional->vertex_identities ||
            additional->vertex_count % 3u != 0u ||
            old_count > UINT32_MAX - additional->vertex_count ||
            (size_t)(old_count + additional->vertex_count) >
                SIZE_MAX / sizeof(*grown) ||
            (size_t)(old_count + additional->vertex_count) >
                SIZE_MAX / sizeof(*grown_identities)) {
            renderer_vulkan_rtx_scene_set_error(
                error, error_size,
                "Vulkan RTX additional scene geometry is invalid");
            goto fail_parts;
        }
        grown = realloc(
            parts[DYNAMIC_PART].vertices,
            (size_t)(old_count + additional->vertex_count) * sizeof(*grown));
        if (!grown) {
            renderer_vulkan_rtx_scene_set_error(
                error, error_size,
                "Vulkan RTX additional scene allocation failed");
            goto fail_parts;
        }
        parts[DYNAMIC_PART].vertices = grown;
        grown_identities = realloc(
            parts[DYNAMIC_PART].vertex_identities,
            (size_t)(old_count + additional->vertex_count) *
                sizeof(*grown_identities));
        if (!grown_identities) {
            renderer_vulkan_rtx_scene_set_error(
                error, error_size,
                "Vulkan RTX additional identity allocation failed");
            goto fail_parts;
        }
        parts[DYNAMIC_PART].vertex_identities = grown_identities;
        memcpy(parts[DYNAMIC_PART].vertices + old_count, additional->vertices,
               (size_t)additional->vertex_count * sizeof(*grown));
        memcpy(parts[DYNAMIC_PART].vertex_identities + old_count,
               additional->vertex_identities,
               (size_t)additional->vertex_count * sizeof(*grown_identities));
        parts[DYNAMIC_PART].vertex_count =
            old_count + additional->vertex_count;
    }
    if (parts[STATIC_PART].vertex_count >
        UINT32_MAX - parts[DYNAMIC_PART].vertex_count) {
        renderer_vulkan_rtx_scene_set_error(
            error, error_size, "Vulkan RTX split scene is too large");
        goto fail_parts;
    }
    total_vertex_count = parts[STATIC_PART].vertex_count +
        parts[DYNAMIC_PART].vertex_count;
    next_cpu.vertices = malloc(
        (size_t)total_vertex_count * sizeof(*next_cpu.vertices));
    next_cpu.vertex_identities = malloc(
        (size_t)total_vertex_count * sizeof(*next_cpu.vertex_identities));
    if (!next_cpu.vertices || !next_cpu.vertex_identities) {
        renderer_vulkan_rtx_cpu_scene_destroy(&next_cpu);
        renderer_vulkan_rtx_scene_set_error(
            error, error_size, "Vulkan RTX split-scene allocation failed");
        goto fail_parts;
    }
    next_cpu.vertex_count = total_vertex_count;
    part_offsets[STATIC_PART] = 0u;
    part_offsets[DYNAMIC_PART] = parts[STATIC_PART].vertex_count;
    memcpy(next_cpu.vertices, parts[STATIC_PART].vertices,
           (size_t)parts[STATIC_PART].vertex_count *
               sizeof(*next_cpu.vertices));
    memcpy(next_cpu.vertices + part_offsets[DYNAMIC_PART],
           parts[DYNAMIC_PART].vertices,
           (size_t)parts[DYNAMIC_PART].vertex_count *
               sizeof(*next_cpu.vertices));
    memcpy(next_cpu.vertex_identities, parts[STATIC_PART].vertex_identities,
           (size_t)parts[STATIC_PART].vertex_count *
               sizeof(*next_cpu.vertex_identities));
    memcpy(next_cpu.vertex_identities + part_offsets[DYNAMIC_PART],
           parts[DYNAMIC_PART].vertex_identities,
           (size_t)parts[DYNAMIC_PART].vertex_count *
               sizeof(*next_cpu.vertex_identities));
    renderer_vulkan_rtx_cpu_scene_destroy(&parts[DYNAMIC_PART]);
    renderer_vulkan_rtx_cpu_scene_destroy(&parts[STATIC_PART]);

    if (scene->cpu.vertices &&
        scene->cpu.vertex_count == next_cpu.vertex_count &&
        scene->static_vertex_count == part_offsets[DYNAMIC_PART]) {
        temporal_compatible = renderer_vulkan_rtx_cpu_scene_link_previous(
            &next_cpu, &scene->cpu);
    }
    signature_views[STATIC_PART].vertices = next_cpu.vertices;
    signature_views[STATIC_PART].vertex_count =
        part_offsets[DYNAMIC_PART];
    signature_views[DYNAMIC_PART].vertices =
        next_cpu.vertices + part_offsets[DYNAMIC_PART];
    signature_views[DYNAMIC_PART].vertex_count =
        next_cpu.vertex_count - part_offsets[DYNAMIC_PART];
    for (uint32_t part = 0u; part < PART_COUNT; ++part) {
        geometry_signatures[part] =
            renderer_vulkan_rtx_scene_geometry_signature(
                &signature_views[part]);
    }
    shading_signature =
        renderer_vulkan_rtx_scene_shading_signature(&next_cpu);
    reuse = scene->bottom_level[STATIC_PART].handle != VK_NULL_HANDLE &&
        scene->bottom_level[DYNAMIC_PART].handle != VK_NULL_HANDLE &&
        scene->top_level.handle != VK_NULL_HANDLE &&
        scene->vertices.size ==
            (VkDeviceSize)next_cpu.vertex_count * sizeof(*next_cpu.vertices) &&
        scene->static_vertex_count == part_offsets[DYNAMIC_PART];

    if (reuse) {
        int update_any = 0;

        if (!renderer_vulkan_buffer_write(
                context, &scene->vertices, next_cpu.vertices,
                (size_t)next_cpu.vertex_count * sizeof(*next_cpu.vertices),
                error, error_size)) {
            goto fail_next;
        }
        for (uint32_t part = 0u; part < PART_COUNT; ++part) {
            uint32_t offset = part_offsets[part];

            triangles[part].sType =
                VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
            triangles[part].vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
            triangles[part].vertexData.deviceAddress =
                scene->vertices.address +
                (VkDeviceSize)offset * sizeof(*next_cpu.vertices);
            triangles[part].vertexStride = sizeof(RendererVulkanRtxVertex);
            triangles[part].maxVertex =
                signature_views[part].vertex_count - 1u;
            triangles[part].indexType = VK_INDEX_TYPE_NONE_KHR;
            geometries[part].sType =
                VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
            geometries[part].geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
            geometries[part].flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
            geometries[part].geometry.triangles = triangles[part];
            builds[part].sType =
                VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
            builds[part].type =
                VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
            builds[part].flags =
                VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR |
                VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
            builds[part].mode =
                VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR;
            builds[part].srcAccelerationStructure =
                scene->bottom_level[part].handle;
            builds[part].dstAccelerationStructure =
                scene->bottom_level[part].handle;
            builds[part].geometryCount = 1u;
            builds[part].pGeometries = &geometries[part];
            builds[part].scratchData.deviceAddress = scene->scratch.address;
            ranges[part].primitiveCount =
                signature_views[part].vertex_count / 3u;
            update_any |= scene->geometry_signature[part] !=
                geometry_signatures[part];
        }
        if (update_any) {
            if (!renderer_vulkan_begin_build_commands(
                    context, error, error_size)) {
                goto fail_next;
            }
            for (uint32_t part = 0u; part < PART_COUNT; ++part) {
                const VkAccelerationStructureBuildRangeInfoKHR *range_pointer =
                    &ranges[part];

                if (scene->geometry_signature[part] ==
                    geometry_signatures[part]) {
                    continue;
                }
                vkCmdBuildAccelerationStructuresKHR(
                    context->build_command_buffer, 1u, &builds[part],
                    &range_pointer);
                memory_barrier.srcAccessMask =
                    VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
                memory_barrier.dstAccessMask =
                    VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
                vkCmdPipelineBarrier(
                    context->build_command_buffer,
                    VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                    VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                    0u, 1u, &memory_barrier, 0u, NULL, 0u, NULL);
            }
            /* Refitting a bottom-level structure moves its bounds, and the
             * top level caches the bounds of everything it references from
             * when it was built. Vulkan therefore requires the top level to
             * be rebuilt or updated whenever a structure below it is.
             * Leaving it stale let rays miss geometry that had moved outside
             * the cached bounds: a door that slid shut kept the bounds it had
             * when open, so shadow rays passed straight through it and its
             * room stayed lit, and primary rays missed it too. The top level
             * is built without ALLOW_UPDATE so it cannot be refitted, but it
             * holds only the two part instances, which makes a rebuild
             * cheap. The barrier also orders the shared scratch buffer
             * between the bottom-level builds above and this one. */
            memory_barrier.srcAccessMask =
                VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
            memory_barrier.dstAccessMask =
                VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR |
                VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
            vkCmdPipelineBarrier(
                context->build_command_buffer,
                VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                0u, 1u, &memory_barrier, 0u, NULL, 0u, NULL);
            instance_data.arrayOfPointers = VK_FALSE;
            instance_data.data.deviceAddress = scene->instances.address;
            top_geometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
            top_geometry.geometry.instances = instance_data;
            top_build.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
            top_build.flags =
                VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
            top_build.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
            top_build.geometryCount = 1u;
            top_build.pGeometries = &top_geometry;
            top_build.dstAccelerationStructure = scene->top_level.handle;
            top_build.scratchData.deviceAddress = scene->scratch.address;
            top_range.primitiveCount = PART_COUNT;
            {
                const VkAccelerationStructureBuildRangeInfoKHR
                    *top_range_pointer = &top_range;

                vkCmdBuildAccelerationStructuresKHR(
                    context->build_command_buffer, 1u, &top_build,
                    &top_range_pointer);
            }
            if (!renderer_vulkan_submit_build_commands(
                    context, error, error_size)) {
                goto fail_next;
            }
        }
        renderer_vulkan_rtx_cpu_scene_destroy(&scene->cpu);
        scene->cpu = next_cpu;
        scene->geometry_signature[STATIC_PART] =
            geometry_signatures[STATIC_PART];
        scene->geometry_signature[DYNAMIC_PART] =
            geometry_signatures[DYNAMIC_PART];
        scene->shading_signature = shading_signature;
        scene->temporal_history_compatible =
            temporal_compatible ? UINT8_MAX : 0u;
        return 1;
    }

    renderer_vulkan_rtx_scene_destroy(context, scene);
    scene->cpu = next_cpu;
    scene->static_vertex_count = part_offsets[DYNAMIC_PART];
    scene->geometry_signature[STATIC_PART] =
        geometry_signatures[STATIC_PART];
    scene->geometry_signature[DYNAMIC_PART] =
        geometry_signatures[DYNAMIC_PART];
    scene->shading_signature = shading_signature;
    scene->temporal_history_compatible = 0u;
    if (!renderer_vulkan_buffer_create(
            context,
            (VkDeviceSize)scene->cpu.vertex_count * sizeof(*scene->cpu.vertices),
            VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
                VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            &scene->vertices, error, error_size) ||
        !renderer_vulkan_buffer_write(
            context, &scene->vertices, scene->cpu.vertices,
            (size_t)scene->cpu.vertex_count * sizeof(*scene->cpu.vertices),
            error, error_size)) {
        renderer_vulkan_rtx_scene_destroy(context, scene);
        return 0;
    }
    for (uint32_t part = 0u; part < PART_COUNT; ++part) {
        uint32_t offset = part == STATIC_PART ? 0u :
            scene->static_vertex_count;

        signature_views[part].vertices = scene->cpu.vertices + offset;
        signature_views[part].vertex_count = part == STATIC_PART ?
            scene->static_vertex_count :
            scene->cpu.vertex_count - scene->static_vertex_count;
        triangles[part].sType =
            VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
        triangles[part].vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
        triangles[part].vertexData.deviceAddress =
            scene->vertices.address +
            (VkDeviceSize)offset * sizeof(*scene->cpu.vertices);
        triangles[part].vertexStride = sizeof(RendererVulkanRtxVertex);
        triangles[part].maxVertex =
            signature_views[part].vertex_count - 1u;
        triangles[part].indexType = VK_INDEX_TYPE_NONE_KHR;
        geometries[part].sType =
            VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
        geometries[part].geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
        geometries[part].flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
        geometries[part].geometry.triangles = triangles[part];
        builds[part].sType =
            VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
        builds[part].type =
            VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
        builds[part].flags =
            VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR |
            VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
        builds[part].mode =
            VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
        builds[part].geometryCount = 1u;
        builds[part].pGeometries = &geometries[part];
        ranges[part].primitiveCount =
            signature_views[part].vertex_count / 3u;
        sizes[part].sType =
            VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
        vkGetAccelerationStructureBuildSizesKHR(
            context->device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
            &builds[part], &ranges[part].primitiveCount, &sizes[part]);
        if (!renderer_vulkan_rtx_acceleration_structure_create(
                context, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
                sizes[part].accelerationStructureSize,
                &scene->bottom_level[part], error, error_size)) {
            renderer_vulkan_rtx_scene_destroy(context, scene);
            return 0;
        }
        if (sizes[part].buildScratchSize > scratch_size) {
            scratch_size = sizes[part].buildScratchSize;
        }
        if (sizes[part].updateScratchSize > scratch_size) {
            scratch_size = sizes[part].updateScratchSize;
        }
    }
    {
        VkTransformMatrixKHR identity = {{
            {1.0f, 0.0f, 0.0f, 0.0f},
            {0.0f, 1.0f, 0.0f, 0.0f},
            {0.0f, 0.0f, 1.0f, 0.0f}
        }};

        for (uint32_t part = 0u; part < PART_COUNT; ++part) {
            VkAccelerationStructureDeviceAddressInfoKHR address_info = {
                VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR
            };

            address_info.accelerationStructure =
                scene->bottom_level[part].handle;
            vk_instances[part].transform = identity;
            vk_instances[part].instanceCustomIndex =
                part == STATIC_PART ? 0u : scene->static_vertex_count;
            vk_instances[part].mask = 0xffu;
            vk_instances[part].instanceShaderBindingTableRecordOffset = 0u;
            vk_instances[part].flags =
                VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
            vk_instances[part].accelerationStructureReference =
                vkGetAccelerationStructureDeviceAddressKHR(
                    context->device, &address_info);
            if (vk_instances[part].accelerationStructureReference == 0u) {
                renderer_vulkan_rtx_scene_set_error(
                    error, error_size, "Vulkan RTX BLAS has no device address");
                renderer_vulkan_rtx_scene_destroy(context, scene);
                return 0;
            }
        }
    }
    if (!renderer_vulkan_buffer_create(
            context, sizeof(vk_instances),
            VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
                VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            &scene->instances, error, error_size) ||
        !renderer_vulkan_buffer_write(
            context, &scene->instances, vk_instances, sizeof(vk_instances),
            error, error_size)) {
        renderer_vulkan_rtx_scene_destroy(context, scene);
        return 0;
    }
    instance_data.arrayOfPointers = VK_FALSE;
    instance_data.data.deviceAddress = scene->instances.address;
    top_geometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    top_geometry.geometry.instances = instance_data;
    top_build.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
    top_build.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
    top_build.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    top_build.geometryCount = 1u;
    top_build.pGeometries = &top_geometry;
    top_range.primitiveCount = PART_COUNT;
    vkGetAccelerationStructureBuildSizesKHR(
        context->device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
        &top_build, &top_range.primitiveCount, &top_size);
    if (!renderer_vulkan_rtx_acceleration_structure_create(
            context, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR,
            top_size.accelerationStructureSize, &scene->top_level,
            error, error_size)) {
        renderer_vulkan_rtx_scene_destroy(context, scene);
        return 0;
    }
    if (top_size.buildScratchSize > scratch_size) {
        scratch_size = top_size.buildScratchSize;
    }
    if (!renderer_vulkan_buffer_create(
            context, scratch_size,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
            &scene->scratch, error, error_size) ||
        !renderer_vulkan_begin_build_commands(context, error, error_size)) {
        renderer_vulkan_rtx_scene_destroy(context, scene);
        return 0;
    }
    for (uint32_t part = 0u; part < PART_COUNT; ++part) {
        const VkAccelerationStructureBuildRangeInfoKHR *range_pointer =
            &ranges[part];

        builds[part].dstAccelerationStructure =
            scene->bottom_level[part].handle;
        builds[part].scratchData.deviceAddress = scene->scratch.address;
        vkCmdBuildAccelerationStructuresKHR(
            context->build_command_buffer, 1u, &builds[part],
            &range_pointer);
        memory_barrier.srcAccessMask =
            VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
        memory_barrier.dstAccessMask =
            VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
        vkCmdPipelineBarrier(
            context->build_command_buffer,
            VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
            VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
            0u, 1u, &memory_barrier, 0u, NULL, 0u, NULL);
    }
    {
        const VkAccelerationStructureBuildRangeInfoKHR *top_range_pointer =
            &top_range;

        top_build.dstAccelerationStructure = scene->top_level.handle;
        top_build.scratchData.deviceAddress = scene->scratch.address;
        vkCmdBuildAccelerationStructuresKHR(
            context->build_command_buffer, 1u, &top_build,
            &top_range_pointer);
    }
    if (!renderer_vulkan_submit_build_commands(context, error, error_size)) {
        renderer_vulkan_rtx_scene_destroy(context, scene);
        return 0;
    }
    return 1;

fail_next:
    renderer_vulkan_rtx_cpu_scene_destroy(&next_cpu);
    return 0;

fail_parts:
    renderer_vulkan_rtx_cpu_scene_destroy(&parts[DYNAMIC_PART]);
    renderer_vulkan_rtx_cpu_scene_destroy(&parts[STATIC_PART]);
    return 0;
}
