#ifndef AB3D2_RENDERER_VULKAN_RTX_PROBE_H
#define AB3D2_RENDERER_VULKAN_RTX_PROBE_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    char device_name[256];
    uint32_t api_version;
    uint32_t vendor_id;
    uint32_t device_id;
    uint32_t graphics_queue_family;
} RendererVulkanRtxCapabilities;

/*
 * Validate the KHR acceleration-structure and ray-tracing-pipeline boundary
 * used by Q2RTX.  This performs no rendering and leaves SDL/Vulkan ownership
 * exactly as it found it.
 */
int renderer_vulkan_rtx_probe(RendererVulkanRtxCapabilities *out_capabilities,
                              char *error, size_t error_size);

#endif
