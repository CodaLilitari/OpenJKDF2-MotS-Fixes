/*
 * OpenJKDF2 Phase 3 — Vulkan 1.3/1.4 Runtime Backend Implementation.
 * Strictly 0BSD core: runtime-loaded Vulkan (VK_NO_PROTOTYPES).
 */
#include "vk_backend.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <dlfcn.h>
#endif

#if defined(SDL2_RENDER) && !defined(OPENJKDF2_VK_STANDALONE) && !defined(GFX_TEST_ENABLE_VULKAN)
#include <SDL.h>
#include <SDL_vulkan.h>
#define VK_BACKEND_HAS_SDL_VULKAN 1
#else
#define VK_BACKEND_HAS_SDL_VULKAN 0
#endif

static void vk_set_error(vk_context_t* ctx, const char* msg)
{
    if (!ctx) return;
    if (!msg) msg = "unknown Vulkan error";
    snprintf(ctx->lastError, sizeof(ctx->lastError), "%s", msg);
}

static int vk_stristr(const char* haystack, const char* needle)
{
    if (!haystack || !needle || !needle[0]) return 0;
    size_t nlen = strlen(needle);
    for (const char* p = haystack; *p; ++p) {
        size_t i = 0;
        while (i < nlen && p[i] &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            ++i;
        }
        if (i == nlen) return 1;
    }
    return 0;
}

static void* vk_dl_open(void)
{
#ifdef _WIN32
    return (void*)LoadLibraryA("vulkan-1.dll");
#elif defined(__APPLE__)
    void* lib = dlopen("libvulkan.1.dylib", RTLD_NOW | RTLD_LOCAL);
    if (!lib) lib = dlopen("libvulkan.dylib", RTLD_NOW | RTLD_LOCAL);
    if (!lib) lib = dlopen("libMoltenVK.dylib", RTLD_NOW | RTLD_LOCAL);
    return lib;
#else
    void* lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!lib) lib = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    return lib;
#endif
}

static void* vk_dl_sym(void* lib, const char* name)
{
    if (!lib || !name) return NULL;
#ifdef _WIN32
    return (void*)GetProcAddress((HMODULE)lib, name);
#else
    return dlsym(lib, name);
#endif
}

static void vk_dl_close(void* lib)
{
    if (!lib) return;
#ifdef _WIN32
    FreeLibrary((HMODULE)lib);
#else
    dlclose(lib);
#endif
}

#define VK_LOAD_GLOBAL(fnTable, name) \
    ((fnTable)->name = (PFN_vk##name)(fnTable)->GetInstanceProcAddr(VK_NULL_HANDLE, "vk" #name))

#define VK_LOAD_INSTANCE(fnTable, inst, name) \
    ((fnTable)->name = (PFN_vk##name)(fnTable)->GetInstanceProcAddr((inst), "vk" #name))

#define VK_LOAD_DEVICE(fnTable, dev, name) \
    ((fnTable)->name = (PFN_vk##name)(fnTable)->GetDeviceProcAddr((dev), "vk" #name))

static int vk_has_ext(const VkExtensionProperties* exts, uint32_t count, const char* name)
{
    for (uint32_t i = 0; i < count; ++i) {
        if (strcmp(exts[i].extensionName, name) == 0) {
            return 1;
        }
    }
    return 0;
}

void vk_backend_classify_gpu(uint32_t vendorId, uint32_t deviceId, VkPhysicalDeviceType deviceType,
                             const char* deviceName, vk_gpu_vendor_t* outVendor, vk_gpu_arch_t* outArch)
{
    vk_gpu_vendor_t vendor = VK_GPU_VENDOR_UNKNOWN;
    vk_gpu_arch_t arch = VK_GPU_ARCH_UNKNOWN;
    const char* name = deviceName ? deviceName : "";

    if (deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU ||
        vendorId == 0x10005u ||
        vk_stristr(name, "llvmpipe") ||
        vk_stristr(name, "lavapipe") ||
        vk_stristr(name, "swiftshader")) {
        vendor = VK_GPU_VENDOR_LAVAPIPE;
        arch = VK_GPU_ARCH_CPU_SOFTWARE;
    } else if (vendorId == 0x10DEu) {
        vendor = VK_GPU_VENDOR_NVIDIA;
        if (vk_stristr(name, "RTX 50") || vk_stristr(name, "GB20") ||
            (deviceId >= 0x2B00u && deviceId <= 0x2CFFu)) {
            arch = VK_GPU_ARCH_NVIDIA_BLACKWELL;
        } else if (vk_stristr(name, "RTX 40") || vk_stristr(name, "AD10") ||
                   (deviceId >= 0x2600u && deviceId <= 0x28FFu)) {
            arch = VK_GPU_ARCH_NVIDIA_ADA;
        } else if (vk_stristr(name, "RTX 30") || vk_stristr(name, "GA10") ||
                   (deviceId >= 0x2200u && deviceId <= 0x25FFu)) {
            arch = VK_GPU_ARCH_NVIDIA_AMPERE;
        } else if (vk_stristr(name, "RTX 20") || vk_stristr(name, "GTX 16") ||
                   (deviceId >= 0x1E00u && deviceId <= 0x21FFu)) {
            arch = VK_GPU_ARCH_NVIDIA_TURING;
        }
    } else if (vendorId == 0x1002u) {
        vendor = VK_GPU_VENDOR_AMD;
        if (vk_stristr(name, "RX 90") || vk_stristr(name, "GFX12") ||
            vk_stristr(name, "RDNA 4") || (deviceId >= 0x7550u && deviceId <= 0x759Fu)) {
            arch = VK_GPU_ARCH_AMD_RDNA4;
        } else if (vk_stristr(name, "RX 7") || vk_stristr(name, "GFX11") ||
                   vk_stristr(name, "RDNA 3") || (deviceId >= 0x7440u && deviceId <= 0x74FFu)) {
            arch = VK_GPU_ARCH_AMD_RDNA3;
        } else if (vk_stristr(name, "RX 6") || vk_stristr(name, "GFX103") ||
                   (deviceId >= 0x73A0u && deviceId <= 0x73FFu)) {
            arch = VK_GPU_ARCH_AMD_RDNA2;
        }
    } else if (vendorId == 0x8086u) {
        vendor = VK_GPU_VENDOR_INTEL;
        if (vk_stristr(name, "Arc") || vk_stristr(name, "Battlemage") || vk_stristr(name, "Alchemist")) {
            arch = VK_GPU_ARCH_INTEL_ARC;
        }
    }

    if (outVendor) *outVendor = vendor;
    if (outArch) *outArch = arch;
}

const char* vk_backend_vendor_name(vk_gpu_vendor_t vendor)
{
    switch (vendor) {
        case VK_GPU_VENDOR_NVIDIA:   return "NVIDIA";
        case VK_GPU_VENDOR_AMD:      return "AMD";
        case VK_GPU_VENDOR_INTEL:    return "Intel";
        case VK_GPU_VENDOR_LAVAPIPE: return "Mesa Lavapipe (CPU)";
        default:                     return "Unknown";
    }
}

const char* vk_backend_arch_name(vk_gpu_arch_t arch)
{
    switch (arch) {
        case VK_GPU_ARCH_NVIDIA_TURING:    return "NVIDIA Turing";
        case VK_GPU_ARCH_NVIDIA_AMPERE:    return "NVIDIA Ampere";
        case VK_GPU_ARCH_NVIDIA_ADA:       return "NVIDIA Ada Lovelace";
        case VK_GPU_ARCH_NVIDIA_BLACKWELL: return "NVIDIA Blackwell (RTX 50)";
        case VK_GPU_ARCH_AMD_RDNA2:        return "AMD RDNA 2";
        case VK_GPU_ARCH_AMD_RDNA3:        return "AMD RDNA 3";
        case VK_GPU_ARCH_AMD_RDNA4:        return "AMD RDNA 4 (FSR 4 Ready)";
        case VK_GPU_ARCH_INTEL_ARC:        return "Intel Arc";
        case VK_GPU_ARCH_CPU_SOFTWARE:     return "CPU Software Vulkan";
        default:                           return "Generic Vulkan";
    }
}

const char* vk_backend_hdr_mode_name(vk_hdr_mode_t mode)
{
    switch (mode) {
        case VK_HDR_MODE_HDR10_ST2084: return "HDR10_ST2084";
        case VK_HDR_MODE_SCRGB_LINEAR: return "scRGB_Linear";
        default:                       return "SDR_sRGB";
    }
}

int vk_backend_format_caps(const vk_gpu_caps_t* caps, char* outBuf, size_t outSize)
{
    if (!caps || !outBuf || outSize == 0) return 0;
    uint32_t major = VK_API_VERSION_MAJOR(caps->apiVersion);
    uint32_t minor = VK_API_VERSION_MINOR(caps->apiVersion);
    uint32_t patch = VK_API_VERSION_PATCH(caps->apiVersion);
    return snprintf(outBuf, outSize,
        "GPU='%s' vendor=%s(0x%04x:0x%04x) arch='%s' api=%u.%u.%u "
        "RT(AS=%d RQ=%d Pipe=%d OMM=%d SER=%d PosFetch=%d) "
        "HDR(CS=%d Meta=%d ST2084=%d scRGB=%d) "
        "Latency(NV_LL2=%d AMD_AntiLag=%d)",
        caps->deviceName,
        vk_backend_vendor_name(caps->vendor),
        (unsigned)caps->vendorId,
        (unsigned)caps->deviceId,
        vk_backend_arch_name(caps->arch),
        (unsigned)major, (unsigned)minor, (unsigned)patch,
        caps->hasAccelStruct, caps->hasRayQuery, caps->hasRayTracingPipeline,
        caps->hasOpacityMicromap, caps->hasSER, caps->hasRayTracingPositionFetch,
        caps->hasSwapchainColorspace, caps->hasHdrMetadata,
        caps->hasHdr10St2084, caps->hasScRgbLinear,
        caps->hasNvLowLatency2, caps->hasAmdAntiLag);
}

static int vk_query_device_caps(vk_context_t* ctx, VkPhysicalDevice phys, vk_gpu_caps_t* caps,
                                uint32_t* outGraphicsQ, uint32_t* outComputeQ, uint32_t* outPresentQ)
{
    memset(caps, 0, sizeof(*caps));

    uint32_t extCount = 0;
    ctx->fn.EnumerateDeviceExtensionProperties(phys, NULL, &extCount, NULL);
    VkExtensionProperties* exts = NULL;
    if (extCount > 0) {
        exts = (VkExtensionProperties*)calloc(extCount, sizeof(VkExtensionProperties));
        if (!exts) return 0;
        ctx->fn.EnumerateDeviceExtensionProperties(phys, NULL, &extCount, exts);
    }

    int extAS       = vk_has_ext(exts, extCount, VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
    int extDHO      = vk_has_ext(exts, extCount, VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
    int extRQ       = vk_has_ext(exts, extCount, VK_KHR_RAY_QUERY_EXTENSION_NAME);
    int extRTPipe   = vk_has_ext(exts, extCount, VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME);
    int extRTM1     = vk_has_ext(exts, extCount, VK_KHR_RAY_TRACING_MAINTENANCE_1_EXTENSION_NAME);
    int extPosFetch = vk_has_ext(exts, extCount, VK_KHR_RAY_TRACING_POSITION_FETCH_EXTENSION_NAME);
    int extOMM      = vk_has_ext(exts, extCount, VK_EXT_OPACITY_MICROMAP_EXTENSION_NAME);
    int extSER      = vk_has_ext(exts, extCount, VK_NV_RAY_TRACING_INVOCATION_REORDER_EXTENSION_NAME);
    int extHdrMeta  = vk_has_ext(exts, extCount, VK_EXT_HDR_METADATA_EXTENSION_NAME);
    int extNvLL2    = vk_has_ext(exts, extCount, VK_NV_LOW_LATENCY_2_EXTENSION_NAME);
    int extAmdAL    = vk_has_ext(exts, extCount, VK_AMD_ANTI_LAG_EXTENSION_NAME);
    int extNvOF     = vk_has_ext(exts, extCount, "VK_NV_optical_flow");
    int extNvBin    = vk_has_ext(exts, extCount, "VK_NVX_binary_import");
    free(exts);

    /* Properties2 chain */
    VkPhysicalDeviceProperties2 props2;
    memset(&props2, 0, sizeof(props2));
    props2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;

    VkPhysicalDeviceDriverProperties drvProps;
    memset(&drvProps, 0, sizeof(drvProps));
    drvProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;

    VkPhysicalDeviceSubgroupProperties subProps;
    memset(&subProps, 0, sizeof(subProps));
    subProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;

    VkPhysicalDeviceAccelerationStructurePropertiesKHR asProps;
    memset(&asProps, 0, sizeof(asProps));
    asProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;

    VkPhysicalDeviceRayTracingPipelinePropertiesKHR rtPipeProps;
    memset(&rtPipeProps, 0, sizeof(rtPipeProps));
    rtPipeProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_PROPERTIES_KHR;

    VkPhysicalDeviceOpacityMicromapPropertiesEXT ommProps;
    memset(&ommProps, 0, sizeof(ommProps));
    ommProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_OPACITY_MICROMAP_PROPERTIES_EXT;

    VkPhysicalDeviceRayTracingInvocationReorderPropertiesNV serProps;
    memset(&serProps, 0, sizeof(serProps));
    serProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_INVOCATION_REORDER_PROPERTIES_NV;

    VkPhysicalDeviceDescriptorIndexingProperties indexing = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_PROPERTIES
    };
    void** pNextTail = &props2.pNext;
    *pNextTail = &indexing; pNextTail = &indexing.pNext;
    *pNextTail = &drvProps; pNextTail = &drvProps.pNext;
    *pNextTail = &subProps; pNextTail = &subProps.pNext;
    if (extAS) { *pNextTail = &asProps; pNextTail = &asProps.pNext; }
    if (extRTPipe) { *pNextTail = &rtPipeProps; pNextTail = &rtPipeProps.pNext; }
    if (extOMM) { *pNextTail = &ommProps; pNextTail = &ommProps.pNext; }
    if (extSER) { *pNextTail = &serProps; pNextTail = &serProps.pNext; }

    if (ctx->fn.GetPhysicalDeviceProperties2) {
        ctx->fn.GetPhysicalDeviceProperties2(phys, &props2);
    } else {
        ctx->fn.GetPhysicalDeviceProperties(phys, &props2.properties);
    }

    caps->apiVersion = props2.properties.apiVersion;
    caps->driverVersion = props2.properties.driverVersion;
    caps->vendorId = props2.properties.vendorID;
    caps->deviceId = props2.properties.deviceID;
    caps->deviceType = props2.properties.deviceType;
    snprintf(caps->deviceName, sizeof(caps->deviceName), "%s", props2.properties.deviceName);
    snprintf(caps->driverName, sizeof(caps->driverName), "%s", drvProps.driverName);
    snprintf(caps->driverInfo, sizeof(caps->driverInfo), "%s", drvProps.driverInfo);
    caps->maxStorageBufferRange = props2.properties.limits.maxStorageBufferRange;
    caps->maxComputeWorkGroupInvocations = props2.properties.limits.maxComputeWorkGroupInvocations;
    caps->subgroupSize = subProps.subgroupSize ? subProps.subgroupSize : 32;

    vk_backend_classify_gpu(caps->vendorId, caps->deviceId, caps->deviceType,
                            caps->deviceName, &caps->vendor, &caps->arch);

    /* Features2 chain */
    VkPhysicalDeviceFeatures2 feats2;
    memset(&feats2, 0, sizeof(feats2));
    feats2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;

    VkPhysicalDeviceVulkan12Features f12;
    memset(&f12, 0, sizeof(f12));
    f12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;

    VkPhysicalDeviceVulkan13Features f13;
    memset(&f13, 0, sizeof(f13));
    f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;

    VkPhysicalDeviceAccelerationStructureFeaturesKHR fAS;
    memset(&fAS, 0, sizeof(fAS));
    fAS.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;

    VkPhysicalDeviceRayQueryFeaturesKHR fRQ;
    memset(&fRQ, 0, sizeof(fRQ));
    fRQ.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;

    VkPhysicalDeviceRayTracingPipelineFeaturesKHR fRTPipe;
    memset(&fRTPipe, 0, sizeof(fRTPipe));
    fRTPipe.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR;

    VkPhysicalDeviceOpacityMicromapFeaturesEXT fOMM;
    memset(&fOMM, 0, sizeof(fOMM));
    fOMM.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_OPACITY_MICROMAP_FEATURES_EXT;

    VkPhysicalDeviceRayTracingInvocationReorderFeaturesNV fSER;
    memset(&fSER, 0, sizeof(fSER));
    fSER.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_INVOCATION_REORDER_FEATURES_NV;

    VkPhysicalDeviceAntiLagFeaturesAMD fAL;
    memset(&fAL, 0, sizeof(fAL));
    fAL.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ANTI_LAG_FEATURES_AMD;

    void** fTail = &feats2.pNext;
    if (caps->apiVersion >= VK_API_VERSION_1_2) {
        *fTail = &f12; fTail = &f12.pNext;
    }
    if (caps->apiVersion >= VK_API_VERSION_1_3) {
        *fTail = &f13; fTail = &f13.pNext;
    }
    if (extAS) { *fTail = &fAS; fTail = &fAS.pNext; }
    if (extRQ) { *fTail = &fRQ; fTail = &fRQ.pNext; }
    if (extRTPipe) { *fTail = &fRTPipe; fTail = &fRTPipe.pNext; }
    if (extOMM) { *fTail = &fOMM; fTail = &fOMM.pNext; }
    if (extSER) { *fTail = &fSER; fTail = &fSER.pNext; }
    if (extAmdAL) { *fTail = &fAL; fTail = &fAL.pNext; }

    if (ctx->fn.GetPhysicalDeviceFeatures2) {
        ctx->fn.GetPhysicalDeviceFeatures2(phys, &feats2);
    }

    /* The bundled SPIR-V 1.6 shaders use dynamic rendering with five color
     * attachments and the SVGF pass binds ten storage images, including RG16F.
     * Skip unsuitable adapters before ranking them or creating pipelines. */
    if (caps->apiVersion < VK_API_VERSION_1_3 || !f13.dynamicRendering || !f13.shaderDemoteToHelperInvocation ||
        !feats2.features.shaderStorageImageExtendedFormats ||
        props2.properties.limits.maxColorAttachments < 5 ||
        props2.properties.limits.maxFragmentOutputAttachments < 5 ||
        props2.properties.limits.maxPerStageDescriptorStorageImages < 10 ||
        props2.properties.limits.maxDescriptorSetStorageImages < 10) return 0;

    caps->hasDynamicRendering      = (f13.dynamicRendering == VK_TRUE) ? 1 : 0;
    caps->hasSync2                 = (f13.synchronization2 == VK_TRUE) ? 1 : 0;
    caps->hasBufferDeviceAddress   = (f12.bufferDeviceAddress == VK_TRUE) ? 1 : 0;
    caps->hasTimelineSemaphore     = (f12.timelineSemaphore == VK_TRUE) ? 1 : 0;
    caps->hasDescriptorIndexing    = (f12.descriptorIndexing == VK_TRUE) ? 1 : 0;
    /* Native materials use one sampler and a partially populated image
     * array in set 1. Leave room for set 0, including the RT bindings.
     * Some drivers expose large arrays only in update-after-bind pools. */
    const VkPhysicalDeviceLimits* limits = &props2.properties.limits;
    const uint32_t imageCount = VK_NATIVE_TEXTURE_COUNT + 1u;
    const uint32_t resources = VK_NATIVE_TEXTURE_COUNT + 12u;
    int regular = limits->maxPerStageDescriptorSampledImages >= imageCount &&
                  limits->maxDescriptorSetSampledImages >= imageCount &&
                  limits->maxPerStageResources >= resources;
    int extended = f12.descriptorBindingSampledImageUpdateAfterBind &&
                   indexing.maxPerStageDescriptorUpdateAfterBindSampledImages >= imageCount &&
                   indexing.maxDescriptorSetUpdateAfterBindSampledImages >= imageCount &&
                   indexing.maxPerStageUpdateAfterBindResources >= resources &&
                   indexing.maxUpdateAfterBindDescriptorsInAllPools >= imageCount;
    VkFormatProperties rgba;
    ctx->fn.GetPhysicalDeviceFormatProperties(phys, VK_FORMAT_R8G8B8A8_UNORM, &rgba);
    const VkFormatFeatureFlags blit = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT |
                                      VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    caps->hasNativeTextures = caps->hasDescriptorIndexing &&
                              f12.shaderSampledImageArrayNonUniformIndexing &&
                              f12.descriptorBindingPartiallyBound && (regular || extended) &&
                              (rgba.optimalTilingFeatures & blit) == blit;
    caps->useTextureUpdateAfterBind = caps->hasNativeTextures && !regular;
    caps->maxTextureDimension = limits->maxImageDimension2D;
    caps->maxTextureAnisotropy = feats2.features.samplerAnisotropy ? limits->maxSamplerAnisotropy : 1.0f;
    caps->hasScalarBlockLayout     = (f12.scalarBlockLayout == VK_TRUE) ? 1 : 0;
    caps->hasFloat16Int8           = (f12.shaderFloat16 == VK_TRUE) ? 1 : 0;

    caps->hasAccelStruct           = (extAS && extDHO && fAS.accelerationStructure == VK_TRUE && caps->hasBufferDeviceAddress) ? 1 : 0;
    caps->hasRayQuery              = (caps->hasAccelStruct && extRQ && fRQ.rayQuery == VK_TRUE) ? 1 : 0;
    caps->hasRayTracingPipeline    = (caps->hasAccelStruct && extRTPipe && fRTPipe.rayTracingPipeline == VK_TRUE) ? 1 : 0;
    caps->hasRayTracingMaintenance1= (caps->hasAccelStruct && extRTM1) ? 1 : 0;
    caps->hasRayTracingPositionFetch = (caps->hasAccelStruct && extPosFetch) ? 1 : 0;
    caps->hasOpacityMicromap       = (caps->hasAccelStruct && extOMM && fOMM.micromap == VK_TRUE) ? 1 : 0;
    caps->hasSER                   = (caps->hasAccelStruct && extSER && fSER.rayTracingInvocationReorder == VK_TRUE) ? 1 : 0;
    caps->serReorderingHint        = (uint32_t)serProps.rayTracingInvocationReorderReorderingHint;
    caps->maxOpacity2StateSubdiv   = ommProps.maxOpacity2StateSubdivisionLevel;
    caps->minAsScratchAlignment    = asProps.minAccelerationStructureScratchOffsetAlignment
                                         ? asProps.minAccelerationStructureScratchOffsetAlignment : 256u;
    caps->shaderGroupHandleSize    = rtPipeProps.shaderGroupHandleSize;
    caps->maxRayRecursionDepth     = rtPipeProps.maxRayRecursionDepth;

    caps->hasHdrMetadata           = extHdrMeta ? 1 : 0;
    caps->hasNvLowLatency2         = extNvLL2 ? 1 : 0;
    caps->hasAmdAntiLag            = (extAmdAL && fAL.antiLag == VK_TRUE) ? 1 : 0;
    caps->hasNvOpticalFlow         = extNvOF ? 1 : 0;
    caps->hasNvBinaryImport        = extNvBin ? 1 : 0;

    /* Find graphics/compute/present queue families */
    uint32_t qCount = 0;
    ctx->fn.GetPhysicalDeviceQueueFamilyProperties(phys, &qCount, NULL);
    if (qCount == 0) return 0;

    VkQueueFamilyProperties* qProps = (VkQueueFamilyProperties*)calloc(qCount, sizeof(VkQueueFamilyProperties));
    if (!qProps) return 0;
    ctx->fn.GetPhysicalDeviceQueueFamilyProperties(phys, &qCount, qProps);

    uint32_t gfxQ = UINT32_MAX, cmpQ = UINT32_MAX, prsQ = UINT32_MAX;
    for (uint32_t i = 0; i < qCount; ++i) {
        VkQueueFlags fl = qProps[i].queueFlags;
        if ((fl & VK_QUEUE_GRAPHICS_BIT) && (fl & VK_QUEUE_COMPUTE_BIT)) {
            if (gfxQ == UINT32_MAX) gfxQ = i;
        }
        if ((fl & VK_QUEUE_COMPUTE_BIT) && cmpQ == UINT32_MAX) {
            cmpQ = i;
        }
        if (ctx->surface != VK_NULL_HANDLE && ctx->fn.GetPhysicalDeviceSurfaceSupportKHR) {
            VkBool32 supported = VK_FALSE;
            if (ctx->fn.GetPhysicalDeviceSurfaceSupportKHR(phys, i, ctx->surface, &supported) == VK_SUCCESS && supported) {
                if (prsQ == UINT32_MAX || i == gfxQ) prsQ = i;
            }
        }
    }
    /* Compute passes are submitted in the same command buffer as graphics. */
    if (cmpQ == UINT32_MAX) cmpQ = gfxQ;
    if (prsQ == UINT32_MAX) prsQ = gfxQ;
    free(qProps);

    if (gfxQ == UINT32_MAX) return 0;
    if (outGraphicsQ) *outGraphicsQ = gfxQ;
    if (outComputeQ)  *outComputeQ  = cmpQ;
    if (outPresentQ)  *outPresentQ  = prsQ;
    return 1;
}

static int vk_score_device(const vk_gpu_caps_t* caps)
{
    int score = 0;
    switch (caps->deviceType) {
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:   score += 10000; break;
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: score += 2000;  break;
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:    score += 1000;  break;
        case VK_PHYSICAL_DEVICE_TYPE_CPU:            score += 100;   break;
        default:                                     score += 50;    break;
    }
    if (caps->apiVersion >= VK_API_VERSION_1_3) score += 1000;
    if (caps->hasDynamicRendering && caps->hasSync2) score += 500;
    if (caps->hasAccelStruct && caps->hasRayQuery) score += 5000;
    if (caps->hasOpacityMicromap) score += 1000;
    if (caps->hasSER) score += 1000;
    if (caps->arch == VK_GPU_ARCH_NVIDIA_BLACKWELL || caps->arch == VK_GPU_ARCH_AMD_RDNA4) score += 500;
    return score;
}

uint32_t vk_backend_find_memory_type(const vk_context_t* ctx, uint32_t typeBits, VkMemoryPropertyFlags props)
{
    if (!ctx) return UINT32_MAX;
    for (uint32_t i = 0; i < ctx->memProps.memoryTypeCount; ++i) {
        if ((typeBits & (1u << i)) && ((ctx->memProps.memoryTypes[i].propertyFlags & props) == props)) {
            return i;
        }
    }
    return UINT32_MAX;
}

int vk_backend_create_buffer(vk_context_t* ctx, VkDeviceSize size, VkBufferUsageFlags usage,
                             VkMemoryPropertyFlags memProps, int needDeviceAddress, vk_buffer_t* outBuf)
{
    if (!ctx || !outBuf || size == 0) return 0;
    memset(outBuf, 0, sizeof(*outBuf));

    if (needDeviceAddress && ctx->caps.hasBufferDeviceAddress) {
        usage |= VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    }

    VkBufferCreateInfo bci;
    memset(&bci, 0, sizeof(bci));
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = size;
    bci.usage = usage;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (ctx->fn.CreateBuffer(ctx->device, &bci, NULL, &outBuf->buffer) != VK_SUCCESS) {
        return 0;
    }

    VkMemoryRequirements req;
    ctx->fn.GetBufferMemoryRequirements(ctx->device, outBuf->buffer, &req);

    uint32_t memType = vk_backend_find_memory_type(ctx, req.memoryTypeBits, memProps);
    if (memType == UINT32_MAX && (memProps & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
        /* Device locality is optional. Callers directly access mapped memory
         * without explicit flush/invalidate, so visibility and coherence are required. */
        memType = vk_backend_find_memory_type(ctx, req.memoryTypeBits, memProps & ~VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    }
    if (memType == UINT32_MAX) {
        ctx->fn.DestroyBuffer(ctx->device, outBuf->buffer, NULL);
        memset(outBuf, 0, sizeof(*outBuf));
        return 0;
    }

    VkMemoryAllocateFlagsInfo allocFlags;
    memset(&allocFlags, 0, sizeof(allocFlags));
    allocFlags.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO;
    allocFlags.flags = (usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT)
                           ? VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT : 0;

    VkMemoryAllocateInfo mai;
    memset(&mai, 0, sizeof(mai));
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.pNext = allocFlags.flags ? &allocFlags : NULL;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = memType;

    if (ctx->fn.AllocateMemory(ctx->device, &mai, NULL, &outBuf->memory) != VK_SUCCESS) {
        ctx->fn.DestroyBuffer(ctx->device, outBuf->buffer, NULL);
        memset(outBuf, 0, sizeof(*outBuf));
        return 0;
    }

    if (ctx->fn.BindBufferMemory(ctx->device, outBuf->buffer, outBuf->memory, 0) != VK_SUCCESS) {
        ctx->fn.FreeMemory(ctx->device, outBuf->memory, NULL);
        ctx->fn.DestroyBuffer(ctx->device, outBuf->buffer, NULL);
        memset(outBuf, 0, sizeof(*outBuf));
        return 0;
    }

    outBuf->size = size;
    if ((memProps & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0) {
        if (ctx->fn.MapMemory(ctx->device, outBuf->memory, 0, size, 0, &outBuf->mapped) != VK_SUCCESS) {
            outBuf->mapped = NULL;
            vk_backend_destroy_buffer(ctx, outBuf);
            return 0;
        }
    }
    if ((usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) && ctx->fn.GetBufferDeviceAddress) {
        VkBufferDeviceAddressInfo bdai;
        memset(&bdai, 0, sizeof(bdai));
        bdai.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
        bdai.buffer = outBuf->buffer;
        outBuf->deviceAddress = ctx->fn.GetBufferDeviceAddress(ctx->device, &bdai);
    }
    return 1;
}

void vk_backend_destroy_buffer(vk_context_t* ctx, vk_buffer_t* buf)
{
    if (!ctx || !buf || ctx->device == VK_NULL_HANDLE) return;
    if (buf->mapped && buf->memory != VK_NULL_HANDLE) {
        ctx->fn.UnmapMemory(ctx->device, buf->memory);
    }
    if (buf->buffer != VK_NULL_HANDLE) {
        ctx->fn.DestroyBuffer(ctx->device, buf->buffer, NULL);
    }
    if (buf->memory != VK_NULL_HANDLE) {
        ctx->fn.FreeMemory(ctx->device, buf->memory, NULL);
    }
    memset(buf, 0, sizeof(*buf));
}

int vk_backend_upload_buffer(vk_context_t* ctx, vk_buffer_t* buf, const void* data, VkDeviceSize size)
{
    if (!ctx || !buf || !data || size == 0 || size > buf->size) return 0;
    if (buf->mapped) {
        memcpy(buf->mapped, data, (size_t)size);
        return 1;
    }

    vk_buffer_t staging;
    if (!vk_backend_create_buffer(ctx, size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                  0, &staging)) {
        return 0;
    }
    memcpy(staging.mapped, data, (size_t)size);

    VkCommandBuffer cmd = vk_backend_begin_oneshot(ctx);
    if (cmd == VK_NULL_HANDLE) {
        vk_backend_destroy_buffer(ctx, &staging);
        return 0;
    }
    VkBufferCopy region;
    region.srcOffset = 0;
    region.dstOffset = 0;
    region.size = size;
    ctx->fn.CmdCopyBuffer(cmd, staging.buffer, buf->buffer, 1, &region);
    int ok = vk_backend_end_oneshot(ctx, cmd);
    vk_backend_destroy_buffer(ctx, &staging);
    return ok;
}

int vk_backend_create_image(vk_context_t* ctx, uint32_t width, uint32_t height, VkFormat format,
                            VkImageUsageFlags usage, VkImageAspectFlags aspect, vk_image_t* outImg)
{
    return vk_backend_create_mip_image(ctx, width, height, 1, format, usage, aspect,
                                       VK_WHOLE_SIZE, outImg);
}

int vk_backend_create_mip_image(vk_context_t* ctx, uint32_t width, uint32_t height, uint32_t levels,
                                VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect,
                                VkDeviceSize available, vk_image_t* outImg)
{
    if (!ctx || !outImg || !width || !height || !levels) return 0;
    memset(outImg, 0, sizeof(*outImg));

    VkImageCreateInfo ici;
    memset(&ici, 0, sizeof(ici));
    ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = format;
    ici.extent.width = width;
    ici.extent.height = height;
    ici.extent.depth = 1;
    ici.mipLevels = levels;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = usage;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    if (ctx->fn.CreateImage(ctx->device, &ici, NULL, &outImg->image) != VK_SUCCESS) {
        return 0;
    }

    VkMemoryRequirements req;
    ctx->fn.GetImageMemoryRequirements(ctx->device, outImg->image, &req);
    if (req.size > available) {
        ctx->fn.DestroyImage(ctx->device, outImg->image, NULL);
        memset(outImg, 0, sizeof(*outImg));
        return 0;
    }

    uint32_t memType = vk_backend_find_memory_type(ctx, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (memType == UINT32_MAX) {
        memType = vk_backend_find_memory_type(ctx, req.memoryTypeBits, 0);
    }
    if (memType == UINT32_MAX) {
        ctx->fn.DestroyImage(ctx->device, outImg->image, NULL);
        memset(outImg, 0, sizeof(*outImg));
        return 0;
    }

    VkMemoryAllocateInfo mai;
    memset(&mai, 0, sizeof(mai));
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = memType;

    if (ctx->fn.AllocateMemory(ctx->device, &mai, NULL, &outImg->memory) != VK_SUCCESS) {
        ctx->fn.DestroyImage(ctx->device, outImg->image, NULL);
        memset(outImg, 0, sizeof(*outImg));
        return 0;
    }

    if (ctx->fn.BindImageMemory(ctx->device, outImg->image, outImg->memory, 0) != VK_SUCCESS) {
        ctx->fn.FreeMemory(ctx->device, outImg->memory, NULL);
        ctx->fn.DestroyImage(ctx->device, outImg->image, NULL);
        memset(outImg, 0, sizeof(*outImg));
        return 0;
    }

    VkImageViewCreateInfo ivci;
    memset(&ivci, 0, sizeof(ivci));
    ivci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    ivci.image = outImg->image;
    ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    ivci.format = format;
    ivci.subresourceRange.aspectMask = aspect;
    ivci.subresourceRange.baseMipLevel = 0;
    ivci.subresourceRange.levelCount = levels;
    ivci.subresourceRange.baseArrayLayer = 0;
    ivci.subresourceRange.layerCount = 1;

    if (ctx->fn.CreateImageView(ctx->device, &ivci, NULL, &outImg->view) != VK_SUCCESS) {
        ctx->fn.FreeMemory(ctx->device, outImg->memory, NULL);
        ctx->fn.DestroyImage(ctx->device, outImg->image, NULL);
        memset(outImg, 0, sizeof(*outImg));
        return 0;
    }

    outImg->format = format;
    outImg->width = width;
    outImg->height = height;
    outImg->mipLevels = levels;
    outImg->allocationSize = req.size;
    outImg->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    return 1;
}

void vk_backend_destroy_image(vk_context_t* ctx, vk_image_t* img)
{
    if (!ctx || !img || ctx->device == VK_NULL_HANDLE) return;
    if (img->view != VK_NULL_HANDLE) ctx->fn.DestroyImageView(ctx->device, img->view, NULL);
    if (img->image != VK_NULL_HANDLE) ctx->fn.DestroyImage(ctx->device, img->image, NULL);
    if (img->memory != VK_NULL_HANDLE) ctx->fn.FreeMemory(ctx->device, img->memory, NULL);
    memset(img, 0, sizeof(*img));
}

void vk_backend_cmd_transition_raw_image(vk_context_t* ctx, VkCommandBuffer cmd, VkImage image,
                                         VkImageLayout oldLayout, VkImageLayout newLayout,
                                         VkImageAspectFlags aspect)
{
    if (!ctx || image == VK_NULL_HANDLE || oldLayout == newLayout) return;

    VkImageMemoryBarrier barrier;
    memset(&barrier, 0, sizeof(barrier));
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = oldLayout;
    barrier.newLayout = newLayout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = aspect;
    barrier.subresourceRange.baseMipLevel = 0;
    barrier.subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS;
    barrier.subresourceRange.baseArrayLayer = 0;
    barrier.subresourceRange.layerCount = 1;
    barrier.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_MEMORY_READ_BIT;
    barrier.dstAccessMask = VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_MEMORY_READ_BIT;

    ctx->fn.CmdPipelineBarrier(cmd,
        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
        0, 0, NULL, 0, NULL, 1, &barrier);
}

void vk_backend_cmd_transition_image(vk_context_t* ctx, VkCommandBuffer cmd, vk_image_t* img,
                                     VkImageLayout newLayout, VkImageAspectFlags aspect)
{
    if (!ctx || !img) return;
    vk_backend_cmd_transition_raw_image(ctx, cmd, img->image, img->layout, newLayout, aspect);
    img->layout = newLayout;
}

VkCommandBuffer vk_backend_begin_oneshot(vk_context_t* ctx)
{
    if (!ctx || ctx->cmdPool == VK_NULL_HANDLE) return VK_NULL_HANDLE;

    VkCommandBufferAllocateInfo cbai;
    memset(&cbai, 0, sizeof(cbai));
    cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbai.commandPool = ctx->cmdPool;
    cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = 1;

    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (ctx->fn.AllocateCommandBuffers(ctx->device, &cbai, &cmd) != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }

    VkCommandBufferBeginInfo bi;
    memset(&bi, 0, sizeof(bi));
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (ctx->fn.BeginCommandBuffer(cmd, &bi) != VK_SUCCESS) {
        ctx->fn.FreeCommandBuffers(ctx->device, ctx->cmdPool, 1, &cmd);
        return VK_NULL_HANDLE;
    }
    return cmd;
}

int vk_backend_end_oneshot(vk_context_t* ctx, VkCommandBuffer cmd)
{
    if (!ctx || cmd == VK_NULL_HANDLE) return 0;
    if (ctx->fn.EndCommandBuffer(cmd) != VK_SUCCESS) {
        ctx->fn.FreeCommandBuffers(ctx->device, ctx->cmdPool, 1, &cmd);
        return 0;
    }

    VkFenceCreateInfo fci;
    memset(&fci, 0, sizeof(fci));
    fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    VkFence fence = VK_NULL_HANDLE;
    if (ctx->fn.CreateFence(ctx->device, &fci, NULL, &fence) != VK_SUCCESS) {
        ctx->fn.FreeCommandBuffers(ctx->device, ctx->cmdPool, 1, &cmd);
        return 0;
    }

    VkSubmitInfo si;
    memset(&si, 0, sizeof(si));
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;

    VkResult res = ctx->fn.QueueSubmit(ctx->graphicsQueue, 1, &si, fence);
    if (res == VK_SUCCESS) {
        res = ctx->fn.WaitForFences(ctx->device, 1, &fence, VK_TRUE, UINT64_MAX);
    }

    ctx->fn.DestroyFence(ctx->device, fence, NULL);
    ctx->fn.FreeCommandBuffers(ctx->device, ctx->cmdPool, 1, &cmd);
    return (res == VK_SUCCESS) ? 1 : 0;
}

int vk_backend_create_shader_module(vk_context_t* ctx, const uint32_t* words, size_t byteSize,
                                    VkShaderModule* outModule)
{
    if (!ctx || !words || byteSize == 0 || (byteSize % 4u) != 0 || !outModule) return 0;
    VkShaderModuleCreateInfo smci;
    memset(&smci, 0, sizeof(smci));
    smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    smci.codeSize = byteSize;
    smci.pCode = words;
    return (ctx->fn.CreateShaderModule(ctx->device, &smci, NULL, outModule) == VK_SUCCESS) ? 1 : 0;
}

void vk_backend_build_hdr_metadata(vk_hdr_mode_t mode, float paperWhiteNits, float peakNits,
                                   VkHdrMetadataEXT* outMeta)
{
    if (!outMeta) return;
    memset(outMeta, 0, sizeof(*outMeta));
    outMeta->sType = VK_STRUCTURE_TYPE_HDR_METADATA_EXT;

    if (paperWhiteNits < 80.0f) paperWhiteNits = 80.0f;
    if (paperWhiteNits > 400.0f) paperWhiteNits = 400.0f;
    if (peakNits < 400.0f) peakNits = 400.0f;
    if (peakNits > 2000.0f) peakNits = 2000.0f;

    if (mode == VK_HDR_MODE_HDR10_ST2084) {
        /* ITU-R BT.2020 mastering primaries + D65 white point */
        outMeta->displayPrimaryRed.x   = 0.708f;
        outMeta->displayPrimaryRed.y   = 0.292f;
        outMeta->displayPrimaryGreen.x = 0.170f;
        outMeta->displayPrimaryGreen.y = 0.797f;
        outMeta->displayPrimaryBlue.x  = 0.131f;
        outMeta->displayPrimaryBlue.y  = 0.046f;
    } else {
        /* ITU-R BT.709 / scRGB primaries + D65 white point */
        outMeta->displayPrimaryRed.x   = 0.640f;
        outMeta->displayPrimaryRed.y   = 0.330f;
        outMeta->displayPrimaryGreen.x = 0.300f;
        outMeta->displayPrimaryGreen.y = 0.600f;
        outMeta->displayPrimaryBlue.x  = 0.150f;
        outMeta->displayPrimaryBlue.y  = 0.060f;
    }
    outMeta->whitePoint.x = 0.3127f;
    outMeta->whitePoint.y = 0.3290f;
    outMeta->maxLuminance = peakNits;
    outMeta->minLuminance = 0.001f;
    outMeta->maxContentLightLevel = peakNits;
    float maxFall = paperWhiteNits * 1.5f;
    if (maxFall > peakNits) maxFall = peakNits;
    outMeta->maxFrameAverageLightLevel = maxFall;
}

int vk_backend_apply_hdr_metadata(vk_context_t* ctx, float paperWhiteNits, float peakNits)
{
    if (!ctx || ctx->swapchain.handle == VK_NULL_HANDLE) return 0;
    if (ctx->swapchain.activeHdrMode == VK_HDR_MODE_SDR) return 0;
    if (!ctx->caps.hasHdrMetadata || !ctx->fn.SetHdrMetadataEXT) return 0;

    VkHdrMetadataEXT meta;
    vk_backend_build_hdr_metadata(ctx->swapchain.activeHdrMode, paperWhiteNits, peakNits, &meta);
    ctx->fn.SetHdrMetadataEXT(ctx->device, 1, &ctx->swapchain.handle, &meta);
    ctx->swapchain.paperWhiteNits = paperWhiteNits;
    ctx->swapchain.peakNits = peakNits;
    ctx->swapchain.hdrMetadataApplied = 1;
    return 1;
}

void vk_backend_destroy_swapchain(vk_context_t* ctx)
{
    if (!ctx || ctx->device == VK_NULL_HANDLE) return;
    for (uint32_t i = 0; i < ctx->swapchain.imageCount; ++i) {
        if (ctx->swapchain.views[i] != VK_NULL_HANDLE) {
            ctx->fn.DestroyImageView(ctx->device, ctx->swapchain.views[i], NULL);
        }
    }
    if (ctx->swapchain.handle != VK_NULL_HANDLE && ctx->fn.DestroySwapchainKHR) {
        ctx->fn.DestroySwapchainKHR(ctx->device, ctx->swapchain.handle, NULL);
    }
    memset(&ctx->swapchain, 0, sizeof(ctx->swapchain));
}

int vk_backend_create_swapchain(vk_context_t* ctx, uint32_t width, uint32_t height,
                                vk_hdr_mode_t hdrMode, float paperWhiteNits, float peakNits, int vsync)
{
    if (!ctx || ctx->surface == VK_NULL_HANDLE || !ctx->fn.CreateSwapchainKHR) {
        return 0;
    }

    VkSurfaceCapabilitiesKHR surfCaps;
    if (ctx->fn.GetPhysicalDeviceSurfaceCapabilitiesKHR(ctx->physicalDevice, ctx->surface, &surfCaps) != VK_SUCCESS) {
        vk_set_error(ctx, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR failed");
        return 0;
    }

    uint32_t fmtCount = 0;
    ctx->fn.GetPhysicalDeviceSurfaceFormatsKHR(ctx->physicalDevice, ctx->surface, &fmtCount, NULL);
    if (fmtCount == 0) {
        vk_set_error(ctx, "No Vulkan surface formats reported");
        return 0;
    }
    VkSurfaceFormatKHR* fmts = (VkSurfaceFormatKHR*)calloc(fmtCount, sizeof(VkSurfaceFormatKHR));
    if (!fmts) return 0;
    ctx->fn.GetPhysicalDeviceSurfaceFormatsKHR(ctx->physicalDevice, ctx->surface, &fmtCount, fmts);

    /* Probe HDR10 ST.2084 and scRGB linear support on this surface */
    ctx->caps.hasHdr10St2084 = 0;
    ctx->caps.hasScRgbLinear = 0;
    VkSurfaceFormatKHR chosen = fmts[0];
    vk_hdr_mode_t activeMode = VK_HDR_MODE_SDR;

    int foundHdr10 = -1, foundScRgb = -1, foundSdr = -1;
    for (uint32_t i = 0; i < fmtCount; ++i) {
        if (fmts[i].colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT &&
            (fmts[i].format == VK_FORMAT_A2B10G10R10_UNORM_PACK32 ||
             fmts[i].format == VK_FORMAT_A2R10G10B10_UNORM_PACK32)) {
            ctx->caps.hasHdr10St2084 = 1;
            if (foundHdr10 < 0 || fmts[i].format == VK_FORMAT_A2B10G10R10_UNORM_PACK32) {
                foundHdr10 = (int)i;
            }
        }
        if (fmts[i].colorSpace == VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT &&
            fmts[i].format == VK_FORMAT_R16G16B16A16_SFLOAT) {
            ctx->caps.hasScRgbLinear = 1;
            if (foundScRgb < 0) foundScRgb = (int)i;
        }
        if (fmts[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR &&
            (fmts[i].format == VK_FORMAT_B8G8R8A8_UNORM || fmts[i].format == VK_FORMAT_R8G8B8A8_UNORM)) {
            if (foundSdr < 0) foundSdr = (int)i;
        }
    }

    if (hdrMode == VK_HDR_MODE_HDR10_ST2084 && foundHdr10 >= 0) {
        chosen = fmts[foundHdr10];
        activeMode = VK_HDR_MODE_HDR10_ST2084;
    } else if (hdrMode == VK_HDR_MODE_SCRGB_LINEAR && foundScRgb >= 0) {
        chosen = fmts[foundScRgb];
        activeMode = VK_HDR_MODE_SCRGB_LINEAR;
    } else if (hdrMode == VK_HDR_MODE_HDR10_ST2084 && foundScRgb >= 0) {
        chosen = fmts[foundScRgb];
        activeMode = VK_HDR_MODE_SCRGB_LINEAR;
    } else if (foundSdr >= 0) {
        chosen = fmts[foundSdr];
        activeMode = VK_HDR_MODE_SDR;
    }
    free(fmts);

    uint32_t pmCount = 0;
    ctx->fn.GetPhysicalDeviceSurfacePresentModesKHR(ctx->physicalDevice, ctx->surface, &pmCount, NULL);
    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
    if (pmCount > 0 && !vsync) {
        VkPresentModeKHR* pms = (VkPresentModeKHR*)calloc(pmCount, sizeof(VkPresentModeKHR));
        if (pms) {
            ctx->fn.GetPhysicalDeviceSurfacePresentModesKHR(ctx->physicalDevice, ctx->surface, &pmCount, pms);
            for (uint32_t i = 0; i < pmCount; ++i) {
                if (pms[i] == VK_PRESENT_MODE_MAILBOX_KHR) { presentMode = VK_PRESENT_MODE_MAILBOX_KHR; break; }
                if (pms[i] == VK_PRESENT_MODE_IMMEDIATE_KHR) { presentMode = VK_PRESENT_MODE_IMMEDIATE_KHR; }
            }
            free(pms);
        }
    }

    VkExtent2D extent;
    if (surfCaps.currentExtent.width != UINT32_MAX && surfCaps.currentExtent.width > 0) {
        extent = surfCaps.currentExtent;
    } else {
        extent.width = width;
        extent.height = height;
        if (extent.width < surfCaps.minImageExtent.width) extent.width = surfCaps.minImageExtent.width;
        if (extent.width > surfCaps.maxImageExtent.width) extent.width = surfCaps.maxImageExtent.width;
        if (extent.height < surfCaps.minImageExtent.height) extent.height = surfCaps.minImageExtent.height;
        if (extent.height > surfCaps.maxImageExtent.height) extent.height = surfCaps.maxImageExtent.height;
    }

    uint32_t imgCount = surfCaps.minImageCount + 1;
    if (surfCaps.maxImageCount > 0 && imgCount > surfCaps.maxImageCount) {
        imgCount = surfCaps.maxImageCount;
    }
    if (imgCount > VK_BACKEND_MAX_SWAPCHAIN_IMAGES) {
        imgCount = VK_BACKEND_MAX_SWAPCHAIN_IMAGES;
    }

    VkSwapchainKHR oldSwapchain = ctx->swapchain.handle;

    VkSwapchainLatencyCreateInfoNV nvLatInfo;
    memset(&nvLatInfo, 0, sizeof(nvLatInfo));
    nvLatInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_LATENCY_CREATE_INFO_NV;
    nvLatInfo.latencyModeEnable = VK_TRUE;

    VkSwapchainCreateInfoKHR sci;
    memset(&sci, 0, sizeof(sci));
    sci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    sci.pNext = ctx->caps.hasNvLowLatency2 ? &nvLatInfo : NULL;
    sci.surface = ctx->surface;
    sci.minImageCount = imgCount;
    sci.imageFormat = chosen.format;
    sci.imageColorSpace = chosen.colorSpace;
    sci.imageExtent = extent;
    sci.imageArrayLayers = 1;
    sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (surfCaps.supportedUsageFlags & VK_IMAGE_USAGE_STORAGE_BIT) {
        sci.imageUsage |= VK_IMAGE_USAGE_STORAGE_BIT;
    }

    uint32_t qIndices[2] = { ctx->graphicsQueueFamily, ctx->presentQueueFamily };
    if (ctx->graphicsQueueFamily != ctx->presentQueueFamily) {
        sci.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        sci.queueFamilyIndexCount = 2;
        sci.pQueueFamilyIndices = qIndices;
    } else {
        sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    }
    sci.preTransform = surfCaps.currentTransform;
    sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    sci.presentMode = presentMode;
    sci.clipped = VK_TRUE;
    sci.oldSwapchain = oldSwapchain;

    VkSwapchainKHR newSc = VK_NULL_HANDLE;
    if (ctx->fn.CreateSwapchainKHR(ctx->device, &sci, NULL, &newSc) != VK_SUCCESS) {
        vk_set_error(ctx, "vkCreateSwapchainKHR failed");
        return 0;
    }

    if (oldSwapchain != VK_NULL_HANDLE) {
        vk_backend_destroy_swapchain(ctx);
    }

    ctx->swapchain.handle = newSc;
    ctx->swapchain.format = chosen.format;
    ctx->swapchain.colorSpace = chosen.colorSpace;
    ctx->swapchain.extent = extent;
    ctx->swapchain.activeHdrMode = activeMode;
    ctx->swapchain.paperWhiteNits = paperWhiteNits;
    ctx->swapchain.peakNits = peakNits;
    ctx->swapchain.vsync = vsync;

    uint32_t actualCount = 0;
    ctx->fn.GetSwapchainImagesKHR(ctx->device, newSc, &actualCount, NULL);
    if (actualCount > VK_BACKEND_MAX_SWAPCHAIN_IMAGES) actualCount = VK_BACKEND_MAX_SWAPCHAIN_IMAGES;
    ctx->fn.GetSwapchainImagesKHR(ctx->device, newSc, &actualCount, ctx->swapchain.images);
    ctx->swapchain.imageCount = actualCount;

    for (uint32_t i = 0; i < actualCount; ++i) {
        VkImageViewCreateInfo ivci;
        memset(&ivci, 0, sizeof(ivci));
        ivci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        ivci.image = ctx->swapchain.images[i];
        ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        ivci.format = chosen.format;
        ivci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        ivci.subresourceRange.levelCount = 1;
        ivci.subresourceRange.layerCount = 1;
        ctx->fn.CreateImageView(ctx->device, &ivci, NULL, &ctx->swapchain.views[i]);
    }

    if (activeMode != VK_HDR_MODE_SDR) {
        vk_backend_apply_hdr_metadata(ctx, paperWhiteNits, peakNits);
    }
    return 1;
}

void vk_backend_destroy_offscreen_targets(vk_context_t* ctx)
{
    if (!ctx) return;
    vk_backend_destroy_image(ctx, &ctx->offscreenHdr);
    vk_backend_destroy_image(ctx, &ctx->offscreenDisplay);
    vk_backend_destroy_buffer(ctx, &ctx->readbackStaging);
}

// Added: the CPU reads every byte of the finished picture. The first coherent
// heap can be uncached, which is fine for uploads but very slow for readback.
// Keep coherence mandatory since the mapped range is read without invalidation.
static int vk_create_readback_buffer(vk_context_t* ctx, VkDeviceSize bytes, vk_buffer_t* out)
{
    const VkMemoryPropertyFlags required = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                           VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    return vk_backend_create_buffer(ctx, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                    required | VK_MEMORY_PROPERTY_HOST_CACHED_BIT, 0, out) ||
           vk_backend_create_buffer(ctx, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                    required, 0, out);
}

int vk_backend_create_offscreen_targets(vk_context_t* ctx, uint32_t width, uint32_t height)
{
    if (!ctx || width == 0 || height == 0) return 0;
    vk_backend_destroy_offscreen_targets(ctx);

    VkImageUsageFlags hdrUsage = VK_IMAGE_USAGE_STORAGE_BIT |
                                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                 VK_IMAGE_USAGE_SAMPLED_BIT |
                                 VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                 VK_IMAGE_USAGE_TRANSFER_DST_BIT;

    if (!vk_backend_create_image(ctx, width, height, VK_FORMAT_R16G16B16A16_SFLOAT,
                                 hdrUsage, VK_IMAGE_ASPECT_COLOR_BIT, &ctx->offscreenHdr)) {
        vk_set_error(ctx, "Failed to create RGBA16F offscreen HDR target");
        return 0;
    }

    VkImageUsageFlags ldrUsage = VK_IMAGE_USAGE_STORAGE_BIT |
                                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                 VK_IMAGE_USAGE_SAMPLED_BIT |
                                 VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                 VK_IMAGE_USAGE_TRANSFER_DST_BIT;

    if (!vk_backend_create_image(ctx, width, height, VK_FORMAT_R8G8B8A8_UNORM,
                                 ldrUsage, VK_IMAGE_ASPECT_COLOR_BIT, &ctx->offscreenDisplay)) {
        vk_backend_destroy_offscreen_targets(ctx);
        vk_set_error(ctx, "Failed to create RGBA8 offscreen display target");
        return 0;
    }

    VkDeviceSize stagingBytes = (VkDeviceSize)width * (VkDeviceSize)height * 4u;
    if (!vk_create_readback_buffer(ctx, stagingBytes, &ctx->readbackStaging)) {
        vk_backend_destroy_offscreen_targets(ctx);
        vk_set_error(ctx, "Failed to create RGBA8 readback staging buffer");
        return 0;
    }

    ctx->renderWidth = width;
    ctx->renderHeight = height;
    return 1;
}

// Altered: share the synchronous transfer between owned copies and the GL presenter.
static int vk_backend_stage_readback(vk_context_t* ctx, vk_image_t* image, size_t pixelBytes,
                                     size_t outBytes, uint32_t* outW, uint32_t* outH, size_t* byteCount)
{
    if (!ctx || !ctx->initialized) return 0;
    uint32_t w = image->width, h = image->height;
    if (!w || !h || w > SIZE_MAX / h / pixelBytes || !image->image ||
        image->layout == VK_IMAGE_LAYOUT_UNDEFINED) return 0;
    size_t needed = (size_t)w * h * pixelBytes;
    if (outBytes < needed || !ctx->readbackStaging.mapped) return 0;
    /* Only scRGB needs a larger buffer. Keep the SDR path intact on OOM. */
    if (ctx->readbackStaging.size < needed) {
        vk_buffer_t staging;
        if (!vk_create_readback_buffer(ctx, needed, &staging)) return 0;
        vk_backend_destroy_buffer(ctx, &ctx->readbackStaging);
        ctx->readbackStaging = staging;
    }

    VkCommandBuffer cmd = vk_backend_begin_oneshot(ctx);
    if (cmd == VK_NULL_HANDLE) return 0;

    VkImageLayout prevLayout = image->layout;
    vk_backend_cmd_transition_image(ctx, cmd, image,
                                    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);

    VkBufferImageCopy region;
    memset(&region, 0, sizeof(region));
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.mipLevel = 0;
    region.imageSubresource.baseArrayLayer = 0;
    region.imageSubresource.layerCount = 1;
    region.imageExtent.width = w;
    region.imageExtent.height = h;
    region.imageExtent.depth = 1;

    ctx->fn.CmdCopyImageToBuffer(cmd, image->image,
                                 VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                 ctx->readbackStaging.buffer, 1, &region);

    vk_backend_cmd_transition_image(ctx, cmd, image, prevLayout, VK_IMAGE_ASPECT_COLOR_BIT);

    if (!vk_backend_end_oneshot(ctx, cmd)) return 0;

    if (byteCount) *byteCount = needed;
    if (outW) *outW = w;
    if (outH) *outH = h;
    return 1;
}

static int vk_backend_readback(vk_context_t* ctx, vk_image_t* image, size_t pixelBytes,
                               void* outRgba, size_t outBytes, uint32_t* outW, uint32_t* outH)
{
    size_t needed;
    if (!outRgba || !vk_backend_stage_readback(ctx, image, pixelBytes, outBytes, outW, outH, &needed))
        return 0;
    memcpy(outRgba, ctx->readbackStaging.mapped, needed);
    return 1;
}

const uint8_t* vk_backend_borrow_rgba8(vk_context_t* ctx, uint32_t* outW, uint32_t* outH)
{
    if (!ctx || !vk_backend_stage_readback(ctx, &ctx->offscreenDisplay, 4, SIZE_MAX, outW, outH, NULL))
        return NULL;
    return (const uint8_t*)ctx->readbackStaging.mapped;
}

int vk_backend_readback_rgba8(vk_context_t* ctx, uint8_t* outRgba, size_t outBytes,
                              uint32_t* outW, uint32_t* outH)
{
    return ctx && vk_backend_readback(ctx, &ctx->offscreenDisplay, 4, outRgba, outBytes, outW, outH);
}

int vk_backend_readback_rgba16f(vk_context_t* ctx, uint16_t* outRgba, size_t outBytes,
                              uint32_t* outW, uint32_t* outH)
{
    return ctx && vk_backend_readback(ctx, &ctx->offscreenHdr, 8, outRgba, outBytes, outW, outH);
}

int vk_backend_readback_rgb8(vk_context_t* ctx, uint8_t* outRgb, size_t outBytes,
                             int flipVertical, uint32_t* outW, uint32_t* outH)
{
    if (!ctx || !ctx->initialized || !outRgb) return 0;
    uint32_t w = ctx->renderWidth;
    uint32_t h = ctx->renderHeight;
    size_t rgbBytes = (size_t)w * (size_t)h * 3u;
    size_t rgbaBytes = (size_t)w * (size_t)h * 4u;
    if (w == 0 || h == 0 || outBytes < rgbBytes) return 0;

    uint8_t* rgba = (uint8_t*)malloc(rgbaBytes);
    if (!rgba) return 0;

    if (!vk_backend_readback_rgba8(ctx, rgba, rgbaBytes, NULL, NULL)) {
        free(rgba);
        return 0;
    }

    for (uint32_t y = 0; y < h; ++y) {
        uint32_t srcY = flipVertical ? (h - 1u - y) : y;
        const uint8_t* srcRow = rgba + (size_t)srcY * (size_t)w * 4u;
        uint8_t* dstRow = outRgb + (size_t)y * (size_t)w * 3u;
        for (uint32_t x = 0; x < w; ++x) {
            dstRow[x * 3u + 0u] = srcRow[x * 4u + 0u];
            dstRow[x * 3u + 1u] = srcRow[x * 4u + 1u];
            dstRow[x * 3u + 2u] = srcRow[x * 4u + 2u];
        }
    }
    free(rgba);

    if (outW) *outW = w;
    if (outH) *outH = h;
    return 1;
}

static void vk_write_be32(uint8_t out[4], uint32_t v)
{
    out[0] = (uint8_t)((v >> 24) & 0xFFu);
    out[1] = (uint8_t)((v >> 16) & 0xFFu);
    out[2] = (uint8_t)((v >>  8) & 0xFFu);
    out[3] = (uint8_t)((v >>  0) & 0xFFu);
}

static int vk_png_write_chunk(FILE* fp, const char tag[4], const uint8_t* payload, uint32_t len)
{
    uint8_t hdr[8];
    vk_write_be32(hdr, len);
    memcpy(hdr + 4, tag, 4);
    if (fwrite(hdr, 1, 8, fp) != 8) return 0;
    if (len > 0 && fwrite(payload, 1, len, fp) != len) return 0;

    uint32_t crc = 0xFFFFFFFFu;
    for (int i = 0; i < 4; ++i) {
        crc ^= (uint32_t)(uint8_t)tag[i];
        for (int b = 0; b < 8; ++b) crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1u)));
    }
    for (uint32_t i = 0; i < len; ++i) {
        crc ^= (uint32_t)payload[i];
        for (int b = 0; b < 8; ++b) crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1u)));
    }
    crc ^= 0xFFFFFFFFu;
    uint8_t crcBe[4];
    vk_write_be32(crcBe, crc);
    return fwrite(crcBe, 1, 4, fp) == 4;
}

/* Self-contained 0BSD PNG writer (ISO/IEC 15948 + RFC 1950/1951 stored deflate blocks).
 * Works with zero libpng link dependency across game, unit tests, and Win64 standalone probes. */
int vk_backend_write_png(vk_context_t* ctx, const char* path)
{
    if (!ctx || !ctx->initialized || !path || !path[0]) return 0;
    uint32_t w = ctx->renderWidth;
    uint32_t h = ctx->renderHeight;
    if (w == 0 || h == 0 || w > 8192u || h > 8192u) return 0;

    size_t rgbBytes = (size_t)w * (size_t)h * 3u;
    uint8_t* rgb = (uint8_t*)malloc(rgbBytes);
    if (!rgb) return 0;

    if (!vk_backend_readback_rgb8(ctx, rgb, rgbBytes, 0, NULL, NULL)) {
        free(rgb);
        return 0;
    }

    size_t rowStride = 1u + (size_t)w * 3u;
    size_t rawBytes  = rowStride * (size_t)h;
    uint8_t* raw = (uint8_t*)malloc(rawBytes);
    if (!raw) { free(rgb); return 0; }

    uint32_t adlerA = 1u, adlerB = 0u;
    for (uint32_t y = 0; y < h; ++y) {
        uint8_t* dst = raw + (size_t)y * rowStride;
        dst[0] = 0u; /* PNG filter None */
        memcpy(dst + 1, rgb + (size_t)y * (size_t)w * 3u, (size_t)w * 3u);
        for (size_t i = 0; i < rowStride; ++i) {
            adlerA = (adlerA + dst[i]) % 65521u;
            adlerB = (adlerB + adlerA) % 65521u;
        }
    }
    free(rgb);

    size_t numBlocks = (rawBytes + 65534u) / 65535u;
    if (numBlocks == 0) numBlocks = 1u;
    size_t zlibBytes = 2u + rawBytes + numBlocks * 5u + 4u;
    uint8_t* zbuf = (uint8_t*)malloc(zlibBytes);
    if (!zbuf) { free(raw); return 0; }

    size_t zp = 0;
    zbuf[zp++] = 0x78u;
    zbuf[zp++] = 0x01u;
    size_t off = 0;
    while (off < rawBytes) {
        size_t chunkLen = rawBytes - off;
        if (chunkLen > 65535u) chunkLen = 65535u;
        uint8_t isFinal = (off + chunkLen >= rawBytes) ? 1u : 0u;
        uint16_t len16  = (uint16_t)chunkLen;
        uint16_t nlen16 = (uint16_t)(~len16);
        zbuf[zp++] = isFinal;
        zbuf[zp++] = (uint8_t)(len16 & 0xFFu);
        zbuf[zp++] = (uint8_t)((len16 >> 8) & 0xFFu);
        zbuf[zp++] = (uint8_t)(nlen16 & 0xFFu);
        zbuf[zp++] = (uint8_t)((nlen16 >> 8) & 0xFFu);
        memcpy(zbuf + zp, raw + off, chunkLen);
        zp += chunkLen;
        off += chunkLen;
    }
    free(raw);
    vk_write_be32(zbuf + zp, (adlerB << 16) | adlerA);
    zp += 4u;

    FILE* fp = fopen(path, "wb");
    if (!fp) { free(zbuf); return 0; }

    static const uint8_t pngSig[8] = { 137u, 80u, 78u, 71u, 13u, 10u, 26u, 10u };
    uint8_t ihdr[13];
    vk_write_be32(ihdr + 0, w);
    vk_write_be32(ihdr + 4, h);
    ihdr[8] = 8u;  /* 8-bit depth */
    ihdr[9] = 2u;  /* RGB */
    ihdr[10] = 0u; /* Deflate */
    ihdr[11] = 0u; /* Adaptive filter */
    ihdr[12] = 0u; /* Non-interlaced */

    int ok = (fwrite(pngSig, 1, 8, fp) == 8) &&
             vk_png_write_chunk(fp, "IHDR", ihdr, 13u) &&
             vk_png_write_chunk(fp, "IDAT", zbuf, (uint32_t)zp) &&
             vk_png_write_chunk(fp, "IEND", NULL, 0u) &&
             !ferror(fp);
    if (fclose(fp) != 0) ok = 0;
    free(zbuf);
    return ok;
}

int vk_backend_init(vk_context_t* ctx, const vk_init_params_t* params)
{
    if (!ctx) return 0;
    memset(ctx, 0, sizeof(*ctx));
    ctx->graphicsQueueFamily = UINT32_MAX;
    ctx->computeQueueFamily  = UINT32_MAX;
    ctx->presentQueueFamily  = UINT32_MAX;

    uint32_t reqW = (params && params->width > 0) ? params->width : 640u;
    uint32_t reqH = (params && params->height > 0) ? params->height : 480u;
    ctx->headless = (params == NULL || params->headless || (!params->sdlWindow && !params->win32Hwnd)) ? 1 : 0;

    ctx->loaderLib = vk_dl_open();
    if (!ctx->loaderLib) {
        vk_set_error(ctx, "Vulkan runtime loader (libvulkan.so.1 / vulkan-1.dll) not found");
        return 0;
    }

    ctx->fn.GetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)vk_dl_sym(ctx->loaderLib, "vkGetInstanceProcAddr");
    if (!ctx->fn.GetInstanceProcAddr) {
        vk_set_error(ctx, "vkGetInstanceProcAddr missing from Vulkan loader");
        vk_backend_shutdown(ctx);
        return 0;
    }

    VK_LOAD_GLOBAL(&ctx->fn, EnumerateInstanceVersion);
    VK_LOAD_GLOBAL(&ctx->fn, EnumerateInstanceExtensionProperties);
    VK_LOAD_GLOBAL(&ctx->fn, CreateInstance);
    if (!ctx->fn.CreateInstance || !ctx->fn.EnumerateInstanceExtensionProperties) {
        vk_set_error(ctx, "Core Vulkan global functions missing");
        vk_backend_shutdown(ctx);
        return 0;
    }

    uint32_t instApiVersion = VK_API_VERSION_1_0;
    if (ctx->fn.EnumerateInstanceVersion) {
        ctx->fn.EnumerateInstanceVersion(&instApiVersion);
    }
    uint32_t requestedApi = (instApiVersion >= VK_API_VERSION_1_3) ? VK_API_VERSION_1_3 : instApiVersion;
    if (requestedApi < VK_API_VERSION_1_3) {
        vk_set_error(ctx, "Vulkan instance API version < 1.3");
        vk_backend_shutdown(ctx);
        return 0;
    }

    uint32_t availInstExtCount = 0;
    ctx->fn.EnumerateInstanceExtensionProperties(NULL, &availInstExtCount, NULL);
    VkExtensionProperties* availInstExts = NULL;
    if (availInstExtCount > 0) {
        availInstExts = (VkExtensionProperties*)calloc(availInstExtCount, sizeof(VkExtensionProperties));
        if (availInstExts) {
            ctx->fn.EnumerateInstanceExtensionProperties(NULL, &availInstExtCount, availInstExts);
        }
    }

    const char* instExts[32];
    uint32_t instExtCount = 0;

    int wantSurface = !ctx->headless;
#if VK_BACKEND_HAS_SDL_VULKAN
    if (wantSurface && params && params->sdlWindow) {
        SDL_WindowFlags wflags = SDL_GetWindowFlags((SDL_Window*)params->sdlWindow);
        if ((wflags & SDL_WINDOW_VULKAN) != 0) {
            Uint32 sdlExtCount = 0;
#if SDL_MAJOR_VERSION >= 3
            char const* const* sdlExts = SDL_Vulkan_GetInstanceExtensions(&sdlExtCount);
            if (sdlExts) {
                for (Uint32 i = 0; i < sdlExtCount && instExtCount < 28; ++i) {
                    if (vk_has_ext(availInstExts, availInstExtCount, sdlExts[i])) {
                        instExts[instExtCount++] = sdlExts[i];
                    }
                }
            }
#else
            if (SDL_Vulkan_GetInstanceExtensions((SDL_Window*)params->sdlWindow, &sdlExtCount, NULL) &&
                sdlExtCount > 0 && sdlExtCount < 28) {
                SDL_Vulkan_GetInstanceExtensions((SDL_Window*)params->sdlWindow, &sdlExtCount, instExts);
                instExtCount = sdlExtCount;
            }
#endif
        } else {
            /* Window is an OpenGL window; run headless offscreen Vulkan and bridge cleanly */
            wantSurface = 0;
            ctx->headless = 1;
        }
    }
#endif

#ifdef VK_USE_PLATFORM_WIN32_KHR
    if (wantSurface && params && params->win32Hwnd && instExtCount == 0) {
        if (vk_has_ext(availInstExts, availInstExtCount, VK_KHR_SURFACE_EXTENSION_NAME) &&
            vk_has_ext(availInstExts, availInstExtCount, VK_KHR_WIN32_SURFACE_EXTENSION_NAME)) {
            instExts[instExtCount++] = VK_KHR_SURFACE_EXTENSION_NAME;
            instExts[instExtCount++] = VK_KHR_WIN32_SURFACE_EXTENSION_NAME;
        }
    }
#endif

    int hasColorspaceExt = vk_has_ext(availInstExts, availInstExtCount, VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
    if (hasColorspaceExt && instExtCount < 31) {
        /* Enable VK_EXT_swapchain_colorspace whenever available (needs VK_KHR_surface too) */
        int alreadySurface = 0;
        for (uint32_t i = 0; i < instExtCount; ++i) {
            if (strcmp(instExts[i], VK_KHR_SURFACE_EXTENSION_NAME) == 0) alreadySurface = 1;
        }
        if (alreadySurface || vk_has_ext(availInstExts, availInstExtCount, VK_KHR_SURFACE_EXTENSION_NAME)) {
            if (!alreadySurface && instExtCount < 30) {
                instExts[instExtCount++] = VK_KHR_SURFACE_EXTENSION_NAME;
            }
            instExts[instExtCount++] = VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME;
        } else {
            hasColorspaceExt = 0;
        }
    }

    free(availInstExts);

    VkApplicationInfo appInfo;
    memset(&appInfo, 0, sizeof(appInfo));
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = "OpenJKDF2";
    appInfo.applicationVersion = VK_MAKE_API_VERSION(0, 1, 0, 0);
    appInfo.pEngineName = "OpenJKDF2-VulkanRT";
    appInfo.engineVersion = VK_MAKE_API_VERSION(0, 3, 0, 0);
    appInfo.apiVersion = requestedApi;

    VkInstanceCreateInfo ici;
    memset(&ici, 0, sizeof(ici));
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo = &appInfo;
    ici.enabledExtensionCount = instExtCount;
    ici.ppEnabledExtensionNames = instExtCount ? instExts : NULL;

    if (ctx->fn.CreateInstance(&ici, NULL, &ctx->instance) != VK_SUCCESS) {
        vk_set_error(ctx, "vkCreateInstance failed");
        vk_backend_shutdown(ctx);
        return 0;
    }

    /* Load instance-level functions */
    VK_LOAD_INSTANCE(&ctx->fn, ctx->instance, DestroyInstance);
    VK_LOAD_INSTANCE(&ctx->fn, ctx->instance, EnumeratePhysicalDevices);
    VK_LOAD_INSTANCE(&ctx->fn, ctx->instance, GetPhysicalDeviceProperties);
    VK_LOAD_INSTANCE(&ctx->fn, ctx->instance, GetPhysicalDeviceProperties2);
    VK_LOAD_INSTANCE(&ctx->fn, ctx->instance, GetPhysicalDeviceFeatures);
    VK_LOAD_INSTANCE(&ctx->fn, ctx->instance, GetPhysicalDeviceFeatures2);
    VK_LOAD_INSTANCE(&ctx->fn, ctx->instance, GetPhysicalDeviceMemoryProperties);
    VK_LOAD_INSTANCE(&ctx->fn, ctx->instance, GetPhysicalDeviceFormatProperties);
    VK_LOAD_INSTANCE(&ctx->fn, ctx->instance, GetPhysicalDeviceQueueFamilyProperties);
    VK_LOAD_INSTANCE(&ctx->fn, ctx->instance, EnumerateDeviceExtensionProperties);
    VK_LOAD_INSTANCE(&ctx->fn, ctx->instance, CreateDevice);
    VK_LOAD_INSTANCE(&ctx->fn, ctx->instance, GetDeviceProcAddr);
    VK_LOAD_INSTANCE(&ctx->fn, ctx->instance, DestroySurfaceKHR);
    VK_LOAD_INSTANCE(&ctx->fn, ctx->instance, GetPhysicalDeviceSurfaceSupportKHR);
    VK_LOAD_INSTANCE(&ctx->fn, ctx->instance, GetPhysicalDeviceSurfaceCapabilitiesKHR);
    VK_LOAD_INSTANCE(&ctx->fn, ctx->instance, GetPhysicalDeviceSurfaceFormatsKHR);
    VK_LOAD_INSTANCE(&ctx->fn, ctx->instance, GetPhysicalDeviceSurfacePresentModesKHR);
#ifdef VK_USE_PLATFORM_WIN32_KHR
    VK_LOAD_INSTANCE(&ctx->fn, ctx->instance, CreateWin32SurfaceKHR);
#endif

    /* Create surface if requested */
    if (wantSurface && params) {
#if VK_BACKEND_HAS_SDL_VULKAN
        if (params->sdlWindow) {
#if SDL_MAJOR_VERSION >= 3
            if (!SDL_Vulkan_CreateSurface((SDL_Window*)params->sdlWindow, ctx->instance, NULL, &ctx->surface)) {
                ctx->surface = VK_NULL_HANDLE;
            }
#else
            if (!SDL_Vulkan_CreateSurface((SDL_Window*)params->sdlWindow, ctx->instance, &ctx->surface)) {
                ctx->surface = VK_NULL_HANDLE;
            }
#endif
        }
#endif
#ifdef VK_USE_PLATFORM_WIN32_KHR
        if (ctx->surface == VK_NULL_HANDLE && params->win32Hwnd && ctx->fn.CreateWin32SurfaceKHR) {
            VkWin32SurfaceCreateInfoKHR wsci;
            memset(&wsci, 0, sizeof(wsci));
            wsci.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
            wsci.hinstance = params->win32Hinstance ? (HINSTANCE)params->win32Hinstance : GetModuleHandleA(NULL);
            wsci.hwnd = (HWND)params->win32Hwnd;
            if (ctx->fn.CreateWin32SurfaceKHR(ctx->instance, &wsci, NULL, &ctx->surface) != VK_SUCCESS) {
                ctx->surface = VK_NULL_HANDLE;
            }
        }
#endif
        if (ctx->surface == VK_NULL_HANDLE) {
            ctx->headless = 1;
        }
    }

    /* Enumerate and score physical devices */
    uint32_t devCount = 0;
    ctx->fn.EnumeratePhysicalDevices(ctx->instance, &devCount, NULL);
    if (devCount == 0) {
        vk_set_error(ctx, "No Vulkan physical devices available");
        vk_backend_shutdown(ctx);
        return 0;
    }

    VkPhysicalDevice* physDevs = (VkPhysicalDevice*)calloc(devCount, sizeof(VkPhysicalDevice));
    if (!physDevs) {
        vk_backend_shutdown(ctx);
        return 0;
    }
    ctx->fn.EnumeratePhysicalDevices(ctx->instance, &devCount, physDevs);

    const char* envDevice = getenv("OPENJKDF2_VK_DEVICE");
    int bestIdx = -1;
    int bestScore = -1;
    vk_gpu_caps_t bestCaps;
    uint32_t bestGfxQ = UINT32_MAX, bestCmpQ = UINT32_MAX, bestPrsQ = UINT32_MAX;
    memset(&bestCaps, 0, sizeof(bestCaps));

    for (uint32_t i = 0; i < devCount; ++i) {
        vk_gpu_caps_t c;
        uint32_t gq = UINT32_MAX, cq = UINT32_MAX, pq = UINT32_MAX;
        if (!vk_query_device_caps(ctx, physDevs[i], &c, &gq, &cq, &pq)) continue;
        c.hasSwapchainColorspace = hasColorspaceExt;

        int score = vk_score_device(&c);
        if (envDevice && envDevice[0]) {
            char idxStr[16];
            snprintf(idxStr, sizeof(idxStr), "%u", (unsigned)i);
            if (strcmp(envDevice, idxStr) == 0 || vk_stristr(c.deviceName, envDevice)) {
                score += 1000000;
            }
        }
        if (score > bestScore) {
            bestScore = score;
            bestIdx = (int)i;
            bestCaps = c;
            bestGfxQ = gq;
            bestCmpQ = cq;
            bestPrsQ = pq;
        }
    }

    if (bestIdx < 0) {
        free(physDevs);
        vk_set_error(ctx, "No suitable Vulkan physical device found");
        vk_backend_shutdown(ctx);
        return 0;
    }

    ctx->physicalDevice = physDevs[bestIdx];
    ctx->caps = bestCaps;
    ctx->graphicsQueueFamily = bestGfxQ;
    ctx->computeQueueFamily  = bestCmpQ;
    ctx->presentQueueFamily  = bestPrsQ;
    free(physDevs);

    ctx->fn.GetPhysicalDeviceMemoryProperties(ctx->physicalDevice, &ctx->memProps);

    /* Query device extension list again to enable exact supported set */
    uint32_t devExtCount = 0;
    ctx->fn.EnumerateDeviceExtensionProperties(ctx->physicalDevice, NULL, &devExtCount, NULL);
    VkExtensionProperties* devExts = NULL;
    if (devExtCount > 0) {
        devExts = (VkExtensionProperties*)calloc(devExtCount, sizeof(VkExtensionProperties));
        if (devExts) {
            ctx->fn.EnumerateDeviceExtensionProperties(ctx->physicalDevice, NULL, &devExtCount, devExts);
        }
    }

    const char* enabledExts[32];
    uint32_t enabledExtCount = 0;

    if (ctx->surface != VK_NULL_HANDLE && vk_has_ext(devExts, devExtCount, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
        enabledExts[enabledExtCount++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    }
    if (ctx->caps.hasAccelStruct) {
        enabledExts[enabledExtCount++] = VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME;
        enabledExts[enabledExtCount++] = VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME;
        if (ctx->caps.hasRayQuery) {
            enabledExts[enabledExtCount++] = VK_KHR_RAY_QUERY_EXTENSION_NAME;
        }
        if (ctx->caps.hasRayTracingPipeline) {
            enabledExts[enabledExtCount++] = VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME;
        }
        if (ctx->caps.hasRayTracingMaintenance1) {
            enabledExts[enabledExtCount++] = VK_KHR_RAY_TRACING_MAINTENANCE_1_EXTENSION_NAME;
        }
        if (ctx->caps.hasRayTracingPositionFetch) {
            enabledExts[enabledExtCount++] = VK_KHR_RAY_TRACING_POSITION_FETCH_EXTENSION_NAME;
        }
        if (ctx->caps.hasOpacityMicromap) {
            enabledExts[enabledExtCount++] = VK_EXT_OPACITY_MICROMAP_EXTENSION_NAME;
        }
        if (ctx->caps.hasSER) {
            enabledExts[enabledExtCount++] = VK_NV_RAY_TRACING_INVOCATION_REORDER_EXTENSION_NAME;
        }
    }
    if (ctx->caps.hasHdrMetadata && ctx->surface != VK_NULL_HANDLE) {
        enabledExts[enabledExtCount++] = VK_EXT_HDR_METADATA_EXTENSION_NAME;
    }
    if (ctx->caps.hasNvLowLatency2 && ctx->surface != VK_NULL_HANDLE) {
        enabledExts[enabledExtCount++] = VK_NV_LOW_LATENCY_2_EXTENSION_NAME;
    }
    if (ctx->caps.hasAmdAntiLag) {
        enabledExts[enabledExtCount++] = VK_AMD_ANTI_LAG_EXTENSION_NAME;
    }
    free(devExts);

    /* Build queue create infos (deduplicated families) */
    float queuePrio = 1.0f;
    VkDeviceQueueCreateInfo qInfos[3];
    uint32_t qInfoCount = 0;
    uint32_t uniqueFams[3];
    uint32_t famCands[3] = { ctx->graphicsQueueFamily, ctx->computeQueueFamily, ctx->presentQueueFamily };
    for (int i = 0; i < 3; ++i) {
        int dup = 0;
        for (uint32_t j = 0; j < qInfoCount; ++j) {
            if (uniqueFams[j] == famCands[i]) { dup = 1; break; }
        }
        if (!dup) {
            uniqueFams[qInfoCount] = famCands[i];
            memset(&qInfos[qInfoCount], 0, sizeof(VkDeviceQueueCreateInfo));
            qInfos[qInfoCount].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
            qInfos[qInfoCount].queueFamilyIndex = famCands[i];
            qInfos[qInfoCount].queueCount = 1;
            qInfos[qInfoCount].pQueuePriorities = &queuePrio;
            qInfoCount++;
        }
    }

    /* Enable only queried & confirmed features */
    VkPhysicalDeviceFeatures2 enFeats2;
    memset(&enFeats2, 0, sizeof(enFeats2));
    enFeats2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    enFeats2.features.shaderStorageImageExtendedFormats = VK_TRUE;

    VkPhysicalDeviceVulkan12Features en12;
    memset(&en12, 0, sizeof(en12));
    en12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    en12.bufferDeviceAddress = ctx->caps.hasBufferDeviceAddress ? VK_TRUE : VK_FALSE;
    en12.timelineSemaphore   = ctx->caps.hasTimelineSemaphore ? VK_TRUE : VK_FALSE;
    en12.descriptorIndexing  = ctx->caps.hasDescriptorIndexing ? VK_TRUE : VK_FALSE;
    if (ctx->caps.hasNativeTextures) {
        en12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
        en12.descriptorBindingPartiallyBound = VK_TRUE;
        en12.descriptorBindingSampledImageUpdateAfterBind = ctx->caps.useTextureUpdateAfterBind;
        enFeats2.features.samplerAnisotropy = ctx->caps.maxTextureAnisotropy > 1.0f;
    }
    en12.scalarBlockLayout   = ctx->caps.hasScalarBlockLayout ? VK_TRUE : VK_FALSE;

    VkPhysicalDeviceVulkan13Features en13;
    memset(&en13, 0, sizeof(en13));
    en13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    en13.dynamicRendering = ctx->caps.hasDynamicRendering ? VK_TRUE : VK_FALSE;
    en13.synchronization2 = ctx->caps.hasSync2 ? VK_TRUE : VK_FALSE;
    /* glslc emits DemoteToHelperInvocation for the material and UI alpha discards. */
    en13.shaderDemoteToHelperInvocation = VK_TRUE;

    VkPhysicalDeviceAccelerationStructureFeaturesKHR enAS;
    memset(&enAS, 0, sizeof(enAS));
    enAS.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
    enAS.accelerationStructure = VK_TRUE;

    VkPhysicalDeviceRayQueryFeaturesKHR enRQ;
    memset(&enRQ, 0, sizeof(enRQ));
    enRQ.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
    enRQ.rayQuery = VK_TRUE;

    VkPhysicalDeviceRayTracingPipelineFeaturesKHR enRTPipe;
    memset(&enRTPipe, 0, sizeof(enRTPipe));
    enRTPipe.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR;
    enRTPipe.rayTracingPipeline = VK_TRUE;

    VkPhysicalDeviceOpacityMicromapFeaturesEXT enOMM;
    memset(&enOMM, 0, sizeof(enOMM));
    enOMM.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_OPACITY_MICROMAP_FEATURES_EXT;
    enOMM.micromap = VK_TRUE;

    VkPhysicalDeviceRayTracingInvocationReorderFeaturesNV enSER;
    memset(&enSER, 0, sizeof(enSER));
    enSER.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_INVOCATION_REORDER_FEATURES_NV;
    enSER.rayTracingInvocationReorder = VK_TRUE;

    VkPhysicalDeviceAntiLagFeaturesAMD enAL;
    memset(&enAL, 0, sizeof(enAL));
    enAL.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ANTI_LAG_FEATURES_AMD;
    enAL.antiLag = VK_TRUE;

    void** pTail = &enFeats2.pNext;
#if defined(OPENJKDF2_FFX)
    /* FidelityFX selects kernels by physical-device support. Enable the
     * corresponding optional features only when the device advertises them. */
    VkPhysicalDeviceVulkan11Features en11 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES };
    if (ctx->caps.apiVersion >= VK_API_VERSION_1_3) {
        VkPhysicalDeviceVulkan13Features f13 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
        VkPhysicalDeviceVulkan12Features f12 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &f13 };
        VkPhysicalDeviceVulkan11Features f11 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, &f12 };
        VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f11 };
        ctx->fn.GetPhysicalDeviceFeatures2(ctx->physicalDevice, &f2);
        enFeats2.features.shaderStorageImageReadWithoutFormat = f2.features.shaderStorageImageReadWithoutFormat;
        enFeats2.features.shaderStorageImageWriteWithoutFormat = f2.features.shaderStorageImageWriteWithoutFormat;
        en11.storageBuffer16BitAccess = f11.storageBuffer16BitAccess;
        en12.shaderFloat16 = f12.shaderFloat16;
        en13.subgroupSizeControl = f13.subgroupSizeControl;
        en13.computeFullSubgroups = f13.computeFullSubgroups;
        *pTail = &en11; pTail = &en11.pNext;
    }
#endif
    if (ctx->caps.apiVersion >= VK_API_VERSION_1_2) { *pTail = &en12; pTail = &en12.pNext; }
    if (ctx->caps.apiVersion >= VK_API_VERSION_1_3) { *pTail = &en13; pTail = &en13.pNext; }
    if (ctx->caps.hasAccelStruct)        { *pTail = &enAS;     pTail = &enAS.pNext; }
    if (ctx->caps.hasRayQuery)           { *pTail = &enRQ;     pTail = &enRQ.pNext; }
    if (ctx->caps.hasRayTracingPipeline) { *pTail = &enRTPipe; pTail = &enRTPipe.pNext; }
    if (ctx->caps.hasOpacityMicromap)    { *pTail = &enOMM;    pTail = &enOMM.pNext; }
    if (ctx->caps.hasSER)                { *pTail = &enSER;    pTail = &enSER.pNext; }
    if (ctx->caps.hasAmdAntiLag)         { *pTail = &enAL;     pTail = &enAL.pNext; }

    VkDeviceCreateInfo dci;
    memset(&dci, 0, sizeof(dci));
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.pNext = &enFeats2;
    dci.queueCreateInfoCount = qInfoCount;
    dci.pQueueCreateInfos = qInfos;
    dci.enabledExtensionCount = enabledExtCount;
    dci.ppEnabledExtensionNames = enabledExtCount ? enabledExts : NULL;

    if (ctx->fn.CreateDevice(ctx->physicalDevice, &dci, NULL, &ctx->device) != VK_SUCCESS) {
        vk_set_error(ctx, "vkCreateDevice failed");
        vk_backend_shutdown(ctx);
        return 0;
    }

    /* Load device-level functions */
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, DestroyDevice);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, DeviceWaitIdle);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, GetDeviceQueue);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, QueueSubmit);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, QueueWaitIdle);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CreateCommandPool);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, DestroyCommandPool);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, ResetCommandPool);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, AllocateCommandBuffers);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, FreeCommandBuffers);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, BeginCommandBuffer);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, EndCommandBuffer);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, ResetCommandBuffer);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CreateFence);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, DestroyFence);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, WaitForFences);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, ResetFences);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CreateSemaphore);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, DestroySemaphore);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CreateBuffer);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, DestroyBuffer);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, GetBufferMemoryRequirements);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, BindBufferMemory);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, GetBufferDeviceAddress);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CreateImage);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, DestroyImage);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, GetImageMemoryRequirements);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, BindImageMemory);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CreateImageView);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, DestroyImageView);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, AllocateMemory);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, FreeMemory);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, MapMemory);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, UnmapMemory);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, FlushMappedMemoryRanges);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, InvalidateMappedMemoryRanges);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CreateSampler);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, DestroySampler);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CreateShaderModule);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, DestroyShaderModule);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CreateDescriptorSetLayout);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, DestroyDescriptorSetLayout);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CreateDescriptorPool);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, DestroyDescriptorPool);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, ResetDescriptorPool);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, AllocateDescriptorSets);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, UpdateDescriptorSets);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CreatePipelineLayout);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, DestroyPipelineLayout);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CreateComputePipelines);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CreateGraphicsPipelines);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, DestroyPipeline);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdPipelineBarrier);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdCopyBuffer);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdCopyImage);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdCopyImageToBuffer);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdCopyBufferToImage);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdBlitImage);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdClearColorImage);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdFillBuffer);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdBindPipeline);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdBindDescriptorSets);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdPushConstants);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdDispatch);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdBeginRendering);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdEndRendering);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdSetViewport);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdSetScissor);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdBindVertexBuffers);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdBindIndexBuffer);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdDraw);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdDrawIndexed);

    /* Extension device functions (NULL when unsupported) */
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CreateSwapchainKHR);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, DestroySwapchainKHR);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, GetSwapchainImagesKHR);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, AcquireNextImageKHR);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, QueuePresentKHR);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, SetHdrMetadataEXT);

    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CreateAccelerationStructureKHR);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, DestroyAccelerationStructureKHR);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, GetAccelerationStructureBuildSizesKHR);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, GetAccelerationStructureDeviceAddressKHR);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdBuildAccelerationStructuresKHR);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CreateRayTracingPipelinesKHR);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, GetRayTracingShaderGroupHandlesKHR);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdTraceRaysKHR);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CreateMicromapEXT);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, DestroyMicromapEXT);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, GetMicromapBuildSizesEXT);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, CmdBuildMicromapsEXT);

    VK_LOAD_DEVICE(&ctx->fn, ctx->device, SetLatencySleepModeNV);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, LatencySleepNV);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, SetLatencyMarkerNV);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, GetLatencyTimingsNV);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, QueueNotifyOutOfBandNV);
    VK_LOAD_DEVICE(&ctx->fn, ctx->device, AntiLagUpdateAMD);

    ctx->fn.GetDeviceQueue(ctx->device, ctx->graphicsQueueFamily, 0, &ctx->graphicsQueue);
    ctx->fn.GetDeviceQueue(ctx->device, ctx->computeQueueFamily, 0, &ctx->computeQueue);
    ctx->fn.GetDeviceQueue(ctx->device, ctx->presentQueueFamily, 0, &ctx->presentQueue);

    /* Command pool & per-frame sync */
    VkCommandPoolCreateInfo cpci;
    memset(&cpci, 0, sizeof(cpci));
    cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cpci.queueFamilyIndex = ctx->graphicsQueueFamily;
    if (ctx->fn.CreateCommandPool(ctx->device, &cpci, NULL, &ctx->cmdPool) != VK_SUCCESS) {
        vk_set_error(ctx, "vkCreateCommandPool failed");
        vk_backend_shutdown(ctx);
        return 0;
    }

    VkCommandBufferAllocateInfo cbai;
    memset(&cbai, 0, sizeof(cbai));
    cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbai.commandPool = ctx->cmdPool;
    cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = VK_BACKEND_FRAMES_IN_FLIGHT;
    if (ctx->fn.AllocateCommandBuffers(ctx->device, &cbai, ctx->frameCmds) != VK_SUCCESS) {
        vk_set_error(ctx, "vkAllocateCommandBuffers failed");
        vk_backend_shutdown(ctx);
        return 0;
    }

    VkFenceCreateInfo fci;
    memset(&fci, 0, sizeof(fci));
    fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    VkSemaphoreCreateInfo sci;
    memset(&sci, 0, sizeof(sci));
    sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

    for (uint32_t i = 0; i < VK_BACKEND_FRAMES_IN_FLIGHT; ++i) {
        if (ctx->fn.CreateFence(ctx->device, &fci, NULL, &ctx->frameFences[i]) != VK_SUCCESS ||
            ctx->fn.CreateSemaphore(ctx->device, &sci, NULL, &ctx->imageAvailSem[i]) != VK_SUCCESS ||
            ctx->fn.CreateSemaphore(ctx->device, &sci, NULL, &ctx->renderDoneSem[i]) != VK_SUCCESS) {
            vk_set_error(ctx, "Failed to create frame sync primitives");
            vk_backend_shutdown(ctx);
            return 0;
        }
    }

    /* Create swapchain if non-headless surface exists */
    if (ctx->surface != VK_NULL_HANDLE) {
        vk_hdr_mode_t hdrMode = params ? params->requestedHdrMode : VK_HDR_MODE_SDR;
        float paperWhite = (params && params->paperWhiteNits > 0.0f) ? params->paperWhiteNits : 200.0f;
        float peakNits = (params && params->peakNits > 0.0f) ? params->peakNits : 1000.0f;
        int vsync = params ? params->vsync : 0;
        if (vk_backend_create_swapchain(ctx, reqW, reqH, hdrMode, paperWhite, peakNits, vsync)) {
            reqW = ctx->swapchain.extent.width;
            reqH = ctx->swapchain.extent.height;
        }
    }

    if (!vk_backend_create_offscreen_targets(ctx, reqW, reqH)) {
        vk_backend_shutdown(ctx);
        return 0;
    }

    ctx->initialized = 1;
    return 1;
}

int vk_backend_resize(vk_context_t* ctx, uint32_t width, uint32_t height,
                      vk_hdr_mode_t hdrMode, float paperWhiteNits, float peakNits, int vsync)
{
    if (!ctx || !ctx->initialized || width == 0 || height == 0) return 0;
    ctx->fn.DeviceWaitIdle(ctx->device);

    if (ctx->surface != VK_NULL_HANDLE) {
        if (vk_backend_create_swapchain(ctx, width, height, hdrMode, paperWhiteNits, peakNits, vsync)) {
            width = ctx->swapchain.extent.width;
            height = ctx->swapchain.extent.height;
        }
    }
    return vk_backend_create_offscreen_targets(ctx, width, height);
}

void vk_backend_shutdown(vk_context_t* ctx)
{
    if (!ctx) return;

    if (ctx->device != VK_NULL_HANDLE) {
        if (ctx->fn.DeviceWaitIdle) ctx->fn.DeviceWaitIdle(ctx->device);

        vk_backend_destroy_offscreen_targets(ctx);
        vk_backend_destroy_swapchain(ctx);

        for (uint32_t i = 0; i < VK_BACKEND_FRAMES_IN_FLIGHT; ++i) {
            if (ctx->frameFences[i] != VK_NULL_HANDLE)
                ctx->fn.DestroyFence(ctx->device, ctx->frameFences[i], NULL);
            if (ctx->imageAvailSem[i] != VK_NULL_HANDLE)
                ctx->fn.DestroySemaphore(ctx->device, ctx->imageAvailSem[i], NULL);
            if (ctx->renderDoneSem[i] != VK_NULL_HANDLE)
                ctx->fn.DestroySemaphore(ctx->device, ctx->renderDoneSem[i], NULL);
        }
        if (ctx->cmdPool != VK_NULL_HANDLE) {
            ctx->fn.DestroyCommandPool(ctx->device, ctx->cmdPool, NULL);
        }
        if (ctx->fn.DestroyDevice) {
            ctx->fn.DestroyDevice(ctx->device, NULL);
        }
    }

    if (ctx->surface != VK_NULL_HANDLE && ctx->instance != VK_NULL_HANDLE && ctx->fn.DestroySurfaceKHR) {
        ctx->fn.DestroySurfaceKHR(ctx->instance, ctx->surface, NULL);
    }
    if (ctx->instance != VK_NULL_HANDLE && ctx->fn.DestroyInstance) {
        ctx->fn.DestroyInstance(ctx->instance, NULL);
    }
    if (ctx->loaderLib) {
        vk_dl_close(ctx->loaderLib);
    }

    /* Initialization failures call shutdown before reporting their cause. */
    char error[sizeof(ctx->lastError)];
    memcpy(error, ctx->lastError, sizeof(error));
    memset(ctx, 0, sizeof(*ctx));
    memcpy(ctx->lastError, error, sizeof(error));
}
