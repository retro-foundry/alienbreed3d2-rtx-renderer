#define SDL_MAIN_HANDLED
#include <vulkan/vulkan_core.h>
#include <SDL.h>

#include <stdio.h>

#include "renderer_vulkan_rtx_probe.h"

int main(void)
{
    RendererVulkanRtxCapabilities capabilities;
    char error[256] = {0};

    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL video initialization failed: %s\n", SDL_GetError());
        return 1;
    }
    if (!renderer_vulkan_rtx_probe(&capabilities, error, sizeof(error))) {
        fprintf(stderr, "Vulkan RTX capability probe failed: %s\n", error);
        SDL_Quit();
        return 1;
    }
    printf("Vulkan RTX device: %s (vendor=%04x device=%04x api=%u.%u.%u queue=%u)\n",
           capabilities.device_name, capabilities.vendor_id, capabilities.device_id,
           VK_API_VERSION_MAJOR(capabilities.api_version),
           VK_API_VERSION_MINOR(capabilities.api_version),
           VK_API_VERSION_PATCH(capabilities.api_version),
           capabilities.graphics_queue_family);
    SDL_Quit();
    return 0;
}
