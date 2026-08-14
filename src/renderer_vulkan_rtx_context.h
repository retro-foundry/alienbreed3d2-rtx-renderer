#ifndef AB3D2_RENDERER_VULKAN_RTX_CONTEXT_H
#define AB3D2_RENDERER_VULKAN_RTX_CONTEXT_H

#include <stddef.h>
#include <stdint.h>

#include <SDL.h>
#include <volk.h>

typedef struct {
    VkBuffer handle;
    VkDeviceMemory memory;
    VkDeviceAddress address;
    VkDeviceSize size;
} RendererVulkanBuffer;

typedef struct {
    VkImage handle;
    VkDeviceMemory memory;
    VkImageView view;
    VkFormat format;
    VkExtent2D extent;
    VkImageLayout layout;
    uint32_t layer_count;
    uint32_t mip_count;
} RendererVulkanImage;

typedef struct {
    SDL_Window *window;
    VkInstance instance;
    VkSurfaceKHR surface;
    VkPhysicalDevice physical_device;
    VkDevice device;
    VkQueue queue;
    uint32_t queue_family;
    VkPhysicalDeviceMemoryProperties memory_properties;
    VkPhysicalDeviceRayTracingPipelinePropertiesKHR ray_pipeline_properties;
    float max_sampler_anisotropy;
    VkSwapchainKHR swapchain;
    VkFormat swapchain_format;
    VkExtent2D swapchain_extent;
    VkImage *swapchain_images;
    uint32_t swapchain_image_count;
    VkCommandPool command_pool;
    VkCommandBuffer build_command_buffer;
    VkCommandBuffer frame_command_buffer;
    VkSemaphore image_available;
    VkSemaphore rendering_finished;
    VkFence frame_fence;
    RendererVulkanImage trace_output;
    uint8_t vulkan_library_loaded;
} RendererVulkanContext;

int renderer_vulkan_context_create(RendererVulkanContext *context,
                                   int window_width, int window_height,
                                   const char *window_title,
                                   int desktop_window, int hidden_window,
                                   char *error, size_t error_size);
void renderer_vulkan_context_destroy(RendererVulkanContext *context);

int renderer_vulkan_context_recreate_swapchain(RendererVulkanContext *context,
                                               char *error, size_t error_size);

int renderer_vulkan_buffer_create(RendererVulkanContext *context,
                                  VkDeviceSize size, VkBufferUsageFlags usage,
                                  VkMemoryPropertyFlags memory_properties,
                                  RendererVulkanBuffer *out_buffer,
                                  char *error, size_t error_size);
void renderer_vulkan_buffer_destroy(RendererVulkanContext *context,
                                    RendererVulkanBuffer *buffer);
int renderer_vulkan_buffer_write(RendererVulkanContext *context,
                                 RendererVulkanBuffer *buffer,
                                 const void *bytes, size_t byte_count,
                                 char *error, size_t error_size);

int renderer_vulkan_image_create(RendererVulkanContext *context,
                                 uint32_t width, uint32_t height,
                                 uint32_t layer_count, VkFormat format,
                                 VkImageUsageFlags usage,
                                 VkImageViewType view_type,
                                 RendererVulkanImage *out_image,
                                 char *error, size_t error_size);
int renderer_vulkan_image_create_mipped(RendererVulkanContext *context,
                                        uint32_t width, uint32_t height,
                                        uint32_t layer_count,
                                        uint32_t mip_count, VkFormat format,
                                        VkImageUsageFlags usage,
                                        VkImageViewType view_type,
                                        RendererVulkanImage *out_image,
                                        char *error, size_t error_size);
void renderer_vulkan_image_destroy(RendererVulkanContext *context,
                                   RendererVulkanImage *image);

int renderer_vulkan_begin_build_commands(RendererVulkanContext *context,
                                         char *error, size_t error_size);
int renderer_vulkan_submit_build_commands(RendererVulkanContext *context,
                                          char *error, size_t error_size);

#endif
