/*
 * OpenJKDF2 Phase 1 & Phase 2 OpenGL Modern Post-Processing & Filtering Module
 *
 * SPDX-License-Identifier: 0BSD
 */

#ifdef SDL2_RENDER

#include "Platform/GL/gl_modern_post.h"
#include "Platform/GL/shader_utils.h"
#include "stdPlatform.h"
#include "globals.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#endif
#ifndef GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
#endif
#ifndef GL_RG16F
#define GL_RG16F 0x822F
#endif
#ifndef GL_RG
#define GL_RG 0x8227
#endif
#ifndef GL_R16F
#define GL_R16F 0x822D
#endif
#ifndef GL_RGBA16F
#define GL_RGBA16F 0x881A
#endif
#ifndef GL_RGBA8
#define GL_RGBA8 0x8058
#endif
#ifndef GL_DEPTH24_STENCIL8
#define GL_DEPTH24_STENCIL8 0x88F0
#endif
#ifndef GL_MAX_SAMPLES
#define GL_MAX_SAMPLES 0x8D57
#endif
#ifndef GL_MAX_COLOR_ATTACHMENTS
#define GL_MAX_COLOR_ATTACHMENTS 0x8CDF
#endif
#ifndef GL_READ_FRAMEBUFFER
#define GL_READ_FRAMEBUFFER 0x8CA8
#endif
#ifndef GL_DRAW_FRAMEBUFFER
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#endif

/* SDL2_helper.h aliases GL_R8 to unsized GL_RED on WIN32; always use the sized enum. */
static const GLint GLMOD_INTERNAL_R8 = 0x8229;

typedef struct glModern_TexTarget_t
{
    GLuint fbo;
    GLuint tex;
    int    w;
    int    h;
    GLint  internalFmt;
} glModern_TexTarget_t;

typedef struct glModern_Stage_t
{
    GLuint program;
    int attempted; // Added: keep failure and success state per stage.
    GLint  attr_coord3d;
    GLint  attr_v_color;
    GLint  attr_v_uv;
    GLint  u_mvp;
    GLint  u_tex;
    GLint  u_tex2;
    GLint  u_tex3;
    GLint  u_tex4;
    GLint  u_iResolution;
    GLint  u_param1;
    GLint  u_param2;
    GLint  u_param3;
    GLint  u_compactZ;
    GLint  u_projParams;
} glModern_Stage_t;

typedef struct glModern_MsaaState_t
{
    GLuint fbo;
    GLuint rboColor0;
    GLuint rboColor1;
    GLuint rboColor2;
    GLuint rboColor3;
    GLuint rboColor4;
    GLuint rboDepth;
    int    w;
    int    h;
    int    samples;
    int    isHdr;
    int    hasPosNormal;
    int    compactZ;
    int    hasVelocity;
} glModern_MsaaState_t;

static glModern_Caps_t      s_caps = {0};
static glModern_MsaaState_t s_msaa = {0};

static glModern_Stage_t s_stageBloomDown = {0};
static glModern_Stage_t s_stageBloomUp   = {0};
static glModern_Stage_t s_stageGtao      = {0};
static glModern_Stage_t s_stageGtaoBlur  = {0};
static glModern_Stage_t s_stageSmaa      = {0};
static glModern_Stage_t s_stageCas       = {0};
static glModern_Stage_t s_stageSsr       = {0};
static glModern_Stage_t s_stageSsgi      = {0};
static glModern_Stage_t s_stageTaa       = {0};

/* Dual-Kawase 5-level bloom pyramid */
#define GLMOD_BLOOM_MIPS 5
static glModern_TexTarget_t s_bloomDown[GLMOD_BLOOM_MIPS];
static glModern_TexTarget_t s_bloomUp[GLMOD_BLOOM_MIPS - 1];
static int s_bloomBaseW = 0;
static int s_bloomBaseH = 0;

/* GTAO targets */
static glModern_TexTarget_t s_gtaoRaw;
static glModern_TexTarget_t s_gtaoBlurH;
static glModern_TexTarget_t s_gtaoBlurV;
static int s_gtaoW = 0;
static int s_gtaoH = 0;
static int s_gtaoScalar = 0;

/* HDR & LDR post-processing ping-pong targets */
static glModern_TexTarget_t s_hdrPing;
static glModern_TexTarget_t s_hdrPong;
static glModern_TexTarget_t s_ldrPing;
static glModern_TexTarget_t s_ldrPong;

/* TAA history ping-pong */
static glModern_TexTarget_t s_taaHist[2];
static int s_taaHistIdx = 0;
static int s_taaHistValid = 0;
static uint32_t s_taaLastFrame = 0;
static int s_taaW = 0;
static int s_taaH = 0;

static void glModern_DrainErrors(void)
{
    for (int i = 0; i < 16 && glGetError() != GL_NO_ERROR; ++i) { }
}

static void glModern_DestroyTarget(glModern_TexTarget_t* t)
{
    if (!t) return;
    if (t->fbo) glDeleteFramebuffers(1, &t->fbo);
    if (t->tex) glDeleteTextures(1, &t->tex);
    memset(t, 0, sizeof(*t));
}

static int glModern_CreateTarget(glModern_TexTarget_t* t, int w, int h, GLint internalFmt, GLenum fmt, GLenum type, GLenum filter)
{
    if (!t) return 0;
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (t->fbo && t->tex && t->w == w && t->h == h && t->internalFmt == internalFmt)
        return 1;

    glModern_DestroyTarget(t);

    GLint prevFbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);

    glActiveTexture(GL_TEXTURE0);
    glGenFramebuffers(1, &t->fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);

    glGenTextures(1, &t->tex);
    glBindTexture(GL_TEXTURE_2D, t->tex);
    glTexImage2D(GL_TEXTURE_2D, 0, internalFmt, w, h, 0, fmt, type, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);

    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->tex, 0);

    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
    {
        /* Fallback to RGBA8 if R8 or RGBA16F attachment failed on a constrained driver */
        if (internalFmt != GL_RGBA8)
        {
            glBindTexture(GL_TEXTURE_2D, t->tex);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
            internalFmt = GL_RGBA8;
        }
    }

    int complete = (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);

    if (!complete)
    {
        glModern_DestroyTarget(t);
        return 0;
    }

    t->w = w;
    t->h = h;
    t->internalFmt = internalFmt;
    return 1;
}

GLuint glModern_LoadProgramVertFrag(const char* vertPath, const char* fragPath)
{
    GLuint vs = load_shader_file(vertPath, GL_VERTEX_SHADER);
    if (vs == 0 || vs == (GLuint)-1)
        return 0;

    GLuint fs = load_shader_file(fragPath, GL_FRAGMENT_SHADER);
    if (fs == 0 || fs == (GLuint)-1)
    {
        glDeleteShader(vs);
        return 0;
    }

    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);

    GLint linkOk = GL_FALSE;
    glGetProgramiv(prog, GL_LINK_STATUS, &linkOk);
    glDeleteShader(vs);
    glDeleteShader(fs);

    if (!linkOk)
    {
        print_log(prog);
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

static int glModern_InitStage(glModern_Stage_t* s, const char* fragPath, const char* projUniformName)
{
    if (s->attempted)
        return s->program != 0;
    memset(s, 0, sizeof(*s));
    s->attempted = 1;
    s->program = glModern_LoadProgramVertFrag("shaders/texfbo_v.glsl", fragPath);
    if (!s->program)
        return 0;

    s->attr_coord3d = glGetAttribLocation(s->program, "coord3d");
    s->attr_v_color = glGetAttribLocation(s->program, "v_color");
    s->attr_v_uv    = glGetAttribLocation(s->program, "v_uv");
    s->u_mvp        = glGetUniformLocation(s->program, "mvp");
    s->u_tex        = glGetUniformLocation(s->program, "tex");
    s->u_tex2       = glGetUniformLocation(s->program, "tex2");
    s->u_tex3       = glGetUniformLocation(s->program, "tex3");
    s->u_tex4       = glGetUniformLocation(s->program, "tex4");
    s->u_iResolution = glGetUniformLocation(s->program, "iResolution");
    s->u_param1     = glGetUniformLocation(s->program, "param1");
    s->u_param2     = glGetUniformLocation(s->program, "param2");
    s->u_param3     = glGetUniformLocation(s->program, "param3");
    s->u_compactZ   = glGetUniformLocation(s->program, "jkCompactPositionZ");
    s->u_projParams = projUniformName ? glGetUniformLocation(s->program, projUniformName) : -1;
    return 1;
}

static void glModern_DestroyStage(glModern_Stage_t* s)
{
    if (s && s->program)
        glDeleteProgram(s->program);
    if (s)
        memset(s, 0, sizeof(*s));
}

// Altered: avoid compiling every optional shader when enabling GPU
// lighting. A NULL config is the explicit full-program verification path.
static void glModern_EnsureShadersLoaded(const std3D_modernConfig_t* cfg)
{
    if (!cfg || cfg->bloomQuality == STD3D_BLOOM_DUAL_KAWASE) {
        glModern_InitStage(&s_stageBloomDown, "shaders/bloom_down_f.glsl", NULL);
        glModern_InitStage(&s_stageBloomUp, "shaders/bloom_up_f.glsl", NULL);
    }
    if (!cfg || cfg->aoMode == STD3D_AO_GTAO) {
        glModern_InitStage(&s_stageGtao, "shaders/gtao_f.glsl", "gtaoProjParams");
        glModern_InitStage(&s_stageGtaoBlur, "shaders/gtao_blur_f.glsl", NULL);
    }
    if (!cfg || cfg->aaMode == STD3D_AA_SMAA)
        glModern_InitStage(&s_stageSmaa, "shaders/smaa_f.glsl", NULL);
    if (!cfg || cfg->casSharpness > 0.001f)
        glModern_InitStage(&s_stageCas, "shaders/cas_f.glsl", NULL);
    if (!cfg || cfg->ssrMode)
        glModern_InitStage(&s_stageSsr, "shaders/ssr_f.glsl", "ssrProjParams");
    if (!cfg || cfg->ssgiMode)
        glModern_InitStage(&s_stageSsgi, "shaders/ssgi_f.glsl", "ssgiProjParams");
    if (!cfg || cfg->aaMode == STD3D_AA_TAA)
        glModern_InitStage(&s_stageTaa, "shaders/taa_f.glsl", NULL);
}

static int glModern_QueryExtension(const char* extName)
{
    if (!extName) return 0;
#if !defined(ARCH_WASM) && !defined(TARGET_ANDROID) && !defined(TARGET_IOS)
    GLint numExts = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &numExts);
    if (glGetError() == GL_NO_ERROR && numExts > 0)
    {
        for (GLint i = 0; i < numExts; ++i)
        {
            const char* e = (const char*)glGetStringi(GL_EXTENSIONS, (GLuint)i);
            if (e && strcmp(e, extName) == 0)
                return 1;
        }
        return 0;
    }
#endif
    const char* allExts = (const char*)glGetString(GL_EXTENSIONS);
    glModern_DrainErrors();
    return (allExts && strstr(allExts, extName) != NULL) ? 1 : 0;
}

void glModern_Init(void)
{
    if (s_caps.initialized)
        return;

    memset(&s_caps, 0, sizeof(s_caps));
    glModern_DrainErrors();

    GLint maj = 3, min = 3;
    glGetIntegerv(GL_MAJOR_VERSION, &maj);
    glGetIntegerv(GL_MINOR_VERSION, &min);
    if (glGetError() != GL_NO_ERROR)
    {
        maj = 3;
        min = 3;
    }
    s_caps.glMajor = (int)maj;
    s_caps.glMinor = (int)min;

    /* Safely probe anisotropic filtering without generating GL errors */
    s_caps.hasAnisotropy = 0;
    s_caps.maxAnisotropy = 1.0f;
    if ((s_caps.glMajor > 4 || (s_caps.glMajor == 4 && s_caps.glMinor >= 6)) ||
        glModern_QueryExtension("GL_EXT_texture_filter_anisotropic") ||
        glModern_QueryExtension("GL_ARB_texture_filter_anisotropic"))
    {
        GLfloat maxAniso = 1.0f;
        glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &maxAniso);
        if (glGetError() == GL_NO_ERROR && maxAniso >= 1.0f)
        {
            s_caps.hasAnisotropy = 1;
            s_caps.maxAnisotropy = (maxAniso > 16.0f) ? 16.0f : maxAniso;
        }
    }

    GLint maxSamples = 0;
    glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
    if (glGetError() != GL_NO_ERROR || maxSamples < 0)
        maxSamples = 0;
    s_caps.maxMsaaSamples = (int)maxSamples;

    GLint maxAttach = 4;
    glGetIntegerv(GL_MAX_COLOR_ATTACHMENTS, &maxAttach);
    if (glGetError() != GL_NO_ERROR || maxAttach < 4)
        maxAttach = 4;
    GLint maxDraw = 0;
    glGetIntegerv(GL_MAX_DRAW_BUFFERS, &maxDraw);
    s_caps.maxColorAttachments = maxDraw < maxAttach ? maxDraw : maxAttach;

    s_caps.hasFloatFbo = 1;
    s_caps.hasRG16F = 1;
    s_caps.initialized = 1;

    glModern_DrainErrors();
    stdPlatform_Printf("glModern: GL %d.%d caps: AF=%d (max %.0fx), MSAA max=%dx, colorAttachments=%d\n",
                       s_caps.glMajor, s_caps.glMinor,
                       s_caps.hasAnisotropy, s_caps.maxAnisotropy,
                       s_caps.maxMsaaSamples, s_caps.maxColorAttachments);
}

const glModern_Caps_t* glModern_GetCaps(void)
{
    if (!s_caps.initialized)
        glModern_Init();
    return &s_caps;
}

void glModern_Shutdown(void)
{
    glModern_DestroyMsaaFbo();

    for (int i = 0; i < GLMOD_BLOOM_MIPS; ++i)
        glModern_DestroyTarget(&s_bloomDown[i]);
    for (int i = 0; i < GLMOD_BLOOM_MIPS - 1; ++i)
        glModern_DestroyTarget(&s_bloomUp[i]);
    s_bloomBaseW = s_bloomBaseH = 0;

    glModern_DestroyTarget(&s_gtaoRaw);
    glModern_DestroyTarget(&s_gtaoBlurH);
    glModern_DestroyTarget(&s_gtaoBlurV);
    s_gtaoW = s_gtaoH = s_gtaoScalar = 0;

    glModern_DestroyTarget(&s_hdrPing);
    glModern_DestroyTarget(&s_hdrPong);
    glModern_DestroyTarget(&s_ldrPing);
    glModern_DestroyTarget(&s_ldrPong);

    glModern_DestroyTarget(&s_taaHist[0]);
    glModern_DestroyTarget(&s_taaHist[1]);
    s_taaHistIdx = 0;
    s_taaHistValid = 0;
    s_taaW = s_taaH = 0;

    glModern_DestroyStage(&s_stageBloomDown);
    glModern_DestroyStage(&s_stageBloomUp);
    glModern_DestroyStage(&s_stageGtao);
    glModern_DestroyStage(&s_stageGtaoBlur);
    glModern_DestroyStage(&s_stageSmaa);
    glModern_DestroyStage(&s_stageCas);
    glModern_DestroyStage(&s_stageSsr);
    glModern_DestroyStage(&s_stageSsgi);
    glModern_DestroyStage(&s_stageTaa);

    memset(&s_caps, 0, sizeof(s_caps));
}

void glModern_ResetTemporalHistory(void)
{
    s_taaHistValid = 0;
}

void glModern_ApplyTextureFiltering(GLenum target, int enableLinear, int generateMips, int anisotropy)
{
    if (!s_caps.initialized)
        glModern_Init();

    if (generateMips)
    {
        glTexParameteri(target, GL_TEXTURE_BASE_LEVEL, 0);
        glTexParameteri(target, GL_TEXTURE_MAX_LEVEL, 1000);
        glGenerateMipmap(target);
    }
    else
    {
        glTexParameteri(target, GL_TEXTURE_BASE_LEVEL, 0);
        glTexParameteri(target, GL_TEXTURE_MAX_LEVEL, 0);
    }

    glModern_UpdateBoundTextureFiltering(target, enableLinear, generateMips, anisotropy);
}

void glModern_UpdateBoundTextureFiltering(GLenum target, int enableLinear, int hasMips, int anisotropy)
{
    if (!s_caps.initialized)
        glModern_Init();

    if (enableLinear)
    {
        glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(target, GL_TEXTURE_MIN_FILTER,
                        hasMips ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    }
    else
    {
        glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(target, GL_TEXTURE_MIN_FILTER,
                        hasMips ? GL_NEAREST_MIPMAP_LINEAR : GL_NEAREST);
    }

    if (s_caps.hasAnisotropy)
    {
        float af = 1.0f;
        if (anisotropy >= 2 && hasMips)
        {
            af = (float)anisotropy;
            if (af > s_caps.maxAnisotropy)
                af = s_caps.maxAnisotropy;
            if (af < 1.0f)
                af = 1.0f;
        }
        glTexParameterf(target, GL_TEXTURE_MAX_ANISOTROPY_EXT, af);
    }
}

int glModern_Expand8BitMatToRGBA(const uint8_t* pixels8,
                                 uint32_t width,
                                 uint32_t height,
                                 uint32_t rowPitch,
                                 const rdColormap* colormap,
                                 uint8_t** outRgba,
                                 uint8_t** outEmissiveRgba,
                                 int* outHasEmissive)
{
    if (!pixels8 || !colormap || width == 0 || height == 0 || !outRgba)
        return 0;

    if (rowPitch < width)
        rowPitch = width;

    size_t pixelCount = (size_t)width * (size_t)height;
    if (pixelCount > (size_t)16384 * 16384)
        return 0;

    uint8_t* rgba = (uint8_t*)malloc(pixelCount * 4);
    if (!rgba)
        return 0;

    uint8_t* emiss = NULL;
    if (outEmissiveRgba)
    {
        emiss = (uint8_t*)calloc(pixelCount, 4);
    }

    const uint8_t* colors = (const uint8_t*)colormap->colors;
    const uint8_t* lightlevel = (const uint8_t*)colormap->lightlevel;
    int hasEmissive = 0;

    for (uint32_t y = 0; y < height; ++y)
    {
        const uint8_t* srcRow = pixels8 + (size_t)y * rowPitch;
        uint8_t* dstRow = rgba + (size_t)y * width * 4;
        uint8_t* emRow  = emiss ? (emiss + (size_t)y * width * 4) : NULL;

        for (uint32_t x = 0; x < width; ++x)
        {
            uint8_t idx = srcRow[x];
            uint8_t r = colors[(size_t)idx * 3 + 0];
            uint8_t g = colors[(size_t)idx * 3 + 1];
            uint8_t b = colors[(size_t)idx * 3 + 2];
            uint8_t a = (idx == 0) ? 0 : 255;

            dstRow[x * 4 + 0] = r;
            dstRow[x * 4 + 1] = g;
            dstRow[x * 4 + 2] = b;
            dstRow[x * 4 + 3] = a;

            /* Identify fullbright / glowing 8-bit palette entries via darkest colormap row 0 */
            if (emRow && lightlevel && idx != 0)
            {
                uint8_t darkIdx = lightlevel[idx]; /* row 0 (darkest) */
                uint8_t dr = colors[(size_t)darkIdx * 3 + 0];
                uint8_t dg = colors[(size_t)darkIdx * 3 + 1];
                uint8_t db = colors[(size_t)darkIdx * 3 + 2];
                float baseLuma = 0.2126f * (float)r + 0.7152f * (float)g + 0.0722f * (float)b;
                float darkLuma = 0.2126f * (float)dr + 0.7152f * (float)dg + 0.0722f * (float)db;
                if (darkLuma > 40.0f && darkLuma >= baseLuma * 0.75f)
                {
                    emRow[x * 4 + 0] = dr;
                    emRow[x * 4 + 1] = dg;
                    emRow[x * 4 + 2] = db;
                    emRow[x * 4 + 3] = 255;
                    hasEmissive = 1;
                }
            }
        }
    }

    /* Dilate RGB into alpha==0 texels from opaque neighbors to avoid black halos under mipmapping/AF */
    for (uint32_t y = 0; y < height; ++y)
    {
        for (uint32_t x = 0; x < width; ++x)
        {
            size_t p = ((size_t)y * width + x) * 4;
            if (rgba[p + 3] != 0)
                continue;

            uint32_t rSum = 0, gSum = 0, bSum = 0, cnt = 0;
            for (int dy = -1; dy <= 1; ++dy)
            {
                int ny = (int)y + dy;
                if (ny < 0 || ny >= (int)height) continue;
                for (int dx = -1; dx <= 1; ++dx)
                {
                    int nx = (int)x + dx;
                    if (nx < 0 || nx >= (int)width) continue;
                    size_t np = ((size_t)ny * width + (size_t)nx) * 4;
                    if (rgba[np + 3] != 0)
                    {
                        rSum += rgba[np + 0];
                        gSum += rgba[np + 1];
                        bSum += rgba[np + 2];
                        cnt++;
                    }
                }
            }
            if (cnt > 0)
            {
                rgba[p + 0] = (uint8_t)(rSum / cnt);
                rgba[p + 1] = (uint8_t)(gSum / cnt);
                rgba[p + 2] = (uint8_t)(bSum / cnt);
            }
        }
    }

    *outRgba = rgba;
    if (outHasEmissive)
        *outHasEmissive = hasEmissive;
    if (outEmissiveRgba)
    {
        if (hasEmissive && emiss)
        {
            *outEmissiveRgba = emiss;
        }
        else
        {
            free(emiss);
            *outEmissiveRgba = NULL;
        }
    }
    return 1;
}

void glModern_DestroyMsaaFbo(void)
{
    if (s_msaa.fbo)       glDeleteFramebuffers(1, &s_msaa.fbo);
    if (s_msaa.rboColor0) glDeleteRenderbuffers(1, &s_msaa.rboColor0);
    if (s_msaa.rboColor1) glDeleteRenderbuffers(1, &s_msaa.rboColor1);
    if (s_msaa.rboColor2) glDeleteRenderbuffers(1, &s_msaa.rboColor2);
    if (s_msaa.rboColor3) glDeleteRenderbuffers(1, &s_msaa.rboColor3);
    if (s_msaa.rboColor4) glDeleteRenderbuffers(1, &s_msaa.rboColor4);
    if (s_msaa.rboDepth)  glDeleteRenderbuffers(1, &s_msaa.rboDepth);
    memset(&s_msaa, 0, sizeof(s_msaa));
}

int glModern_EnsureMsaaFbo(int width, int height, int requestedSamples, int isHdr,
                           int needPosNormal, int compactPositionZ, int needVelocity)
{
    if (!s_caps.initialized)
        glModern_Init();

    if (requestedSamples < 2 || s_caps.maxMsaaSamples < 2 || width < 1 || height < 1)
    {
        if (s_msaa.fbo)
            glModern_DestroyMsaaFbo();
        return 0;
    }

    int samples = requestedSamples;
    if (samples > s_caps.maxMsaaSamples)
        samples = s_caps.maxMsaaSamples;
    if (samples < 2)
    {
        if (s_msaa.fbo)
            glModern_DestroyMsaaFbo();
        return 0;
    }

    if (needVelocity && s_caps.maxColorAttachments < 5)
        needVelocity = 0;

    if (s_msaa.fbo &&
        s_msaa.w == width && s_msaa.h == height &&
        s_msaa.samples == samples &&
        s_msaa.isHdr == (isHdr ? 1 : 0) &&
        s_msaa.hasPosNormal == (needPosNormal ? 1 : 0) &&
        s_msaa.compactZ == (compactPositionZ ? 1 : 0) &&
        s_msaa.hasVelocity == (needVelocity ? 1 : 0))
    {
        return s_msaa.samples;
    }

    glModern_DestroyMsaaFbo();

    GLint prevFbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);

    glGenFramebuffers(1, &s_msaa.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, s_msaa.fbo);

    /* Color 0: Scene color (HDR RGBA16F or SDR RGBA8) */
    glGenRenderbuffers(1, &s_msaa.rboColor0);
    glBindRenderbuffer(GL_RENDERBUFFER, s_msaa.rboColor0);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, isHdr ? GL_RGBA16F : GL_RGBA8, width, height);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, s_msaa.rboColor0);

    /* Color 1: Emissive (RGBA16F) */
    glGenRenderbuffers(1, &s_msaa.rboColor1);
    glBindRenderbuffer(GL_RENDERBUFFER, s_msaa.rboColor1);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA16F, width, height);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_RENDERBUFFER, s_msaa.rboColor1);

    if (needPosNormal)
    {
        glGenRenderbuffers(1, &s_msaa.rboColor2);
        glBindRenderbuffer(GL_RENDERBUFFER, s_msaa.rboColor2);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, compactPositionZ ? GL_R16F : GL_RGBA16F, width, height);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_RENDERBUFFER, s_msaa.rboColor2);

        glGenRenderbuffers(1, &s_msaa.rboColor3);
        glBindRenderbuffer(GL_RENDERBUFFER, s_msaa.rboColor3);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA16F, width, height);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT3, GL_RENDERBUFFER, s_msaa.rboColor3);
    }

    if (needVelocity)
    {
        glGenRenderbuffers(1, &s_msaa.rboColor4);
        glBindRenderbuffer(GL_RENDERBUFFER, s_msaa.rboColor4);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RG16F, width, height);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT4, GL_RENDERBUFFER, s_msaa.rboColor4);
    }

    glGenRenderbuffers(1, &s_msaa.rboDepth);
    glBindRenderbuffer(GL_RENDERBUFFER, s_msaa.rboDepth);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH24_STENCIL8, width, height);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, s_msaa.rboDepth);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);

    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE && needPosNormal && compactPositionZ)
    {
        /* Retry color2 as RGBA16F if driver dislikes multisampled R16F */
        glBindRenderbuffer(GL_RENDERBUFFER, s_msaa.rboColor2);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA16F, width, height);
        glBindRenderbuffer(GL_RENDERBUFFER, 0);
        status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);

    if (status != GL_FRAMEBUFFER_COMPLETE || glGetError() != GL_NO_ERROR)
    {
        stdPlatform_Printf("glModern: MSAA %dx FBO incomplete (status=0x%x), falling back to non-MSAA.\n",
                           samples, (unsigned)status);
        glModern_DestroyMsaaFbo();
        glModern_DrainErrors();
        return 0;
    }

    s_msaa.w = width;
    s_msaa.h = height;
    s_msaa.samples = samples;
    s_msaa.isHdr = isHdr ? 1 : 0;
    s_msaa.hasPosNormal = needPosNormal ? 1 : 0;
    s_msaa.compactZ = compactPositionZ ? 1 : 0;
    s_msaa.hasVelocity = needVelocity ? 1 : 0;
    return samples;
}

GLuint glModern_GetMsaaFbo(void)
{
    return s_msaa.fbo;
}

int glModern_GetActiveMsaaSamples(void)
{
    return s_msaa.fbo ? s_msaa.samples : 0;
}

void glModern_SetMsaaDrawBuffers(int count)
{
    static const GLenum bufs[5] = {
        GL_COLOR_ATTACHMENT0,
        GL_COLOR_ATTACHMENT1,
        GL_COLOR_ATTACHMENT2,
        GL_COLOR_ATTACHMENT3,
        GL_COLOR_ATTACHMENT4
    };
    if (count < 1) count = 1;
    if (count > 5) count = 5;
    if (!s_msaa.hasVelocity && count > 4) count = 4;
    if (!s_msaa.hasPosNormal && count > 2) count = 2;
    glDrawBuffers(count, bufs);
}

void glModern_ResolveMsaaToScene(GLuint dstFbo, int width, int height,
                                   int hasPosNormal, int hasVelocity)
{
    if (!s_msaa.fbo || !dstFbo || s_msaa.w != width || s_msaa.h != height)
        return;

    glBindFramebuffer(GL_READ_FRAMEBUFFER, s_msaa.fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dstFbo);

    int numAttachments = 2;
    if (hasPosNormal && s_msaa.hasPosNormal) numAttachments = 4;
    if (hasVelocity && s_msaa.hasVelocity && numAttachments == 4) numAttachments = 5;

    for (int i = 0; i < numAttachments; ++i)
    {
        GLenum att = (GLenum)(GL_COLOR_ATTACHMENT0 + i);
        glReadBuffer(att);
        glDrawBuffers(1, &att);
        glBlitFramebuffer(0, 0, width, height, 0, 0, width, height,
                          GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }

    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glBindFramebuffer(GL_FRAMEBUFFER, dstFbo);
    {
        static const GLenum restoreBufs[5] = {
            GL_COLOR_ATTACHMENT0,
            GL_COLOR_ATTACHMENT1,
            GL_COLOR_ATTACHMENT2,
            GL_COLOR_ATTACHMENT3,
            GL_COLOR_ATTACHMENT4
        };
        glDrawBuffers(numAttachments, restoreBufs);
    }
}

static void glModern_DrawStageQuad(const glModern_Stage_t* st,
                                   GLuint dstFbo, int dstW, int dstH,
                                   GLuint vboQuad, GLuint iboQuad,
                                   GLuint tex0, GLuint tex1, GLuint tex2, GLuint tex3,
                                   GLuint fallbackBlank,
                                   float param1, float param2, float param3,
                                   int compactZ,
                                   const float projParams[4])
{
    if (!st || !st->program)
        return;

    glBindFramebuffer(GL_FRAMEBUFFER, dstFbo);
    glViewport(0, 0, dstW, dstH);
    glUseProgram(st->program);

    glActiveTexture(GL_TEXTURE0 + 0);
    glBindTexture(GL_TEXTURE_2D, tex0 ? tex0 : fallbackBlank);
    glActiveTexture(GL_TEXTURE0 + 1);
    glBindTexture(GL_TEXTURE_2D, tex1 ? tex1 : fallbackBlank);
    glActiveTexture(GL_TEXTURE0 + 2);
    glBindTexture(GL_TEXTURE_2D, tex2 ? tex2 : fallbackBlank);
    glActiveTexture(GL_TEXTURE0 + 3);
    glBindTexture(GL_TEXTURE_2D, tex3 ? tex3 : fallbackBlank);
    glActiveTexture(GL_TEXTURE0 + 0);

    if (st->u_tex  >= 0) glUniform1i(st->u_tex, 0);
    if (st->u_tex2 >= 0) glUniform1i(st->u_tex2, 1);
    if (st->u_tex3 >= 0) glUniform1i(st->u_tex3, 2);
    if (st->u_tex4 >= 0) glUniform1i(st->u_tex4, 3);
    if (st->u_iResolution >= 0) glUniform2f(st->u_iResolution, (float)dstW, (float)dstH);
    if (st->u_param1 >= 0) glUniform1f(st->u_param1, param1);
    if (st->u_param2 >= 0) glUniform1f(st->u_param2, param2);
    if (st->u_param3 >= 0) glUniform1f(st->u_param3, param3);
    if (st->u_compactZ >= 0) glUniform1i(st->u_compactZ, compactZ ? 1 : 0);
    if (st->u_projParams >= 0 && projParams)
        glUniform4f(st->u_projParams, projParams[0], projParams[1], projParams[2], projParams[3]);

    float w = (float)dstW;
    float h = (float)dstH;
    float scaleX = 2.0f / (w > 1.0f ? w : 1.0f);
    float scaleY = 2.0f / (h > 1.0f ? h : 1.0f);
    float mvp[16] = {
        scaleX,   0.0f,    0.0f, 0.0f,
        0.0f,    -scaleY,  0.0f, 0.0f,
        0.0f,     0.0f,    1.0f, 0.0f,
       -1.0f,     1.0f,   -1.0f, 1.0f
    };
    if (st->u_mvp >= 0)
        glUniformMatrix4fv(st->u_mvp, 1, GL_FALSE, mvp);

    D3DVERTEX verts[4];
    memset(verts, 0, sizeof(verts));
    verts[0].x = 0.0f; verts[0].y = 0.0f; verts[0].tu = 0.0f; verts[0].tv = 1.0f; verts[0].color = 0xFFFFFFFFu;
    verts[1].x = 0.0f; verts[1].y = h;    verts[1].tu = 0.0f; verts[1].tv = 0.0f; verts[1].color = 0xFFFFFFFFu;
    verts[2].x = w;    verts[2].y = h;    verts[2].tu = 1.0f; verts[2].tv = 0.0f; verts[2].color = 0xFFFFFFFFu;
    verts[3].x = w;    verts[3].y = 0.0f; verts[3].tu = 1.0f; verts[3].tv = 1.0f; verts[3].color = 0xFFFFFFFFu;

    static const GLushort indices[6] = { 1, 0, 2, 0, 3, 2 };

    glBindBuffer(GL_ARRAY_BUFFER, vboQuad);
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STREAM_DRAW);
    if (st->attr_coord3d >= 0)
    {
        glVertexAttribPointer((GLuint)st->attr_coord3d, 3, GL_FLOAT, GL_FALSE, sizeof(D3DVERTEX), (GLvoid*)offsetof(D3DVERTEX, x));
        glEnableVertexAttribArray((GLuint)st->attr_coord3d);
    }
    if (st->attr_v_color >= 0)
    {
        glVertexAttribPointer((GLuint)st->attr_v_color, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(D3DVERTEX), (GLvoid*)offsetof(D3DVERTEX, color));
        glEnableVertexAttribArray((GLuint)st->attr_v_color);
    }
    if (st->attr_v_uv >= 0)
    {
        glVertexAttribPointer((GLuint)st->attr_v_uv, 2, GL_FLOAT, GL_FALSE, sizeof(D3DVERTEX), (GLvoid*)offsetof(D3DVERTEX, tu));
        glEnableVertexAttribArray((GLuint)st->attr_v_uv);
    }

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, iboQuad);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(indices), indices, GL_STREAM_DRAW);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, 0);

    if (st->attr_v_uv    >= 0) glDisableVertexAttribArray((GLuint)st->attr_v_uv);
    if (st->attr_v_color >= 0) glDisableVertexAttribArray((GLuint)st->attr_v_color);
    if (st->attr_coord3d >= 0) glDisableVertexAttribArray((GLuint)st->attr_coord3d);
}

static int glModern_EnsureBloomPyramid(int sceneW, int sceneH)
{
    if (s_bloomBaseW == sceneW && s_bloomBaseH == sceneH && s_bloomDown[0].fbo)
        return 1;

    int w = sceneW / 2;
    int h = sceneH / 2;
    for (int i = 0; i < GLMOD_BLOOM_MIPS; ++i)
    {
        if (w < 1) w = 1;
        if (h < 1) h = 1;
        if (!glModern_CreateTarget(&s_bloomDown[i], w, h, GL_RGBA16F, GL_RGBA, GL_FLOAT, GL_LINEAR))
            return 0;
        if (i < GLMOD_BLOOM_MIPS - 1)
        {
            if (!glModern_CreateTarget(&s_bloomUp[i], w, h, GL_RGBA16F, GL_RGBA, GL_FLOAT, GL_LINEAR))
                return 0;
        }
        w /= 2;
        h /= 2;
    }

    s_bloomBaseW = sceneW;
    s_bloomBaseH = sceneH;
    return 1;
}

static int glModern_EnsureGtaoTargets(int sceneW, int sceneH, int scalarAO)
{
    int gw = sceneW;
    int gh = sceneH;
    if (gw > 1280)
    {
        gh = (gh * 1280) / gw;
        gw = 1280;
    }
    if (gw < 1) gw = 1;
    if (gh < 1) gh = 1;

    if (s_gtaoW == gw && s_gtaoH == gh && s_gtaoScalar == scalarAO && s_gtaoRaw.fbo)
        return 1;

    GLint  iFmt = scalarAO ? GLMOD_INTERNAL_R8 : GL_RGBA8;
    GLenum fmt  = scalarAO ? GL_RED : GL_RGBA;

    if (!glModern_CreateTarget(&s_gtaoRaw,   gw, gh, iFmt, fmt, GL_UNSIGNED_BYTE, GL_LINEAR)) return 0;
    if (!glModern_CreateTarget(&s_gtaoBlurH, gw, gh, iFmt, fmt, GL_UNSIGNED_BYTE, GL_LINEAR)) return 0;
    if (!glModern_CreateTarget(&s_gtaoBlurV, gw, gh, iFmt, fmt, GL_UNSIGNED_BYTE, GL_LINEAR)) return 0;

    s_gtaoW = gw;
    s_gtaoH = gh;
    s_gtaoScalar = scalarAO;
    return 1;
}

static void glModern_DrawComposite(const glModern_PostPassInput_t* in,
                                   const std3D_modernConfig_t* cfg,
                                   GLuint dstFbo, int dstW, int dstH,
                                   GLuint sceneColorTex,
                                   GLuint bloomTex,
                                   float bloomStrength,
                                   GLuint aoTex,
                                   int aoMixEnabled,
                                   float aoScale)
{
    GLuint prog = in->progTexFbo;
    glBindFramebuffer(GL_FRAMEBUFFER, dstFbo);
    glViewport(0, 0, dstW, dstH);
    glUseProgram(prog);

    glActiveTexture(GL_TEXTURE0 + 0);
    glBindTexture(GL_TEXTURE_2D, sceneColorTex ? sceneColorTex : in->texBlank);
    glActiveTexture(GL_TEXTURE0 + 1);
    glBindTexture(GL_TEXTURE_2D, bloomTex ? bloomTex : in->texBlank);
    glActiveTexture(GL_TEXTURE0 + 2);
    glBindTexture(GL_TEXTURE_2D, aoTex ? aoTex : in->texBlank);
    glActiveTexture(GL_TEXTURE0 + 0);

    GLint loc;
    if ((loc = glGetUniformLocation(prog, "tex"))           >= 0) glUniform1i(loc, 0);
    if ((loc = glGetUniformLocation(prog, "tex2"))          >= 0) glUniform1i(loc, 1);
    if ((loc = glGetUniformLocation(prog, "tex3"))          >= 0) glUniform1i(loc, 2);
    if ((loc = glGetUniformLocation(prog, "iResolution"))   >= 0) glUniform2f(loc, (float)dstW, (float)dstH);
    if ((loc = glGetUniformLocation(prog, "param1"))        >= 0) glUniform1f(loc, 1.0f);
    if ((loc = glGetUniformLocation(prog, "param2"))        >= 0) glUniform1f(loc, 1.0f);
    if ((loc = glGetUniformLocation(prog, "param3"))        >= 0) glUniform1f(loc, (in->gamma > 0.05f) ? in->gamma : 1.0f);
    if ((loc = glGetUniformLocation(prog, "tonemapMode"))   >= 0) glUniform1i(loc, cfg->tonemapMode);
    if ((loc = glGetUniformLocation(prog, "hdrExposure"))   >= 0) glUniform1f(loc, 1.0f);
    if ((loc = glGetUniformLocation(prog, "bloomStrength")) >= 0) glUniform1f(loc, bloomStrength);
    if ((loc = glGetUniformLocation(prog, "ditherEnabled")) >= 0) glUniform1i(loc, cfg->ditherOutput ? 1 : 0);
    if ((loc = glGetUniformLocation(prog, "frameSeed"))     >= 0) glUniform1f(loc, (float)(in->frameIndex & 255u));
    if ((loc = glGetUniformLocation(prog, "aoMixEnabled"))  >= 0) glUniform1i(loc, aoMixEnabled ? 1 : 0);
    if ((loc = glGetUniformLocation(prog, "aoMixScale"))    >= 0) glUniform1f(loc, aoScale);
    if ((loc = glGetUniformLocation(prog, "inputIsLinear")) >= 0) glUniform1i(loc, in->inputIsLinear ? 1 : 0);

    float w = (float)dstW;
    float h = (float)dstH;
    float scaleX = 2.0f / (w > 1.0f ? w : 1.0f);
    float scaleY = 2.0f / (h > 1.0f ? h : 1.0f);
    float mvp[16] = {
        scaleX,   0.0f,    0.0f, 0.0f,
        0.0f,    -scaleY,  0.0f, 0.0f,
        0.0f,     0.0f,    1.0f, 0.0f,
       -1.0f,     1.0f,   -1.0f, 1.0f
    };
    if ((loc = glGetUniformLocation(prog, "mvp")) >= 0)
        glUniformMatrix4fv(loc, 1, GL_FALSE, mvp);

    D3DVERTEX verts[4];
    memset(verts, 0, sizeof(verts));
    verts[0].x = 0.0f; verts[0].y = 0.0f; verts[0].tu = 0.0f; verts[0].tv = 1.0f; verts[0].color = 0xFFFFFFFFu;
    verts[1].x = 0.0f; verts[1].y = h;    verts[1].tu = 0.0f; verts[1].tv = 0.0f; verts[1].color = 0xFFFFFFFFu;
    verts[2].x = w;    verts[2].y = h;    verts[2].tu = 1.0f; verts[2].tv = 0.0f; verts[2].color = 0xFFFFFFFFu;
    verts[3].x = w;    verts[3].y = 0.0f; verts[3].tu = 1.0f; verts[3].tv = 1.0f; verts[3].color = 0xFFFFFFFFu;

    static const GLushort indices[6] = { 1, 0, 2, 0, 3, 2 };

    glBindBuffer(GL_ARRAY_BUFFER, in->vboQuad);
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STREAM_DRAW);

    GLint aPos = glGetAttribLocation(prog, "coord3d");
    GLint aCol = glGetAttribLocation(prog, "v_color");
    GLint aUv  = glGetAttribLocation(prog, "v_uv");
    if (aPos >= 0) {
        glVertexAttribPointer((GLuint)aPos, 3, GL_FLOAT, GL_FALSE, sizeof(D3DVERTEX), (GLvoid*)offsetof(D3DVERTEX, x));
        glEnableVertexAttribArray((GLuint)aPos);
    }
    if (aCol >= 0) {
        glVertexAttribPointer((GLuint)aCol, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(D3DVERTEX), (GLvoid*)offsetof(D3DVERTEX, color));
        glEnableVertexAttribArray((GLuint)aCol);
    }
    if (aUv >= 0) {
        glVertexAttribPointer((GLuint)aUv, 2, GL_FLOAT, GL_FALSE, sizeof(D3DVERTEX), (GLvoid*)offsetof(D3DVERTEX, tu));
        glEnableVertexAttribArray((GLuint)aUv);
    }

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, in->iboQuad);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(indices), indices, GL_STREAM_DRAW);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, 0);

    if (aUv  >= 0) glDisableVertexAttribArray((GLuint)aUv);
    if (aCol >= 0) glDisableVertexAttribArray((GLuint)aCol);
    if (aPos >= 0) glDisableVertexAttribArray((GLuint)aPos);

    /* Reset modern uniforms back to classic defaults so subsequent legacy texfbo draws stay clean */
    if ((loc = glGetUniformLocation(prog, "tonemapMode"))   >= 0) glUniform1i(loc, 0);
    if ((loc = glGetUniformLocation(prog, "bloomStrength")) >= 0) glUniform1f(loc, 0.0f);
    if ((loc = glGetUniformLocation(prog, "ditherEnabled")) >= 0) glUniform1i(loc, 0);
    if ((loc = glGetUniformLocation(prog, "aoMixEnabled"))  >= 0) glUniform1i(loc, 0);
    if ((loc = glGetUniformLocation(prog, "inputIsLinear")) >= 0) glUniform1i(loc, 0);
}

int glModern_ExecutePostPipeline(const glModern_PostPassInput_t* in,
                                 const std3D_modernConfig_t* cfg)
{
    if (!in || !cfg)
        return 0;

    if (!s_caps.initialized)
        glModern_Init();
    glModern_EnsureShadersLoaded(cfg);

    GLboolean prevDepthTest = glIsEnabled(GL_DEPTH_TEST);
    GLboolean prevCullFace  = glIsEnabled(GL_CULL_FACE);
    GLboolean prevBlend     = glIsEnabled(GL_BLEND);
    GLboolean prevDepthMask = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &prevDepthMask);

    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);

    GLuint curColorTex = in->texColor;
    int    curHdrPing  = 0;

    /* ---- 1. Phase 2 SSGI (colored saber / emissive screen-space bounce in HDR) ---- */
    if (cfg->ssgiMode && !in->isCharPreview && in->texPosDepth && in->texNormal && s_stageSsgi.program)
    {
        glModern_TexTarget_t* dst = curHdrPing ? &s_hdrPong : &s_hdrPing;
        if (glModern_CreateTarget(dst, in->sceneW, in->sceneH, GL_RGBA16F, GL_RGBA, GL_FLOAT, GL_LINEAR))
        {
            float proj[4] = { in->tanHalfFovX, in->tanHalfFovY, in->texEmissive ? 1.0f : 0.0f, 0.0f };
            glModern_DrawStageQuad(&s_stageSsgi, dst->fbo, dst->w, dst->h,
                                   in->vboQuad, in->iboQuad,
                                   curColorTex, in->texPosDepth, in->texNormal, in->texEmissive,
                                   in->texBlank,
                                   0.45f, 3.0f, (float)(in->frameIndex & 255u),
                                   in->compactPositionZ, proj);
            curColorTex = dst->tex;
            curHdrPing ^= 1;
        }
    }

    /* ---- 2. Phase 2 SSR (glossy metal & water screen-space reflections in HDR) ---- */
    if (cfg->ssrMode && !in->isCharPreview && in->texPosDepth && in->texNormal && s_stageSsr.program)
    {
        glModern_TexTarget_t* dst = curHdrPing ? &s_hdrPong : &s_hdrPing;
        if (glModern_CreateTarget(dst, in->sceneW, in->sceneH, GL_RGBA16F, GL_RGBA, GL_FLOAT, GL_LINEAR))
        {
            float proj[4] = { in->tanHalfFovX, in->tanHalfFovY, 0.35f, 0.0f };
            glModern_DrawStageQuad(&s_stageSsr, dst->fbo, dst->w, dst->h,
                                   in->vboQuad, in->iboQuad,
                                   curColorTex, in->texPosDepth, in->texNormal, 0,
                                   in->texBlank,
                                   0.40f, 0.48f, (float)(in->frameIndex & 255u),
                                   in->compactPositionZ, proj);
            curColorTex = dst->tex;
            curHdrPing ^= 1;
        }
    }

    /* ---- 3. Phase 2 TAA (motion-vector-driven temporal AA in HDR) ---- */
    if (cfg->aaMode == STD3D_AA_TAA && !in->isCharPreview && in->texVelocity && s_stageTaa.program)
    {
        /* Classic rendering, Vulkan and skipped frames bypass this pass.
         * Their images cannot serve as the preceding GL TAA history. */
        if (s_taaW != in->sceneW || s_taaH != in->sceneH || in->frameIndex != s_taaLastFrame + 1u)
        {
            s_taaHistValid = 0;
            s_taaW = in->sceneW;
            s_taaH = in->sceneH;
        }
        int dstIdx = s_taaHistIdx ^ 1;
        int prevIdx = s_taaHistIdx;
        if (glModern_CreateTarget(&s_taaHist[0], in->sceneW, in->sceneH, GL_RGBA16F, GL_RGBA, GL_FLOAT, GL_LINEAR) &&
            glModern_CreateTarget(&s_taaHist[1], in->sceneW, in->sceneH, GL_RGBA16F, GL_RGBA, GL_FLOAT, GL_LINEAR))
        {
            glModern_DrawStageQuad(&s_stageTaa, s_taaHist[dstIdx].fbo, in->sceneW, in->sceneH,
                                   in->vboQuad, in->iboQuad,
                                   curColorTex, s_taaHist[prevIdx].tex, in->texVelocity, in->texPosDepth,
                                   in->texBlank,
                                   0.88f, 1.25f, s_taaHistValid ? 1.0f : 0.0f,
                                   in->compactPositionZ, NULL);
            curColorTex = s_taaHist[dstIdx].tex;
            s_taaHistIdx = dstIdx;
            s_taaLastFrame = in->frameIndex;
            s_taaHistValid = 1;
        }
        else
        {
            s_taaHistValid = 0;
        }
    }
    else
    {
        s_taaHistValid = 0;
    }

    /* ---- 4. Phase 1 Ambient Occlusion (GTAO + separable bilateral blur, or Legacy SSAO) ---- */
    GLuint aoTex = 0;
    int    aoMixEnabled = 0;
    float  aoMixScale = 1.0f;

    /* Respect the engine's Force Blind and player preview suppression. */
    int allowAO = in->drawAO && !in->isCharPreview && in->texPosDepth && in->texNormal;
    int wantGtao = allowAO && cfg->aoMode == STD3D_AO_GTAO;
    int wantLegacySsao = allowAO && cfg->aoMode != STD3D_AO_GTAO;

    if (wantGtao && s_stageGtao.program && s_stageGtaoBlur.program &&
        glModern_EnsureGtaoTargets(in->sceneW, in->sceneH, in->scalarAO))
    {
        float gtaoProj[4] = {
            in->tanHalfFovX,
            in->tanHalfFovY,
            in->useNormalTexForAO ? 1.0f : 0.0f,
            1.0f
        };
        glModern_DrawStageQuad(&s_stageGtao, s_gtaoRaw.fbo, s_gtaoRaw.w, s_gtaoRaw.h,
                               in->vboQuad, in->iboQuad,
                               in->texPosDepth, in->texNormal, in->texTiledRand, 0,
                               in->texBlank,
                               (float)(in->frameIndex & 255u), 1.35f, 0.90f,
                               in->compactPositionZ, gtaoProj);

        /* Separable horizontal + vertical depth/normal-aware bilateral blur */
        glModern_DrawStageQuad(&s_stageGtaoBlur, s_gtaoBlurH.fbo, s_gtaoBlurH.w, s_gtaoBlurH.h,
                               in->vboQuad, in->iboQuad,
                               s_gtaoRaw.tex, in->texPosDepth, in->texNormal, 0,
                               in->texBlank,
                               1.0f, 0.0f, 1.0f,
                               in->compactPositionZ, NULL);

        glModern_DrawStageQuad(&s_stageGtaoBlur, s_gtaoBlurV.fbo, s_gtaoBlurV.w, s_gtaoBlurV.h,
                               in->vboQuad, in->iboQuad,
                               s_gtaoBlurH.tex, in->texPosDepth, in->texNormal, 0,
                               in->texBlank,
                               0.0f, 1.0f, 1.0f,
                               in->compactPositionZ, NULL);

        aoTex = s_gtaoBlurV.tex;
        aoMixEnabled = 1;
        aoMixScale = 1.0f;
    }
    else if (wantLegacySsao && in->progLegacySsao && in->progLegacyBlur &&
             glModern_EnsureGtaoTargets(in->sceneW, in->sceneH, in->scalarAO))
    {
        /* Legacy SSAO composited cleanly into the HDR pipeline before bloom/tonemap */
        glModern_Stage_t tmpSsao = {0}, tmpBlur = {0};
        tmpSsao.program = in->progLegacySsao;
        tmpSsao.attr_coord3d = glGetAttribLocation(tmpSsao.program, "coord3d");
        tmpSsao.attr_v_color = glGetAttribLocation(tmpSsao.program, "v_color");
        tmpSsao.attr_v_uv    = glGetAttribLocation(tmpSsao.program, "v_uv");
        tmpSsao.u_mvp        = glGetUniformLocation(tmpSsao.program, "mvp");
        tmpSsao.u_tex        = glGetUniformLocation(tmpSsao.program, "tex");
        tmpSsao.u_tex2       = glGetUniformLocation(tmpSsao.program, "tex2");
        tmpSsao.u_tex3       = glGetUniformLocation(tmpSsao.program, "tex3");
        tmpSsao.u_tex4       = -1;
        tmpSsao.u_iResolution = glGetUniformLocation(tmpSsao.program, "iResolution");
        tmpSsao.u_param1     = glGetUniformLocation(tmpSsao.program, "param1");
        tmpSsao.u_param2     = glGetUniformLocation(tmpSsao.program, "param2");
        tmpSsao.u_param3     = glGetUniformLocation(tmpSsao.program, "param3");
        tmpSsao.u_compactZ   = glGetUniformLocation(tmpSsao.program, "jkCompactPositionZ");
        tmpSsao.u_projParams = -1;

        tmpBlur.program = in->progLegacyBlur;
        tmpBlur.attr_coord3d = glGetAttribLocation(tmpBlur.program, "coord3d");
        tmpBlur.attr_v_color = glGetAttribLocation(tmpBlur.program, "v_color");
        tmpBlur.attr_v_uv    = glGetAttribLocation(tmpBlur.program, "v_uv");
        tmpBlur.u_mvp        = glGetUniformLocation(tmpBlur.program, "mvp");
        tmpBlur.u_tex        = glGetUniformLocation(tmpBlur.program, "tex");
        tmpBlur.u_tex2       = -1;
        tmpBlur.u_tex3       = -1;
        tmpBlur.u_tex4       = -1;
        tmpBlur.u_iResolution = glGetUniformLocation(tmpBlur.program, "iResolution");
        tmpBlur.u_param1     = glGetUniformLocation(tmpBlur.program, "param1");
        tmpBlur.u_param2     = glGetUniformLocation(tmpBlur.program, "param2");
        tmpBlur.u_param3     = glGetUniformLocation(tmpBlur.program, "param3");
        tmpBlur.u_compactZ   = -1;
        tmpBlur.u_projParams = -1;

        glModern_DrawStageQuad(&tmpSsao, s_gtaoRaw.fbo, s_gtaoRaw.w, s_gtaoRaw.h,
                               in->vboQuad, in->iboQuad,
                               in->texPosDepth, in->texNormal, in->texTiledRand, 0,
                               in->texBlank,
                               1.0f, 0.0f, 0.0f,
                               in->compactPositionZ, NULL);

        float radScale = (float)s_gtaoRaw.w / 640.0f;
        glModern_DrawStageQuad(&tmpBlur, s_gtaoBlurV.fbo, s_gtaoBlurV.w, s_gtaoBlurV.h,
                               in->vboQuad, in->iboQuad,
                               s_gtaoRaw.tex, 0, 0, 0,
                               in->texBlank,
                               14.0f, 3.0f, radScale,
                               0, NULL);

        aoTex = s_gtaoBlurV.tex;
        aoMixEnabled = 1;
        aoMixScale = 1.1f;
    }

    /* ---- 5. Phase 1 5-Level Dual-Kawase HDR Bloom ---- */
    GLuint bloomTex = 0;
    float  bloomStrength = 0.0f;
    int    wantDualKawase = (in->drawBloom || cfg->bloomQuality == STD3D_BLOOM_DUAL_KAWASE)
                            && (cfg->bloomQuality == STD3D_BLOOM_DUAL_KAWASE)
                            && in->texEmissive && s_stageBloomDown.program && s_stageBloomUp.program;

    if (wantDualKawase && glModern_EnsureBloomPyramid(in->sceneW, in->sceneH))
    {
        float hdrThreshold = (cfg->hdrPipeline || in->inputIsLinear) ? 1.35f : 0.0f;

        /* Mip 0 downsample with Karis average + strict >1.15 HDR scene bleed */
        glModern_DrawStageQuad(&s_stageBloomDown, s_bloomDown[0].fbo, s_bloomDown[0].w, s_bloomDown[0].h,
                               in->vboQuad, in->iboQuad,
                               in->texEmissive, curColorTex, 0, 0,
                               in->texBlank,
                               0.0f, hdrThreshold, 0.20f,
                               0, NULL);

        /* Mips 1..4 downsample */
        for (int i = 1; i < GLMOD_BLOOM_MIPS; ++i)
        {
            glModern_DrawStageQuad(&s_stageBloomDown, s_bloomDown[i].fbo, s_bloomDown[i].w, s_bloomDown[i].h,
                                   in->vboQuad, in->iboQuad,
                                   s_bloomDown[i - 1].tex, 0, 0, 0,
                                   in->texBlank,
                                   (float)i, 0.0f, 0.0f,
                                   0, NULL);
        }

        /* Upsample 4 -> 3 -> 2 -> 1 -> 0 with energy-conserving 3x3 tent filter */
        for (int i = GLMOD_BLOOM_MIPS - 2; i >= 0; --i)
        {
            GLuint lowerTex = (i == GLMOD_BLOOM_MIPS - 2) ? s_bloomDown[i + 1].tex : s_bloomUp[i + 1].tex;
            glModern_DrawStageQuad(&s_stageBloomUp, s_bloomUp[i].fbo, s_bloomUp[i].w, s_bloomUp[i].h,
                                   in->vboQuad, in->iboQuad,
                                   lowerTex, s_bloomDown[i].tex, 0, 0,
                                   in->texBlank,
                                   1.25f, 0.60f, 0.65f,
                                   0, NULL);
        }

        bloomTex = s_bloomUp[0].tex;
        bloomStrength = 0.35f;
    }
    else if (in->texEmissive)
    {
        /* Preserve raw emissives even when bloom is off in HDR pipeline */
        bloomTex = in->texEmissive;
        bloomStrength = 1.0f;
    }

    /* ---- 6. Composite + Tonemapping (AgX/ACES/Neutral) + Dithering + SMAA + CAS ---- */
    int wantSmaa = (cfg->aaMode == STD3D_AA_SMAA) && !in->isCharPreview && s_stageSmaa.program;
    int wantCas  = (cfg->casSharpness > 0.001f) && !in->isCharPreview && s_stageCas.program;

    int postLdrStages = (wantSmaa ? 1 : 0) + (wantCas ? 1 : 0);

    if (postLdrStages == 0)
    {
        /* Direct composite into window FBO: zero extra copy! */
        glModern_DrawComposite(in, cfg,
                               in->windowFbo, in->windowW, in->windowH,
                               curColorTex, bloomTex, bloomStrength,
                               aoTex, aoMixEnabled, aoMixScale);
    }
    else
    {
        int okPing = glModern_CreateTarget(&s_ldrPing, in->windowW, in->windowH, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, GL_LINEAR);
        int okPong = (postLdrStages > 1)
            ? glModern_CreateTarget(&s_ldrPong, in->windowW, in->windowH, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, GL_LINEAR)
            : 1;

        if (!okPing || !okPong)
        {
            glModern_DrawComposite(in, cfg,
                                   in->windowFbo, in->windowW, in->windowH,
                                   curColorTex, bloomTex, bloomStrength,
                                   aoTex, aoMixEnabled, aoMixScale);
        }
        else
        {
            /* Render tonemapped LDR scene into s_ldrPing */
            glModern_DrawComposite(in, cfg,
                                   s_ldrPing.fbo, s_ldrPing.w, s_ldrPing.h,
                                   curColorTex, bloomTex, bloomStrength,
                                   aoTex, aoMixEnabled, aoMixScale);

            GLuint curLdrTex = s_ldrPing.tex;

            if (wantSmaa)
            {
                GLuint dstFbo = wantCas ? s_ldrPong.fbo : in->windowFbo;
                int    dstW   = wantCas ? s_ldrPong.w   : in->windowW;
                int    dstH   = wantCas ? s_ldrPong.h   : in->windowH;

                glModern_DrawStageQuad(&s_stageSmaa, dstFbo, dstW, dstH,
                                       in->vboQuad, in->iboQuad,
                                       curLdrTex, 0, 0, 0,
                                       in->texBlank,
                                       0.0f, 0.0833f, 0.65f,
                                       0, NULL);
                if (wantCas)
                    curLdrTex = s_ldrPong.tex;
            }

            if (wantCas)
            {
                glModern_DrawStageQuad(&s_stageCas, in->windowFbo, in->windowW, in->windowH,
                                       in->vboQuad, in->iboQuad,
                                       curLdrTex, 0, 0, 0,
                                       in->texBlank,
                                       cfg->casSharpness, 0.0f, 0.0f,
                                       0, NULL);
            }
        }
    }

    /* Restore GL state expected by std3D_DrawMenu / HUD */
    glBindFramebuffer(GL_FRAMEBUFFER, in->windowFbo);
    glViewport(0, 0, in->windowW, in->windowH);
    glDepthMask(prevDepthMask);
    if (prevDepthTest) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (prevCullFace)  glEnable(GL_CULL_FACE);  else glDisable(GL_CULL_FACE);
    if (prevBlend)     glEnable(GL_BLEND);      else glDisable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    return 1;
}

int glModern_VerifyPostShaders(void)
{
    glModern_EnsureShadersLoaded(NULL);
    return (s_stageBloomDown.program != 0 &&
            s_stageBloomUp.program   != 0 &&
            s_stageGtao.program      != 0 &&
            s_stageGtaoBlur.program  != 0 &&
            s_stageSmaa.program      != 0 &&
            s_stageCas.program       != 0 &&
            s_stageSsr.program       != 0 &&
            s_stageSsgi.program      != 0 &&
            s_stageTaa.program       != 0) ? 1 : 0;
}

#endif /* SDL2_RENDER */
