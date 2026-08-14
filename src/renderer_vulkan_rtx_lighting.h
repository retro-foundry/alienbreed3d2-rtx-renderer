#ifndef AB3D2_RENDERER_VULKAN_RTX_LIGHTING_H
#define AB3D2_RENDERER_VULKAN_RTX_LIGHTING_H

/* CPU oracle for the shader's final PBR channel composition. */
void renderer_vulkan_rtx_compose_channels(
    const float albedo[3], const float direct_irradiance[3],
    const float indirect_irradiance[3], const float specular_radiance[3],
    float out_radiance[3]);

#endif
