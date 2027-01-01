/*
 * OpenJKDF2 Phase 3 — Vulkan Raster PBR, RT Hybrid, Multi-Bounce Path-Traced GI,
 * Built-in 0BSD SVGF Denoiser, CAS + HDR10/scRGB/AgX/ACES Tonemapper & UI Overlay.
 *
 * SPDX-License-Identifier: 0BSD
 */
#include "vk_pathtrace.h"
#include "vk_shaders_spv.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct vk_atrous_pc_s {
    int32_t stepSize;
    int32_t iterIndex;
    int32_t width;
    int32_t height;
    int32_t fog;
} vk_atrous_pc_t;

typedef struct vk_ui_pc_s {
    float params[4]; /* x = paperWhiteScale, y = useTexture, z = 0, w = 0 */
} vk_ui_pc_t;

static void vk_cmd_compute_barrier(vk_context_t* ctx, VkCommandBuffer cmd)
{
    VkMemoryBarrier mb;
    memset(&mb, 0, sizeof(mb));
    mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT;
    ctx->fn.CmdPipelineBarrier(cmd,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
        0, 1, &mb, 0, NULL, 0, NULL);
}

static void vk_destroy_render_targets(vk_pathtrace_t* pt, vk_context_t* ctx)
{
    vk_backend_destroy_image(ctx, &pt->directHdr);
    vk_backend_destroy_image(ctx, &pt->rtRaw);
    vk_backend_destroy_image(ctx, &pt->albedoMetallic);
    vk_backend_destroy_image(ctx, &pt->normalRough[0]);
    vk_backend_destroy_image(ctx, &pt->normalRough[1]);
    vk_backend_destroy_image(ctx, &pt->worldPosDepth[0]);
    vk_backend_destroy_image(ctx, &pt->worldPosDepth[1]);
    vk_backend_destroy_image(ctx, &pt->motionVectors);
    vk_backend_destroy_image(ctx, &pt->depthImg);
    vk_backend_destroy_image(ctx, &pt->svgfAccum[0]);
    vk_backend_destroy_image(ctx, &pt->svgfAccum[1]);
    vk_backend_destroy_image(ctx, &pt->svgfMoments[0]);
    vk_backend_destroy_image(ctx, &pt->svgfMoments[1]);
    vk_backend_destroy_image(ctx, &pt->upscaled);
    vk_backend_destroy_image(ctx, &pt->deviceDepth);
    vk_backend_destroy_image(ctx, &pt->atrousPing);
    vk_backend_destroy_image(ctx, &pt->atrousPong);
    vk_backend_destroy_image(ctx, &pt->uiOverlayImg);
    vk_backend_destroy_buffer(ctx, &pt->uiStagingBuf);
}

static int vk_create_render_targets(vk_pathtrace_t* pt, vk_context_t* ctx, uint32_t w, uint32_t h)
{
    vk_destroy_render_targets(pt, ctx);

    VkImageUsageFlags gbufUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                  VK_IMAGE_USAGE_STORAGE_BIT |
                                  VK_IMAGE_USAGE_SAMPLED_BIT |
                                  VK_IMAGE_USAGE_TRANSFER_DST_BIT;

    VkImageUsageFlags storUsage = VK_IMAGE_USAGE_STORAGE_BIT |
                                  VK_IMAGE_USAGE_SAMPLED_BIT |
                                  VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                  VK_IMAGE_USAGE_TRANSFER_SRC_BIT;

    VkImageUsageFlags uiUsage   = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                  VK_IMAGE_USAGE_STORAGE_BIT |
                                  VK_IMAGE_USAGE_SAMPLED_BIT |
                                  VK_IMAGE_USAGE_TRANSFER_DST_BIT;

    int ok = 1;
    ok &= vk_backend_create_image(ctx, w, h, VK_FORMAT_R16G16B16A16_SFLOAT, gbufUsage, VK_IMAGE_ASPECT_COLOR_BIT, &pt->directHdr);
    ok &= vk_backend_create_image(ctx, w, h, VK_FORMAT_R16G16B16A16_SFLOAT, storUsage | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT, &pt->rtRaw);
    ok &= vk_backend_create_image(ctx, w, h, VK_FORMAT_R16G16B16A16_SFLOAT, gbufUsage, VK_IMAGE_ASPECT_COLOR_BIT, &pt->albedoMetallic);
    ok &= vk_backend_create_image(ctx, w, h, VK_FORMAT_R16G16B16A16_SFLOAT, gbufUsage, VK_IMAGE_ASPECT_COLOR_BIT, &pt->normalRough[0]);
    ok &= vk_backend_create_image(ctx, w, h, VK_FORMAT_R16G16B16A16_SFLOAT, gbufUsage, VK_IMAGE_ASPECT_COLOR_BIT, &pt->normalRough[1]);
    ok &= vk_backend_create_image(ctx, w, h, VK_FORMAT_R16G16B16A16_SFLOAT, gbufUsage, VK_IMAGE_ASPECT_COLOR_BIT, &pt->worldPosDepth[0]);
    ok &= vk_backend_create_image(ctx, w, h, VK_FORMAT_R16G16B16A16_SFLOAT, gbufUsage, VK_IMAGE_ASPECT_COLOR_BIT, &pt->worldPosDepth[1]);
    ok &= vk_backend_create_image(ctx, w, h, VK_FORMAT_R16G16_SFLOAT,       gbufUsage, VK_IMAGE_ASPECT_COLOR_BIT, &pt->motionVectors);
    ok &= vk_backend_create_image(ctx, w, h, VK_FORMAT_D32_SFLOAT,          VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, &pt->depthImg);
    ok &= vk_backend_create_image(ctx, w, h, VK_FORMAT_R16G16B16A16_SFLOAT, storUsage, VK_IMAGE_ASPECT_COLOR_BIT, &pt->svgfAccum[0]);
    ok &= vk_backend_create_image(ctx, w, h, VK_FORMAT_R16G16B16A16_SFLOAT, storUsage, VK_IMAGE_ASPECT_COLOR_BIT, &pt->svgfAccum[1]);
    ok &= vk_backend_create_image(ctx, w, h, VK_FORMAT_R16G16B16A16_SFLOAT, storUsage, VK_IMAGE_ASPECT_COLOR_BIT, &pt->svgfMoments[0]);
    ok &= vk_backend_create_image(ctx, w, h, VK_FORMAT_R16G16B16A16_SFLOAT, storUsage, VK_IMAGE_ASPECT_COLOR_BIT, &pt->svgfMoments[1]);
    ok &= vk_backend_create_image(ctx, w, h, VK_FORMAT_R16G16B16A16_SFLOAT, storUsage, VK_IMAGE_ASPECT_COLOR_BIT, &pt->atrousPing);
    ok &= vk_backend_create_image(ctx, w, h, VK_FORMAT_R16G16B16A16_SFLOAT, storUsage, VK_IMAGE_ASPECT_COLOR_BIT, &pt->atrousPong);
    ok &= vk_backend_create_image(ctx, w, h, VK_FORMAT_R32_SFLOAT, storUsage, VK_IMAGE_ASPECT_COLOR_BIT, &pt->deviceDepth);
    /* UI always uses the final display grid. */
    uint32_t dw = ctx->renderWidth, dh = ctx->renderHeight;
    ok &= vk_backend_create_image(ctx, dw, dh, VK_FORMAT_R8G8B8A8_UNORM, uiUsage, VK_IMAGE_ASPECT_COLOR_BIT, &pt->uiOverlayImg);
    ok &= vk_backend_create_buffer(ctx, (VkDeviceSize)dw * (VkDeviceSize)dh * 4u,
                                   VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                   0, &pt->uiStagingBuf);
    if (!ok) {
        vk_destroy_render_targets(pt, ctx);
        return 0;
    }

    /* Initialize all storage/history images into GENERAL layout with clean zeros */
    VkCommandBuffer cmd = vk_backend_begin_oneshot(ctx);
    if (cmd == VK_NULL_HANDLE) {
        vk_destroy_render_targets(pt, ctx);
        return 0;
    }

    VkClearColorValue zeroClear;
    memset(&zeroClear, 0, sizeof(zeroClear));
    VkImageSubresourceRange colorRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };

    vk_image_t* clearImgs[16] = {
        &pt->directHdr, &pt->rtRaw, &pt->albedoMetallic,
        &pt->normalRough[0], &pt->normalRough[1],
        &pt->worldPosDepth[0], &pt->worldPosDepth[1],
        &pt->motionVectors,
        &pt->svgfAccum[0], &pt->svgfAccum[1],
        &pt->svgfMoments[0], &pt->svgfMoments[1],
        &pt->atrousPing, &pt->atrousPong,
        &pt->deviceDepth, &pt->uiOverlayImg
    };
    for (int i = 0; i < 16; ++i) {
        vk_backend_cmd_transition_image(ctx, cmd, clearImgs[i], VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_ASPECT_COLOR_BIT);
        ctx->fn.CmdClearColorImage(cmd, clearImgs[i]->image, VK_IMAGE_LAYOUT_GENERAL, &zeroClear, 1, &colorRange);
    }
    vk_backend_cmd_transition_image(ctx, cmd, &pt->depthImg, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_DEPTH_BIT);
    vk_backend_cmd_transition_image(ctx, cmd, &ctx->offscreenHdr, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_ASPECT_COLOR_BIT);
    vk_backend_cmd_transition_image(ctx, cmd, &ctx->offscreenDisplay, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_ASPECT_COLOR_BIT);

    if (!vk_backend_end_oneshot(ctx, cmd)) {
        vk_destroy_render_targets(pt, ctx);
        return 0;
    }

    pt->width = w;
    pt->height = h;
    pt->historySlot = 0;
    pt->historyValid = 0;
    pt->stats.width = w;
    pt->stats.height = h;
    return 1;
}

static int vk_create_compute_pipe(vk_context_t* ctx, const uint32_t* spv, size_t spvBytes,
                                  VkPipelineLayout layout, VkPipeline* outPipe)
{
    VkShaderModule mod = VK_NULL_HANDLE;
    if (!vk_backend_create_shader_module(ctx, spv, spvBytes, &mod)) return 0;

    VkComputePipelineCreateInfo cpci;
    memset(&cpci, 0, sizeof(cpci));
    cpci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    cpci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cpci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cpci.stage.module = mod;
    cpci.stage.pName = "main";
    cpci.layout = layout;

    VkResult res = ctx->fn.CreateComputePipelines(ctx->device, VK_NULL_HANDLE, 1, &cpci, NULL, outPipe);
    ctx->fn.DestroyShaderModule(ctx->device, mod, NULL);
    return (res == VK_SUCCESS) ? 1 : 0;
}

static int vk_create_gbuffer_pipeline(vk_pathtrace_t* pt, vk_context_t* ctx)
{
    VkDescriptorSetLayoutBinding bindings[4];
    memset(bindings, 0, sizeof(bindings));
    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[2].binding = 2;
    bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[2].descriptorCount = 1;
    bindings[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[3].binding = 3;
    bindings[3].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[3].descriptorCount = 1;
    bindings[3].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo dslci;
    memset(&dslci, 0, sizeof(dslci));
    dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dslci.bindingCount = 4;
    dslci.pBindings = bindings;
    if (ctx->fn.CreateDescriptorSetLayout(ctx->device, &dslci, NULL, &pt->gbufferSetLayout) != VK_SUCCESS) return 0;

    VkPipelineLayoutCreateInfo plci;
    memset(&plci, 0, sizeof(plci));
    plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    VkDescriptorSetLayout layouts[] = { pt->gbufferSetLayout, pt->textureLayout };
    plci.setLayoutCount = pt->textureLayout ? 2u : 1u;
    plci.pSetLayouts = layouts;
    if (ctx->fn.CreatePipelineLayout(ctx->device, &plci, NULL, &pt->gbufferPipeLayout) != VK_SUCCESS) return 0;

    VkShaderModule vertMod = VK_NULL_HANDLE, fragMod = VK_NULL_HANDLE;
    if (!vk_backend_create_shader_module(ctx, vk_spv_gbuffer_vert, vk_spv_gbuffer_vert_size, &vertMod) ||
        !vk_backend_create_shader_module(ctx,
            pt->textureLayout ? vk_spv_gbuffer_frag_native : vk_spv_gbuffer_frag,
            pt->textureLayout ? vk_spv_gbuffer_frag_native_size : vk_spv_gbuffer_frag_size, &fragMod)) {
        if (vertMod) ctx->fn.DestroyShaderModule(ctx->device, vertMod, NULL);
        if (fragMod) ctx->fn.DestroyShaderModule(ctx->device, fragMod, NULL);
        return 0;
    }

    VkPipelineShaderStageCreateInfo stages[2];
    memset(stages, 0, sizeof(stages));
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertMod;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragMod;
    stages[1].pName = "main";

    VkVertexInputBindingDescription vbind;
    vbind.binding = 0;
    vbind.stride = (uint32_t)sizeof(vk_raster_vertex_t);
    vbind.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

    VkVertexInputAttributeDescription vattrs[7];
    memset(vattrs, 0, sizeof(vattrs));
    vattrs[0].location = 0; vattrs[0].binding = 0; vattrs[0].format = VK_FORMAT_R32G32B32_SFLOAT;    vattrs[0].offset = (uint32_t)offsetof(vk_raster_vertex_t, pos);
    vattrs[1].location = 1; vattrs[1].binding = 0; vattrs[1].format = VK_FORMAT_R32G32B32_SFLOAT;    vattrs[1].offset = (uint32_t)offsetof(vk_raster_vertex_t, prevPos);
    vattrs[2].location = 2; vattrs[2].binding = 0; vattrs[2].format = VK_FORMAT_R32G32B32_SFLOAT;    vattrs[2].offset = (uint32_t)offsetof(vk_raster_vertex_t, normal);
    vattrs[3].location = 3; vattrs[3].binding = 0; vattrs[3].format = VK_FORMAT_R32G32_SFLOAT;       vattrs[3].offset = (uint32_t)offsetof(vk_raster_vertex_t, uv);
    vattrs[4].location = 4; vattrs[4].binding = 0; vattrs[4].format = VK_FORMAT_R32G32B32A32_SFLOAT; vattrs[4].offset = (uint32_t)offsetof(vk_raster_vertex_t, color);
    vattrs[5].location = 5; vattrs[5].binding = 0; vattrs[5].format = VK_FORMAT_R32G32B32A32_SFLOAT; vattrs[5].offset = (uint32_t)offsetof(vk_raster_vertex_t, emissive);
    vattrs[6].location = 6; vattrs[6].binding = 0; vattrs[6].format = VK_FORMAT_R32G32_UINT;         vattrs[6].offset = (uint32_t)offsetof(vk_raster_vertex_t, matId);

    VkPipelineVertexInputStateCreateInfo vi;
    memset(&vi, 0, sizeof(vi));
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &vbind;
    vi.vertexAttributeDescriptionCount = 7;
    vi.pVertexAttributeDescriptions = vattrs;

    VkPipelineInputAssemblyStateCreateInfo ia;
    memset(&ia, 0, sizeof(ia));
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vp;
    memset(&vp, 0, sizeof(vp));
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rs;
    memset(&rs, 0, sizeof(rs));
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE; /* Matches JK double-sided / mixed-winding geometry */
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms;
    memset(&ms, 0, sizeof(ms));
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo ds;
    memset(&ds, 0, sizeof(ds));
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    ds.depthTestEnable = VK_TRUE;
    ds.depthWriteEnable = VK_TRUE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

    VkPipelineColorBlendAttachmentState blends[5];
    memset(blends, 0, sizeof(blends));
    for (int i = 0; i < 5; ++i) {
        blends[i].colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                   VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    }

    VkPipelineColorBlendStateCreateInfo cb;
    memset(&cb, 0, sizeof(cb));
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 5;
    cb.pAttachments = blends;

    VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dyn;
    memset(&dyn, 0, sizeof(dyn));
    dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates = dynStates;

    VkFormat colorFormats[5] = {
        VK_FORMAT_R16G16B16A16_SFLOAT,
        VK_FORMAT_R16G16B16A16_SFLOAT,
        VK_FORMAT_R16G16B16A16_SFLOAT,
        VK_FORMAT_R16G16B16A16_SFLOAT,
        VK_FORMAT_R16G16_SFLOAT
    };
    VkPipelineRenderingCreateInfo rendInfo;
    memset(&rendInfo, 0, sizeof(rendInfo));
    rendInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendInfo.colorAttachmentCount = 5;
    rendInfo.pColorAttachmentFormats = colorFormats;
    rendInfo.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;

    VkGraphicsPipelineCreateInfo gpci;
    memset(&gpci, 0, sizeof(gpci));
    gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    gpci.pNext = &rendInfo;
    gpci.stageCount = 2;
    gpci.pStages = stages;
    gpci.pVertexInputState = &vi;
    gpci.pInputAssemblyState = &ia;
    gpci.pViewportState = &vp;
    gpci.pRasterizationState = &rs;
    gpci.pMultisampleState = &ms;
    gpci.pDepthStencilState = &ds;
    gpci.pColorBlendState = &cb;
    gpci.pDynamicState = &dyn;
    gpci.layout = pt->gbufferPipeLayout;

    VkResult res = ctx->fn.CreateGraphicsPipelines(ctx->device, VK_NULL_HANDLE, 1, &gpci, NULL, &pt->gbufferPipeline);
    VkShaderModule glowMod = VK_NULL_HANDLE;
    if (res == VK_SUCCESS && !vk_backend_create_shader_module(ctx,
            pt->textureLayout ? vk_spv_glow_frag_native : vk_spv_glow_frag,
            pt->textureLayout ? vk_spv_glow_frag_native_size : vk_spv_glow_frag_size, &glowMod))
        res = VK_ERROR_INITIALIZATION_FAILED;
    if (res == VK_SUCCESS) {
        /* One HDR color attachment, additive RGB only. Preserve the packed
         * lighting hint (alpha), depth, normals, and underlying motion. */
        stages[1].module = glowMod;
        ds.depthWriteEnable = VK_FALSE;
        blends[0].blendEnable = VK_TRUE;
        blends[0].srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        blends[0].dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        blends[0].colorBlendOp = VK_BLEND_OP_ADD;
        blends[0].srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        blends[0].dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blends[0].alphaBlendOp = VK_BLEND_OP_ADD;
        blends[0].colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                   VK_COLOR_COMPONENT_B_BIT;
        cb.attachmentCount = 1;
        rendInfo.colorAttachmentCount = 1;
        res = ctx->fn.CreateGraphicsPipelines(ctx->device, VK_NULL_HANDLE, 1, &gpci, NULL, &pt->glowOverlayPipeline);
    }
    if (res == VK_SUCCESS && ctx->caps.hasAccelStruct && ctx->caps.hasRayQuery) {
        /* Reuse the single-target shader in hybrid mode. Only opaque
         * fragments matching the original G-buffer depth write a layer. */
        ds.depthCompareOp = VK_COMPARE_OP_EQUAL;
        blends[0].blendEnable = VK_FALSE;
        blends[0].colorWriteMask |= VK_COLOR_COMPONENT_A_BIT;
        res = ctx->fn.CreateGraphicsPipelines(ctx->device, VK_NULL_HANDLE, 1, &gpci, NULL, &pt->fogLayerPipeline);
    }
    if (glowMod) ctx->fn.DestroyShaderModule(ctx->device, glowMod, NULL);
    ctx->fn.DestroyShaderModule(ctx->device, vertMod, NULL);
    ctx->fn.DestroyShaderModule(ctx->device, fragMod, NULL);
    return (res == VK_SUCCESS) ? 1 : 0;
}

static int vk_create_ui_pipeline(vk_pathtrace_t* pt, vk_context_t* ctx)
{
    VkDescriptorSetLayoutBinding b;
    memset(&b, 0, sizeof(b));
    b.binding = 0;
    b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    b.descriptorCount = 1;
    b.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo dslci;
    memset(&dslci, 0, sizeof(dslci));
    dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dslci.bindingCount = 1;
    dslci.pBindings = &b;
    if (ctx->fn.CreateDescriptorSetLayout(ctx->device, &dslci, NULL, &pt->uiSetLayout) != VK_SUCCESS) return 0;

    VkPushConstantRange pcr;
    pcr.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    pcr.offset = 0;
    pcr.size = (uint32_t)sizeof(vk_ui_pc_t);

    VkPipelineLayoutCreateInfo plci;
    memset(&plci, 0, sizeof(plci));
    plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &pt->uiSetLayout;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &pcr;
    if (ctx->fn.CreatePipelineLayout(ctx->device, &plci, NULL, &pt->uiPipeLayout) != VK_SUCCESS) return 0;

    VkShaderModule vertMod = VK_NULL_HANDLE, fragMod = VK_NULL_HANDLE;
    if (!vk_backend_create_shader_module(ctx, vk_spv_ui_overlay_vert, vk_spv_ui_overlay_vert_size, &vertMod) ||
        !vk_backend_create_shader_module(ctx, vk_spv_ui_overlay_frag, vk_spv_ui_overlay_frag_size, &fragMod)) {
        if (vertMod) ctx->fn.DestroyShaderModule(ctx->device, vertMod, NULL);
        if (fragMod) ctx->fn.DestroyShaderModule(ctx->device, fragMod, NULL);
        return 0;
    }

    VkPipelineShaderStageCreateInfo stages[2];
    memset(stages, 0, sizeof(stages));
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertMod;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragMod;
    stages[1].pName = "main";

    VkVertexInputBindingDescription vbind = { 0, (uint32_t)sizeof(vk_ui_vertex_t), VK_VERTEX_INPUT_RATE_VERTEX };
    VkVertexInputAttributeDescription vattrs[3];
    memset(vattrs, 0, sizeof(vattrs));
    vattrs[0].location = 0; vattrs[0].format = VK_FORMAT_R32G32_SFLOAT;       vattrs[0].offset = (uint32_t)offsetof(vk_ui_vertex_t, posNdc);
    vattrs[1].location = 1; vattrs[1].format = VK_FORMAT_R32G32_SFLOAT;       vattrs[1].offset = (uint32_t)offsetof(vk_ui_vertex_t, uv);
    vattrs[2].location = 2; vattrs[2].format = VK_FORMAT_R32G32B32A32_SFLOAT; vattrs[2].offset = (uint32_t)offsetof(vk_ui_vertex_t, color);

    VkPipelineVertexInputStateCreateInfo vi;
    memset(&vi, 0, sizeof(vi));
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &vbind;
    vi.vertexAttributeDescriptionCount = 3;
    vi.pVertexAttributeDescriptions = vattrs;

    VkPipelineInputAssemblyStateCreateInfo ia;
    memset(&ia, 0, sizeof(ia));
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vp;
    memset(&vp, 0, sizeof(vp));
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rs;
    memset(&rs, 0, sizeof(rs));
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms;
    memset(&ms, 0, sizeof(ms));
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineColorBlendAttachmentState blend;
    memset(&blend, 0, sizeof(blend));
    blend.blendEnable = VK_TRUE;
    blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.colorBlendOp = VK_BLEND_OP_ADD;
    blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.alphaBlendOp = VK_BLEND_OP_ADD;
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                           VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

    VkPipelineColorBlendStateCreateInfo cb;
    memset(&cb, 0, sizeof(cb));
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &blend;

    VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dyn;
    memset(&dyn, 0, sizeof(dyn));
    dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates = dynStates;

    VkFormat uiFmt = VK_FORMAT_R8G8B8A8_UNORM;
    VkPipelineRenderingCreateInfo rendInfo;
    memset(&rendInfo, 0, sizeof(rendInfo));
    rendInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendInfo.colorAttachmentCount = 1;
    rendInfo.pColorAttachmentFormats = &uiFmt;

    VkGraphicsPipelineCreateInfo gpci;
    memset(&gpci, 0, sizeof(gpci));
    gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    gpci.pNext = &rendInfo;
    gpci.stageCount = 2;
    gpci.pStages = stages;
    gpci.pVertexInputState = &vi;
    gpci.pInputAssemblyState = &ia;
    gpci.pViewportState = &vp;
    gpci.pRasterizationState = &rs;
    gpci.pMultisampleState = &ms;
    gpci.pColorBlendState = &cb;
    gpci.pDynamicState = &dyn;
    gpci.layout = pt->uiPipeLayout;

    VkResult res = ctx->fn.CreateGraphicsPipelines(ctx->device, VK_NULL_HANDLE, 1, &gpci, NULL, &pt->uiPipeline);
    ctx->fn.DestroyShaderModule(ctx->device, vertMod, NULL);
    ctx->fn.DestroyShaderModule(ctx->device, fragMod, NULL);
    return (res == VK_SUCCESS) ? 1 : 0;
}

static int vk_create_rt_and_compute_pipelines(vk_pathtrace_t* pt, vk_context_t* ctx)
{
    /* RT Hybrid & Path-Traced GI share identical 11-binding descriptor layout (binding 10 = albedo atlas) */
    if (ctx->caps.hasAccelStruct && ctx->caps.hasRayQuery) {
        VkDescriptorSetLayoutBinding rtB[12];
        memset(rtB, 0, sizeof(rtB));
        rtB[0].binding = 0; rtB[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;             rtB[0].descriptorCount = 1; rtB[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        rtB[1].binding = 1; rtB[1].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR; rtB[1].descriptorCount = 1; rtB[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        rtB[2].binding = 2; rtB[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;             rtB[2].descriptorCount = 1; rtB[2].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        rtB[3].binding = 3; rtB[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;             rtB[3].descriptorCount = 1; rtB[3].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        rtB[4].binding = 4; rtB[4].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;             rtB[4].descriptorCount = 1; rtB[4].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        for (uint32_t i = 5; i < 10; ++i) {
            rtB[i].binding = i;
            rtB[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            rtB[i].descriptorCount = 1;
            rtB[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        }
        rtB[10].binding = 10; rtB[10].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;  rtB[10].descriptorCount = 1; rtB[10].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

        VkDescriptorSetLayoutCreateInfo dslci;
        memset(&dslci, 0, sizeof(dslci));
        dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        dslci.bindingCount = 11;
        dslci.pBindings = rtB;

        VkResult layoutResult = ctx->fn.CreateDescriptorSetLayout(ctx->device, &dslci, NULL, &pt->rtHybridSetLayout);
        rtB[11] = rtB[9];
        rtB[11].binding = 11;
        dslci.bindingCount = 12;
        if (layoutResult == VK_SUCCESS &&
            ctx->fn.CreateDescriptorSetLayout(ctx->device, &dslci, NULL, &pt->pathtraceSetLayout) == VK_SUCCESS) {
            VkPipelineLayoutCreateInfo plci;
            memset(&plci, 0, sizeof(plci));
            plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
            VkDescriptorSetLayout layouts[] = { pt->rtHybridSetLayout, pt->textureLayout };
            plci.setLayoutCount = pt->textureLayout ? 2u : 1u;
            plci.pSetLayouts = layouts;
            VkResult layoutH = ctx->fn.CreatePipelineLayout(ctx->device, &plci, NULL, &pt->rtHybridPipeLayout);

            layouts[0] = pt->pathtraceSetLayout;
            VkResult layoutP = ctx->fn.CreatePipelineLayout(ctx->device, &plci, NULL, &pt->pathtracePipeLayout);

            int okH = layoutH == VK_SUCCESS && vk_create_compute_pipe(ctx,
                    pt->textureLayout ? vk_spv_rt_hybrid_comp_native : vk_spv_rt_hybrid_comp,
                    pt->textureLayout ? vk_spv_rt_hybrid_comp_native_size : vk_spv_rt_hybrid_comp_size,
                    pt->rtHybridPipeLayout, &pt->rtHybridPipeline);
            int okP = layoutP == VK_SUCCESS && vk_create_compute_pipe(ctx,
                    pt->textureLayout ? vk_spv_pathtrace_comp_native : vk_spv_pathtrace_comp,
                    pt->textureLayout ? vk_spv_pathtrace_comp_native_size : vk_spv_pathtrace_comp_size,
                    pt->pathtracePipeLayout, &pt->pathtracePipeline);
            pt->stats.rtPipelinesCompiled = (okH && okP) ? 1 : 0;
        }
    }

    /* SVGF Temporal: 1 UBO + 11 storage images */
    {
        VkDescriptorSetLayoutBinding sb[12];
        memset(sb, 0, sizeof(sb));
        sb[0].binding = 0; sb[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; sb[0].descriptorCount = 1; sb[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        for (uint32_t i = 1; i < 12; ++i) {
            sb[i].binding = i; sb[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE; sb[i].descriptorCount = 1; sb[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        }
        VkDescriptorSetLayoutCreateInfo dslci = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 12, sb };
        if (ctx->fn.CreateDescriptorSetLayout(ctx->device, &dslci, NULL, &pt->svgfTempSetLayout) != VK_SUCCESS) return 0;
        VkPipelineLayoutCreateInfo plci = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &pt->svgfTempSetLayout, 0, NULL };
        if (ctx->fn.CreatePipelineLayout(ctx->device, &plci, NULL, &pt->svgfTempPipeLayout) != VK_SUCCESS) return 0;
        if (!vk_create_compute_pipe(ctx, vk_spv_svgf_temporal_comp, vk_spv_svgf_temporal_comp_size,
                                    pt->svgfTempPipeLayout, &pt->svgfTempPipeline)) return 0;
    }

    /* SVGF À-Trous: 5 storage images + push constants */
    {
        VkDescriptorSetLayoutBinding ab[6];
        memset(ab, 0, sizeof(ab));
        for (uint32_t i = 0; i < 6; ++i) {
            ab[i].binding = i; ab[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE; ab[i].descriptorCount = 1; ab[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        }
        VkDescriptorSetLayoutCreateInfo dslci = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 6, ab };
        if (ctx->fn.CreateDescriptorSetLayout(ctx->device, &dslci, NULL, &pt->svgfAtrousSetLayout) != VK_SUCCESS) return 0;
        VkPushConstantRange pcr = { VK_SHADER_STAGE_COMPUTE_BIT, 0, (uint32_t)sizeof(vk_atrous_pc_t) };
        VkPipelineLayoutCreateInfo plci = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &pt->svgfAtrousSetLayout, 1, &pcr };
        if (ctx->fn.CreatePipelineLayout(ctx->device, &plci, NULL, &pt->svgfAtrousPipeLayout) != VK_SUCCESS) return 0;
        if (!vk_create_compute_pipe(ctx, vk_spv_svgf_atrous_comp, vk_spv_svgf_atrous_comp_size,
                                    pt->svgfAtrousPipeLayout, &pt->svgfAtrousPipeline)) return 0;
    }

    /* CAS + Tonemap + Albedo Remodulation: 1 UBO + 6 storage images */
    {
        VkDescriptorSetLayoutBinding cb[7];
        memset(cb, 0, sizeof(cb));
        cb[0].binding = 0; cb[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; cb[0].descriptorCount = 1; cb[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        for (uint32_t i = 1; i < 7; ++i) {
            cb[i].binding = i; cb[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE; cb[i].descriptorCount = 1; cb[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        }
        VkDescriptorSetLayoutCreateInfo dslci = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 7, cb };
        if (ctx->fn.CreateDescriptorSetLayout(ctx->device, &dslci, NULL, &pt->casSetLayout) != VK_SUCCESS) return 0;
        VkPipelineLayoutCreateInfo plci = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &pt->casSetLayout, 0, NULL };
        if (ctx->fn.CreatePipelineLayout(ctx->device, &plci, NULL, &pt->casPipeLayout) != VK_SUCCESS) return 0;
        if (!vk_create_compute_pipe(ctx, vk_spv_cas_tonemap_comp, vk_spv_cas_tonemap_comp_size,
                                    pt->casPipeLayout, &pt->casPipeline)) return 0;
    }

    return 1;
}

static int vk_allocate_descriptors(vk_pathtrace_t* pt, vk_context_t* ctx)
{
    VkDescriptorPoolSize sizes[5];
    uint32_t sizeCount = 4;
    sizes[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;         sizes[0].descriptorCount = 16;
    sizes[1].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;         sizes[1].descriptorCount = 16;
    sizes[2].type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;          sizes[2].descriptorCount = 96;
    sizes[3].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; sizes[3].descriptorCount = 16;
    if (ctx->caps.hasAccelStruct) {
        sizes[4].type = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
        sizes[4].descriptorCount = 4;
        sizeCount = 5;
    }

    VkDescriptorPoolCreateInfo dpci;
    memset(&dpci, 0, sizeof(dpci));
    dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dpci.maxSets = 16;
    dpci.poolSizeCount = sizeCount;
    dpci.pPoolSizes = sizes;
    if (ctx->fn.CreateDescriptorPool(ctx->device, &dpci, NULL, &pt->descPool) != VK_SUCCESS) return 0;

    VkDescriptorSetAllocateInfo dsai;
    memset(&dsai, 0, sizeof(dsai));
    dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    dsai.descriptorPool = pt->descPool;
    dsai.descriptorSetCount = 1;

    dsai.pSetLayouts = &pt->gbufferSetLayout;
    if (ctx->fn.AllocateDescriptorSets(ctx->device, &dsai, &pt->gbufferDescSet) != VK_SUCCESS) return 0;

    if (pt->rtHybridSetLayout != VK_NULL_HANDLE) {
        dsai.pSetLayouts = &pt->rtHybridSetLayout;
        if (ctx->fn.AllocateDescriptorSets(ctx->device, &dsai, &pt->rtHybridDescSet) != VK_SUCCESS)
            pt->stats.rtPipelinesCompiled = 0;
    }
    if (pt->pathtraceSetLayout != VK_NULL_HANDLE) {
        dsai.pSetLayouts = &pt->pathtraceSetLayout;
        if (ctx->fn.AllocateDescriptorSets(ctx->device, &dsai, &pt->pathtraceDescSet) != VK_SUCCESS)
            pt->stats.rtPipelinesCompiled = 0;
    }

    dsai.pSetLayouts = &pt->svgfTempSetLayout;
    if (ctx->fn.AllocateDescriptorSets(ctx->device, &dsai, &pt->svgfTempDescSet) != VK_SUCCESS) return 0;

    for (int i = 0; i < 3; ++i) {
        dsai.pSetLayouts = &pt->svgfAtrousSetLayout;
        if (ctx->fn.AllocateDescriptorSets(ctx->device, &dsai, &pt->svgfAtrousDescSets[i]) != VK_SUCCESS) return 0;
    }

    dsai.pSetLayouts = &pt->casSetLayout;
    if (ctx->fn.AllocateDescriptorSets(ctx->device, &dsai, &pt->casDescSet) != VK_SUCCESS) return 0;

    dsai.pSetLayouts = &pt->uiSetLayout;
    if (ctx->fn.AllocateDescriptorSets(ctx->device, &dsai, &pt->uiDescSet) != VK_SUCCESS) return 0;

    return 1;
}

int vk_pathtrace_init(vk_pathtrace_t* pt, vk_context_t* ctx, uint32_t width, uint32_t height,
                       VkDescriptorSetLayout textureLayout)
{
    if (!pt || !ctx || !ctx->initialized) return 0;
    memset(pt, 0, sizeof(*pt));
    pt->textureLayout = textureLayout;

    if (width == 0) width = ctx->renderWidth ? ctx->renderWidth : 640u;
    if (height == 0) height = ctx->renderHeight ? ctx->renderHeight : 480u;

    if (!vk_backend_create_buffer(ctx, sizeof(vk_scene_ubo_t), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                  0, &pt->uboBuf)) {
        return 0;
    }

    if (!vk_backend_create_buffer(ctx, sizeof(vk_ui_vertex_t) * 6u * 256u, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                  0, &pt->uiVertBuf)) {
        vk_pathtrace_shutdown(pt, ctx);
        return 0;
    }

    VkSamplerCreateInfo sci;
    memset(&sci, 0, sizeof(sci));
    sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = VK_FILTER_LINEAR;
    sci.minFilter = VK_FILTER_LINEAR;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (ctx->fn.CreateSampler(ctx->device, &sci, NULL, &pt->uiSampler) != VK_SUCCESS) {
        vk_pathtrace_shutdown(pt, ctx);
        return 0;
    }

    if (!vk_create_render_targets(pt, ctx, width, height) ||
        !vk_create_gbuffer_pipeline(pt, ctx) ||
        !vk_create_ui_pipeline(pt, ctx) ||
        !vk_create_rt_and_compute_pipelines(pt, ctx) ||
        !vk_allocate_descriptors(pt, ctx)) {
        vk_pathtrace_shutdown(pt, ctx);
        return 0;
    }

    pt->stats.allPipelinesCompiled = 1;
    pt->initialized = 1;
    return 1;
}

void vk_pathtrace_shutdown(vk_pathtrace_t* pt, vk_context_t* ctx)
{
    if (!pt) return;
    if (ctx && ctx->device != VK_NULL_HANDLE) {
        if (ctx->fn.DeviceWaitIdle) ctx->fn.DeviceWaitIdle(ctx->device);

        if (pt->glowOverlayPipeline) ctx->fn.DestroyPipeline(ctx->device, pt->glowOverlayPipeline, NULL);
        if (pt->fogLayerPipeline) ctx->fn.DestroyPipeline(ctx->device, pt->fogLayerPipeline, NULL);
        if (pt->gbufferPipeline)   ctx->fn.DestroyPipeline(ctx->device, pt->gbufferPipeline, NULL);
        if (pt->gbufferPipeLayout) ctx->fn.DestroyPipelineLayout(ctx->device, pt->gbufferPipeLayout, NULL);
        if (pt->gbufferSetLayout)  ctx->fn.DestroyDescriptorSetLayout(ctx->device, pt->gbufferSetLayout, NULL);

        if (pt->rtHybridPipeline)   ctx->fn.DestroyPipeline(ctx->device, pt->rtHybridPipeline, NULL);
        if (pt->rtHybridPipeLayout) ctx->fn.DestroyPipelineLayout(ctx->device, pt->rtHybridPipeLayout, NULL);
        if (pt->rtHybridSetLayout)  ctx->fn.DestroyDescriptorSetLayout(ctx->device, pt->rtHybridSetLayout, NULL);

        if (pt->pathtracePipeline)   ctx->fn.DestroyPipeline(ctx->device, pt->pathtracePipeline, NULL);
        if (pt->pathtracePipeLayout) ctx->fn.DestroyPipelineLayout(ctx->device, pt->pathtracePipeLayout, NULL);
        if (pt->pathtraceSetLayout)  ctx->fn.DestroyDescriptorSetLayout(ctx->device, pt->pathtraceSetLayout, NULL);

        if (pt->svgfTempPipeline)   ctx->fn.DestroyPipeline(ctx->device, pt->svgfTempPipeline, NULL);
        if (pt->svgfTempPipeLayout) ctx->fn.DestroyPipelineLayout(ctx->device, pt->svgfTempPipeLayout, NULL);
        if (pt->svgfTempSetLayout)  ctx->fn.DestroyDescriptorSetLayout(ctx->device, pt->svgfTempSetLayout, NULL);

        if (pt->svgfAtrousPipeline)   ctx->fn.DestroyPipeline(ctx->device, pt->svgfAtrousPipeline, NULL);
        if (pt->svgfAtrousPipeLayout) ctx->fn.DestroyPipelineLayout(ctx->device, pt->svgfAtrousPipeLayout, NULL);
        if (pt->svgfAtrousSetLayout)  ctx->fn.DestroyDescriptorSetLayout(ctx->device, pt->svgfAtrousSetLayout, NULL);

        if (pt->casPipeline)   ctx->fn.DestroyPipeline(ctx->device, pt->casPipeline, NULL);
        if (pt->casPipeLayout) ctx->fn.DestroyPipelineLayout(ctx->device, pt->casPipeLayout, NULL);
        if (pt->casSetLayout)  ctx->fn.DestroyDescriptorSetLayout(ctx->device, pt->casSetLayout, NULL);

        if (pt->uiPipeline)   ctx->fn.DestroyPipeline(ctx->device, pt->uiPipeline, NULL);
        if (pt->uiPipeLayout) ctx->fn.DestroyPipelineLayout(ctx->device, pt->uiPipeLayout, NULL);
        if (pt->uiSetLayout)  ctx->fn.DestroyDescriptorSetLayout(ctx->device, pt->uiSetLayout, NULL);

        if (pt->descPool)  ctx->fn.DestroyDescriptorPool(ctx->device, pt->descPool, NULL);
        if (pt->uiSampler) ctx->fn.DestroySampler(ctx->device, pt->uiSampler, NULL);

        vk_destroy_render_targets(pt, ctx);
        vk_backend_destroy_buffer(ctx, &pt->uiVertBuf);
        vk_backend_destroy_buffer(ctx, &pt->uboBuf);
    }
    memset(pt, 0, sizeof(*pt));
}

int vk_pathtrace_resize(vk_pathtrace_t* pt, vk_context_t* ctx, uint32_t width, uint32_t height)
{
    if (!pt || !pt->initialized || !ctx || width == 0 || height == 0) return 0;
    ctx->fn.DeviceWaitIdle(ctx->device);
    return vk_create_render_targets(pt, ctx, width, height);
}

void vk_pathtrace_reset_history(vk_pathtrace_t* pt)
{
    if (!pt) return;
    pt->historyValid = 0;
}

void vk_pathtrace_clear_ui(vk_pathtrace_t* pt)
{
    if (!pt) return;
    pt->hasUiOverlay = 0;
    pt->stats.uiOverlayActive = 0;
}

int vk_pathtrace_upload_ui_rgba(vk_pathtrace_t* pt, vk_context_t* ctx,
                                const uint8_t* rgba, uint32_t width, uint32_t height)
{
    if (!pt || !pt->initialized || !ctx || !rgba || width == 0 || height == 0) return 0;
    if (width != pt->uiOverlayImg.width || height != pt->uiOverlayImg.height || !pt->uiStagingBuf.mapped) return 0;

    size_t bytes = (size_t)width * (size_t)height * 4u;
    memcpy(pt->uiStagingBuf.mapped, rgba, bytes);

    VkCommandBuffer cmd = vk_backend_begin_oneshot(ctx);
    if (cmd == VK_NULL_HANDLE) return 0;

    vk_backend_cmd_transition_image(ctx, cmd, &pt->uiOverlayImg,
                                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
    VkBufferImageCopy reg;
    memset(&reg, 0, sizeof(reg));
    reg.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    reg.imageSubresource.layerCount = 1;
    reg.imageExtent.width = width;
    reg.imageExtent.height = height;
    reg.imageExtent.depth = 1;
    ctx->fn.CmdCopyBufferToImage(cmd, pt->uiStagingBuf.buffer, pt->uiOverlayImg.image,
                                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &reg);
    vk_backend_cmd_transition_image(ctx, cmd, &pt->uiOverlayImg,
                                    VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_ASPECT_COLOR_BIT);
    if (!vk_backend_end_oneshot(ctx, cmd)) return 0;

    pt->hasUiOverlay = 1;
    pt->stats.uiOverlayActive = 1;
    return 1;
}

int vk_pathtrace_draw_ui_quads(vk_pathtrace_t* pt, vk_context_t* ctx,
                               const vk_ui_vertex_t* verts, uint32_t vertCount,
                               float paperWhiteScale, int clearFirst)
{
    if (!pt || !pt->initialized || !ctx || !verts || vertCount == 0) return 0;
    uint32_t maxVerts = (uint32_t)(pt->uiVertBuf.size / sizeof(vk_ui_vertex_t));
    if (vertCount > maxVerts) vertCount = maxVerts;
    memcpy(pt->uiVertBuf.mapped, verts, (size_t)vertCount * sizeof(vk_ui_vertex_t));

    VkDescriptorImageInfo imgInfo = { pt->uiSampler, pt->uiOverlayImg.view, VK_IMAGE_LAYOUT_GENERAL };
    VkWriteDescriptorSet w = {
        VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, pt->uiDescSet, 0, 0, 1,
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &imgInfo, NULL, NULL
    };
    ctx->fn.UpdateDescriptorSets(ctx->device, 1, &w, 0, NULL);

    VkCommandBuffer cmd = vk_backend_begin_oneshot(ctx);
    if (cmd == VK_NULL_HANDLE) return 0;

    vk_backend_cmd_transition_image(ctx, cmd, &pt->uiOverlayImg,
                                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);

    VkRenderingAttachmentInfo att;
    memset(&att, 0, sizeof(att));
    att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    att.imageView = pt->uiOverlayImg.view;
    att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    att.loadOp = clearFirst ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

    VkRenderingInfo ri;
    memset(&ri, 0, sizeof(ri));
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    ri.renderArea.extent.width = pt->uiOverlayImg.width;
    ri.renderArea.extent.height = pt->uiOverlayImg.height;
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &att;

    ctx->fn.CmdBeginRendering(cmd, &ri);
    ctx->fn.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pt->uiPipeline);
    ctx->fn.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pt->uiPipeLayout, 0, 1, &pt->uiDescSet, 0, NULL);

    VkViewport vp = { 0.0f, 0.0f, (float)pt->uiOverlayImg.width, (float)pt->uiOverlayImg.height, 0.0f, 1.0f };
    VkRect2D sc = { { 0, 0 }, { pt->uiOverlayImg.width, pt->uiOverlayImg.height } };
    ctx->fn.CmdSetViewport(cmd, 0, 1, &vp);
    ctx->fn.CmdSetScissor(cmd, 0, 1, &sc);

    vk_ui_pc_t pc;
    pc.params[0] = (paperWhiteScale > 0.0f) ? paperWhiteScale : 1.0f;
    pc.params[1] = 0.0f; /* solid/vertex-colored quads */
    pc.params[2] = 0.0f;
    pc.params[3] = 0.0f;
    ctx->fn.CmdPushConstants(cmd, pt->uiPipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);

    VkDeviceSize off = 0;
    ctx->fn.CmdBindVertexBuffers(cmd, 0, 1, &pt->uiVertBuf.buffer, &off);
    ctx->fn.CmdDraw(cmd, vertCount, 1, 0, 0);
    ctx->fn.CmdEndRendering(cmd);

    vk_backend_cmd_transition_image(ctx, cmd, &pt->uiOverlayImg,
                                    VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_ASPECT_COLOR_BIT);
    if (!vk_backend_end_oneshot(ctx, cmd)) return 0;

    pt->hasUiOverlay = 1;
    pt->stats.uiOverlayActive = 1;
    return 1;
}

static void vk_update_descriptors(vk_pathtrace_t* pt, vk_context_t* ctx, vk_rt_scene_t* rt,
                                  int curSlot, int prevSlot, int effMode)
{
    VkDescriptorBufferInfo uboInfo   = { pt->uboBuf.buffer,   0, sizeof(vk_scene_ubo_t) };
    VkDescriptorBufferInfo triInfo   = { rt->triBuf.buffer,   0, VK_WHOLE_SIZE };
    VkDescriptorBufferInfo matInfo   = { rt->matBuf.buffer,   0, VK_WHOLE_SIZE };
    VkDescriptorBufferInfo lightInfo = { rt->lightBuf.buffer, 0, VK_WHOLE_SIZE };
    VkDescriptorImageInfo  atlasInfo = { rt->textures.atlasSampler, rt->textures.atlas.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };

    /* 1. GBuffer descriptors */
    {
        VkWriteDescriptorSet ws[4];
        memset(ws, 0, sizeof(ws));
        ws[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; ws[0].dstSet = pt->gbufferDescSet; ws[0].dstBinding = 0; ws[0].descriptorCount = 1; ws[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; ws[0].pBufferInfo = &uboInfo;
        ws[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; ws[1].dstSet = pt->gbufferDescSet; ws[1].dstBinding = 1; ws[1].descriptorCount = 1; ws[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; ws[1].pBufferInfo = &matInfo;
        ws[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; ws[2].dstSet = pt->gbufferDescSet; ws[2].dstBinding = 2; ws[2].descriptorCount = 1; ws[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; ws[2].pBufferInfo = &lightInfo;
        ws[3].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; ws[3].dstSet = pt->gbufferDescSet; ws[3].dstBinding = 3; ws[3].descriptorCount = 1; ws[3].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; ws[3].pImageInfo = &atlasInfo;
        ctx->fn.UpdateDescriptorSets(ctx->device, 4, ws, 0, NULL);
    }

    /* 2. RT Hybrid & Path-Traced GI descriptors (when TLAS ready) */
    if (rt->stats.tlasReady && rt->tlas.handle != VK_NULL_HANDLE) {
        VkWriteDescriptorSetAccelerationStructureKHR asWrite;
        memset(&asWrite, 0, sizeof(asWrite));
        asWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
        asWrite.accelerationStructureCount = 1;
        asWrite.pAccelerationStructures = &rt->tlas.handle;

        if (effMode == STD3D_RT_HYBRID && pt->rtHybridDescSet != VK_NULL_HANDLE) {
            VkDescriptorImageInfo imgs[5] = {
                { VK_NULL_HANDLE, pt->directHdr.view,              VK_IMAGE_LAYOUT_GENERAL },
                { VK_NULL_HANDLE, pt->albedoMetallic.view,         VK_IMAGE_LAYOUT_GENERAL },
                { VK_NULL_HANDLE, pt->normalRough[curSlot].view,   VK_IMAGE_LAYOUT_GENERAL },
                { VK_NULL_HANDLE, pt->worldPosDepth[curSlot].view, VK_IMAGE_LAYOUT_GENERAL },
                { VK_NULL_HANDLE, pt->rtRaw.view,                  VK_IMAGE_LAYOUT_GENERAL }
            };
            VkWriteDescriptorSet ws[11];
            memset(ws, 0, sizeof(ws));
            ws[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; ws[0].dstSet = pt->rtHybridDescSet; ws[0].dstBinding = 0; ws[0].descriptorCount = 1; ws[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; ws[0].pBufferInfo = &uboInfo;
            ws[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; ws[1].pNext = &asWrite; ws[1].dstSet = pt->rtHybridDescSet; ws[1].dstBinding = 1; ws[1].descriptorCount = 1; ws[1].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
            ws[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; ws[2].dstSet = pt->rtHybridDescSet; ws[2].dstBinding = 2; ws[2].descriptorCount = 1; ws[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; ws[2].pBufferInfo = &triInfo;
            ws[3].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; ws[3].dstSet = pt->rtHybridDescSet; ws[3].dstBinding = 3; ws[3].descriptorCount = 1; ws[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; ws[3].pBufferInfo = &matInfo;
            ws[4].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; ws[4].dstSet = pt->rtHybridDescSet; ws[4].dstBinding = 4; ws[4].descriptorCount = 1; ws[4].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; ws[4].pBufferInfo = &lightInfo;
            for (uint32_t i = 0; i < 5; ++i) {
                ws[5 + i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                ws[5 + i].dstSet = pt->rtHybridDescSet;
                ws[5 + i].dstBinding = 5 + i;
                ws[5 + i].descriptorCount = 1;
                ws[5 + i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
                ws[5 + i].pImageInfo = &imgs[i];
            }
            ws[10].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; ws[10].dstSet = pt->rtHybridDescSet; ws[10].dstBinding = 10; ws[10].descriptorCount = 1; ws[10].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; ws[10].pImageInfo = &atlasInfo;
            ctx->fn.UpdateDescriptorSets(ctx->device, 11, ws, 0, NULL);
        }

        if (effMode == STD3D_RT_PATHTRACED_GI && pt->pathtraceDescSet != VK_NULL_HANDLE) {
            VkDescriptorImageInfo imgs[6] = {
                { VK_NULL_HANDLE, pt->rtRaw.view,                  VK_IMAGE_LAYOUT_GENERAL },
                { VK_NULL_HANDLE, pt->albedoMetallic.view,         VK_IMAGE_LAYOUT_GENERAL },
                { VK_NULL_HANDLE, pt->normalRough[curSlot].view,   VK_IMAGE_LAYOUT_GENERAL },
                { VK_NULL_HANDLE, pt->worldPosDepth[curSlot].view, VK_IMAGE_LAYOUT_GENERAL },
                { VK_NULL_HANDLE, pt->motionVectors.view,          VK_IMAGE_LAYOUT_GENERAL },
                { VK_NULL_HANDLE, pt->directHdr.view,              VK_IMAGE_LAYOUT_GENERAL }
            };
            VkWriteDescriptorSet ws[12];
            memset(ws, 0, sizeof(ws));
            ws[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; ws[0].dstSet = pt->pathtraceDescSet; ws[0].dstBinding = 0; ws[0].descriptorCount = 1; ws[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; ws[0].pBufferInfo = &uboInfo;
            ws[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; ws[1].pNext = &asWrite; ws[1].dstSet = pt->pathtraceDescSet; ws[1].dstBinding = 1; ws[1].descriptorCount = 1; ws[1].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
            ws[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; ws[2].dstSet = pt->pathtraceDescSet; ws[2].dstBinding = 2; ws[2].descriptorCount = 1; ws[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; ws[2].pBufferInfo = &triInfo;
            ws[3].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; ws[3].dstSet = pt->pathtraceDescSet; ws[3].dstBinding = 3; ws[3].descriptorCount = 1; ws[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; ws[3].pBufferInfo = &matInfo;
            ws[4].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; ws[4].dstSet = pt->pathtraceDescSet; ws[4].dstBinding = 4; ws[4].descriptorCount = 1; ws[4].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; ws[4].pBufferInfo = &lightInfo;
            for (uint32_t i = 0; i < 5; ++i) {
                ws[5 + i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                ws[5 + i].dstSet = pt->pathtraceDescSet;
                ws[5 + i].dstBinding = 5 + i;
                ws[5 + i].descriptorCount = 1;
                ws[5 + i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
                ws[5 + i].pImageInfo = &imgs[i];
            }
            ws[10].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; ws[10].dstSet = pt->pathtraceDescSet; ws[10].dstBinding = 10; ws[10].descriptorCount = 1; ws[10].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; ws[10].pImageInfo = &atlasInfo;
            ws[11] = ws[5];
            ws[11].dstBinding = 11;
            ws[11].pImageInfo = &imgs[5];
            ctx->fn.UpdateDescriptorSets(ctx->device, 12, ws, 0, NULL);
        }
    }

    /* 3. SVGF Temporal descriptors */
    {
        VkImageView rawView = (effMode == STD3D_RT_OFF) ? pt->directHdr.view : pt->rtRaw.view;
        VkDescriptorImageInfo imgs[11] = {
            { VK_NULL_HANDLE, rawView,                           VK_IMAGE_LAYOUT_GENERAL },
            { VK_NULL_HANDLE, pt->svgfAccum[prevSlot].view,      VK_IMAGE_LAYOUT_GENERAL },
            { VK_NULL_HANDLE, pt->svgfMoments[prevSlot].view,    VK_IMAGE_LAYOUT_GENERAL },
            { VK_NULL_HANDLE, pt->normalRough[curSlot].view,     VK_IMAGE_LAYOUT_GENERAL },
            { VK_NULL_HANDLE, pt->normalRough[prevSlot].view,    VK_IMAGE_LAYOUT_GENERAL },
            { VK_NULL_HANDLE, pt->worldPosDepth[curSlot].view,   VK_IMAGE_LAYOUT_GENERAL },
            { VK_NULL_HANDLE, pt->worldPosDepth[prevSlot].view,  VK_IMAGE_LAYOUT_GENERAL },
            { VK_NULL_HANDLE, pt->motionVectors.view,            VK_IMAGE_LAYOUT_GENERAL },
            { VK_NULL_HANDLE, pt->svgfAccum[curSlot].view,       VK_IMAGE_LAYOUT_GENERAL },
            { VK_NULL_HANDLE, pt->svgfMoments[curSlot].view,     VK_IMAGE_LAYOUT_GENERAL },
            { VK_NULL_HANDLE, pt->deviceDepth.view,              VK_IMAGE_LAYOUT_GENERAL }
        };
        VkWriteDescriptorSet ws[12];
        memset(ws, 0, sizeof(ws));
        ws[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; ws[0].dstSet = pt->svgfTempDescSet; ws[0].dstBinding = 0; ws[0].descriptorCount = 1; ws[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; ws[0].pBufferInfo = &uboInfo;
        for (uint32_t i = 0; i < 11; ++i) {
            ws[1 + i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            ws[1 + i].dstSet = pt->svgfTempDescSet;
            ws[1 + i].dstBinding = 1 + i;
            ws[1 + i].descriptorCount = 1;
            ws[1 + i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            ws[1 + i].pImageInfo = &imgs[i];
        }
        ctx->fn.UpdateDescriptorSets(ctx->device, 12, ws, 0, NULL);
    }

    /* 4. SVGF À-Trous 3-pass ping-pong descriptors */
    {
        VkImageView inViews[3]  = { pt->svgfAccum[curSlot].view, pt->atrousPing.view, pt->atrousPong.view };
        VkImageView outViews[3] = { pt->atrousPing.view,         pt->atrousPong.view, pt->atrousPing.view };
        for (int pass = 0; pass < 3; ++pass) {
            VkDescriptorImageInfo imgs[6] = {
                { VK_NULL_HANDLE, inViews[pass],                     VK_IMAGE_LAYOUT_GENERAL },
                { VK_NULL_HANDLE, pt->normalRough[curSlot].view,     VK_IMAGE_LAYOUT_GENERAL },
                { VK_NULL_HANDLE, pt->worldPosDepth[curSlot].view,   VK_IMAGE_LAYOUT_GENERAL },
                { VK_NULL_HANDLE, outViews[pass],                    VK_IMAGE_LAYOUT_GENERAL },
                { VK_NULL_HANDLE, pt->albedoMetallic.view,           VK_IMAGE_LAYOUT_GENERAL },
                { VK_NULL_HANDLE, pt->directHdr.view,                VK_IMAGE_LAYOUT_GENERAL }
            };
            VkWriteDescriptorSet ws[6];
            memset(ws, 0, sizeof(ws));
            for (uint32_t i = 0; i < 6; ++i) {
                ws[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                ws[i].dstSet = pt->svgfAtrousDescSets[pass];
                ws[i].dstBinding = i;
                ws[i].descriptorCount = 1;
                ws[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
                ws[i].pImageInfo = &imgs[i];
            }
            ctx->fn.UpdateDescriptorSets(ctx->device, 6, ws, 0, NULL);
        }
    }

    /* 5. CAS + Tonemap + Albedo Remodulation descriptors */
    {
        VkImageView denoisedView = (effMode > STD3D_RT_OFF) ? pt->atrousPing.view : pt->svgfAccum[curSlot].view;
        VkDescriptorImageInfo imgs[6] = {
            { VK_NULL_HANDLE, denoisedView,                    VK_IMAGE_LAYOUT_GENERAL },
            { VK_NULL_HANDLE, pt->uiOverlayImg.view,           VK_IMAGE_LAYOUT_GENERAL },
            { VK_NULL_HANDLE, ctx->offscreenHdr.view,          VK_IMAGE_LAYOUT_GENERAL },
            { VK_NULL_HANDLE, ctx->offscreenDisplay.view,      VK_IMAGE_LAYOUT_GENERAL },
            { VK_NULL_HANDLE, pt->albedoMetallic.view,         VK_IMAGE_LAYOUT_GENERAL },
            { VK_NULL_HANDLE, pt->worldPosDepth[curSlot].view, VK_IMAGE_LAYOUT_GENERAL }
        };
        VkWriteDescriptorSet ws[7];
        memset(ws, 0, sizeof(ws));
        ws[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; ws[0].dstSet = pt->casDescSet; ws[0].dstBinding = 0; ws[0].descriptorCount = 1; ws[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; ws[0].pBufferInfo = &uboInfo;
        for (uint32_t i = 0; i < 6; ++i) {
            ws[1 + i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            ws[1 + i].dstSet = pt->casDescSet;
            ws[1 + i].dstBinding = 1 + i;
            ws[1 + i].descriptorCount = 1;
            ws[1 + i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            ws[1 + i].pImageInfo = &imgs[i];
        }
        ctx->fn.UpdateDescriptorSets(ctx->device, 7, ws, 0, NULL);
    }
}

/* The glow rays are primary rays. Bound them, and the additive raster
 * draw, to the screen area touched by the emitting cards. Do not cull
 * anything from the scene, from visibility tests or from the BVH. */
static void vk_glow_rect(vk_scene_ubo_t* ubo, const std3D_sceneFrame_t* scene)
{
    const float* m = ubo->viewProjUnjittered;
    int w = (int)ubo->flags[0], h = (int)ubo->flags[1];
    int left = w, top = h, right = 0, bottom = 0;
    /* Keep the complete edge pixel, subpixel AA samples and projection jitter. */
    float padX = 2.0f + 0.5f * w * fabsf(ubo->fogEndDensity[2]);
    float padY = 2.0f + 0.5f * h * fabsf(ubo->fogEndDensity[3]);
    for (uint32_t i = 0; i < scene->triCount; ++i) {
        const std3D_sceneTri_t* t = &scene->tris[i];
        if (t->matId >= scene->materialCount || (t->surfaceFlags & STD3D_SURF_FLAG_SABER_BLADE))
            continue;
        const std3D_sceneMaterial_t* mat = &scene->materials[t->matId];
        if (mat->albedoFactor[3] != 0.0f ||
            ((mat->flags & STD3D_MAT_FLAG_JKGM_ATLAS) && !mat->cpuEmissiveRgba))
            continue;
        float x0 = (float)w, y0 = (float)h, x1 = 0.0f, y1 = 0.0f;
        int behind = 0;
        for (int k = 0; k < 3; ++k) {
            const float* p = t->v[k].pos;
            float cw = m[3]*p[0] + m[7]*p[1] + m[11]*p[2] + m[15];
            if (cw < -1e-4f) { ++behind; continue; }
            if (!(cw > 1e-4f)) goto full;
            float x = 0.5f * w * (1.0f + (m[0]*p[0] + m[4]*p[1] + m[8]*p[2] + m[12]) / cw);
            float y = 0.5f * h * (1.0f - (m[1]*p[0] + m[5]*p[1] + m[9]*p[2] + m[13]) / cw);
            if (!isfinite(x) || !isfinite(y)) goto full;
            if (x - padX < x0) x0 = x - padX;
            if (y - padY < y0) y0 = y - padY;
            if (x + padX > x1) x1 = x + padX;
            if (y + padY > y1) y1 = y + padY;
        }
        if (behind == 3) continue;
        if (behind) goto full; /* Clipping at the eye could widen the projection. */
        /* Reject each box before taking the union. Offscreen cards on
         * opposite sides must not form a rectangle across the whole view. */
        if (x0 >= w || y0 >= h || x1 <= 0 || y1 <= 0) continue;
        if (x0 < left)   left   = x0 <= 0 ? 0 : (int)x0;
        if (y0 < top)    top    = y0 <= 0 ? 0 : (int)y0;
        if (x1 > right)  right  = x1 >= w ? w : (int)ceilf(x1);
        if (y1 > bottom) bottom = y1 >= h ? h : (int)ceilf(y1);
    }
    if (left >= right || top >= bottom) return; /* Zero-initialized empty rect. */
    ubo->glowRect[0] = left;
    ubo->glowRect[1] = top;
    ubo->glowRect[2] = right;
    ubo->glowRect[3] = bottom;
    return;
full:
    ubo->glowRect[2] = w;
    ubo->glowRect[3] = h;
}

int vk_pathtrace_render_frame(vk_pathtrace_t* pt, vk_context_t* ctx,
                              vk_rt_scene_t* rt, vk_upscalers_state_t* upscalers,
                              const std3D_sceneFrame_t* scene, const std3D_modernConfig_t* cfg)
{
    if (!pt || !pt->initialized || !ctx || !ctx->initialized || !rt ||
        pt->textureLayout != rt->textures.layout) return 0;

    std3D_modernConfig_t localCfg;
    if (cfg) localCfg = *cfg;
    else std3D_modernInitDefaults(&localCfg);

    /* Reduce only the scene grid. Readback, HUD and presentation remain native. */
    int external = upscalers && upscalers->fsrContext && upscalers->status.fidelityFxDllLoaded;
    uint32_t rw = external ? upscalers->status.renderWidth : ctx->renderWidth;
    uint32_t rh = external ? upscalers->status.renderHeight : ctx->renderHeight;
    if (pt->width != rw || pt->height != rh) {
        if (!vk_pathtrace_resize(pt, ctx, rw, rh)) return 0;
    }
    if (external && !pt->upscaled.image) {
        if (!vk_backend_create_image(ctx, ctx->renderWidth, ctx->renderHeight, VK_FORMAT_R16G16B16A16_SFLOAT,
                                     VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                                     VK_IMAGE_ASPECT_COLOR_BIT, &pt->upscaled)) return 0;
        pt->historyValid = 0;
    }
    if (upscalers) {
        vk_upscalers_begin_frame_latency(upscalers, ctx, &localCfg);
    }

    /* Resolve effective RT mode with graceful fallback on non-RT GPUs */
    int reqMode = localCfg.rtMode;
    int canRt = (rt->stats.hwRtAvailable && rt->stats.tlasReady && pt->stats.rtPipelinesCompiled &&
                 pt->rtHybridPipeline != VK_NULL_HANDLE && pt->pathtracePipeline != VK_NULL_HANDLE);
    int effMode = (reqMode > STD3D_RT_OFF && canRt) ? reqMode : STD3D_RT_OFF;

    pt->stats.lastRequestedRtMode = reqMode;
    pt->stats.lastEffectiveRtMode = effMode;
    pt->stats.lastRtFallback = (reqMode > STD3D_RT_OFF && effMode == STD3D_RT_OFF) ? 1 : 0;

    /* Discard pre-switch colors when the setting changes, while keeping
     * temporal samples during ordinary room-to-room interpolation. */
    int fogMode = scene && scene->fogEnabled ? scene->fogMode : 0;
    if (pt->lastEffectiveMode != effMode || pt->lastFogMode != fogMode) {
        pt->historyValid = 0;
        pt->lastEffectiveMode = effMode;
        pt->lastFogMode = fogMode;
    }

    /* Raster with AA off must stay steady even if RT fell back, motion
     * vectors are requested or a dormant upscaler request is stored. */
    int temporal = external || effMode != STD3D_RT_OFF || localCfg.aaMode == STD3D_AA_TAA;

    /* Populate Scene UBO */
    vk_scene_ubo_t ubo;
    memset(&ubo, 0, sizeof(ubo));
    if (scene) {
        memcpy(ubo.view,               scene->camera.view,               sizeof(float) * 16u);
        memcpy(ubo.proj, temporal ? scene->camera.proj : scene->camera.projUnjittered, sizeof(ubo.proj));
        memcpy(ubo.viewProj, temporal ? scene->camera.viewProj : scene->camera.viewProjUnjittered, sizeof(ubo.viewProj));
        memcpy(ubo.viewProjUnjittered, scene->camera.viewProjUnjittered, sizeof(float) * 16u);
        memcpy(ubo.invViewProj,        scene->camera.invViewProj,        sizeof(float) * 16u);
        memcpy(ubo.prevViewProj,       scene->camera.prevViewProj,       sizeof(float) * 16u);

        ubo.camPos[0] = scene->camera.camPos[0];
        ubo.camPos[1] = scene->camera.camPos[1];
        ubo.camPos[2] = scene->camera.camPos[2];
        ubo.camPos[3] = scene->camera.nearPlane > 0.0f ? scene->camera.nearPlane : 0.05f;

        ubo.camForward[0] = scene->camera.camForward[0];
        ubo.camForward[1] = scene->camera.camForward[1];
        ubo.camForward[2] = scene->camera.camForward[2];
        ubo.camForward[3] = scene->camera.farPlane > 0.0f ? scene->camera.farPlane : 500.0f;

        ubo.ambientFog0[0] = scene->ambientRGB[0];
        ubo.ambientFog0[1] = scene->ambientRGB[1];
        ubo.ambientFog0[2] = scene->ambientRGB[2];
        ubo.ambientFog0[3] = fogMode ? 1.0f : 0.0f;

        ubo.skyFog1[0] = scene->skyColorRGB[0];
        ubo.skyFog1[1] = scene->skyColorRGB[1];
        ubo.skyFog1[2] = scene->skyColorRGB[2];
        ubo.skyFog1[3] = (float)fogMode;

        ubo.fogColorStart[0] = scene->fogColorRGB[0];
        ubo.fogColorStart[1] = scene->fogColorRGB[1];
        ubo.fogColorStart[2] = scene->fogColorRGB[2];
        ubo.fogColorStart[3] = scene->fogStart;

        ubo.fogEndDensity[0] = scene->fogEnd;
        ubo.fogEndDensity[1] = scene->fogDensity;
        if (fogMode) {
            ubo.fogProfile[0] = scene->fogMaxOpacity;
            ubo.fogProfile[1] = scene->fogSkyFactor;
            ubo.fogProfile[2] = scene->fogEmissiveAttenuation;
            ubo.fogProfile[3] = (float)scene->fogRadial;
        }
        if (external) {
            float jx, jy;
            std3D_modernGetHaltonJitter(scene->camera.frameIndex, rw, rh, &jx, &jy);
            ubo.proj[8] = jx;
            ubo.proj[9] = jy;
            std3D_sceneMat4Multiply(ubo.viewProj, ubo.proj, ubo.view);
        }
        ubo.fogEndDensity[2] = temporal ? ubo.proj[8] : 0.0f;
        ubo.fogEndDensity[3] = temporal ? ubo.proj[9] : 0.0f;
    } else {
        std3D_sceneMat4Identity(ubo.view);
        std3D_sceneMat4Identity(ubo.proj);
        std3D_sceneMat4Identity(ubo.viewProj);
        std3D_sceneMat4Identity(ubo.viewProjUnjittered);
        std3D_sceneMat4Identity(ubo.invViewProj);
        std3D_sceneMat4Identity(ubo.prevViewProj);
        ubo.ambientFog0[0] = ubo.ambientFog0[1] = ubo.ambientFog0[2] = 0.15f;
        ubo.skyFog1[0] = 0.10f; ubo.skyFog1[1] = 0.15f; ubo.skyFog1[2] = 0.25f;
    }

    int useTemporal = temporal && pt->historyValid && scene && scene->camera.hasPrevViewProj;
    int hasGlowOnly = 0, needsGlowPass = 0;
    if (scene && scene->materials) {
        for (uint32_t i = 0; i < scene->materialCount; ++i) {
            const std3D_sceneMaterial_t* m = &scene->materials[i];
            if (m->albedoFactor[3] != 0.0f) continue;
            hasGlowOnly = 1;
            /* An idle JKGM flash cel with no emission map is invisible. It
             * must still be skipped by visibility rays, but cannot contribute
             * any light, even with an emissive factor (materialEmission). */
            if (!(m->flags & STD3D_MAT_FLAG_JKGM_ATLAS) || m->cpuEmissiveRgba) {
                needsGlowPass = 1;
                break;
            }
        }
    }

    ubo.counts[0] = rt->stats.totalTriCount;
    ubo.counts[1] = rt->stats.staticTriCount;
    ubo.counts[2] = rt->stats.lightCount;
    ubo.counts[3] = rt->stats.materialCount ? rt->stats.materialCount : 1u;

    ubo.rtParams[0] = (uint32_t)effMode;
    ubo.rtParams[1] = (uint32_t)(localCfg.rtBounces < 1 ? 1 : (localCfg.rtBounces > 4 ? 4 : localCfg.rtBounces));
    ubo.rtParams[2] = (uint32_t)(localCfg.rtSpp < 1 ? 1 : (localCfg.rtSpp > 8 ? 8 : localCfg.rtSpp));
    ubo.rtParams[3] = scene ? scene->camera.frameIndex : (uint32_t)pt->stats.framesRendered;

    ubo.flags[0] = pt->width;
    ubo.flags[1] = pt->height;
    ubo.flags[2] = useTemporal ? 1u : 0u;
    if (needsGlowPass && scene->tris) vk_glow_rect(&ubo, scene);
    ubo.flags[3] = (canRt ? 1u : 0u) | (external ? 2u : 0u) |
                   (hasGlowOnly ? 4u : 0u) | (needsGlowPass ? 8u : 0u);

    ubo.postParams[0] = (float)localCfg.tonemapMode;
    /* Private mode 3 writes scRGB to RGBA16F while preserving the SDR RGBA8
     * bridge exactly for screenshots, ordinary windows and fallback. */
    ubo.postParams[1] = (!ctx->headless && ctx->swapchain.handle != VK_NULL_HANDLE)
                            ? (float)ctx->swapchain.activeHdrMode
                            : (localCfg.hdrDisplay == STD3D_HDR_SCRGB ? 3.0f : (float)VK_HDR_MODE_SDR);
    ubo.postParams[2] = localCfg.hdrPaperWhiteNits > 0.0f ? localCfg.hdrPaperWhiteNits : 200.0f;
    ubo.postParams[3] = localCfg.hdrPeakNits > 0.0f ? localCfg.hdrPeakNits : 1000.0f;

    ubo.postParams2[0] = localCfg.casSharpness;
    ubo.postParams2[1] = (float)localCfg.ditherOutput;
    ubo.postParams2[2] = 1.0f;
    ubo.postParams2[3] = pt->hasUiOverlay ? 1.0f : 0.0f;

    memcpy(pt->uboBuf.mapped, &ubo, sizeof(ubo));

    int curSlot  = pt->historySlot;
    int prevSlot = 1 - curSlot;

    uint32_t frameSlot = ctx->frameSlot;
    if (ctx->fn.WaitForFences(ctx->device, 1, &ctx->frameFences[frameSlot], VK_TRUE, UINT64_MAX) != VK_SUCCESS)
        return 0;

    vk_update_descriptors(pt, ctx, rt, curSlot, prevSlot, effMode);

    uint32_t swapIdx = 0;
    int hasSwapPresent = 0;
    if (!ctx->headless && ctx->swapchain.handle != VK_NULL_HANDLE && ctx->fn.AcquireNextImageKHR) {
        VkResult acq = ctx->fn.AcquireNextImageKHR(ctx->device, ctx->swapchain.handle, UINT64_MAX,
                                                   ctx->imageAvailSem[frameSlot], VK_NULL_HANDLE, &swapIdx);
        if (acq == VK_SUCCESS || acq == VK_SUBOPTIMAL_KHR) {
            hasSwapPresent = 1;
        }
    }

    VkCommandBuffer cmd = ctx->frameCmds[frameSlot];
    if (ctx->fn.ResetCommandBuffer(cmd, 0) != VK_SUCCESS) return 0;

    VkCommandBufferBeginInfo bi;
    memset(&bi, 0, sizeof(bi));
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (ctx->fn.BeginCommandBuffer(cmd, &bi) != VK_SUCCESS) return 0;

    uint32_t gx = (pt->width + 7u) / 8u;
    uint32_t gy = (pt->height + 7u) / 8u;

    /* ---- PASS A: Primary Visibility (Raster G-Buffer or Hardware Path Tracing) ---- */
    if (effMode == STD3D_RT_OFF || effMode == STD3D_RT_HYBRID) {
        vk_backend_cmd_transition_image(ctx, cmd, &pt->directHdr,              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
        vk_backend_cmd_transition_image(ctx, cmd, &pt->albedoMetallic,         VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
        vk_backend_cmd_transition_image(ctx, cmd, &pt->normalRough[curSlot],   VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
        vk_backend_cmd_transition_image(ctx, cmd, &pt->worldPosDepth[curSlot], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
        vk_backend_cmd_transition_image(ctx, cmd, &pt->motionVectors,          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
        vk_backend_cmd_transition_image(ctx, cmd, &pt->depthImg,               VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_DEPTH_BIT);

        VkRenderingAttachmentInfo colorAtts[5];
        memset(colorAtts, 0, sizeof(colorAtts));
        VkImageView views[5] = {
            pt->directHdr.view,
            pt->albedoMetallic.view,
            pt->normalRough[curSlot].view,
            pt->worldPosDepth[curSlot].view,
            pt->motionVectors.view
        };
        for (int i = 0; i < 5; ++i) {
            colorAtts[i].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            colorAtts[i].imageView = views[i];
            colorAtts[i].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            colorAtts[i].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            colorAtts[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        }
        /* Missing indoor geometry must stay black. The sky is drawn by sky faces. */
        colorAtts[0].clearValue.color.float32[3] = 1.0f;

        VkRenderingAttachmentInfo depthAtt;
        memset(&depthAtt, 0, sizeof(depthAtt));
        depthAtt.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        depthAtt.imageView = pt->depthImg.view;
        depthAtt.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depthAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depthAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depthAtt.clearValue.depthStencil.depth = 1.0f;

        VkRenderingInfo ri;
        memset(&ri, 0, sizeof(ri));
        ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        ri.renderArea.extent.width = pt->width;
        ri.renderArea.extent.height = pt->height;
        ri.layerCount = 1;
        ri.colorAttachmentCount = 5;
        ri.pColorAttachments = colorAtts;
        ri.pDepthAttachment = &depthAtt;

        ctx->fn.CmdBeginRendering(cmd, &ri);
        if (rt->rasterVertCount > 0) {
            ctx->fn.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pt->gbufferPipeline);
            VkDescriptorSet sets[] = { pt->gbufferDescSet, rt->textures.set };
            ctx->fn.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pt->gbufferPipeLayout,
                                          0, pt->textureLayout ? 2 : 1, sets, 0, NULL);
            VkViewport vp = { 0.0f, 0.0f, (float)pt->width, (float)pt->height, 0.0f, 1.0f };
            VkRect2D sc = { { 0, 0 }, { pt->width, pt->height } };
            ctx->fn.CmdSetViewport(cmd, 0, 1, &vp);
            ctx->fn.CmdSetScissor(cmd, 0, 1, &sc);
            VkDeviceSize off = 0;
            ctx->fn.CmdBindVertexBuffers(cmd, 0, 1, &rt->rasterVertBuf.buffer, &off);
            ctx->fn.CmdDraw(cmd, rt->rasterVertCount, 1, 0, 0);
        }
        ctx->fn.CmdEndRendering(cmd);

        /* No extra image allocation or pass when fog is off. Reuse rtRaw
         * until hybrid consumes the layer and writes that pixel's radiance. */
        int hybridFog = effMode == STD3D_RT_HYBRID && fogMode;
        if (hybridFog || (effMode == STD3D_RT_OFF && rt->rasterVertCount > 0 && ubo.glowRect[2] > 0)) {
            VkMemoryBarrier barrier;
            memset(&barrier, 0, sizeof(barrier));
            barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
            ctx->fn.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                       VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                                       VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                       VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, 0, 1, &barrier, 0, NULL, 0, NULL);
            if (hybridFog) {
                vk_backend_cmd_transition_image(ctx, cmd, &pt->rtRaw, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
                colorAtts[0].imageView = pt->rtRaw.view;
                colorAtts[0].clearValue.color.float32[3] = 0.0f;
            } else {
                colorAtts[0].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            }
            depthAtt.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            ri.colorAttachmentCount = 1;
            ctx->fn.CmdBeginRendering(cmd, &ri);
            if (rt->rasterVertCount > 0) {
                ctx->fn.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                         hybridFog ? pt->fogLayerPipeline : pt->glowOverlayPipeline);
                if (!hybridFog) {
                    VkRect2D bounds = {
                        {ubo.glowRect[0], ubo.glowRect[1]},
                        {(uint32_t)(ubo.glowRect[2] - ubo.glowRect[0]), (uint32_t)(ubo.glowRect[3] - ubo.glowRect[1])}
                    };
                    ctx->fn.CmdSetScissor(cmd, 0, 1, &bounds);
                }
                ctx->fn.CmdDraw(cmd, rt->rasterVertCount, 1, 0, 0);
            }
            ctx->fn.CmdEndRendering(cmd);
        }

        vk_backend_cmd_transition_image(ctx, cmd, &pt->directHdr,              VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_ASPECT_COLOR_BIT);
        vk_backend_cmd_transition_image(ctx, cmd, &pt->albedoMetallic,         VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_ASPECT_COLOR_BIT);
        vk_backend_cmd_transition_image(ctx, cmd, &pt->normalRough[curSlot],   VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_ASPECT_COLOR_BIT);
        vk_backend_cmd_transition_image(ctx, cmd, &pt->worldPosDepth[curSlot], VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_ASPECT_COLOR_BIT);
        vk_backend_cmd_transition_image(ctx, cmd, &pt->motionVectors,          VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_ASPECT_COLOR_BIT);
        vk_cmd_compute_barrier(ctx, cmd);

        if (effMode == STD3D_RT_HYBRID) {
            vk_backend_cmd_transition_image(ctx, cmd, &pt->rtRaw, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_ASPECT_COLOR_BIT);
            ctx->fn.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pt->rtHybridPipeline);
            VkDescriptorSet sets[] = { pt->rtHybridDescSet, rt->textures.set };
            ctx->fn.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pt->rtHybridPipeLayout,
                                          0, pt->textureLayout ? 2 : 1, sets, 0, NULL);
            ctx->fn.CmdDispatch(cmd, gx, gy, 1);
            vk_cmd_compute_barrier(ctx, cmd);
        }
    } else {
        /* Multi-Bounce Hardware Path-Traced GI (rtMode == 2) */
        vk_backend_cmd_transition_image(ctx, cmd, &pt->directHdr,              VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_ASPECT_COLOR_BIT);
        vk_backend_cmd_transition_image(ctx, cmd, &pt->rtRaw,                  VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_ASPECT_COLOR_BIT);
        vk_backend_cmd_transition_image(ctx, cmd, &pt->albedoMetallic,         VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_ASPECT_COLOR_BIT);
        vk_backend_cmd_transition_image(ctx, cmd, &pt->normalRough[curSlot],   VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_ASPECT_COLOR_BIT);
        vk_backend_cmd_transition_image(ctx, cmd, &pt->worldPosDepth[curSlot], VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_ASPECT_COLOR_BIT);
        vk_backend_cmd_transition_image(ctx, cmd, &pt->motionVectors,          VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_ASPECT_COLOR_BIT);

        ctx->fn.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pt->pathtracePipeline);
        VkDescriptorSet sets[] = { pt->pathtraceDescSet, rt->textures.set };
        ctx->fn.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pt->pathtracePipeLayout,
                                      0, pt->textureLayout ? 2 : 1, sets, 0, NULL);
        ctx->fn.CmdDispatch(cmd, gx, gy, 1);
        vk_cmd_compute_barrier(ctx, cmd);
    }

    /* ---- PASS B: denoise at render size, then reconstruct full-resolution color ---- */
    int svgfPasses = 0;
    {
        /* SVGF Temporal accumulation + variance estimation */
        ctx->fn.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pt->svgfTempPipeline);
        ctx->fn.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pt->svgfTempPipeLayout, 0, 1, &pt->svgfTempDescSet, 0, NULL);
        ctx->fn.CmdDispatch(cmd, gx, gy, 1);
        vk_cmd_compute_barrier(ctx, cmd);
        svgfPasses = 1;

        /* 3-iteration edge-stopping À-Trous spatial wavelet denoiser for RT Hybrid & Path-Traced GI */
        if (effMode > STD3D_RT_OFF) {
            ctx->fn.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pt->svgfAtrousPipeline);
            const int32_t steps[3] = { 1, 2, 4 };
            for (int iter = 0; iter < 3; ++iter) {
                vk_atrous_pc_t pc;
                pc.stepSize  = steps[iter];
                pc.iterIndex = iter;
                pc.width     = (int32_t)pt->width;
                pc.height    = (int32_t)pt->height;
                pc.fog       = fogMode != 0;
                ctx->fn.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pt->svgfAtrousPipeLayout,
                                              0, 1, &pt->svgfAtrousDescSets[iter], 0, NULL);
                ctx->fn.CmdPushConstants(cmd, pt->svgfAtrousPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
                ctx->fn.CmdDispatch(cmd, gx, gy, 1);
                vk_cmd_compute_barrier(ctx, cmd);
                svgfPasses++;
            }
        }
    }
    pt->stats.svgfPassesExecuted = svgfPasses;

    if (external) {
        vk_image_t* source = effMode == STD3D_RT_OFF ? &pt->directHdr : &pt->atrousPing;
        vk_backend_cmd_transition_image(ctx, cmd, &pt->upscaled, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_ASPECT_COLOR_BIT);
        vk_upscaler_inputs_t in = {0};
        in.colorHdr = source->image;
        in.colorHdrView = source->view;
        in.outputHdr = pt->upscaled.image;
        in.outputHdrView = pt->upscaled.view;
        in.depth = pt->deviceDepth.image;
        in.depthView = pt->deviceDepth.view;
        in.motionVectors = pt->motionVectors.image;
        in.motionVectorsView = pt->motionVectors.view;
        in.renderWidth = rw;
        in.renderHeight = rh;
        in.displayWidth = ctx->renderWidth;
        in.displayHeight = ctx->renderHeight;
        in.jitterX = -0.5f * rw * ubo.fogEndDensity[2];
        in.jitterY =  0.5f * rh * ubo.fogEndDensity[3];
        in.cameraNear = ubo.camPos[3];
        in.cameraFar = scene ? scene->camera.farPlane : 100.0f;
        in.cameraFovY = scene ? scene->camera.fovY : 1.0f;
        in.resetHistory = !useTemporal;
        in.frameIndex = ubo.rtParams[3];
        if (vk_upscalers_evaluate(upscalers, ctx, cmd, &in, &localCfg)) {
            vk_cmd_compute_barrier(ctx, cmd);
            VkDescriptorImageInfo src = { VK_NULL_HANDLE, pt->upscaled.view, VK_IMAGE_LAYOUT_GENERAL };
            VkWriteDescriptorSet write = {0};
            write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            write.dstSet = pt->casDescSet;
            write.dstBinding = 1;
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            write.pImageInfo = &src;
            ctx->fn.UpdateDescriptorSets(ctx->device, 1, &write, 0, NULL);
        }
    }

    /* ---- PASS C: CAS Sharpening + HDR10 PQ / scRGB / AgX / ACES Tonemap + Dither + UI Composite ---- */
    vk_backend_cmd_transition_image(ctx, cmd, &ctx->offscreenHdr,     VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_ASPECT_COLOR_BIT);
    vk_backend_cmd_transition_image(ctx, cmd, &ctx->offscreenDisplay, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_ASPECT_COLOR_BIT);

    ctx->fn.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pt->casPipeline);
    ctx->fn.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pt->casPipeLayout, 0, 1, &pt->casDescSet, 0, NULL);
    ctx->fn.CmdDispatch(cmd, (ctx->renderWidth + 7u) / 8u, (ctx->renderHeight + 7u) / 8u, 1);
    vk_cmd_compute_barrier(ctx, cmd);

    /* ---- PASS D: Optional Swapchain Present Blit (SDR / HDR10 ST2084 / scRGB) ---- */
    if (hasSwapPresent) {
        vk_image_t* srcPresent = (ctx->swapchain.activeHdrMode == VK_HDR_MODE_SCRGB_LINEAR)
                                     ? &ctx->offscreenHdr : &ctx->offscreenDisplay;
        vk_backend_cmd_transition_image(ctx, cmd, srcPresent, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
        vk_backend_cmd_transition_raw_image(ctx, cmd, ctx->swapchain.images[swapIdx],
                                            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                            VK_IMAGE_ASPECT_COLOR_BIT);

        VkImageBlit blit;
        memset(&blit, 0, sizeof(blit));
        blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        blit.srcSubresource.layerCount = 1;
        blit.srcOffsets[1].x = (int32_t)srcPresent->width;
        blit.srcOffsets[1].y = (int32_t)srcPresent->height;
        blit.srcOffsets[1].z = 1;
        blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        blit.dstSubresource.layerCount = 1;
        blit.dstOffsets[1].x = (int32_t)ctx->swapchain.extent.width;
        blit.dstOffsets[1].y = (int32_t)ctx->swapchain.extent.height;
        blit.dstOffsets[1].z = 1;

        ctx->fn.CmdBlitImage(cmd,
                             srcPresent->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                             ctx->swapchain.images[swapIdx], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                             1, &blit, VK_FILTER_LINEAR);

        vk_backend_cmd_transition_raw_image(ctx, cmd, ctx->swapchain.images[swapIdx],
                                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                                            VK_IMAGE_ASPECT_COLOR_BIT);
        vk_backend_cmd_transition_image(ctx, cmd, srcPresent, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_ASPECT_COLOR_BIT);
    }

    if (ctx->fn.EndCommandBuffer(cmd) != VK_SUCCESS) return 0;

    if (upscalers) {
        vk_upscalers_mark_simulation_end(upscalers, ctx);
        vk_upscalers_mark_render_submit_start(upscalers, ctx);
    }

    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo si;
    memset(&si, 0, sizeof(si));
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    if (hasSwapPresent) {
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &ctx->imageAvailSem[frameSlot];
        si.pWaitDstStageMask = &waitStage;
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = &ctx->renderDoneSem[frameSlot];
    }

    if (ctx->fn.ResetFences(ctx->device, 1, &ctx->frameFences[frameSlot]) != VK_SUCCESS) return 0;
    VkResult subRes = ctx->fn.QueueSubmit(ctx->graphicsQueue, 1, &si, ctx->frameFences[frameSlot]);
    if (upscalers) {
        vk_upscalers_mark_render_submit_end(upscalers, ctx);
    }
    if (subRes != VK_SUCCESS) return 0;

    if (hasSwapPresent && ctx->fn.QueuePresentKHR) {
        if (upscalers) vk_upscalers_mark_present_start(upscalers, ctx);
        VkPresentInfoKHR pi;
        memset(&pi, 0, sizeof(pi));
        pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &ctx->renderDoneSem[frameSlot];
        pi.swapchainCount = 1;
        pi.pSwapchains = &ctx->swapchain.handle;
        pi.pImageIndices = &swapIdx;
        ctx->fn.QueuePresentKHR(ctx->presentQueue, &pi);
        if (upscalers) vk_upscalers_mark_present_end(upscalers, ctx);
    }
    /* The UBO, geometry, descriptors and render targets are shared by all
     * slots. Finish their use before the next scene upload or readback. */
    if (ctx->fn.WaitForFences(ctx->device, 1, &ctx->frameFences[frameSlot], VK_TRUE, UINT64_MAX) != VK_SUCCESS)
        return 0;

    pt->historySlot = prevSlot;
    pt->historyValid = 1;
    pt->stats.framesRendered++;
    ctx->frameSlot = (ctx->frameSlot + 1u) % VK_BACKEND_FRAMES_IN_FLIGHT;
    ctx->frameCounter++;
    return 1;
}

const vk_pathtrace_stats_t* vk_pathtrace_get_stats(const vk_pathtrace_t* pt)
{
    return pt ? &pt->stats : NULL;
}
