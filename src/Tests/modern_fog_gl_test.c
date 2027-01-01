// Real OpenGL readback of level fog in the modern world pass. Synthetic geometry only; no game assets.
// The scene is built with the production std3D_scene.c, drawn by the production gl_modern_pbr.c with
// the shaders in resource/shaders, and read back as floats from an isolated EGL pbuffer context.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "Platform/GL/gl_modern_pbr.h"
#include "Platform/GL/shader_utils.h"
#include "Platform/std3D_modern.h"
#include "Platform/std3D_scene.h"

#define FOGTEST_SIZE 256
#define FOGTEST_PATCH_HALF 0.1f
#define FOGTEST_TOLERANCE 0.0002f

// ---- What the production files expect from the rest of the engine ----

int Window_bRenderProbe = 1; // shader_utils.c then reports to stderr and opens no message box

int stdPlatform_Printf(const char* pFmt, ...)
{
    (void)pFmt;
    return 0;
}

char* stdEmbeddedRes_Load(const char* pFilepath, size_t* pOutSz)
{
    char aPath[512];
    snprintf(aPath, sizeof(aPath), "resource/%s", pFilepath);
    FILE* pFile = fopen(aPath, "rb");
    if (!pFile) return NULL;
    fseek(pFile, 0, SEEK_END);
    long size = ftell(pFile);
    fseek(pFile, 0, SEEK_SET);
    char* pText = (char*)malloc((size_t)size + 1);
    if (pText && fread(pText, 1, (size_t)size, pFile) != (size_t)size)
    {
        free(pText);
        pText = NULL;
    }
    fclose(pFile);
    if (!pText) return NULL;
    pText[size] = '\0';
    if (pOutSz) *pOutSz = (size_t)size;
    return pText;
}

// The same steps as gl_modern_post.c, which needs the whole post chain to build.
GLuint glModern_LoadProgramVertFrag(const char* pVertPath, const char* pFragPath)
{
    GLuint vs = load_shader_file(pVertPath, GL_VERTEX_SHADER);
    if (vs == 0 || vs == (GLuint)-1) return 0;
    GLuint fs = load_shader_file(pFragPath, GL_FRAGMENT_SHADER);
    if (fs == 0 || fs == (GLuint)-1)
    {
        glDeleteShader(vs);
        return 0;
    }
    GLuint program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glLinkProgram(program);
    GLint bLinked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &bLinked);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (!bLinked)
    {
        print_log(program);
        glDeleteProgram(program);
        return 0;
    }
    return program;
}

void glModern_SetMsaaDrawBuffers(int count)
{
    (void)count;
    abort(); // the test never draws multisampled
}

// ---- The scene: twelve patches that face a camera looking along +Y ----

typedef struct fogTestPatch_t
{
    const char* pName;
    float ndcX;
    float ndcY;
    float depth;
    uint32_t surfaceFlags;
    float glow;
} fogTestPatch_t;

enum
{
    PATCH_WALL,
    PATCH_WALL_LISTED_AS_SKY,
    PATCH_LEVEL_SKY,
    PATCH_WALL_LOW,
    PATCH_MIDDLE,
    PATCH_FAR,
    PATCH_EXCLUDED,
    PATCH_LISTED_IN_BOTH,
    PATCH_GLOW,
    PATCH_GLOW_EXCLUDED,
    PATCH_GLOW_LISTED_AS_SKY,
    PATCH_FIRST_PERSON,
    PATCH_COUNT
};

// The wall and the wall listed as sky mirror each other across the middle, and so do the level's
// own sky and the low wall. The sun lies in the mirror plane, so each pair is lit alike unless
// the pass treats one of the two differently.
static const fogTestPatch_t fogTest_aPatches[PATCH_COUNT] = {
    [PATCH_WALL]               = { "wall",                    0.66f,  0.6f,  8.0f, STD3D_SURF_FLAG_NONE, 0.0f },
    [PATCH_WALL_LISTED_AS_SKY] = { "wall listed as sky",     -0.66f,  0.6f,  8.0f, STD3D_SURF_FLAG_FOG_SKY, 0.0f },
    [PATCH_LEVEL_SKY]          = { "the level's own sky",     0.66f, -0.6f,  8.0f, STD3D_SURF_FLAG_SKY, 0.0f },
    [PATCH_WALL_LOW]           = { "low wall",               -0.66f, -0.6f,  8.0f, STD3D_SURF_FLAG_NONE, 0.0f },
    [PATCH_MIDDLE]             = { "wall near the middle",    0.22f,  0.0f,  8.0f, STD3D_SURF_FLAG_NONE, 0.0f },
    [PATCH_FAR]                = { "far wall",               -0.22f,  0.0f, 40.0f, STD3D_SURF_FLAG_NONE, 0.0f },
    [PATCH_EXCLUDED]           = { "excluded wall",           0.22f,  0.6f,  8.0f, STD3D_SURF_FLAG_FOG_EXEMPT, 0.0f },
    [PATCH_LISTED_IN_BOTH]     = { "wall in both lists",     -0.22f,  0.6f,  8.0f,
                                   STD3D_SURF_FLAG_FOG_SKY | STD3D_SURF_FLAG_FOG_EXEMPT, 0.0f },
    [PATCH_GLOW]               = { "glowing wall",            0.66f,  0.0f,  8.0f, STD3D_SURF_FLAG_NONE, 0.5f },
    [PATCH_GLOW_EXCLUDED]      = { "glowing excluded wall",  -0.66f,  0.0f,  8.0f, STD3D_SURF_FLAG_FOG_EXEMPT, 0.5f },
    [PATCH_GLOW_LISTED_AS_SKY] = { "glowing wall as sky",     0.22f, -0.6f,  8.0f, STD3D_SURF_FLAG_FOG_SKY, 0.5f },
    [PATCH_FIRST_PERSON]       = { "first-person model",     -0.22f, -0.6f,  0.5f, STD3D_SURF_FLAG_POV_MODEL, 0.0f },
};

typedef struct fogTestCase_t
{
    const char* pName;
    int mode; // 1 = linear, 2 = exp2, as in sithFogMode_t
    int bRadial;
    float start;
    float end;
    float density;
    float maxOpacity;
    float skyFogFactor;
    float emissiveAttenuation;
} fogTestCase_t;

static const fogTestCase_t fogTest_aCases[] = {
    { "linear, from the eye",          1, 1,  2.0f, 14.0f, 0.0f, 1.0f, 0.2f,  0.75f },
    { "linear, along the view",        1, 0,  2.0f, 14.0f, 0.0f, 1.0f, 0.2f,  0.75f },
    { "capped at 0.6, sky above that", 1, 1,  2.0f, 14.0f, 0.0f, 0.6f, 0.8f,  1.0f  },
    { "exp2, glow kept",               2, 1,  2.0f, 24.0f, 0.1f, 1.0f, 0.0f,  0.0f  },
    { "haze at the eye",               1, 0, -2.0f, 18.0f, 0.0f, 1.0f, 0.35f, 0.5f  },
};

static const float fogTest_aFogColor[3] = { 0.2f, 0.5f, 0.9f };

typedef struct fogTestSample_t
{
    float aColor[4];
    float aGlow[4];
    float aViewPos[4]; // x, y and the depth along the view, as the pass writes them for its later stages
} fogTestSample_t;

static int fogTest_numFailed;
static int fogTest_numChecks;

static void fogTest_Require(int bValue, const char* pMessage)
{
    if (bValue) return;
    fprintf(stderr, "FAILED setup: %s\n", pMessage);
    exit(2);
}

static void fogTest_Check(int bValue, const char* pCase, const char* pPatch, const char* pWhat, float expected, float actual)
{
    ++fogTest_numChecks;
    if (bValue) return;
    ++fogTest_numFailed;
    printf("FAIL  %-30s %-24s %-22s expected %.4f, drawn %.4f\n", pCase, pPatch, pWhat, expected, actual);
}

static void fogTest_BuildScene(std3D_sceneFrame_t* pScene, uint32_t frameIndex, const fogTestCase_t* pFog)
{
    static const float aCamPos[3] = { 0.0f, 0.0f, 0.0f };
    static const float aCamRight[3] = { 1.0f, 0.0f, 0.0f };
    static const float aCamForward[3] = { 0.0f, 1.0f, 0.0f };
    static const float aCamUp[3] = { 0.0f, 0.0f, 1.0f };
    static const float aSunDir[3] = { 0.0f, -0.6f, 0.8f };
    static const float aSunColor[3] = { 1.0f, 1.0f, 1.0f };
    static const int aCorners[6][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, -1 }, { 1, 1 }, { -1, 1 } };

    std3D_sceneBeginFrame(pScene, frameIndex);
    // A 90 degree square view: a point at depth d and screen position (x, y) is at (x*d, d, y*d).
    std3D_sceneSetCamera(pScene, aCamPos, aCamRight, aCamForward, aCamUp, 1.57079632679f, 1.0f, 0.05f, 128.0f,
                         FOGTEST_SIZE, FOGTEST_SIZE, 0.0f, 0.0f);
    std3D_sceneAddDirectionalSkyLight(pScene, aSunDir, aSunColor, 0.5f, 0);

    // One material for every patch: only the surface flags tell the patches apart.
    std3D_sceneMaterial_t material;
    memset(&material, 0, sizeof(material));
    material.albedoFactor[0] = material.albedoFactor[1] = material.albedoFactor[2] = material.albedoFactor[3] = 1.0f;
    material.roughnessFactor = 0.8f;
    snprintf(material.matName, sizeof(material.matName), "fogtest.mat");
    uint32_t matId = std3D_sceneRegisterMaterial(pScene, &material);

    for (int i = 0; i < PATCH_COUNT; ++i)
    {
        const fogTestPatch_t* pPatch = &fogTest_aPatches[i];
        for (int t = 0; t < 2; ++t)
        {
            std3D_sceneTri_t tri;
            memset(&tri, 0, sizeof(tri));
            for (int k = 0; k < 3; ++k)
            {
                std3D_sceneVertex_t* pVertex = &tri.v[k];
                const int* pCorner = aCorners[t * 3 + k];
                pVertex->pos[0] = (pPatch->ndcX + (float)pCorner[0] * FOGTEST_PATCH_HALF) * pPatch->depth;
                pVertex->pos[1] = pPatch->depth;
                pVertex->pos[2] = (pPatch->ndcY + (float)pCorner[1] * FOGTEST_PATCH_HALF) * pPatch->depth;
                memcpy(pVertex->prevPos, pVertex->pos, sizeof(pVertex->pos));
                pVertex->normal[1] = -1.0f;
                pVertex->tangent[0] = 1.0f;
                pVertex->tangent[3] = 1.0f;
                pVertex->colorRGBA[0] = pVertex->colorRGBA[1] = pVertex->colorRGBA[2] = 0.8f;
                pVertex->colorRGBA[3] = 1.0f;
                pVertex->emissiveRGB[0] = pVertex->emissiveRGB[1] = pVertex->emissiveRGB[2] = pPatch->glow;
            }
            tri.matId = matId;
            tri.surfaceFlags = pPatch->surfaceFlags;
            tri.sectorId = 0;
            tri.objectId = -1;
            fogTest_Require(std3D_sceneAddTriangle(pScene, &tri), "the scene took a triangle");
        }
    }

    if (pFog)
    {
        // The fields that sithRender.c copies from the fog module's std3DFogParams.
        pScene->fogEnabled = 1;
        pScene->fogMode = pFog->mode;
        memcpy(pScene->fogColorRGB, fogTest_aFogColor, sizeof(fogTest_aFogColor));
        pScene->fogStart = pFog->start;
        pScene->fogEnd = pFog->end;
        pScene->fogDensity = pFog->density;
        pScene->fogMaxOpacity = pFog->maxOpacity;
        pScene->fogSkyFactor = pFog->skyFogFactor;
        pScene->fogEmissiveAttenuation = pFog->emissiveAttenuation;
        pScene->fogRadial = pFog->bRadial;
    }
    std3D_sceneEndFrame(pScene);
}

static void fogTest_ReadPatches(GLuint fbo, fogTestSample_t* paSamples)
{
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
    for (int i = 0; i < PATCH_COUNT; ++i)
    {
        const fogTestPatch_t* pPatch = &fogTest_aPatches[i];
        int x = (int)((pPatch->ndcX * 0.5f + 0.5f) * (float)FOGTEST_SIZE);
        int y = (int)((pPatch->ndcY * 0.5f + 0.5f) * (float)FOGTEST_SIZE);
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        glReadPixels(x, y, 1, 1, GL_RGBA, GL_FLOAT, paSamples[i].aColor);
        glReadBuffer(GL_COLOR_ATTACHMENT1);
        glReadPixels(x, y, 1, 1, GL_RGBA, GL_FLOAT, paSamples[i].aGlow);
        glReadBuffer(GL_COLOR_ATTACHMENT2);
        glReadPixels(x, y, 1, 1, GL_RGBA, GL_FLOAT, paSamples[i].aViewPos);
    }
    fogTest_Require(glGetError() == GL_NO_ERROR, "reading the picture back raised no GL error");
}

// docs/level-fog.md: what a level's fog file asks for at a surface.
static float fogTest_ExpectedFog(const fogTestCase_t* pFog, const fogTestPatch_t* pPatch, const float* pViewPos)
{
    if (pPatch->surfaceFlags & (STD3D_SURF_FLAG_FOG_EXEMPT | STD3D_SURF_FLAG_POV_MODEL))
        return 0.0f; // exclusion wins, and the first-person model stays clear
    if (pPatch->surfaceFlags & (STD3D_SURF_FLAG_SKY | STD3D_SURF_FLAG_FOG_SKY))
        return pFog->skyFogFactor; // an independent blend: no distance and no opacity limit

    float distance = pViewPos[2];
    if (pFog->bRadial)
        distance = sqrtf(pViewPos[0] * pViewPos[0] + pViewPos[1] * pViewPos[1] + pViewPos[2] * pViewPos[2]);

    float fog;
    if (pFog->mode == 1)
    {
        fog = (distance - pFog->start) / (pFog->end - pFog->start);
        fog = fminf(fmaxf(fog, 0.0f), 1.0f);
    }
    else
    {
        float d = fmaxf(distance - pFog->start, 0.0f) * pFog->density;
        fog = 1.0f - expf(-(d * d));
    }
    return fminf(fog, pFog->maxOpacity);
}

int main(void)
{
    // ---- A private GL 3.3 core context with no window ----
    EGLDisplay display = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, NULL, NULL);
    fogTest_Require(display != EGL_NO_DISPLAY, "an isolated surfaceless EGL display");
    EGLint major = 0, minor = 0;
    fogTest_Require(eglInitialize(display, &major, &minor), "EGL initialization");
    fogTest_Require(eglBindAPI(EGL_OPENGL_API), "the desktop OpenGL API");
    const EGLint aConfigArgs[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
                                   EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE };
    EGLConfig config;
    EGLint numConfigs = 0;
    fogTest_Require(eglChooseConfig(display, aConfigArgs, &config, 1, &numConfigs) && numConfigs == 1, "an EGL config");
    const EGLint aPbufferArgs[] = { EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE };
    EGLSurface surface = eglCreatePbufferSurface(display, config, aPbufferArgs);
    fogTest_Require(surface != EGL_NO_SURFACE, "a pbuffer");
    const EGLint aContextArgs[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3,
                                    EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE };
    EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, aContextArgs);
    fogTest_Require(context != EGL_NO_CONTEXT, "an OpenGL 3.3 core context");
    fogTest_Require(eglMakeCurrent(display, surface, surface, context), "binding the private context");
    printf("Renderer: %s\n", (const char*)glGetString(GL_RENDERER));
    printf("OpenGL: %s\n", (const char*)glGetString(GL_VERSION));

    // ---- The four float targets and the depth buffer the pass draws into ----
    GLuint fbo = 0;
    GLuint aTargets[4] = { 0, 0, 0, 0 };
    GLuint depth = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glGenTextures(4, aTargets);
    for (int i = 0; i < 4; ++i)
    {
        glBindTexture(GL_TEXTURE_2D, aTargets[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, FOGTEST_SIZE, FOGTEST_SIZE, 0, GL_RGBA, GL_FLOAT, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + (GLenum)i, GL_TEXTURE_2D, aTargets[i], 0);
    }
    glGenRenderbuffers(1, &depth);
    glBindRenderbuffer(GL_RENDERBUFFER, depth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, FOGTEST_SIZE, FOGTEST_SIZE);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
    fogTest_Require(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE, "a complete float framebuffer");

    GLuint aBlank[2] = { 0, 0 }; // black, white
    glGenTextures(2, aBlank);
    for (int i = 0; i < 2; ++i)
    {
        const unsigned char aPixel[4] = { (unsigned char)(i * 255), (unsigned char)(i * 255), (unsigned char)(i * 255), 255 };
        glBindTexture(GL_TEXTURE_2D, aBlank[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, aPixel);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }

    glModernPbr_RenderContext_t renderContext;
    memset(&renderContext, 0, sizeof(renderContext));
    renderContext.targetFbo = fbo;
    renderContext.targetW = FOGTEST_SIZE;
    renderContext.targetH = FOGTEST_SIZE;
    renderContext.worldPaletteTex = aBlank[1];
    renderContext.worldPaletteLightsTex = aBlank[0];
    renderContext.blankTex = aBlank[0];
    renderContext.blankWhiteTex = aBlank[1];
    renderContext.colorFilter[0] = renderContext.colorFilter[1] = renderContext.colorFilter[2] = 1.0f;
    renderContext.colorFade = 1.0f;

    std3D_modernConfig_t config3D;
    memset(&config3D, 0, sizeof(config3D));
    config3D.gpuLighting = 1; // the sun then lights walls and skips the level's own sky

    std3D_sceneFrame_t scene;
    std3D_sceneInit(&scene);

    // ---- The picture without fog ----
    fogTestSample_t aClear[PATCH_COUNT];
    uint32_t frameIndex = 1;
    fogTest_BuildScene(&scene, frameIndex++, NULL);
    fogTest_Require(glModernPbr_RenderScene(&scene, &config3D, &renderContext) == 1, "the modern world pass drew the scene");
    fogTest_ReadPatches(fbo, aClear);
    for (int i = 0; i < PATCH_COUNT; ++i)
    {
        const fogTestPatch_t* pPatch = &fogTest_aPatches[i];
        fogTest_Require(aClear[i].aColor[0] > 0.3f && aClear[i].aColor[3] > 0.99f, "every patch is drawn where it is read");
        // SSR and SSGI identify real sky beyond 20000. A wall listed in skyMaterials keeps its own depth.
        if (i == PATCH_LEVEL_SKY)
            fogTest_Require(isfinite(aClear[i].aViewPos[2]) && aClear[i].aViewPos[2] > 20000.0f, "level sky is beyond geometry");
        else
            fogTest_Require(fabsf(aClear[i].aViewPos[2] - pPatch->depth) < 0.001f * pPatch->depth, "geometry keeps its depth");
        fogTest_Require((pPatch->glow > 0.0f) == (aClear[i].aGlow[0] > 0.01f), "only the glowing patches glow");
    }
    // Listing a material as sky is a matter of fog alone: the wall is still lit as a wall.
    fogTest_Check(fabsf(aClear[PATCH_WALL_LISTED_AS_SKY].aColor[0] - aClear[PATCH_WALL].aColor[0]) < 1e-4f, "no fog",
                  fogTest_aPatches[PATCH_WALL_LISTED_AS_SKY].pName, "lit like its twin wall",
                  aClear[PATCH_WALL].aColor[0], aClear[PATCH_WALL_LISTED_AS_SKY].aColor[0]);
    // The sky is fullbright. Compare each surface with itself after turning the sun off.
    fogTestSample_t aNoSun[PATCH_COUNT];
    scene.lightCount = 0;
    fogTest_Require(glModernPbr_RenderScene(&scene, &config3D, &renderContext) == 1, "draw the same scene without the sun");
    fogTest_ReadPatches(fbo, aNoSun);
    fogTest_Require(aClear[PATCH_WALL_LOW].aColor[0] - aNoSun[PATCH_WALL_LOW].aColor[0] > 0.01f, "the sun lights the low wall");
    fogTest_Require(aClear[PATCH_WALL_LISTED_AS_SKY].aColor[0] - aNoSun[PATCH_WALL_LISTED_AS_SKY].aColor[0] > 0.01f,
                    "the sun still lights a wall listed as sky");
    fogTest_Require(fabsf(aClear[PATCH_LEVEL_SKY].aColor[0] - aNoSun[PATCH_LEVEL_SKY].aColor[0]) < 1e-4f,
                    "the sun leaves the level's own sky unchanged");

    // ---- The same picture under each fog ----
    float aFogLinear[3];
    for (int c = 0; c < 3; ++c)
        aFogLinear[c] = powf(fogTest_aFogColor[c], 2.2f); // the pass blends in linear light
    for (size_t caseIdx = 0; caseIdx < sizeof(fogTest_aCases) / sizeof(fogTest_aCases[0]); ++caseIdx)
    {
        const fogTestCase_t* pFog = &fogTest_aCases[caseIdx];
        fogTestSample_t aFogged[PATCH_COUNT];
        fogTest_BuildScene(&scene, frameIndex++, pFog);
        fogTest_Require(glModernPbr_RenderScene(&scene, &config3D, &renderContext) == 1, "the modern world pass drew the fogged scene");
        fogTest_ReadPatches(fbo, aFogged);
        for (int i = 0; i < PATCH_COUNT; ++i)
        {
            const fogTestPatch_t* pPatch = &fogTest_aPatches[i];
            float expected = fogTest_ExpectedFog(pFog, pPatch, aFogged[i].aViewPos);
            // colour = mix(clear, fog, amount), so the red channel gives the amount back
            float drawn = (aClear[i].aColor[0] - aFogged[i].aColor[0]) / (aClear[i].aColor[0] - aFogLinear[0]);
            fogTest_Check(fabsf(drawn - expected) < FOGTEST_TOLERANCE, pFog->pName, pPatch->pName, "fog", expected, drawn);
            if (pPatch->glow > 0.0f)
            {
                float expectedGlow = 1.0f - expected * pFog->emissiveAttenuation;
                float drawnGlow = aFogged[i].aGlow[0] / aClear[i].aGlow[0];
                fogTest_Check(fabsf(drawnGlow - expectedGlow) < FOGTEST_TOLERANCE, pFog->pName, pPatch->pName,
                              "glow left by the fog", expectedGlow, drawnGlow);
            }
        }
    }

    std3D_sceneShutdown(&scene);
    glModernPbr_Shutdown();
    glDeleteTextures(2, aBlank);
    glDeleteRenderbuffers(1, &depth);
    glDeleteTextures(4, aTargets);
    glDeleteFramebuffers(1, &fbo);
    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, context);
    eglDestroySurface(display, surface);
    eglTerminate(display);

    if (fogTest_numFailed)
    {
        printf("FAILED: %d of %d fog readbacks differ from the level's fog file\n", fogTest_numFailed, fogTest_numChecks);
        return 1;
    }
    printf("PASS: %d fog readbacks from the modern world pass match the level's fog file\n", fogTest_numChecks);
    return 0;
}
