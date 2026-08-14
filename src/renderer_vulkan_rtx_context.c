#include "renderer_vulkan_rtx_context.h"

#include <SDL_vulkan.h>

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *renderer_vulkan_required_device_extensions[] = {
    VK_KHR_SWAPCHAIN_EXTENSION_NAME,
    VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
    VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME,
    VK_KHR_PIPELINE_LIBRARY_EXTENSION_NAME,
    VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME
};

static void renderer_vulkan_set_error(char *error, size_t error_size,
                                      const char *message)
{
    if (error && error_size > 0u) {
        (void)snprintf(error, error_size, "%s", message);
    }
}

static void renderer_vulkan_set_result_error(char *error, size_t error_size,
                                             const char *operation, VkResult result)
{
    if (error && error_size > 0u) {
        (void)snprintf(error, error_size, "%s failed with VkResult %d",
                       operation, (int)result);
    }
}

static int renderer_vulkan_has_extension(const VkExtensionProperties *extensions,
                                         uint32_t extension_count,
                                         const char *name)
{
    for (uint32_t index = 0u; index < extension_count; ++index) {
        if (strcmp(extensions[index].extensionName, name) == 0) {
            return 1;
        }
    }
    return 0;
}

static uint32_t renderer_vulkan_find_memory_type(
    const RendererVulkanContext *context, uint32_t type_bits,
    VkMemoryPropertyFlags required_properties)
{
    for (uint32_t index = 0u;
         index < context->memory_properties.memoryTypeCount; ++index) {
        if ((type_bits & (1u << index)) != 0u &&
            (context->memory_properties.memoryTypes[index].propertyFlags &
             required_properties) == required_properties) {
            return index;
        }
    }
    return UINT32_MAX;
}

int renderer_vulkan_buffer_create(RendererVulkanContext *context,
                                  VkDeviceSize size, VkBufferUsageFlags usage,
                                  VkMemoryPropertyFlags memory_properties,
                                  RendererVulkanBuffer *out_buffer,
                                  char *error, size_t error_size)
{
    VkBufferCreateInfo buffer_info = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    VkMemoryAllocateFlagsInfo allocation_flags = {
        VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO
    };
    VkMemoryAllocateInfo allocation_info = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    VkMemoryRequirements requirements;
    VkBufferDeviceAddressInfo address_info = {
        VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO
    };
    uint32_t memory_type;
    VkResult result;

    if (!context || !context->device || !out_buffer || size == 0u) {
        renderer_vulkan_set_error(error, error_size,
                                  "Vulkan buffer creation input is invalid");
        return 0;
    }
    memset(out_buffer, 0, sizeof(*out_buffer));
    buffer_info.size = size;
    buffer_info.usage = usage;
    buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    result = vkCreateBuffer(context->device, &buffer_info, NULL, &out_buffer->handle);
    if (result != VK_SUCCESS) {
        renderer_vulkan_set_result_error(error, error_size, "vkCreateBuffer", result);
        return 0;
    }
    vkGetBufferMemoryRequirements(context->device, out_buffer->handle, &requirements);
    memory_type = renderer_vulkan_find_memory_type(
        context, requirements.memoryTypeBits, memory_properties);
    if (memory_type == UINT32_MAX) {
        renderer_vulkan_set_error(error, error_size,
                                  "no Vulkan memory type satisfies the buffer requirements");
        renderer_vulkan_buffer_destroy(context, out_buffer);
        return 0;
    }
    allocation_info.allocationSize = requirements.size;
    allocation_info.memoryTypeIndex = memory_type;
    if ((usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) != 0u) {
        allocation_flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
        allocation_info.pNext = &allocation_flags;
    }
    result = vkAllocateMemory(context->device, &allocation_info, NULL, &out_buffer->memory);
    if (result != VK_SUCCESS) {
        renderer_vulkan_set_result_error(error, error_size, "vkAllocateMemory(buffer)", result);
        renderer_vulkan_buffer_destroy(context, out_buffer);
        return 0;
    }
    result = vkBindBufferMemory(context->device, out_buffer->handle,
                                out_buffer->memory, 0u);
    if (result != VK_SUCCESS) {
        renderer_vulkan_set_result_error(error, error_size, "vkBindBufferMemory", result);
        renderer_vulkan_buffer_destroy(context, out_buffer);
        return 0;
    }
    out_buffer->size = size;
    if ((usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) != 0u) {
        address_info.buffer = out_buffer->handle;
        out_buffer->address = vkGetBufferDeviceAddress(context->device, &address_info);
        if (out_buffer->address == 0u) {
            renderer_vulkan_set_error(error, error_size,
                                      "Vulkan buffer has no device address");
            renderer_vulkan_buffer_destroy(context, out_buffer);
            return 0;
        }
    }
    return 1;
}

void renderer_vulkan_buffer_destroy(RendererVulkanContext *context,
                                    RendererVulkanBuffer *buffer)
{
    if (!context || !buffer) {
        return;
    }
    if (buffer->handle != VK_NULL_HANDLE && context->device != VK_NULL_HANDLE) {
        vkDestroyBuffer(context->device, buffer->handle, NULL);
    }
    if (buffer->memory != VK_NULL_HANDLE && context->device != VK_NULL_HANDLE) {
        vkFreeMemory(context->device, buffer->memory, NULL);
    }
    memset(buffer, 0, sizeof(*buffer));
}

int renderer_vulkan_buffer_write(RendererVulkanContext *context,
                                 RendererVulkanBuffer *buffer,
                                 const void *bytes, size_t byte_count,
                                 char *error, size_t error_size)
{
    void *mapped = NULL;
    VkResult result;

    if (!context || !buffer || !bytes || byte_count == 0u ||
        byte_count > buffer->size) {
        renderer_vulkan_set_error(error, error_size,
                                  "Vulkan buffer upload input is invalid");
        return 0;
    }
    result = vkMapMemory(context->device, buffer->memory, 0u,
                         (VkDeviceSize)byte_count, 0u, &mapped);
    if (result != VK_SUCCESS || !mapped) {
        renderer_vulkan_set_result_error(error, error_size, "vkMapMemory", result);
        return 0;
    }
    memcpy(mapped, bytes, byte_count);
    vkUnmapMemory(context->device, buffer->memory);
    return 1;
}

void renderer_vulkan_image_destroy(RendererVulkanContext *context,
                                   RendererVulkanImage *image)
{
    if (!context || !image) {
        return;
    }
    if (image->view != VK_NULL_HANDLE && context->device != VK_NULL_HANDLE) {
        vkDestroyImageView(context->device, image->view, NULL);
    }
    if (image->handle != VK_NULL_HANDLE && context->device != VK_NULL_HANDLE) {
        vkDestroyImage(context->device, image->handle, NULL);
    }
    if (image->memory != VK_NULL_HANDLE && context->device != VK_NULL_HANDLE) {
        vkFreeMemory(context->device, image->memory, NULL);
    }
    memset(image, 0, sizeof(*image));
}

int renderer_vulkan_image_create_mipped(RendererVulkanContext *context,
                                        uint32_t width, uint32_t height,
                                        uint32_t layer_count,
                                        uint32_t mip_count, VkFormat format,
                                        VkImageUsageFlags usage,
                                        VkImageViewType view_type,
                                        RendererVulkanImage *out_image,
                                        char *error, size_t error_size)
{
    VkImageCreateInfo image_info = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    VkMemoryAllocateInfo allocation_info = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    VkImageViewCreateInfo view_info = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    VkMemoryRequirements requirements;
    uint32_t memory_type;
    VkResult result;

    if (!context || context->device == VK_NULL_HANDLE || !out_image ||
        width == 0u || height == 0u || layer_count == 0u || mip_count == 0u) {
        renderer_vulkan_set_error(error, error_size,
                                  "Vulkan image creation input is invalid");
        return 0;
    }
    memset(out_image, 0, sizeof(*out_image));
    image_info.imageType = VK_IMAGE_TYPE_2D;
    image_info.format = format;
    image_info.extent.width = width;
    image_info.extent.height = height;
    image_info.extent.depth = 1u;
    image_info.mipLevels = mip_count;
    image_info.arrayLayers = layer_count;
    image_info.samples = VK_SAMPLE_COUNT_1_BIT;
    image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    image_info.usage = usage;
    image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    result = vkCreateImage(context->device, &image_info, NULL,
                           &out_image->handle);
    if (result != VK_SUCCESS) {
        renderer_vulkan_set_result_error(error, error_size,
                                         "vkCreateImage", result);
        return 0;
    }
    vkGetImageMemoryRequirements(context->device, out_image->handle,
                                 &requirements);
    memory_type = renderer_vulkan_find_memory_type(
        context, requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (memory_type == UINT32_MAX) {
        renderer_vulkan_set_error(error, error_size,
                                  "Vulkan image has no device-local memory type");
        renderer_vulkan_image_destroy(context, out_image);
        return 0;
    }
    allocation_info.allocationSize = requirements.size;
    allocation_info.memoryTypeIndex = memory_type;
    result = vkAllocateMemory(context->device, &allocation_info, NULL,
                              &out_image->memory);
    if (result == VK_SUCCESS) {
        result = vkBindImageMemory(context->device, out_image->handle,
                                   out_image->memory, 0u);
    }
    if (result != VK_SUCCESS) {
        renderer_vulkan_set_result_error(error, error_size,
                                         "Vulkan image memory setup", result);
        renderer_vulkan_image_destroy(context, out_image);
        return 0;
    }
    view_info.image = out_image->handle;
    view_info.viewType = view_type;
    view_info.format = format;
    view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    view_info.subresourceRange.levelCount = mip_count;
    view_info.subresourceRange.layerCount = layer_count;
    result = vkCreateImageView(context->device, &view_info, NULL,
                               &out_image->view);
    if (result != VK_SUCCESS) {
        renderer_vulkan_set_result_error(error, error_size,
                                         "vkCreateImageView", result);
        renderer_vulkan_image_destroy(context, out_image);
        return 0;
    }
    out_image->format = format;
    out_image->extent.width = width;
    out_image->extent.height = height;
    out_image->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    out_image->layer_count = layer_count;
    out_image->mip_count = mip_count;
    return 1;
}

int renderer_vulkan_image_create(RendererVulkanContext *context,
                                 uint32_t width, uint32_t height,
                                 uint32_t layer_count, VkFormat format,
                                 VkImageUsageFlags usage,
                                 VkImageViewType view_type,
                                 RendererVulkanImage *out_image,
                                 char *error, size_t error_size)
{
    return renderer_vulkan_image_create_mipped(
        context, width, height, layer_count, 1u, format, usage, view_type,
        out_image, error, error_size);
}

static int renderer_vulkan_create_trace_output(RendererVulkanContext *context,
                                               char *error, size_t error_size)
{
    VkImageCreateInfo image_info = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    VkMemoryAllocateInfo allocation_info = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    VkImageViewCreateInfo view_info = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    VkMemoryRequirements requirements;
    uint32_t memory_type;
    VkResult result;

    renderer_vulkan_image_destroy(context, &context->trace_output);
    image_info.imageType = VK_IMAGE_TYPE_2D;
    image_info.format = VK_FORMAT_R8G8B8A8_UNORM;
    image_info.extent.width = context->swapchain_extent.width;
    image_info.extent.height = context->swapchain_extent.height;
    image_info.extent.depth = 1u;
    image_info.mipLevels = 1u;
    image_info.arrayLayers = 1u;
    image_info.samples = VK_SAMPLE_COUNT_1_BIT;
    image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    image_info.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    result = vkCreateImage(context->device, &image_info, NULL,
                           &context->trace_output.handle);
    if (result != VK_SUCCESS) {
        renderer_vulkan_set_result_error(error, error_size, "vkCreateImage(trace output)", result);
        return 0;
    }
    vkGetImageMemoryRequirements(context->device, context->trace_output.handle,
                                 &requirements);
    memory_type = renderer_vulkan_find_memory_type(
        context, requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (memory_type == UINT32_MAX) {
        renderer_vulkan_set_error(error, error_size,
                                  "trace output has no device-local Vulkan memory type");
        renderer_vulkan_image_destroy(context, &context->trace_output);
        return 0;
    }
    allocation_info.allocationSize = requirements.size;
    allocation_info.memoryTypeIndex = memory_type;
    result = vkAllocateMemory(context->device, &allocation_info, NULL,
                              &context->trace_output.memory);
    if (result != VK_SUCCESS) {
        renderer_vulkan_set_result_error(error, error_size,
                                         "vkAllocateMemory(trace output)", result);
        renderer_vulkan_image_destroy(context, &context->trace_output);
        return 0;
    }
    result = vkBindImageMemory(context->device, context->trace_output.handle,
                               context->trace_output.memory, 0u);
    if (result != VK_SUCCESS) {
        renderer_vulkan_set_result_error(error, error_size,
                                         "vkBindImageMemory(trace output)", result);
        renderer_vulkan_image_destroy(context, &context->trace_output);
        return 0;
    }
    view_info.image = context->trace_output.handle;
    view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = image_info.format;
    view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    view_info.subresourceRange.levelCount = 1u;
    view_info.subresourceRange.layerCount = 1u;
    result = vkCreateImageView(context->device, &view_info, NULL,
                               &context->trace_output.view);
    if (result != VK_SUCCESS) {
        renderer_vulkan_set_result_error(error, error_size,
                                         "vkCreateImageView(trace output)", result);
        renderer_vulkan_image_destroy(context, &context->trace_output);
        return 0;
    }
    context->trace_output.format = image_info.format;
    context->trace_output.extent = context->swapchain_extent;
    context->trace_output.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    context->trace_output.layer_count = 1u;
    return 1;
}

static VkSurfaceFormatKHR renderer_vulkan_choose_surface_format(
    const VkSurfaceFormatKHR *formats, uint32_t format_count)
{
    VkSurfaceFormatKHR selected = formats[0];

    for (uint32_t index = 0u; index < format_count; ++index) {
        if (formats[index].format == VK_FORMAT_B8G8R8A8_UNORM &&
            formats[index].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            return formats[index];
        }
        if (formats[index].format == VK_FORMAT_R8G8B8A8_UNORM &&
            formats[index].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            selected = formats[index];
        }
    }
    return selected;
}

static VkCompositeAlphaFlagBitsKHR renderer_vulkan_choose_composite_alpha(
    VkCompositeAlphaFlagsKHR supported)
{
    static const VkCompositeAlphaFlagBitsKHR choices[] = {
        VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
        VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
        VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR
    };

    for (size_t index = 0u; index < sizeof(choices) / sizeof(choices[0]); ++index) {
        if ((supported & choices[index]) != 0u) {
            return choices[index];
        }
    }
    return VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
}

static void renderer_vulkan_destroy_swapchain(RendererVulkanContext *context)
{
    if (!context || context->device == VK_NULL_HANDLE) {
        return;
    }
    renderer_vulkan_image_destroy(context, &context->trace_output);
    if (context->swapchain != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(context->device, context->swapchain, NULL);
    }
    free(context->swapchain_images);
    context->swapchain_images = NULL;
    context->swapchain_image_count = 0u;
    context->swapchain = VK_NULL_HANDLE;
    context->swapchain_extent.width = 0u;
    context->swapchain_extent.height = 0u;
}

int renderer_vulkan_context_recreate_swapchain(RendererVulkanContext *context,
                                               char *error, size_t error_size)
{
    VkSurfaceCapabilitiesKHR capabilities;
    VkSurfaceFormatKHR *formats = NULL;
    VkPresentModeKHR *present_modes = NULL;
    VkSwapchainCreateInfoKHR create_info = {
        VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR
    };
    VkSurfaceFormatKHR selected_format;
    VkExtent2D extent;
    uint32_t format_count = 0u;
    uint32_t present_mode_count = 0u;
    uint32_t image_count;
    int drawable_width = 0;
    int drawable_height = 0;
    VkResult result;
    int success = 0;

    if (!context || context->device == VK_NULL_HANDLE || !context->window) {
        renderer_vulkan_set_error(error, error_size,
                                  "Vulkan swapchain recreation state is invalid");
        return 0;
    }
    result = vkDeviceWaitIdle(context->device);
    if (result != VK_SUCCESS) {
        renderer_vulkan_set_result_error(error, error_size, "vkDeviceWaitIdle", result);
        return 0;
    }
    renderer_vulkan_destroy_swapchain(context);
    result = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(
        context->physical_device, context->surface, &capabilities);
    if (result != VK_SUCCESS ||
        vkGetPhysicalDeviceSurfaceFormatsKHR(
            context->physical_device, context->surface, &format_count, NULL) != VK_SUCCESS ||
        format_count == 0u ||
        vkGetPhysicalDeviceSurfacePresentModesKHR(
            context->physical_device, context->surface,
            &present_mode_count, NULL) != VK_SUCCESS ||
        present_mode_count == 0u) {
        renderer_vulkan_set_error(error, error_size,
                                  "Vulkan surface capabilities are unavailable");
        return 0;
    }
    formats = malloc((size_t)format_count * sizeof(*formats));
    present_modes = malloc((size_t)present_mode_count * sizeof(*present_modes));
    if (!formats || !present_modes ||
        vkGetPhysicalDeviceSurfaceFormatsKHR(
            context->physical_device, context->surface,
            &format_count, formats) != VK_SUCCESS ||
        vkGetPhysicalDeviceSurfacePresentModesKHR(
            context->physical_device, context->surface,
            &present_mode_count, present_modes) != VK_SUCCESS) {
        renderer_vulkan_set_error(error, error_size,
                                  "Vulkan surface-format allocation failed");
        goto done;
    }
    selected_format = renderer_vulkan_choose_surface_format(formats, format_count);
    if (capabilities.currentExtent.width != UINT32_MAX) {
        extent = capabilities.currentExtent;
    } else {
        SDL_Vulkan_GetDrawableSize(context->window, &drawable_width, &drawable_height);
        if (drawable_width < 1 || drawable_height < 1) {
            renderer_vulkan_set_error(error, error_size,
                                      "SDL Vulkan drawable has zero extent");
            goto done;
        }
        extent.width = (uint32_t)drawable_width;
        extent.height = (uint32_t)drawable_height;
        if (extent.width < capabilities.minImageExtent.width) {
            extent.width = capabilities.minImageExtent.width;
        } else if (extent.width > capabilities.maxImageExtent.width) {
            extent.width = capabilities.maxImageExtent.width;
        }
        if (extent.height < capabilities.minImageExtent.height) {
            extent.height = capabilities.minImageExtent.height;
        } else if (extent.height > capabilities.maxImageExtent.height) {
            extent.height = capabilities.maxImageExtent.height;
        }
    }
    if ((capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) == 0u) {
        renderer_vulkan_set_error(error, error_size,
                                  "Vulkan swapchain images cannot receive RTX output transfers");
        goto done;
    }
    image_count = capabilities.minImageCount + 1u;
    if (capabilities.maxImageCount != 0u && image_count > capabilities.maxImageCount) {
        image_count = capabilities.maxImageCount;
    }
    create_info.surface = context->surface;
    create_info.minImageCount = image_count;
    create_info.imageFormat = selected_format.format;
    create_info.imageColorSpace = selected_format.colorSpace;
    create_info.imageExtent = extent;
    create_info.imageArrayLayers = 1u;
    create_info.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    create_info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    create_info.preTransform = capabilities.currentTransform;
    create_info.compositeAlpha = renderer_vulkan_choose_composite_alpha(
        capabilities.supportedCompositeAlpha);
    create_info.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    create_info.clipped = VK_TRUE;
    result = vkCreateSwapchainKHR(context->device, &create_info, NULL,
                                  &context->swapchain);
    if (result != VK_SUCCESS) {
        renderer_vulkan_set_result_error(error, error_size, "vkCreateSwapchainKHR", result);
        goto done;
    }
    result = vkGetSwapchainImagesKHR(context->device, context->swapchain,
                                     &context->swapchain_image_count, NULL);
    if (result != VK_SUCCESS || context->swapchain_image_count == 0u) {
        renderer_vulkan_set_error(error, error_size,
                                  "Vulkan swapchain returned no images");
        goto done;
    }
    context->swapchain_images = malloc(
        (size_t)context->swapchain_image_count * sizeof(*context->swapchain_images));
    if (!context->swapchain_images ||
        vkGetSwapchainImagesKHR(context->device, context->swapchain,
                                &context->swapchain_image_count,
                                context->swapchain_images) != VK_SUCCESS) {
        renderer_vulkan_set_error(error, error_size,
                                  "Vulkan swapchain-image allocation failed");
        goto done;
    }
    context->swapchain_format = selected_format.format;
    context->swapchain_extent = extent;
    if (!renderer_vulkan_create_trace_output(context, error, error_size)) {
        goto done;
    }
    success = 1;

done:
    free(present_modes);
    free(formats);
    if (!success) {
        renderer_vulkan_destroy_swapchain(context);
    }
    return success;
}

static int renderer_vulkan_device_has_required_extensions(VkPhysicalDevice device)
{
    VkExtensionProperties *extensions = NULL;
    uint32_t extension_count = 0u;
    int supported = 0;

    if (vkEnumerateDeviceExtensionProperties(
            device, NULL, &extension_count, NULL) != VK_SUCCESS ||
        extension_count == 0u) {
        return 0;
    }
    extensions = malloc((size_t)extension_count * sizeof(*extensions));
    if (!extensions || vkEnumerateDeviceExtensionProperties(
            device, NULL, &extension_count, extensions) != VK_SUCCESS) {
        free(extensions);
        return 0;
    }
    supported = 1;
    for (size_t index = 0u;
         index < sizeof(renderer_vulkan_required_device_extensions) /
                     sizeof(renderer_vulkan_required_device_extensions[0]); ++index) {
        if (!renderer_vulkan_has_extension(
                extensions, extension_count,
                renderer_vulkan_required_device_extensions[index])) {
            supported = 0;
            break;
        }
    }
    free(extensions);
    return supported;
}

static int renderer_vulkan_select_device(RendererVulkanContext *context,
                                         char *error, size_t error_size)
{
    VkPhysicalDevice *devices = NULL;
    uint32_t device_count = 0u;
    int selected = 0;

    if (vkEnumeratePhysicalDevices(context->instance, &device_count, NULL) != VK_SUCCESS ||
        device_count == 0u) {
        renderer_vulkan_set_error(error, error_size,
                                  "Vulkan found no physical devices");
        return 0;
    }
    devices = malloc((size_t)device_count * sizeof(*devices));
    if (!devices || vkEnumeratePhysicalDevices(
            context->instance, &device_count, devices) != VK_SUCCESS) {
        free(devices);
        renderer_vulkan_set_error(error, error_size,
                                  "Vulkan physical-device enumeration failed");
        return 0;
    }
    for (uint32_t device_index = 0u; device_index < device_count && !selected;
         ++device_index) {
        VkPhysicalDeviceVulkan12Features vulkan_12_features = {
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES
        };
        VkPhysicalDeviceAccelerationStructureFeaturesKHR acceleration_features = {
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR
        };
        VkPhysicalDeviceRayTracingPipelineFeaturesKHR ray_pipeline_features = {
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR
        };
        VkPhysicalDeviceFeatures2 features = {
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2
        };
        VkQueueFamilyProperties *queue_families = NULL;
        uint32_t queue_family_count = 0u;

        vulkan_12_features.pNext = &acceleration_features;
        acceleration_features.pNext = &ray_pipeline_features;
        features.pNext = &vulkan_12_features;
        vkGetPhysicalDeviceFeatures2(devices[device_index], &features);
        if (!features.features.samplerAnisotropy ||
            !features.features.shaderStorageBufferArrayDynamicIndexing ||
            !vulkan_12_features.bufferDeviceAddress ||
            !vulkan_12_features.descriptorIndexing ||
            !vulkan_12_features.scalarBlockLayout ||
            !acceleration_features.accelerationStructure ||
            !ray_pipeline_features.rayTracingPipeline ||
            !renderer_vulkan_device_has_required_extensions(devices[device_index])) {
            continue;
        }
        vkGetPhysicalDeviceQueueFamilyProperties(
            devices[device_index], &queue_family_count, NULL);
        queue_families = malloc(
            (size_t)queue_family_count * sizeof(*queue_families));
        if (!queue_families) {
            continue;
        }
        vkGetPhysicalDeviceQueueFamilyProperties(
            devices[device_index], &queue_family_count, queue_families);
        for (uint32_t queue_index = 0u; queue_index < queue_family_count; ++queue_index) {
            VkBool32 present_supported = VK_FALSE;

            if (queue_families[queue_index].queueCount != 0u &&
                (queue_families[queue_index].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0u &&
                vkGetPhysicalDeviceSurfaceSupportKHR(
                    devices[device_index], queue_index,
                    context->surface, &present_supported) == VK_SUCCESS &&
                present_supported) {
                context->physical_device = devices[device_index];
                context->queue_family = queue_index;
                selected = 1;
                break;
            }
        }
        free(queue_families);
    }
    free(devices);
    if (!selected) {
        renderer_vulkan_set_error(
            error, error_size,
            "no Vulkan device supports the required Q2RTX KHR ray-tracing and presentation features");
    }
    return selected;
}

static int renderer_vulkan_create_device(RendererVulkanContext *context,
                                         char *error, size_t error_size)
{
    float queue_priority = 1.0f;
    VkDeviceQueueCreateInfo queue_info = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    VkPhysicalDeviceRayTracingPipelineFeaturesKHR ray_pipeline_features = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR
    };
    VkPhysicalDeviceAccelerationStructureFeaturesKHR acceleration_features = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR
    };
    VkPhysicalDeviceVulkan12Features vulkan_12_features = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES
    };
    VkDeviceCreateInfo device_info = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    VkPhysicalDeviceFeatures device_features = {0};
    VkPhysicalDeviceProperties2 properties = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2
    };
    VkResult result;

    ray_pipeline_features.rayTracingPipeline = VK_TRUE;
    ray_pipeline_features.pNext = &acceleration_features;
    acceleration_features.accelerationStructure = VK_TRUE;
    acceleration_features.pNext = &vulkan_12_features;
    vulkan_12_features.bufferDeviceAddress = VK_TRUE;
    vulkan_12_features.descriptorIndexing = VK_TRUE;
    vulkan_12_features.scalarBlockLayout = VK_TRUE;
    device_features.samplerAnisotropy = VK_TRUE;
    device_features.shaderStorageBufferArrayDynamicIndexing = VK_TRUE;
    queue_info.queueFamilyIndex = context->queue_family;
    queue_info.queueCount = 1u;
    queue_info.pQueuePriorities = &queue_priority;
    device_info.pNext = &ray_pipeline_features;
    device_info.pEnabledFeatures = &device_features;
    device_info.queueCreateInfoCount = 1u;
    device_info.pQueueCreateInfos = &queue_info;
    device_info.enabledExtensionCount =
        (uint32_t)(sizeof(renderer_vulkan_required_device_extensions) /
                   sizeof(renderer_vulkan_required_device_extensions[0]));
    device_info.ppEnabledExtensionNames = renderer_vulkan_required_device_extensions;
    result = vkCreateDevice(context->physical_device, &device_info, NULL,
                            &context->device);
    if (result != VK_SUCCESS) {
        renderer_vulkan_set_result_error(error, error_size, "vkCreateDevice", result);
        return 0;
    }
    volkLoadDevice(context->device);
    vkGetDeviceQueue(context->device, context->queue_family, 0u, &context->queue);
    vkGetPhysicalDeviceMemoryProperties(context->physical_device,
                                        &context->memory_properties);
    context->ray_pipeline_properties.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_PROPERTIES_KHR;
    properties.pNext = &context->ray_pipeline_properties;
    vkGetPhysicalDeviceProperties2(context->physical_device, &properties);
    context->max_sampler_anisotropy =
        properties.properties.limits.maxSamplerAnisotropy;
    return 1;
}

static int renderer_vulkan_create_commands_and_sync(RendererVulkanContext *context,
                                                    char *error, size_t error_size)
{
    VkCommandPoolCreateInfo pool_info = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    VkCommandBufferAllocateInfo command_info = {
        VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO
    };
    VkCommandBuffer commands[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkSemaphoreCreateInfo semaphore_info = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkFenceCreateInfo fence_info = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkResult result;

    pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool_info.queueFamilyIndex = context->queue_family;
    result = vkCreateCommandPool(context->device, &pool_info, NULL,
                                 &context->command_pool);
    if (result != VK_SUCCESS) {
        renderer_vulkan_set_result_error(error, error_size, "vkCreateCommandPool", result);
        return 0;
    }
    command_info.commandPool = context->command_pool;
    command_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    command_info.commandBufferCount = 2u;
    result = vkAllocateCommandBuffers(context->device, &command_info, commands);
    if (result != VK_SUCCESS) {
        renderer_vulkan_set_result_error(error, error_size, "vkAllocateCommandBuffers", result);
        return 0;
    }
    context->build_command_buffer = commands[0];
    context->frame_command_buffer = commands[1];
    if (vkCreateSemaphore(context->device, &semaphore_info, NULL,
                          &context->image_available) != VK_SUCCESS ||
        vkCreateSemaphore(context->device, &semaphore_info, NULL,
                          &context->rendering_finished) != VK_SUCCESS) {
        renderer_vulkan_set_error(error, error_size,
                                  "Vulkan semaphore creation failed");
        return 0;
    }
    fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    result = vkCreateFence(context->device, &fence_info, NULL,
                           &context->frame_fence);
    if (result != VK_SUCCESS) {
        renderer_vulkan_set_result_error(error, error_size, "vkCreateFence", result);
        return 0;
    }
    return 1;
}

static int renderer_vulkan_expand_desktop_window(SDL_Window *window,
                                                 int desktop_x, int desktop_y,
                                                 char *error, size_t error_size)
{
    int top = 0;
    int left = 0;
    int bottom = 0;
    int right = 0;
    int client_width = 0;
    int client_height = 0;

    if (SDL_GetWindowBordersSize(window, &top, &left, &bottom, &right) != 0) {
        if (error && error_size > 0u) {
            (void)snprintf(error, error_size,
                           "SDL Vulkan window border measurement failed: %s",
                           SDL_GetError());
        }
        return 0;
    }
    SDL_GetWindowSize(window, &client_width, &client_height);
    if (top < 0 || left < 0 || bottom < 0 || right < 0 ||
        client_width < 1 || client_height < 1 ||
        client_width > INT_MAX - left || client_height > INT_MAX - top) {
        renderer_vulkan_set_error(error, error_size,
                                  "SDL Vulkan desktop window dimensions are invalid");
        return 0;
    }
    SDL_SetWindowSize(window, client_width + left, client_height + top);
    SDL_SetWindowPosition(window, desktop_x - left, desktop_y - top);
    return 1;
}

int renderer_vulkan_context_create(RendererVulkanContext *context,
                                   int window_width, int window_height,
                                   const char *window_title,
                                   int desktop_window, int hidden_window,
                                   char *error, size_t error_size)
{
    VkApplicationInfo application_info = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    VkInstanceCreateInfo instance_info = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    const char **instance_extensions = NULL;
    unsigned int instance_extension_count = 0u;
    int window_x = SDL_WINDOWPOS_CENTERED;
    int window_y = SDL_WINDOWPOS_CENTERED;
    Uint32 window_flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE |
        (hidden_window != 0 ? SDL_WINDOW_HIDDEN : SDL_WINDOW_SHOWN);
    VkResult result;

    if (!context || !window_title || window_width < 1 || window_height < 1) {
        renderer_vulkan_set_error(error, error_size,
                                  "Vulkan RTX window configuration is invalid");
        return 0;
    }
    memset(context, 0, sizeof(*context));
    if (desktop_window != 0 && hidden_window == 0) {
        SDL_DisplayMode desktop_mode;
        SDL_Rect desktop_bounds;

        if (SDL_GetDesktopDisplayMode(0, &desktop_mode) == 0 &&
            desktop_mode.w >= 96 && desktop_mode.h >= 80) {
            window_width = desktop_mode.w;
            window_height = desktop_mode.h;
        }
        if (SDL_GetDisplayBounds(0, &desktop_bounds) == 0) {
            window_x = desktop_bounds.x;
            window_y = desktop_bounds.y;
            if (desktop_bounds.w >= 96 && desktop_bounds.h >= 80) {
                window_width = desktop_bounds.w;
                window_height = desktop_bounds.h;
            }
        }
    }
    context->window = SDL_CreateWindow(window_title, window_x, window_y,
                                       window_width, window_height, window_flags);
    if (!context->window) {
        if (error && error_size > 0u) {
            (void)snprintf(error, error_size,
                           "SDL Vulkan window creation failed: %s", SDL_GetError());
        }
        return 0;
    }
    if (desktop_window != 0 && hidden_window == 0 &&
        !renderer_vulkan_expand_desktop_window(
            context->window, window_x, window_y, error, error_size)) {
        renderer_vulkan_context_destroy(context);
        return 0;
    }
    if (SDL_Vulkan_LoadLibrary(NULL) != 0) {
        if (error && error_size > 0u) {
            (void)snprintf(error, error_size,
                           "SDL could not load Vulkan: %s", SDL_GetError());
        }
        renderer_vulkan_context_destroy(context);
        return 0;
    }
    context->vulkan_library_loaded = 1u;
    if (!SDL_Vulkan_GetVkGetInstanceProcAddr()) {
        renderer_vulkan_set_error(error, error_size,
                                  "SDL returned no Vulkan instance loader entry point");
        renderer_vulkan_context_destroy(context);
        return 0;
    }
    volkInitializeCustom(
        (PFN_vkGetInstanceProcAddr)SDL_Vulkan_GetVkGetInstanceProcAddr());
    if (!SDL_Vulkan_GetInstanceExtensions(
            context->window, &instance_extension_count, NULL) ||
        instance_extension_count == 0u) {
        renderer_vulkan_set_error(error, error_size,
                                  "SDL returned no Vulkan instance extensions");
        renderer_vulkan_context_destroy(context);
        return 0;
    }
    instance_extensions = malloc(
        (size_t)instance_extension_count * sizeof(*instance_extensions));
    if (!instance_extensions || !SDL_Vulkan_GetInstanceExtensions(
            context->window, &instance_extension_count, instance_extensions)) {
        free(instance_extensions);
        renderer_vulkan_set_error(error, error_size,
                                  "SDL Vulkan instance-extension allocation failed");
        renderer_vulkan_context_destroy(context);
        return 0;
    }
    application_info.pApplicationName = "Alien Breed 3D II";
    application_info.applicationVersion = VK_MAKE_API_VERSION(0, 1, 0, 0);
    application_info.pEngineName = "AB3D2 RTX";
    application_info.engineVersion = VK_MAKE_API_VERSION(0, 1, 0, 0);
    application_info.apiVersion = VK_API_VERSION_1_2;
    instance_info.pApplicationInfo = &application_info;
    instance_info.enabledExtensionCount = instance_extension_count;
    instance_info.ppEnabledExtensionNames = instance_extensions;
    result = vkCreateInstance(&instance_info, NULL, &context->instance);
    free(instance_extensions);
    if (result != VK_SUCCESS) {
        renderer_vulkan_set_result_error(error, error_size, "vkCreateInstance", result);
        renderer_vulkan_context_destroy(context);
        return 0;
    }
    volkLoadInstance(context->instance);
    if (!SDL_Vulkan_CreateSurface(context->window, context->instance,
                                  &context->surface)) {
        if (error && error_size > 0u) {
            (void)snprintf(error, error_size,
                           "SDL Vulkan surface creation failed: %s", SDL_GetError());
        }
        renderer_vulkan_context_destroy(context);
        return 0;
    }
    if (!renderer_vulkan_select_device(context, error, error_size) ||
        !renderer_vulkan_create_device(context, error, error_size) ||
        !renderer_vulkan_create_commands_and_sync(context, error, error_size) ||
        !renderer_vulkan_context_recreate_swapchain(context, error, error_size)) {
        renderer_vulkan_context_destroy(context);
        return 0;
    }
    return 1;
}

void renderer_vulkan_context_destroy(RendererVulkanContext *context)
{
    if (!context) {
        return;
    }
    if (context->device != VK_NULL_HANDLE) {
        (void)vkDeviceWaitIdle(context->device);
        renderer_vulkan_destroy_swapchain(context);
        if (context->frame_fence != VK_NULL_HANDLE) {
            vkDestroyFence(context->device, context->frame_fence, NULL);
        }
        if (context->rendering_finished != VK_NULL_HANDLE) {
            vkDestroySemaphore(context->device, context->rendering_finished, NULL);
        }
        if (context->image_available != VK_NULL_HANDLE) {
            vkDestroySemaphore(context->device, context->image_available, NULL);
        }
        if (context->command_pool != VK_NULL_HANDLE) {
            vkDestroyCommandPool(context->device, context->command_pool, NULL);
        }
        vkDestroyDevice(context->device, NULL);
    }
    if (context->surface != VK_NULL_HANDLE && context->instance != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(context->instance, context->surface, NULL);
    }
    if (context->instance != VK_NULL_HANDLE) {
        vkDestroyInstance(context->instance, NULL);
    }
    if (context->vulkan_library_loaded != 0u) {
        SDL_Vulkan_UnloadLibrary();
    }
    if (context->window) {
        SDL_DestroyWindow(context->window);
    }
    memset(context, 0, sizeof(*context));
}

int renderer_vulkan_begin_build_commands(RendererVulkanContext *context,
                                         char *error, size_t error_size)
{
    VkCommandBufferBeginInfo begin_info = {
        VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO
    };
    VkResult result;

    if (!context || context->build_command_buffer == VK_NULL_HANDLE) {
        renderer_vulkan_set_error(error, error_size,
                                  "Vulkan build command state is invalid");
        return 0;
    }
    result = vkResetCommandBuffer(context->build_command_buffer, 0u);
    if (result == VK_SUCCESS) {
        begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        result = vkBeginCommandBuffer(context->build_command_buffer, &begin_info);
    }
    if (result != VK_SUCCESS) {
        renderer_vulkan_set_result_error(error, error_size,
                                         "begin Vulkan build commands", result);
        return 0;
    }
    return 1;
}

int renderer_vulkan_submit_build_commands(RendererVulkanContext *context,
                                          char *error, size_t error_size)
{
    VkSubmitInfo submit_info = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    VkResult result;

    result = vkEndCommandBuffer(context->build_command_buffer);
    if (result == VK_SUCCESS) {
        submit_info.commandBufferCount = 1u;
        submit_info.pCommandBuffers = &context->build_command_buffer;
        result = vkQueueSubmit(context->queue, 1u, &submit_info, VK_NULL_HANDLE);
    }
    if (result == VK_SUCCESS) {
        result = vkQueueWaitIdle(context->queue);
    }
    if (result != VK_SUCCESS) {
        renderer_vulkan_set_result_error(error, error_size,
                                         "submit Vulkan build commands", result);
        return 0;
    }
    return 1;
}
