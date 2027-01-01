/*
 * OpenJKDF2 Phase 3 — Vulkan 1.3/1.4 Runtime Backend, Device Capabilities,
 * Headless Offscreen Render Target, and Windows HDR10/scRGB Swapchain.
 *
 * Strictly 0BSD core: runtime-loaded Vulkan via VK_NO_PROTOTYPES (no link-time
 * dependency on libvulkan or vulkan-1.lib).
 */
#ifndef OPENJKDF2_VK_BACKEND_H
#define OPENJKDF2_VK_BACKEND_H

#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#ifndef VK_USE_PLATFORM_WIN32_KHR
#define VK_USE_PLATFORM_WIN32_KHR
#endif
#endif

#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VK_BACKEND_MAX_SWAPCHAIN_IMAGES 8
#define VK_BACKEND_FRAMES_IN_FLIGHT     2
/* One base color and one glow per level cache entry. See material_textures.inc. */
#define VK_NATIVE_TEXTURE_COUNT         2048u

typedef enum vk_gpu_vendor_e {
    VK_GPU_VENDOR_UNKNOWN  = 0,
    VK_GPU_VENDOR_NVIDIA   = 1,
    VK_GPU_VENDOR_AMD      = 2,
    VK_GPU_VENDOR_INTEL    = 3,
    VK_GPU_VENDOR_LAVAPIPE = 4
} vk_gpu_vendor_t;

typedef enum vk_gpu_arch_e {
    VK_GPU_ARCH_UNKNOWN          = 0,
    VK_GPU_ARCH_NVIDIA_TURING    = 1,
    VK_GPU_ARCH_NVIDIA_AMPERE    = 2,
    VK_GPU_ARCH_NVIDIA_ADA       = 3,
    VK_GPU_ARCH_NVIDIA_BLACKWELL = 4, /* GeForce RTX 50-series (e.g. RTX 5070 Ti 0x2C05) */
    VK_GPU_ARCH_AMD_RDNA2        = 5,
    VK_GPU_ARCH_AMD_RDNA3        = 6, /* Radeon RX 7000 series */
    VK_GPU_ARCH_AMD_RDNA4        = 7, /* Radeon RX 9000 series (FSR 4 upgradeable) */
    VK_GPU_ARCH_INTEL_ARC        = 8,
    VK_GPU_ARCH_CPU_SOFTWARE     = 9  /* Mesa Lavapipe / SwiftShader */
} vk_gpu_arch_t;

typedef enum vk_hdr_mode_e {
    VK_HDR_MODE_SDR          = 0,
    VK_HDR_MODE_HDR10_ST2084 = 1,
    VK_HDR_MODE_SCRGB_LINEAR = 2
} vk_hdr_mode_t;

typedef struct vk_gpu_caps_s {
    uint32_t apiVersion;
    uint32_t driverVersion;
    uint32_t vendorId;
    uint32_t deviceId;
    VkPhysicalDeviceType deviceType;
    vk_gpu_vendor_t vendor;
    vk_gpu_arch_t arch;
    char deviceName[256];
    char driverName[256];
    char driverInfo[256];

    /* Core Vulkan 1.2 / 1.3 capabilities */
    int hasDynamicRendering;
    int hasSync2;
    int hasBufferDeviceAddress;
    int hasTimelineSemaphore;
    int hasDescriptorIndexing;
    int hasNativeTextures;
    int useTextureUpdateAfterBind;
    uint32_t maxTextureDimension;
    float maxTextureAnisotropy;
    int hasScalarBlockLayout;
    int hasFloat16Int8;

    /* Hardware Ray Tracing capabilities */
    int hasAccelStruct;
    int hasRayQuery;
    int hasRayTracingPipeline;
    int hasRayTracingMaintenance1;
    int hasRayTracingPositionFetch;
    int hasOpacityMicromap;
    int hasSER; /* VK_NV_ray_tracing_invocation_reorder */
    uint32_t serReorderingHint;
    uint32_t maxOpacity2StateSubdiv;
    uint32_t minAsScratchAlignment;
    uint32_t shaderGroupHandleSize;
    uint32_t maxRayRecursionDepth;

    /* Display HDR & Latency capabilities */
    int hasSwapchainColorspace;
    int hasHdrMetadata;
    int hasHdr10St2084;
    int hasScRgbLinear;
    int hasNvLowLatency2;
    int hasAmdAntiLag;
    int hasNvOpticalFlow;
    int hasNvBinaryImport;

    /* Limits */
    uint32_t maxStorageBufferRange;
    uint32_t maxComputeWorkGroupInvocations;
    uint32_t subgroupSize;
} vk_gpu_caps_t;

typedef struct vk_proc_table_s {
    /* Global */
    PFN_vkGetInstanceProcAddr                    GetInstanceProcAddr;
    PFN_vkEnumerateInstanceVersion               EnumerateInstanceVersion;
    PFN_vkEnumerateInstanceExtensionProperties   EnumerateInstanceExtensionProperties;
    PFN_vkCreateInstance                         CreateInstance;

    /* Instance */
    PFN_vkDestroyInstance                        DestroyInstance;
    PFN_vkEnumeratePhysicalDevices               EnumeratePhysicalDevices;
    PFN_vkGetPhysicalDeviceProperties            GetPhysicalDeviceProperties;
    PFN_vkGetPhysicalDeviceProperties2           GetPhysicalDeviceProperties2;
    PFN_vkGetPhysicalDeviceFeatures              GetPhysicalDeviceFeatures;
    PFN_vkGetPhysicalDeviceFeatures2             GetPhysicalDeviceFeatures2;
    PFN_vkGetPhysicalDeviceMemoryProperties      GetPhysicalDeviceMemoryProperties;
    PFN_vkGetPhysicalDeviceFormatProperties      GetPhysicalDeviceFormatProperties;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties GetPhysicalDeviceQueueFamilyProperties;
    PFN_vkEnumerateDeviceExtensionProperties     EnumerateDeviceExtensionProperties;
    PFN_vkCreateDevice                           CreateDevice;
    PFN_vkGetDeviceProcAddr                      GetDeviceProcAddr;
    PFN_vkDestroySurfaceKHR                      DestroySurfaceKHR;
    PFN_vkGetPhysicalDeviceSurfaceSupportKHR     GetPhysicalDeviceSurfaceSupportKHR;
    PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR GetPhysicalDeviceSurfaceCapabilitiesKHR;
    PFN_vkGetPhysicalDeviceSurfaceFormatsKHR     GetPhysicalDeviceSurfaceFormatsKHR;
    PFN_vkGetPhysicalDeviceSurfacePresentModesKHR GetPhysicalDeviceSurfacePresentModesKHR;
#ifdef VK_USE_PLATFORM_WIN32_KHR
    PFN_vkCreateWin32SurfaceKHR                  CreateWin32SurfaceKHR;
#endif

    /* Device core */
    PFN_vkDestroyDevice                          DestroyDevice;
    PFN_vkDeviceWaitIdle                         DeviceWaitIdle;
    PFN_vkGetDeviceQueue                         GetDeviceQueue;
    PFN_vkQueueSubmit                            QueueSubmit;
    PFN_vkQueueWaitIdle                          QueueWaitIdle;
    PFN_vkCreateCommandPool                      CreateCommandPool;
    PFN_vkDestroyCommandPool                     DestroyCommandPool;
    PFN_vkResetCommandPool                       ResetCommandPool;
    PFN_vkAllocateCommandBuffers                 AllocateCommandBuffers;
    PFN_vkFreeCommandBuffers                     FreeCommandBuffers;
    PFN_vkBeginCommandBuffer                     BeginCommandBuffer;
    PFN_vkEndCommandBuffer                       EndCommandBuffer;
    PFN_vkResetCommandBuffer                     ResetCommandBuffer;
    PFN_vkCreateFence                            CreateFence;
    PFN_vkDestroyFence                           DestroyFence;
    PFN_vkWaitForFences                          WaitForFences;
    PFN_vkResetFences                            ResetFences;
    PFN_vkCreateSemaphore                        CreateSemaphore;
    PFN_vkDestroySemaphore                       DestroySemaphore;
    PFN_vkCreateBuffer                           CreateBuffer;
    PFN_vkDestroyBuffer                          DestroyBuffer;
    PFN_vkGetBufferMemoryRequirements            GetBufferMemoryRequirements;
    PFN_vkBindBufferMemory                       BindBufferMemory;
    PFN_vkGetBufferDeviceAddress                 GetBufferDeviceAddress;
    PFN_vkCreateImage                            CreateImage;
    PFN_vkDestroyImage                           DestroyImage;
    PFN_vkGetImageMemoryRequirements             GetImageMemoryRequirements;
    PFN_vkBindImageMemory                        BindImageMemory;
    PFN_vkCreateImageView                        CreateImageView;
    PFN_vkDestroyImageView                       DestroyImageView;
    PFN_vkAllocateMemory                         AllocateMemory;
    PFN_vkFreeMemory                             FreeMemory;
    PFN_vkMapMemory                              MapMemory;
    PFN_vkUnmapMemory                            UnmapMemory;
    PFN_vkFlushMappedMemoryRanges                FlushMappedMemoryRanges;
    PFN_vkInvalidateMappedMemoryRanges           InvalidateMappedMemoryRanges;
    PFN_vkCreateSampler                          CreateSampler;
    PFN_vkDestroySampler                         DestroySampler;
    PFN_vkCreateShaderModule                     CreateShaderModule;
    PFN_vkDestroyShaderModule                    DestroyShaderModule;
    PFN_vkCreateDescriptorSetLayout              CreateDescriptorSetLayout;
    PFN_vkDestroyDescriptorSetLayout             DestroyDescriptorSetLayout;
    PFN_vkCreateDescriptorPool                   CreateDescriptorPool;
    PFN_vkDestroyDescriptorPool                  DestroyDescriptorPool;
    PFN_vkResetDescriptorPool                    ResetDescriptorPool;
    PFN_vkAllocateDescriptorSets                 AllocateDescriptorSets;
    PFN_vkUpdateDescriptorSets                   UpdateDescriptorSets;
    PFN_vkCreatePipelineLayout                   CreatePipelineLayout;
    PFN_vkDestroyPipelineLayout                  DestroyPipelineLayout;
    PFN_vkCreateComputePipelines                 CreateComputePipelines;
    PFN_vkCreateGraphicsPipelines                CreateGraphicsPipelines;
    PFN_vkDestroyPipeline                        DestroyPipeline;
    PFN_vkCmdPipelineBarrier                     CmdPipelineBarrier;
    PFN_vkCmdCopyBuffer                          CmdCopyBuffer;
    PFN_vkCmdCopyImage                           CmdCopyImage;
    PFN_vkCmdCopyImageToBuffer                   CmdCopyImageToBuffer;
    PFN_vkCmdCopyBufferToImage                   CmdCopyBufferToImage;
    PFN_vkCmdBlitImage                           CmdBlitImage;
    PFN_vkCmdClearColorImage                     CmdClearColorImage;
    PFN_vkCmdFillBuffer                          CmdFillBuffer;
    PFN_vkCmdBindPipeline                        CmdBindPipeline;
    PFN_vkCmdBindDescriptorSets                  CmdBindDescriptorSets;
    PFN_vkCmdPushConstants                       CmdPushConstants;
    PFN_vkCmdDispatch                            CmdDispatch;
    PFN_vkCmdBeginRendering                      CmdBeginRendering;
    PFN_vkCmdEndRendering                        CmdEndRendering;
    PFN_vkCmdSetViewport                         CmdSetViewport;
    PFN_vkCmdSetScissor                          CmdSetScissor;
    PFN_vkCmdBindVertexBuffers                   CmdBindVertexBuffers;
    PFN_vkCmdBindIndexBuffer                     CmdBindIndexBuffer;
    PFN_vkCmdDraw                                CmdDraw;
    PFN_vkCmdDrawIndexed                         CmdDrawIndexed;

    /* Swapchain & HDR */
    PFN_vkCreateSwapchainKHR                     CreateSwapchainKHR;
    PFN_vkDestroySwapchainKHR                    DestroySwapchainKHR;
    PFN_vkGetSwapchainImagesKHR                  GetSwapchainImagesKHR;
    PFN_vkAcquireNextImageKHR                    AcquireNextImageKHR;
    PFN_vkQueuePresentKHR                        QueuePresentKHR;
    PFN_vkSetHdrMetadataEXT                      SetHdrMetadataEXT;

    /* Acceleration Structure / RT / OMM */
    PFN_vkCreateAccelerationStructureKHR         CreateAccelerationStructureKHR;
    PFN_vkDestroyAccelerationStructureKHR        DestroyAccelerationStructureKHR;
    PFN_vkGetAccelerationStructureBuildSizesKHR  GetAccelerationStructureBuildSizesKHR;
    PFN_vkGetAccelerationStructureDeviceAddressKHR GetAccelerationStructureDeviceAddressKHR;
    PFN_vkCmdBuildAccelerationStructuresKHR      CmdBuildAccelerationStructuresKHR;
    PFN_vkCreateRayTracingPipelinesKHR           CreateRayTracingPipelinesKHR;
    PFN_vkGetRayTracingShaderGroupHandlesKHR     GetRayTracingShaderGroupHandlesKHR;
    PFN_vkCmdTraceRaysKHR                        CmdTraceRaysKHR;
    PFN_vkCreateMicromapEXT                      CreateMicromapEXT;
    PFN_vkDestroyMicromapEXT                     DestroyMicromapEXT;
    PFN_vkGetMicromapBuildSizesEXT               GetMicromapBuildSizesEXT;
    PFN_vkCmdBuildMicromapsEXT                   CmdBuildMicromapsEXT;

    /* Low Latency */
    PFN_vkSetLatencySleepModeNV                  SetLatencySleepModeNV;
    PFN_vkLatencySleepNV                         LatencySleepNV;
    PFN_vkSetLatencyMarkerNV                     SetLatencyMarkerNV;
    PFN_vkGetLatencyTimingsNV                    GetLatencyTimingsNV;
    PFN_vkQueueNotifyOutOfBandNV                 QueueNotifyOutOfBandNV;
    PFN_vkAntiLagUpdateAMD                       AntiLagUpdateAMD;
} vk_proc_table_t;

typedef struct vk_buffer_s {
    VkBuffer        buffer;
    VkDeviceMemory  memory;
    VkDeviceSize    size;
    VkDeviceAddress deviceAddress;
    void*           mapped;
} vk_buffer_t;

typedef struct vk_image_s {
    VkImage        image;
    VkImageView    view;
    VkDeviceMemory memory;
    VkFormat       format;
    uint32_t       width;
    uint32_t       height;
    uint32_t       mipLevels;
    VkDeviceSize   allocationSize;
    VkImageLayout  layout;
} vk_image_t;

typedef struct vk_swapchain_s {
    VkSwapchainKHR   handle;
    VkFormat         format;
    VkColorSpaceKHR  colorSpace;
    VkExtent2D       extent;
    uint32_t         imageCount;
    VkImage          images[VK_BACKEND_MAX_SWAPCHAIN_IMAGES];
    VkImageView      views[VK_BACKEND_MAX_SWAPCHAIN_IMAGES];
    vk_hdr_mode_t    activeHdrMode;
    float            paperWhiteNits;
    float            peakNits;
    int              hdrMetadataApplied;
    int              vsync;
} vk_swapchain_t;

typedef struct vk_context_s {
    int              initialized;
    int              headless;
    void*            loaderLib;
    vk_proc_table_t  fn;

    VkInstance       instance;
    VkPhysicalDevice physicalDevice;
    VkDevice         device;
    uint32_t         graphicsQueueFamily;
    uint32_t         computeQueueFamily;
    uint32_t         presentQueueFamily;
    VkQueue          graphicsQueue;
    VkQueue          computeQueue;
    VkQueue          presentQueue;

    VkPhysicalDeviceMemoryProperties memProps;
    vk_gpu_caps_t    caps;

    VkSurfaceKHR     surface;
    vk_swapchain_t   swapchain;

    /* Offscreen primary HDR + LDR render targets (always created for headless/probe/readback) */
    uint32_t         renderWidth;
    uint32_t         renderHeight;
    vk_image_t       offscreenHdr;     /* VK_FORMAT_R16G16B16A16_SFLOAT */
    vk_image_t       offscreenDisplay; /* VK_FORMAT_R8G8B8A8_UNORM */
    vk_buffer_t      readbackStaging;  /* Host-visible RGBA8 / RGBA16F staging buffer */

    /* Command execution */
    VkCommandPool    cmdPool;
    VkCommandBuffer  frameCmds[VK_BACKEND_FRAMES_IN_FLIGHT];
    VkFence          frameFences[VK_BACKEND_FRAMES_IN_FLIGHT];
    VkSemaphore      imageAvailSem[VK_BACKEND_FRAMES_IN_FLIGHT];
    VkSemaphore      renderDoneSem[VK_BACKEND_FRAMES_IN_FLIGHT];
    uint32_t         frameSlot;
    uint64_t         frameCounter;

    char             lastError[256];
} vk_context_t;

typedef struct vk_init_params_s {
    uint32_t      width;
    uint32_t      height;
    int           headless;           /* 1 = offscreen only (Lavapipe/tests/GL-blit bridge) */
    void*         sdlWindow;          /* Optional SDL_Window* created with SDL_WINDOW_VULKAN */
    void*         win32Hinstance;     /* Optional HINSTANCE for native Win32 surface */
    void*         win32Hwnd;          /* Optional HWND for native Win32 surface */
    vk_hdr_mode_t requestedHdrMode;
    float         paperWhiteNits;
    float         peakNits;
    int           vsync;
    int           enableValidation;
} vk_init_params_t;

/* Lifecycle */
int  vk_backend_init(vk_context_t* ctx, const vk_init_params_t* params);
void vk_backend_shutdown(vk_context_t* ctx);
int  vk_backend_resize(vk_context_t* ctx, uint32_t width, uint32_t height,
                       vk_hdr_mode_t hdrMode, float paperWhiteNits, float peakNits, int vsync);

/* Swapchain / HDR10 & scRGB metadata */
int  vk_backend_create_swapchain(vk_context_t* ctx, uint32_t width, uint32_t height,
                                 vk_hdr_mode_t hdrMode, float paperWhiteNits, float peakNits, int vsync);
void vk_backend_destroy_swapchain(vk_context_t* ctx);
int  vk_backend_apply_hdr_metadata(vk_context_t* ctx, float paperWhiteNits, float peakNits);
void vk_backend_build_hdr_metadata(vk_hdr_mode_t mode, float paperWhiteNits, float peakNits,
                                   VkHdrMetadataEXT* outMeta);

/* Offscreen target & readback */
int  vk_backend_create_offscreen_targets(vk_context_t* ctx, uint32_t width, uint32_t height);
void vk_backend_destroy_offscreen_targets(vk_context_t* ctx);
/* Borrowed top-down pixels. Consume immediately on the rendering thread, before
 * any other readback, target resize or shutdown. Never free the returned pointer. */
const uint8_t* vk_backend_borrow_rgba8(vk_context_t* ctx, uint32_t* outW, uint32_t* outH);
int  vk_backend_readback_rgba8(vk_context_t* ctx, uint8_t* outRgba, size_t outBytes,
                               uint32_t* outW, uint32_t* outH);
int  vk_backend_readback_rgba16f(vk_context_t* ctx, uint16_t* outRgba, size_t outBytes,
                               uint32_t* outW, uint32_t* outH);
int  vk_backend_readback_rgb8(vk_context_t* ctx, uint8_t* outRgb, size_t outBytes,
                              int flipVertical, uint32_t* outW, uint32_t* outH);
int  vk_backend_write_png(vk_context_t* ctx, const char* path);

/* Buffer / Image / Command helpers */
uint32_t vk_backend_find_memory_type(const vk_context_t* ctx, uint32_t typeBits, VkMemoryPropertyFlags props);
int  vk_backend_create_buffer(vk_context_t* ctx, VkDeviceSize size, VkBufferUsageFlags usage,
                              VkMemoryPropertyFlags memProps, int needDeviceAddress, vk_buffer_t* outBuf);
void vk_backend_destroy_buffer(vk_context_t* ctx, vk_buffer_t* buf);
int  vk_backend_upload_buffer(vk_context_t* ctx, vk_buffer_t* buf, const void* data, VkDeviceSize size);

int  vk_backend_create_image(vk_context_t* ctx, uint32_t width, uint32_t height, VkFormat format,
                             VkImageUsageFlags usage, VkImageAspectFlags aspect, vk_image_t* outImg);
int vk_backend_create_mip_image(vk_context_t* ctx, uint32_t width, uint32_t height, uint32_t levels,
                                VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect,
                                VkDeviceSize available, vk_image_t* outImg);
void vk_backend_destroy_image(vk_context_t* ctx, vk_image_t* img);
void vk_backend_cmd_transition_image(vk_context_t* ctx, VkCommandBuffer cmd, vk_image_t* img,
                                     VkImageLayout newLayout, VkImageAspectFlags aspect);
void vk_backend_cmd_transition_raw_image(vk_context_t* ctx, VkCommandBuffer cmd, VkImage image,
                                         VkImageLayout oldLayout, VkImageLayout newLayout,
                                         VkImageAspectFlags aspect);

VkCommandBuffer vk_backend_begin_oneshot(vk_context_t* ctx);
int  vk_backend_end_oneshot(vk_context_t* ctx, VkCommandBuffer cmd);
int  vk_backend_create_shader_module(vk_context_t* ctx, const uint32_t* words, size_t byteSize,
                                     VkShaderModule* outModule);

/* Capabilities & architecture helpers */
const char* vk_backend_vendor_name(vk_gpu_vendor_t vendor);
const char* vk_backend_arch_name(vk_gpu_arch_t arch);
const char* vk_backend_hdr_mode_name(vk_hdr_mode_t mode);
int  vk_backend_format_caps(const vk_gpu_caps_t* caps, char* outBuf, size_t outSize);
void vk_backend_classify_gpu(uint32_t vendorId, uint32_t deviceId, VkPhysicalDeviceType deviceType,
                             const char* deviceName, vk_gpu_vendor_t* outVendor, vk_gpu_arch_t* outArch);

#ifdef __cplusplus
}
#endif

#endif /* OPENJKDF2_VK_BACKEND_H */
