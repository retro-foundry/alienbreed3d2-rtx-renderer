#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <SDL.h>
#include <SDL_vulkan.h>

#include "renderer_vulkan_rtx_probe.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    PFN_vkGetInstanceProcAddr get_instance_proc_addr;
    PFN_vkCreateInstance create_instance;
    PFN_vkDestroyInstance destroy_instance;
    PFN_vkEnumeratePhysicalDevices enumerate_physical_devices;
    PFN_vkGetPhysicalDeviceProperties get_physical_device_properties;
    PFN_vkGetPhysicalDeviceFeatures2 get_physical_device_features_2;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties get_queue_family_properties;
    PFN_vkEnumerateDeviceExtensionProperties enumerate_device_extensions;
} RendererVulkanRtxProbeFunctions;

static void renderer_vulkan_rtx_probe_set_error(char *error, size_t error_size,
                                                 const char *message)
{
    if (error && error_size > 0u) {
        (void)snprintf(error, error_size, "%s", message);
    }
}

static int renderer_vulkan_rtx_probe_has_extension(
    const VkExtensionProperties *extensions, uint32_t extension_count,
    const char *name)
{
    for (uint32_t index = 0u; index < extension_count; ++index) {
        if (strcmp(extensions[index].extensionName, name) == 0) {
            return 1;
        }
    }
    return 0;
}

static int renderer_vulkan_rtx_probe_load_global(
    RendererVulkanRtxProbeFunctions *functions, char *error, size_t error_size)
{
    functions->get_instance_proc_addr =
        (PFN_vkGetInstanceProcAddr)SDL_Vulkan_GetVkGetInstanceProcAddr();
    if (!functions->get_instance_proc_addr) {
        renderer_vulkan_rtx_probe_set_error(
            error, error_size, "SDL did not expose vkGetInstanceProcAddr");
        return 0;
    }
    functions->create_instance = (PFN_vkCreateInstance)
        functions->get_instance_proc_addr(VK_NULL_HANDLE, "vkCreateInstance");
    if (!functions->create_instance) {
        renderer_vulkan_rtx_probe_set_error(
            error, error_size, "the Vulkan loader did not expose vkCreateInstance");
        return 0;
    }
    return 1;
}

static int renderer_vulkan_rtx_probe_load_instance(
    RendererVulkanRtxProbeFunctions *functions, VkInstance instance,
    char *error, size_t error_size)
{
#define AB3D2_LOAD_INSTANCE(member, type, name)                                      \
    do {                                                                             \
        functions->member = (type)functions->get_instance_proc_addr(instance, name); \
        if (!functions->member) {                                                     \
            renderer_vulkan_rtx_probe_set_error(                                     \
                error, error_size, "the Vulkan loader is missing " name);            \
            return 0;                                                                \
        }                                                                            \
    } while (0)
    AB3D2_LOAD_INSTANCE(destroy_instance, PFN_vkDestroyInstance, "vkDestroyInstance");
    AB3D2_LOAD_INSTANCE(enumerate_physical_devices, PFN_vkEnumeratePhysicalDevices,
                        "vkEnumeratePhysicalDevices");
    AB3D2_LOAD_INSTANCE(get_physical_device_properties, PFN_vkGetPhysicalDeviceProperties,
                        "vkGetPhysicalDeviceProperties");
    AB3D2_LOAD_INSTANCE(get_physical_device_features_2, PFN_vkGetPhysicalDeviceFeatures2,
                        "vkGetPhysicalDeviceFeatures2");
    AB3D2_LOAD_INSTANCE(get_queue_family_properties,
                        PFN_vkGetPhysicalDeviceQueueFamilyProperties,
                        "vkGetPhysicalDeviceQueueFamilyProperties");
    AB3D2_LOAD_INSTANCE(enumerate_device_extensions,
                        PFN_vkEnumerateDeviceExtensionProperties,
                        "vkEnumerateDeviceExtensionProperties");
#undef AB3D2_LOAD_INSTANCE
    return 1;
}

static int renderer_vulkan_rtx_probe_device(
    const RendererVulkanRtxProbeFunctions *functions, VkPhysicalDevice device,
    RendererVulkanRtxCapabilities *out_capabilities)
{
    static const char *required_extensions[] = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME,
        VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
        VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME,
        VK_KHR_PIPELINE_LIBRARY_EXTENSION_NAME,
        VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME
    };
    VkPhysicalDeviceAccelerationStructureFeaturesKHR acceleration_features = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR
    };
    VkPhysicalDeviceRayTracingPipelineFeaturesKHR ray_pipeline_features = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR
    };
    VkPhysicalDeviceVulkan12Features vulkan_12_features = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES
    };
    VkPhysicalDeviceFeatures2 features = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    VkPhysicalDeviceProperties properties;
    VkExtensionProperties *extensions = NULL;
    VkQueueFamilyProperties *queue_families = NULL;
    uint32_t extension_count = 0u;
    uint32_t queue_family_count = 0u;
    uint32_t graphics_queue_family = UINT32_MAX;
    int supported = 0;

    vulkan_12_features.pNext = &acceleration_features;
    acceleration_features.pNext = &ray_pipeline_features;
    features.pNext = &vulkan_12_features;
    functions->get_physical_device_features_2(device, &features);
    if (!vulkan_12_features.bufferDeviceAddress ||
        !vulkan_12_features.descriptorIndexing ||
        !acceleration_features.accelerationStructure ||
        !ray_pipeline_features.rayTracingPipeline) {
        return 0;
    }
    if (functions->enumerate_device_extensions(
            device, NULL, &extension_count, NULL) != VK_SUCCESS ||
        extension_count == 0u ||
        extension_count > SIZE_MAX / sizeof(*extensions)) {
        return 0;
    }
    extensions = malloc((size_t)extension_count * sizeof(*extensions));
    if (!extensions || functions->enumerate_device_extensions(
            device, NULL, &extension_count, extensions) != VK_SUCCESS) {
        goto done;
    }
    for (size_t index = 0u;
         index < sizeof(required_extensions) / sizeof(required_extensions[0]); ++index) {
        if (!renderer_vulkan_rtx_probe_has_extension(
                extensions, extension_count, required_extensions[index])) {
            goto done;
        }
    }
    functions->get_queue_family_properties(device, &queue_family_count, NULL);
    if (queue_family_count == 0u ||
        queue_family_count > SIZE_MAX / sizeof(*queue_families)) {
        goto done;
    }
    queue_families = malloc((size_t)queue_family_count * sizeof(*queue_families));
    if (!queue_families) {
        goto done;
    }
    functions->get_queue_family_properties(device, &queue_family_count, queue_families);
    for (uint32_t index = 0u; index < queue_family_count; ++index) {
        if (queue_families[index].queueCount != 0u &&
            (queue_families[index].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0u) {
            graphics_queue_family = index;
            break;
        }
    }
    if (graphics_queue_family == UINT32_MAX) {
        goto done;
    }
    memset(&properties, 0, sizeof(properties));
    functions->get_physical_device_properties(device, &properties);
    memset(out_capabilities, 0, sizeof(*out_capabilities));
    (void)snprintf(out_capabilities->device_name,
                   sizeof(out_capabilities->device_name), "%s", properties.deviceName);
    out_capabilities->api_version = properties.apiVersion;
    out_capabilities->vendor_id = properties.vendorID;
    out_capabilities->device_id = properties.deviceID;
    out_capabilities->graphics_queue_family = graphics_queue_family;
    supported = 1;

done:
    free(queue_families);
    free(extensions);
    return supported;
}

int renderer_vulkan_rtx_probe(RendererVulkanRtxCapabilities *out_capabilities,
                              char *error, size_t error_size)
{
    RendererVulkanRtxProbeFunctions functions;
    VkApplicationInfo application_info = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    VkInstanceCreateInfo create_info = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    VkPhysicalDevice *devices = NULL;
    VkInstance instance = VK_NULL_HANDLE;
    unsigned int sdl_extension_count = 0u;
    const char **sdl_extensions = NULL;
    uint32_t device_count = 0u;
    VkResult result;
    int success = 0;

    if (!out_capabilities) {
        renderer_vulkan_rtx_probe_set_error(
            error, error_size, "Vulkan RTX capability output is null");
        return 0;
    }
    memset(out_capabilities, 0, sizeof(*out_capabilities));
    memset(&functions, 0, sizeof(functions));
    if (SDL_Vulkan_LoadLibrary(NULL) != 0) {
        if (error && error_size > 0u) {
            (void)snprintf(error, error_size, "SDL could not load Vulkan: %s", SDL_GetError());
        }
        return 0;
    }
    if (!renderer_vulkan_rtx_probe_load_global(&functions, error, error_size) ||
        !SDL_Vulkan_GetInstanceExtensions(NULL, &sdl_extension_count, NULL) ||
        sdl_extension_count == 0u ||
        sdl_extension_count > SIZE_MAX / sizeof(*sdl_extensions)) {
        if (error && error_size > 0u && error[0] == '\0') {
            (void)snprintf(error, error_size,
                           "SDL could not enumerate Vulkan instance extensions: %s",
                           SDL_GetError());
        }
        goto done;
    }
    sdl_extensions = malloc((size_t)sdl_extension_count * sizeof(*sdl_extensions));
    if (!sdl_extensions ||
        !SDL_Vulkan_GetInstanceExtensions(NULL, &sdl_extension_count, sdl_extensions)) {
        renderer_vulkan_rtx_probe_set_error(
            error, error_size, "Vulkan instance-extension allocation failed");
        goto done;
    }
    application_info.pApplicationName = "Alien Breed 3D II";
    application_info.applicationVersion = VK_MAKE_API_VERSION(0, 1, 0, 0);
    application_info.pEngineName = "AB3D2 RTX";
    application_info.engineVersion = VK_MAKE_API_VERSION(0, 1, 0, 0);
    application_info.apiVersion = VK_API_VERSION_1_2;
    create_info.pApplicationInfo = &application_info;
    create_info.enabledExtensionCount = sdl_extension_count;
    create_info.ppEnabledExtensionNames = sdl_extensions;
    result = functions.create_instance(&create_info, NULL, &instance);
    if (result != VK_SUCCESS) {
        if (error && error_size > 0u) {
            (void)snprintf(error, error_size,
                           "vkCreateInstance failed with VkResult %d", (int)result);
        }
        goto done;
    }
    if (!renderer_vulkan_rtx_probe_load_instance(&functions, instance, error, error_size)) {
        goto done;
    }
    result = functions.enumerate_physical_devices(instance, &device_count, NULL);
    if (result != VK_SUCCESS || device_count == 0u ||
        device_count > SIZE_MAX / sizeof(*devices)) {
        renderer_vulkan_rtx_probe_set_error(
            error, error_size, "Vulkan found no physical devices");
        goto done;
    }
    devices = malloc((size_t)device_count * sizeof(*devices));
    if (!devices || functions.enumerate_physical_devices(
            instance, &device_count, devices) != VK_SUCCESS) {
        renderer_vulkan_rtx_probe_set_error(
            error, error_size, "Vulkan physical-device enumeration failed");
        goto done;
    }
    for (uint32_t index = 0u; index < device_count; ++index) {
        if (renderer_vulkan_rtx_probe_device(
                &functions, devices[index], out_capabilities)) {
            success = 1;
            break;
        }
    }
    if (!success) {
        renderer_vulkan_rtx_probe_set_error(
            error, error_size,
            "no Vulkan device supports the required Q2RTX KHR ray-tracing features");
    }

done:
    free(devices);
    free(sdl_extensions);
    if (instance != VK_NULL_HANDLE && functions.destroy_instance) {
        functions.destroy_instance(instance, NULL);
    }
    SDL_Vulkan_UnloadLibrary();
    return success;
}
