#include "renderer_vulkan_rtx_lighting.h"

#define AB3D2_RTX_PI 3.14159265358979323846f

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
