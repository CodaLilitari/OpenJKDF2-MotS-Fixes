/*
 * SPDX-License-Identifier: 0BSD
 * Surfaceless Mesa regression for the real OpenGL world draw, from the repo root.
 * Use a Linux build's generated/globals.h, SDL3, GLEW, OpenAL and EGL headers.
 *
 * cc -std=gnu11 -fshort-wchar -DSTDSOUND_OPENAL -DSDL2_RENDER -DPLATFORM_POSIX \
 *    -DNO_JK_MMAP -DARCH_64BIT -DLINUX -DPLATFORM_LINUX -DQOL_IMPROVEMENTS \
 *    -Isrc -I"$BUILD/generated" -I/usr/include/SDL3 -I/usr/include/AL \
 *    tests/gl_pbr_draw.c src/Platform/GL/gl_modern_{pbr,post}.c \
 *    src/Platform/std3D_{scene,modern}.c -o "$BUILD/gl_pbr_draw" -lGLEW -lEGL -lGL -lm
 * LIBGL_ALWAYS_SOFTWARE=1 "$BUILD/gl_pbr_draw"
 */
#include "Platform/GL/gl_modern_pbr.h"
#include "Platform/GL/gl_modern_post.h"
#include "Platform/GL/shader_utils.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
// Added: count actual fragment shader requests, including verification.
static int loadedFragments;
#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "Failed: %s\n", #expr); exit(1); } } while (0)

int stdPlatform_Printf(const char *fmt, ...) { return 0; }

void print_log(GLuint obj)
{
    char log[4096] = {0};
    if (glIsShader(obj)) glGetShaderInfoLog(obj, sizeof log, NULL, log);
    else glGetProgramInfoLog(obj, sizeof log, NULL, log);
    fprintf(stderr, "%s\n", log);
}

/* Load the repository shaders directly without the game resource filesystem. */
GLuint load_shader_file(const char* filepath, GLenum type)
{
    if (type == GL_FRAGMENT_SHADER) ++loadedFragments;
    char path[256], buf[65536];
    snprintf(path, sizeof path, "resource/%s", filepath);
    FILE *f = fopen(path, "rb");
    REQUIRE(f);
    size_t n = fread(buf, 1, sizeof buf, f);
    REQUIRE(n && n < sizeof buf && feof(f));
    fclose(f);
    buf[n] = 0;
    const char *source[] = {"#version 330\n", buf};
    GLuint id = glCreateShader(type);
    glShaderSource(id, 2, source, NULL);
    glCompileShader(id);
    GLint ok = 0;
    glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
    if (!ok) print_log(id);
    REQUIRE(ok);
    return id;
}

static void checkPixel(const char* label, int target, float r, float g, float b)
{
    float p[4];
    glReadBuffer(GL_COLOR_ATTACHMENT0 + target);
    glReadPixels(8, 8, 1, 1, GL_RGBA, GL_FLOAT, p);
    REQUIRE(glGetError() == GL_NO_ERROR);
    int ok = fabsf(p[0] - r) < 0.002f && fabsf(p[1] - g) < 0.002f && fabsf(p[2] - b) < 0.002f;
    printf("%s %s (%g, %g, %g)\n", ok ? "PASS" : "FAIL", label, p[0], p[1], p[2]);
    failures += !ok;
}

int main(void)
{
    EGLDisplay display = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, NULL, NULL);
    REQUIRE(eglInitialize(display, NULL, NULL) && eglBindAPI(EGL_OPENGL_API));
    EGLint attrs[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE };
    EGLint profile[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3,
                         EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE };
    EGLConfig eglCfg;
    EGLint count;
    REQUIRE(eglChooseConfig(display, attrs, &eglCfg, 1, &count) && count);
    EGLContext ctx = eglCreateContext(display, eglCfg, EGL_NO_CONTEXT, profile);
    REQUIRE(eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx));
    glewExperimental = GL_TRUE;
    GLenum init = glewInit();
    REQUIRE(init == GLEW_OK || init == GLEW_ERROR_NO_GLX_DISPLAY);
    REQUIRE(GLEW_VERSION_3_3);
    printf("GL renderer %s\n", glGetString(GL_RENDERER));
    glModern_Init();

    glModernPbr_RenderContext_t draw = {.targetW=16, .targetH=16, .hasVelocityMrt=1,
                                        .colorFilter={1,1,1}, .colorFade=1};
    glGenFramebuffers(1, &draw.targetFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, draw.targetFbo);
    GLuint rb[6];
    glGenRenderbuffers(6, rb);
    for (int i=0; i<6; i++) {
        glBindRenderbuffer(GL_RENDERBUFFER, rb[i]);
        glRenderbufferStorage(GL_RENDERBUFFER, i==5 ? GL_DEPTH_COMPONENT24 : i==4 ? GL_RG16F : GL_RGBA16F, 16, 16);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, i==5 ? GL_DEPTH_ATTACHMENT : GL_COLOR_ATTACHMENT0+i,
                                  GL_RENDERBUFFER, rb[i]);
    }
    REQUIRE(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);

    std3D_sceneTri_t tri[3] = {0};
    std3D_sceneFrame_t scene = {.frameValid=1, .tris=tri, .triCount=3};
    std3D_modernConfig_t cfg = {0};
    std3D_sceneMat4Identity(scene.camera.viewProjUnjittered);
    std3D_sceneMat4Identity(scene.camera.view);
    scene.camera.camPos[2] = 1;
    /* Red wall, half-transparent green glass and a blue POV object behind both. */
    tri[1].surfaceFlags = STD3D_SURF_FLAG_TRANSLUCENT;
    tri[2].surfaceFlags = STD3D_SURF_FLAG_POV_MODEL;
    for (int i=0; i<3; i++) {
        for (int k=0; k<3; k++) {
            std3D_sceneVertex_t *v = &tri[i].v[k];
            v->pos[0] = k==1 ? 3 : -1;
            v->pos[1] = k==2 ? 3 : -1;
            v->pos[2] = i==0 ? -0.5f : i==1 ? -0.75f : 0.5f;
            memcpy(v->prevPos, v->pos, sizeof(v->pos));
            if (i==1) v->prevPos[0] -= 0.5f;
            v->normal[2] = 1;
            v->colorRGBA[i] = 1;
            v->colorRGBA[3] = i==1 ? 0.5f : 1;
        }
    }
    REQUIRE(glModernPbr_RenderScene(&scene, &cfg, &draw));
    checkPixel("POV after transparent world", 0, 0, 0, 1);
    scene.triCount = 2;
    REQUIRE(glModernPbr_RenderScene(&scene, &cfg, &draw));
    checkPixel("half-transparent glass", 0, 0.5f, 0.5f, 0);
    checkPixel("motion through glass", 4, 0.125f, 0, 0);
    for (int k=0; k<3; k++) tri[1].v[k].emissiveRGB[1] = 1;
    REQUIRE(glModernPbr_RenderScene(&scene, &cfg, &draw));
    checkPixel("emissive glass", 1, 0, 0.5f, 0);
    draw.colorFade = 0;
    REQUIRE(glModernPbr_RenderScene(&scene, &cfg, &draw));
    checkPixel("blackout suppresses bloom", 1, 0, 0, 0);

    /* A JkGfxMod picture with an albedo factor of all zeros only glows. The
     * blank frame of a muzzle flash shows nothing at all, and the glow of an
     * explosion is added to the wall, whichever way the face is cut out. */
    draw.colorFade = 1;
    for (int k=0; k<3; k++) tri[1].v[k].emissiveRGB[1] = 0;
    static const unsigned char black[] = {0,0,0,255}, white[] = {255,255,255,255};
    GLuint only[2];
    glGenTextures(2, only);
    for (int i=0; i<2; i++) {
        glBindTexture(GL_TEXTURE_2D, only[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, i ? white : black);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    }
    std3D_sceneMaterial_t wall = {.albedoFactor={1,1,1,1}, .roughnessFactor=1};
    std3D_sceneMaterial_t blank = {.albedoTexId=only[0], .roughnessFactor=1, .matName="blank"};
    std3D_sceneMaterial_t flash = {.albedoTexId=only[0], .emissiveTexId=only[1], .emissiveFactor={0,0,1},
                                   .roughnessFactor=1, .matName="flash"};
    std3D_sceneFrame_t made;
    std3D_sceneInit(&made);
    std3D_sceneBeginFrame(&made, 0);
    tri[0].matId = std3D_sceneRegisterMaterial(&made, &wall);
    const uint32_t blankId = std3D_sceneRegisterMaterial(&made, &blank);
    const uint32_t flashId = std3D_sceneRegisterMaterial(&made, &flash);
    scene.materials = made.materials;
    scene.materialCount = made.materialCount;
    const uint32_t cuts[] = {STD3D_SURF_FLAG_TRANSLUCENT, STD3D_SURF_FLAG_ALPHA_TEST, 0};
    for (int i=0; i<3; i++) {
        tri[1].surfaceFlags = cuts[i];
        for (int k=0; k<3; k++) tri[1].v[k].colorRGBA[3] = i==0 ? 0.5f : 1;
        tri[1].matId = blankId;
        REQUIRE(glModernPbr_RenderScene(&scene, &cfg, &draw));
        checkPixel("blank picture", 0, 1, 0, 0);
        checkPixel("blank picture's glow", 1, 0, 0, 0);
        tri[1].matId = flashId;
        REQUIRE(glModernPbr_RenderScene(&scene, &cfg, &draw));
        checkPixel("glow over the wall", 0, 1, 0, i==0 ? 0.425f : 0.85f);
        scene.fogEnabled = scene.fogMode = 1; scene.fogEnd = 0.001f;
        scene.fogMaxOpacity = 1; scene.fogColorRGB[1] = 1;
        tri[1].matId = blankId;
        REQUIRE(glModernPbr_RenderScene(&scene, &cfg, &draw));
        checkPixel("blank picture in fog", 0, 0, 1, 0);
        scene.fogEnabled = scene.fogMode = 0;
    }
    /* The reported first-person flash is in the POV bucket. Exercise the
     * real lit path as well as unlit compositing, and verify that screen tint
     * is applied once to the background rather than twice on the empty card. */
    for (int lit = 0; lit < 2; ++lit) {
        cfg.gpuLighting = lit;
        cfg.pbrMaterials = lit;
        draw.colorAdd[1] = 0.25f;
        scene.triCount = 1;
        REQUIRE(glModernPbr_RenderScene(&scene, &cfg, &draw));
        float background[4];
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        glReadPixels(8, 8, 1, 1, GL_RGBA, GL_FLOAT, background);
        REQUIRE(glGetError() == GL_NO_ERROR && background[1] > 0.01f);
        scene.triCount = 2;
        tri[1].surfaceFlags = STD3D_SURF_FLAG_POV_MODEL | STD3D_SURF_FLAG_ALPHA_TEST;
        tri[1].matId = blankId;
        REQUIRE(glModernPbr_RenderScene(&scene, &cfg, &draw));
        checkPixel("empty first-person picture with tint", 0, background[0], background[1], background[2]);
        tri[1].matId = flashId;
        REQUIRE(glModernPbr_RenderScene(&scene, &cfg, &draw));
        checkPixel("first-person glow with tint", 0, background[0], background[1], background[2] + 0.85f);
        checkPixel("first-person emissive glow", 1, 0, 0, 1);
    }
    draw.colorAdd[1] = 0;
    cfg.pbrMaterials = cfg.gpuLighting = 0;
    std3D_sceneShutdown(&made);
    glDeleteTextures(2, only);
    memset(&scene.fogColorRGB, 0, sizeof scene.fogColorRGB);
    scene.fogEnd = scene.fogMaxOpacity = 0;
    scene.materials = NULL;
    scene.materialCount = 0;
    tri[0].matId = tri[1].matId = 0;

    /* Two coincident light sources, with an occluder between them and the
     * receiver. Only the green source casts shadows, independent of order. */
    draw.colorFade = 1;
    cfg.gpuLighting = 1;
    cfg.shadows = STD3D_SHADOWS_PCF;
    scene.camera.camForward[2] = -1;
    tri[1] = tri[2];
    tri[1].surfaceFlags = 0;
    std3D_sceneLight_t lights[2] = {
        {.posA={0,0,1}, .colorRGB={1,0,0}, .intensity=2, .radius=4},
        {.posA={0,0,1}, .colorRGB={0,1,0}, .intensity=2, .radius=4, .castShadows=1}
    };
    scene.lights = lights;
    scene.lightCount = 2;
    REQUIRE(glModernPbr_RenderScene(&scene, &cfg, &draw));
    float p[4];
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glReadPixels(8, 8, 1, 1, GL_RGBA, GL_FLOAT, p);
    std3D_sceneLight_t swap = lights[0];
    lights[0] = lights[1];
    lights[1] = swap;
    REQUIRE(glModernPbr_RenderScene(&scene, &cfg, &draw));
    checkPixel("shadow follows its light", 0, p[0], p[1], p[2]);
    REQUIRE(p[0] > 1.0f && p[1] < 0.001f);

    /* A sky's coordinates are homogeneous with their divisor in red. The edge
     * of its white half lies in column 12, and without the division in column
     * 3. The lamps next to it change nothing, and the level's fog has a share
     * of its own there. */
    static const unsigned char halves[] = {0,0,0,255, 255,255,255,255};
    std3D_sceneMaterial_t sky = {.albedoFactor={1,1,1,1}, .roughnessFactor=1};
    glGenTextures(1, &sky.albedoTexId);
    glBindTexture(GL_TEXTURE_2D, sky.albedoTexId);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 2, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, halves);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    scene.materials = &sky;
    scene.materialCount = scene.triCount = 1;
    tri[0].surfaceFlags = STD3D_SURF_FLAG_SKY;
    for (int k=0; k<3; k++) {
        std3D_sceneVertex_t *v = &tri[0].v[k];
        const float q = 2 + v->pos[0];
        v->uv[0] = 0.5f * q + 0.2f * (v->pos[0] - 0.5f);
        v->uv[1] = 0;
        v->colorRGBA[0] = q;
        v->colorRGBA[1] = v->colorRGBA[2] = 1;
    }
    REQUIRE(glModernPbr_RenderScene(&scene, &cfg, &draw));
    checkPixel("sky before the edge", 0, 0, 0, 0);
    for (int k=0; k<3; k++) tri[0].v[k].uv[0] += 0.3f * tri[0].v[k].colorRGBA[0];
    REQUIRE(glModernPbr_RenderScene(&scene, &cfg, &draw));
    checkPixel("sky after it", 0, 1, 1, 1);
    glReadBuffer(GL_COLOR_ATTACHMENT2);
    glReadPixels(8, 8, 1, 1, GL_RGBA, GL_FLOAT, p);
    REQUIRE(p[2] > 25000 && p[2] < 65000); /* no distance for GTAO, SSR and SSGI */
    scene.fogEnabled = scene.fogMode = 1;
    scene.fogEnd = 0.001f;
    scene.fogMaxOpacity = 1;
    REQUIRE(glModernPbr_RenderScene(&scene, &cfg, &draw));
    checkPixel("sky without fog", 0, 1, 1, 1);
    scene.fogSky = 0.25f;
    REQUIRE(glModernPbr_RenderScene(&scene, &cfg, &draw));
    checkPixel("sky with a quarter of fog", 0, 0.75f, 0.75f, 0.75f);
    glDeleteTextures(1, &sky.albedoTexId);

    /* Draw a single changed pixel. Consecutive TAA frames should blend it,
     * while a frame skipped during a backend switch must start clean. */
    GLuint vao, tex[2];
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glGenTextures(2, tex);
    unsigned char data[16 * 16 * 4];
    for (int i=0; i<2; i++) {
        memset(data, i==0 ? 255 : 0, sizeof data);
        glBindTexture(GL_TEXTURE_2D, tex[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
    glModern_PostPassInput_t post = {.windowFbo=draw.targetFbo, .sceneW=16, .sceneH=16,
        .windowW=16, .windowH=16, .texColor=tex[0], .texVelocity=tex[1], .texPosDepth=tex[1],
        .texBlank=tex[1], .gamma=1, .frameIndex=1};
    post.progTexFbo = glModern_LoadProgramVertFrag("shaders/texfbo_v.glsl", "shaders/texfbo_f.glsl");
    REQUIRE(post.progTexFbo);
    const int prior = loadedFragments;
    glGenBuffers(1, &post.vboQuad);
    glGenBuffers(1, &post.iboQuad);
    // Added: GPU lighting alone needs the existing composite program.
    // Enabling TAA later should request exactly one new post stage.
    REQUIRE(glModern_ExecutePostPipeline(&post, &cfg));
    REQUIRE(loadedFragments == prior);
    cfg.aaMode = STD3D_AA_TAA;
    REQUIRE(glModern_ExecutePostPipeline(&post, &cfg));
    checkPixel("TAA first frame", 0, 1, 1, 1);
    glBindTexture(GL_TEXTURE_2D, tex[0]);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 8, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, data);
    post.frameIndex = 2;
    REQUIRE(glModern_ExecutePostPipeline(&post, &cfg));
    /* History 0.88 / (1 + luma=1), current 0.12 / (1 + luma=0). */
    checkPixel("TAA consecutive frame", 0, 0.44f/0.56f, 0.44f/0.56f, 0.44f/0.56f);
    post.frameIndex = 4;
    REQUIRE(glModern_ExecutePostPipeline(&post, &cfg));
    checkPixel("TAA interrupted frame", 0, 0, 0, 0);

    REQUIRE(loadedFragments == prior + 1);
    REQUIRE(glModern_VerifyPostShaders() && loadedFragments == prior + 9);
    REQUIRE(glModern_VerifyPostShaders() && loadedFragments == prior + 9);

    glDeleteTextures(2, tex);
    glDeleteProgram(post.progTexFbo);
    glDeleteBuffers(1, &post.vboQuad);
    glDeleteBuffers(1, &post.iboQuad);
    glDeleteVertexArrays(1, &vao);
    glModernPbr_Shutdown();
    glModern_Shutdown();
    glModern_Init();
    REQUIRE(glModern_VerifyPostShaders() && loadedFragments == prior + 18);
    glModern_Shutdown();
    glDeleteRenderbuffers(6, rb);
    glDeleteFramebuffers(1, &draw.targetFbo);
    REQUIRE(glGetError() == GL_NO_ERROR);
    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, ctx);
    eglTerminate(display);
    return failures ? 1 : 0;
}
