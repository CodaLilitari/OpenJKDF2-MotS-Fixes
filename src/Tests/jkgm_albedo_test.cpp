// Isolated host test. Use the real metadata parser, PNG reader, GL upload and
// purge functions with path lookup and a single reusable texture slot.
#define GL_GLEXT_PROTOTYPES
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <png.h>
#include <nlohmann/json.hpp>
#include <array>
#include <cassert>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <unordered_map>
#include "Platform/GL/jkgm_cache_lookup.hpp"
#include "Platform/GL/jkgm_texture_upload.hpp"
namespace fs = std::filesystem;
#define _memcpy std::memcpy
#define _memset std::memset
#define stdPlatform_Printf printf

struct jkgm_cache_entry_t;
void jkgm_free_cache_entry(jkgm_cache_entry_t*);
struct rdDDrawSurface {
    jkgm_cache_entry_t* cache_entry;
    GLuint texture_id, emissive_texture_id, displacement_texture_id;
    void *albedo_data, *emissive_data, *displacement_data, *pDataDepthConverted;
    float albedo_factor[4], emissive_factor[3], displacement_factor;
    int texture_loaded, skip_jkgm, is_16bit;
};
struct tVBuffer { struct { struct { int is16bit; } format; } format; };
struct rdMaterial { const char *mat_full_fpath; };
struct rdTexture { int has_jkgm_override; };
constexpr int JKGM_PENDING_PALETTE = 2, STD3D_MAX_TEXTURES = 1;
static int Main_bHeadless, jkPlayer_bEnableJkgm = 1, jkPlayer_enableTextureFilter;
static int Window_bRenderProbe = 1;
static GLuint worldpal_texture, std3D_aLoadedTextures[1];
static rdDDrawSurface* std3D_aLoadedSurfaces[1];
static size_t std3D_loadedTexturesAmt;
static int std3D_IsReady() { return 1; }
static int std3D_GetSceneColormap() { return 1; }
static size_t std3D_GetTextureCacheSlot() { return std3D_aLoadedSurfaces[0] ? 1 : 0; }
static std::string jkgm_get_tex_hash(tVBuffer*, rdDDrawSurface*, rdMaterial*, int) { return {}; }
#include "production.inc"

using Pixel = std::array<GLubyte, 4>;
static Pixel readback(GLuint id) {
    assert(glIsTexture(id));
    glBindTexture(GL_TEXTURE_2D, id);
    GLint w, h, filter;
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &w);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &h);
    glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &filter);
    assert(w == 1 && h == 1);
    assert(filter == (jkPlayer_enableTextureFilter ? GL_LINEAR : GL_NEAREST));
    Pixel rgba{};
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    assert(glGetError() == GL_NO_ERROR);
    return rgba;
}

static void test(int cel, bool trueColor) {
    rdDDrawSurface tex{};
    rdTexture owner{};
    tVBuffer buffer{};
    buffer.format.format.is16bit = trueColor;
    rdMaterial material{"lamp.mat"};
    const bool valid = cel < 4 || cel == 8;
    bool loaded = jkgm_std3D_AddToTextureCache(&buffer, &tex, 1, 0, &material, &owner, cel);
    assert(loaded == valid && tex.texture_loaded == valid && owner.has_jkgm_override == valid);
    assert(glGetError() == GL_NO_ERROR);
    if (!valid) {
        assert(!tex.texture_id && !tex.emissive_texture_id && !std3D_aLoadedSurfaces[0]);
        return;
    }
    assert(std3D_aLoadedSurfaces[0] == &tex && std3D_loadedTexturesAmt == 1);
    const auto image = tex.texture_id, glow = tex.emissive_texture_id;
    const Pixel white{255,255,255,255}, light{19,63,127,255};
    assert(readback(image) == white);
    assert((tex.albedo_data != nullptr) == (cel == 1 || cel == 8));
    const float factor[] = {0.125f, 0.25f, 0.5f, 0.75f};
    for (int i = 0; i < 4; ++i)
        assert(tex.albedo_factor[i] == (cel < 3 ? factor[i] : 1.f));
    if (cel == 0 || cel == 1) {
        assert(tex.emissive_factor[0] == 1.5f && tex.emissive_factor[1] == 1.f &&
               tex.emissive_factor[2] == 0.5f);
    }
    if (cel == 0 || cel == 1 || cel == 3) assert(readback(glow) == light);
    else assert(!glow);
    std3D_PurgeTextureEntry(0);
    assert(!tex.texture_loaded && !std3D_aLoadedSurfaces[0] && !std3D_aLoadedTextures[0]);
    assert(!glIsTexture(image) && !glIsTexture(glow));
    assert(glGetError() == GL_NO_ERROR);
}

int main() {
    EGLDisplay display = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, nullptr, nullptr);
    assert(display != EGL_NO_DISPLAY && eglInitialize(display, nullptr, nullptr));
    assert(eglBindAPI(EGL_OPENGL_API));
    const EGLint attrs[] = { EGL_SURFACE_TYPE,EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE,EGL_OPENGL_BIT, EGL_NONE };
    EGLConfig config{};
    EGLint count = 0;
    assert(eglChooseConfig(display,attrs,&config,1,&count) && count == 1);
    const EGLint size[] = { EGL_WIDTH,1, EGL_HEIGHT,1, EGL_NONE };
    auto surface = eglCreatePbufferSurface(display,config,size);
    auto context = eglCreateContext(display,config,EGL_NO_CONTEXT,nullptr);
    assert(eglMakeCurrent(display,surface,surface,context));
    std::cout << "Renderer " << glGetString(GL_RENDERER) << std::endl;
    for (int round = 0; round < 2; ++round) {
        for (int filter : {0,1}) {
            jkPlayer_enableTextureFilter = filter;
            for (bool trueColor : {false, true})
                for (int i = 0; i <= 8; ++i) test(i, trueColor);
        }
        jkgm_startup();
        assert(jkgm_cache.empty() && jkgm_cache_hash.empty());
    }
    eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
    eglDestroyContext(display,context);
    eglDestroySurface(display,surface);
    eglTerminate(display);
    std::cout << "PASS 72 albedo cases including purge, reload and both filters\n";
}
