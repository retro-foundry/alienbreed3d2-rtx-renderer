#ifndef AB3D2_RENDERER_VULKAN_RTX_LIGHTING_H
#define AB3D2_RENDERER_VULKAN_RTX_LIGHTING_H

/*
 * Camera-independent Amiga palette-row response carried to secondary hits.
 * Walls use 32 shade rows; Gouraud floors and ceilings use 31.
 */
float renderer_vulkan_rtx_world_secondary_irradiance(
    float source_light_level, int wall);

/* Vector-model compilation has already converted its source shade row to 0..1. */
float renderer_vulkan_rtx_vector_secondary_irradiance(float source_light);

/* Temporal current-frame weight for an authored-light change. */
float renderer_vulkan_rtx_secondary_history_alpha(
    float history_length, float source_irradiance_change);

/* CPU oracle for primary.rchit's authored emissive response. */
void renderer_vulkan_rtx_authored_emissive_radiance(
    const float emissive[3], float source_irradiance,
    float out_radiance[3]);

/* CPU oracle for indirect.rgen's secondary-hit surface response. */
void renderer_vulkan_rtx_secondary_surface_radiance(
    const float albedo[3], const float traced_irradiance[3],
    float source_irradiance, const float emissive[3],
    float out_radiance[3]);

/* CPU oracle for the shader's final PBR channel composition. */
void renderer_vulkan_rtx_compose_channels(
    const float albedo[3], const float direct_irradiance[3],
    const float indirect_irradiance[3], const float specular_radiance[3],
    float out_radiance[3]);

#endif
