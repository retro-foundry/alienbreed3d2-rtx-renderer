#define SDL_MAIN_HANDLED
#include <SDL.h>

#include <stdio.h>

#include "renderer_vulkan_rtx_context.h"

int main(void)
{
    RendererVulkanContext context;
    char error[256] = {0};

    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL video initialization failed: %s\n", SDL_GetError());
        return 1;
    }
    if (!renderer_vulkan_context_create(&context, 640, 360,
                                        "AB3D2 Vulkan RTX context smoke",
                                        0, 1, error, sizeof(error))) {
        fprintf(stderr, "Vulkan RTX context creation failed: %s\n", error);
        SDL_Quit();
        return 1;
    }
    if (context.swapchain == VK_NULL_HANDLE ||
        context.trace_output.handle == VK_NULL_HANDLE ||
        context.swapchain_extent.width == 0u ||
        context.swapchain_extent.height == 0u) {
        fprintf(stderr, "Vulkan RTX context is incomplete after creation\n");
        renderer_vulkan_context_destroy(&context);
        SDL_Quit();
        return 1;
    }
    printf("Vulkan RTX context: %ux%u, %u swapchain images\n",
           context.swapchain_extent.width, context.swapchain_extent.height,
           context.swapchain_image_count);
    renderer_vulkan_context_destroy(&context);
    SDL_Quit();
    return 0;
}
