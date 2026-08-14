#include "renderer_vulkan_rtx_lighting.h"

#define AB3D2_RTX_PI 3.14159265358979323846f
#define AB3D2_RTX_Q2_BSP_RADIANCE_SCALE 0.001f

static float renderer_vulkan_rtx_clamp_unit(float value)
{
    if (value < 0.0f) return 0.0f;
    if (value > 1.0f) return 1.0f;
    return value;
}

float renderer_vulkan_rtx_world_secondary_irradiance(
    float source_light_level, int wall)
{
    const float shade_row_count = wall ? 32.0f : 31.0f;
    const float maximum_shade = shade_row_count - 1.0f;
    float shade = source_light_level - 300.0f;

    if (shade < 0.0f) shade = 0.0f;
    if (shade > maximum_shade) shade = maximum_shade;
    return 1.0f - shade / maximum_shade;
}

float renderer_vulkan_rtx_vector_secondary_irradiance(float source_light)
{
    return renderer_vulkan_rtx_clamp_unit(source_light);
}

float renderer_vulkan_rtx_authored_secondary_irradiance(
    float source_response, int wall_or_vector)
{
    const float source_intervals = wall_or_vector ? 31.0f : 30.0f;

    return renderer_vulkan_rtx_clamp_unit(source_response) *
        source_intervals * AB3D2_RTX_Q2_BSP_RADIANCE_SCALE;
}

float renderer_vulkan_rtx_secondary_history_alpha(
    float history_length, float source_irradiance_change)
{
    float base_alpha;
    float authored_change_alpha;

    if (history_length < 1.0f) history_length = 1.0f;
    base_alpha = 1.0f / history_length;
    if (base_alpha < 0.01f) base_alpha = 0.01f;
    /* A full wall shade-row change is 1/31 of the transported field. */
    authored_change_alpha = renderer_vulkan_rtx_clamp_unit(
        source_irradiance_change * 31.0f);
    return base_alpha > authored_change_alpha ?
        base_alpha : authored_change_alpha;
}

void renderer_vulkan_rtx_authored_emissive_radiance(
    const float emissive[3], float source_irradiance,
    float out_radiance[3])
{
    float source = renderer_vulkan_rtx_clamp_unit(source_irradiance);

    for (unsigned component = 0u; component < 3u; ++component) {
        out_radiance[component] = emissive[component] * source;
    }
}

void renderer_vulkan_rtx_secondary_surface_radiance(
    const float albedo[3], const float traced_irradiance[3],
    float source_response, int wall_or_vector, const float emissive[3],
    float out_radiance[3])
{
    float source = renderer_vulkan_rtx_clamp_unit(source_response);
    float source_irradiance =
        renderer_vulkan_rtx_authored_secondary_irradiance(
            source_response, wall_or_vector);
    float authored_emissive[3];

    renderer_vulkan_rtx_authored_emissive_radiance(
        emissive, source, authored_emissive);

    for (unsigned component = 0u; component < 3u; ++component) {
        out_radiance[component] = authored_emissive[component] +
            albedo[component] *
                (traced_irradiance[component] + source_irradiance) /
                    AB3D2_RTX_PI;
    }
}

void renderer_vulkan_rtx_compose_channels(
    const float albedo[3], const float direct_irradiance[3],
    const float indirect_irradiance[3], const float specular_radiance[3],
    float out_radiance[3])
{
    for (unsigned component = 0u; component < 3u; ++component) {
        out_radiance[component] =
            albedo[component] *
                (direct_irradiance[component] +
                 indirect_irradiance[component]) / AB3D2_RTX_PI +
            specular_radiance[component];
    }
}
