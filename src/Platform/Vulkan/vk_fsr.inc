/*
 * Optional AMD FSR 3.1 upscaling for Vulkan. Included only by vk_upscalers.c.
 * SPDX-License-Identifier: 0BSD
 */
#if defined(_WIN64) && defined(OPENJKDF2_FFX)

#include <stdbool.h>
#include <math.h>
#include <wchar.h>
#include <api/include/vk/ffx_api_vk.h>
#include <upscalers/include/ffx_upscale.h>

typedef struct vk_fsr_s {
    HMODULE loader;
    PfnFfxDestroyContext destroy;
    PfnFfxDispatch dispatch;
    ffxContext context;
    /* ffxCreateContext requires the chained pointers to outlive the context. */
    struct ffxCreateContextDescUpscale create;
    struct ffxCreateBackendVKDesc backend;
    struct ffxCreateContextDescUpscaleVersion api;
    struct ffxOverrideVersion provider;
    int hasHistory;
} vk_fsr_t;

/* Use the installed SDK loader and its adjacent upscaler. Never fall back to
 * searching the working directory, which may be a mod or level directory. */
static HMODULE vk_fsr_load(void)
{
    static const wchar_t loader[] = L"amd_fidelityfx_loader_vk.dll";
    static const wchar_t effect[] = L"amd_fidelityfx_upscaler_vk.dll";
    wchar_t path[MAX_PATH];
    DWORD length = GetModuleFileNameW(NULL, path, MAX_PATH);
    if (!length || length >= MAX_PATH) return NULL;
    wchar_t* leaf = wcsrchr(path, L'\\');
    if (!leaf) return NULL;
    ++leaf;
    if ((size_t)(leaf - path) + sizeof(effect) / sizeof(*effect) > MAX_PATH ||
        (size_t)(leaf - path) + sizeof(loader) / sizeof(*loader) > MAX_PATH) return NULL;

    memcpy(leaf, effect, sizeof(effect));
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return NULL;
    /* The AMD loader prefers an already-loaded effect of the same name. */
    HMODULE existing = GetModuleHandleW(effect);
    if (existing) {
        wchar_t loaded[MAX_PATH];
        length = GetModuleFileNameW(existing, loaded, MAX_PATH);
        if (!length || length >= MAX_PATH || _wcsicmp(path, loaded) != 0) return NULL;
    }
    memcpy(leaf, loader, sizeof(loader));
    return LoadLibraryExW(path, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
}

/* The caller drains all frames submitted with this context before teardown. */
static void vk_fsr_destroy(void** opaque)
{
    if (!opaque || !*opaque) return;
    vk_fsr_t* fsr = (vk_fsr_t*)*opaque;
    *opaque = NULL;
    if (fsr->context) fsr->destroy(&fsr->context, NULL);
    if (fsr->loader) FreeLibrary(fsr->loader);
    free(fsr);
}

static int vk_fsr_select_version(vk_fsr_t* fsr, PfnFfxQuery query)
{
    /* SDK 2.4 can default to a different major version on some devices.
     * Match the user's FSR 3 selection using the provider's own IDs. */
    uint64_t ids[16];
    const char* names[16] = {0};
    uint64_t count = sizeof(ids) / sizeof(*ids);
    struct ffxQueryDescGetVersions versions = {0};
    versions.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS;
    versions.createDescType = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
    versions.device = &fsr->backend.deviceContext;
    versions.outputCount = &count;
    versions.versionIds = ids;
    versions.versionNames = names;
    ffxReturnCode_t result = query(NULL, &versions.header);
    if (result != FFX_API_RETURN_OK || count > sizeof(ids) / sizeof(*ids)) {
        fprintf(stderr, "Vulkan: FSR version query failed (code %u).\n", result);
        return 0;
    }
    for (uint64_t i = 0; i < count; ++i) {
        if (names[i] && strncmp(names[i], "3.1.", 4) == 0) {
            fsr->provider.header.type = FFX_API_DESC_TYPE_OVERRIDE_VERSION;
            fsr->provider.versionId = ids[i];
            return 1;
        }
    }
    fprintf(stderr, "Vulkan: AMD loader returned no FSR 3.1 provider.\n");
    return 0;
}

static int vk_fsr_prepare(void** opaque, vk_context_t* ctx,
                          uint32_t renderW, uint32_t renderH, uint32_t displayW, uint32_t displayH)
{
    if (!opaque || !ctx || !ctx->instance || !ctx->physicalDevice || !ctx->device ||
        !ctx->fn.GetInstanceProcAddr || !ctx->fn.GetDeviceProcAddr || !ctx->fn.CmdPipelineBarrier ||
        !renderW || !renderH || renderW > displayW || renderH > displayH) return 0;

    vk_fsr_t* fsr = (vk_fsr_t*)*opaque;
    if (fsr) {
        /* A device or size change requires shutdown after the GPU is idle. */
        return fsr->context && fsr->backend.deviceContext.vkDevice == ctx->device &&
               fsr->create.maxRenderSize.width == renderW && fsr->create.maxRenderSize.height == renderH &&
               fsr->create.maxUpscaleSize.width == displayW && fsr->create.maxUpscaleSize.height == displayH;
    }

    PFN_vkGetPhysicalDeviceFormatProperties getFormat = (PFN_vkGetPhysicalDeviceFormatProperties)
        ctx->fn.GetInstanceProcAddr(ctx->instance, "vkGetPhysicalDeviceFormatProperties");
    VkFormatProperties format = {0};
    if (!getFormat) return 0;
    getFormat(ctx->physicalDevice, VK_FORMAT_R16G16B16A16_UNORM, &format);
    if (!(format.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)) return 0;

    fsr = (vk_fsr_t*)calloc(1, sizeof(*fsr));
    if (!fsr) return 0;
    *opaque = fsr;
    fsr->loader = vk_fsr_load();
    if (!fsr->loader) goto failed;
    PfnFfxCreateContext create = (PfnFfxCreateContext)(void*)GetProcAddress(fsr->loader, "ffxCreateContext");
    PfnFfxQuery query = (PfnFfxQuery)(void*)GetProcAddress(fsr->loader, "ffxQuery");
    fsr->destroy = (PfnFfxDestroyContext)(void*)GetProcAddress(fsr->loader, "ffxDestroyContext");
    fsr->dispatch = (PfnFfxDispatch)(void*)GetProcAddress(fsr->loader, "ffxDispatch");
    if (!create || !query || !fsr->destroy || !fsr->dispatch) goto failed;

    fsr->backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
    fsr->backend.deviceContext.vkDevice = ctx->device;
    fsr->backend.deviceContext.vkPhysicalDevice = ctx->physicalDevice;
    fsr->backend.deviceContext.vkDeviceProcAddr = ctx->fn.GetDeviceProcAddr;
    if (!vk_fsr_select_version(fsr, query)) goto failed;
    fsr->api.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION;
    fsr->api.version = FFX_UPSCALER_VERSION;
    fsr->create.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
    fsr->create.header.pNext = &fsr->backend.header;
    fsr->backend.header.pNext = &fsr->api.header;
    fsr->api.header.pNext = &fsr->provider.header;
    fsr->create.flags = FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE | FFX_UPSCALE_ENABLE_AUTO_EXPOSURE;
    fsr->create.maxRenderSize.width = renderW;
    fsr->create.maxRenderSize.height = renderH;
    fsr->create.maxUpscaleSize.width = displayW;
    fsr->create.maxUpscaleSize.height = displayH;
    ffxReturnCode_t result = create(&fsr->context, &fsr->create.header, NULL);
    if (result != FFX_API_RETURN_OK || !fsr->context) {
        fprintf(stderr, "Vulkan: FSR 3.1 context creation failed (code %u).\n", result);
        goto failed;
    }
    return 1;

failed:
    vk_fsr_destroy(opaque);
    return 0;
}

/* C equivalent of the SDK's C++ ffxApiGetResourceVK for our single-mip,
 * single-layer storage images. Normalized depth is R32F, not a depth target. */
static struct FfxApiResource vk_fsr_resource(VkImage image, uint32_t format,
                                             struct FfxApiDimensions2D size, uint32_t state)
{
    struct FfxApiResource resource = {0};
    resource.resource = (void*)image;
    resource.description.type = FFX_API_RESOURCE_TYPE_TEXTURE2D;
    resource.description.format = format;
    resource.description.width = size.width;
    resource.description.height = size.height;
    resource.description.depth = 1;
    resource.description.mipCount = 1;
    resource.description.usage = FFX_API_RESOURCE_USAGE_UAV;
    resource.state = state;
    return resource;
}

/* Keep the engine's GENERAL layout contract outside the SDK call. Include
 * the output even though its layout stays GENERAL to order its UAV writes. */
static void vk_fsr_barriers(vk_context_t* ctx, VkCommandBuffer cmd,
                            const vk_upscaler_inputs_t* in, int before)
{
    VkImage images[] = {in->colorHdr, in->depth, in->motionVectors, in->outputHdr};
    VkImageMemoryBarrier barriers[4] = {0};
    for (int i = 0; i < 4; ++i) {
        VkImageMemoryBarrier* b = &barriers[i];
        VkImageLayout layout = i == 3 ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkAccessFlags access = i == 3 ? VK_ACCESS_SHADER_WRITE_BIT : VK_ACCESS_SHADER_READ_BIT;
        b->sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b->srcAccessMask = before ? VK_ACCESS_MEMORY_WRITE_BIT : access;
        b->dstAccessMask = before ? access : (VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
        b->oldLayout = before ? VK_IMAGE_LAYOUT_GENERAL : layout;
        b->newLayout = before ? layout : VK_IMAGE_LAYOUT_GENERAL;
        b->srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b->dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b->image = images[i];
        b->subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        b->subresourceRange.levelCount = 1;
        b->subresourceRange.layerCount = 1;
    }
    ctx->fn.CmdPipelineBarrier(cmd,
        before ? VK_PIPELINE_STAGE_ALL_COMMANDS_BIT : VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        before ? VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT : VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
        0, 0, NULL, 0, NULL, 4, barriers);
}

static int vk_fsr_dispatch(void** opaque, vk_context_t* ctx, VkCommandBuffer cmd,
                           const vk_upscaler_inputs_t* in)
{
    if (!opaque || !*opaque || !cmd || !in || !in->colorHdr || !in->depth || !in->motionVectors ||
        !in->outputHdr || in->outputHdr == in->colorHdr || in->outputHdr == in->depth ||
        in->outputHdr == in->motionVectors || !(in->cameraNear > 0.0f && in->cameraFar > in->cameraNear) ||
        !isfinite(in->cameraFar) || !(in->cameraFovY > 0.0f && in->cameraFovY < 3.141593f) ||
        !isfinite(in->jitterX) || !isfinite(in->jitterY) ||
        !vk_fsr_prepare(opaque, ctx, in->renderWidth, in->renderHeight, in->displayWidth, in->displayHeight))
        return 0;
    vk_fsr_t* fsr = (vk_fsr_t*)*opaque;
    struct ffxDispatchDescUpscale d = {0};
    d.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
    d.commandList = (void*)cmd;
    d.renderSize = fsr->create.maxRenderSize;
    d.upscaleSize = fsr->create.maxUpscaleSize;
    d.color = vk_fsr_resource(in->colorHdr, FFX_API_SURFACE_FORMAT_R16G16B16A16_FLOAT,
                              d.renderSize, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.depth = vk_fsr_resource(in->depth, FFX_API_SURFACE_FORMAT_R32_FLOAT,
                              d.renderSize, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.motionVectors = vk_fsr_resource(in->motionVectors, FFX_API_SURFACE_FORMAT_R16G16_FLOAT,
                                      d.renderSize, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.output = vk_fsr_resource(in->outputHdr, FFX_API_SURFACE_FORMAT_R16G16B16A16_FLOAT,
                               d.upscaleSize, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
    d.jitterOffset.x = in->jitterX;
    d.jitterOffset.y = in->jitterY;
    /* Motion vectors are unjittered previous UV minus current UV. */
    d.motionVectorScale.x = (float)in->renderWidth;
    d.motionVectorScale.y = (float)in->renderHeight;
    d.sharpness = in->sharpness > 0.0f ? (in->sharpness < 1.0f ? in->sharpness : 1.0f) : 0.0f;
    d.enableSharpening = d.sharpness > 0.0f;
    d.frameTimeDelta = in->deltaTimeMs > 0.0f && isfinite(in->deltaTimeMs) ? in->deltaTimeMs : 1000.0f / 60.0f;
    d.preExposure = 1.0f;
    d.reset = !fsr->hasHistory || in->resetHistory;
    d.cameraNear = in->cameraNear;
    d.cameraFar = in->cameraFar;
    d.cameraFovAngleVertical = in->cameraFovY;
    d.viewSpaceToMetersFactor = 10.0f; /* One Jedi Knight unit is approximately ten meters. */

    vk_fsr_barriers(ctx, cmd, in, 1);
    ffxReturnCode_t result = fsr->dispatch(&fsr->context, &d.header);
    vk_fsr_barriers(ctx, cmd, in, 0);
    if (result != FFX_API_RETURN_OK)
        fprintf(stderr, "Vulkan: FSR 3.1 dispatch returned code %u.\n", result);
    fsr->hasHistory = result == FFX_API_RETURN_OK;
    return fsr->hasHistory;
}

#endif
