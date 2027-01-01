#include "jkgm.h"

#include "SDL2_helper.h"

#include <iostream>
#include <fstream>
#include <vector>
#include <cstring>
#include <stdlib.h>
#ifndef _WIN32
#include <unistd.h>
#endif
#include <nlohmann/json.hpp>
#include <filesystem>
#include <unordered_map>
#include "Platform/GL/jkgm_cache_lookup.hpp"
#include "General/md5.h"
#include "Engine/rdMaterial.h"
#include "Platform/std3D.h"
#include "stdPlatform.h"
#include "jk.h"

namespace fs = std::filesystem;

extern "C" {

void* jkgm_alloc_aligned(size_t amt)
{
    void *buffer = NULL;

#ifdef PLAT_MACOS
    int pagesize = getpagesize();

    if (posix_memalign((void **)&buffer, pagesize, amt) != 0) {
        return NULL;
    }
#elif defined(WIN64_MINGW)
    buffer = _aligned_malloc(amt, 0x1000);
#else
    buffer = malloc(amt);
#endif
    return buffer;
}

void jkgm_aligned_free(void* p)
{
    if (!p) return;

#ifdef PLAT_MACOS
    free(p);
#elif defined(WIN64_MINGW)
    _aligned_free(p);
#else
    free(p);
#endif
}

}

#ifdef SDL2_RENDER
#if defined(TARGET_CAN_JKGM)

#include "Platform/GL/jkgm_atlas.h"
#include "Platform/GL/jkgm_texture_upload.hpp"
#ifndef OPENJKDF2_GL_HOST_TEST
#include "Platform/std3D_modern.h"
#include "Platform/GL/gl_modern_post.h"
#endif

extern "C" {

#include <png.h>

extern rdDDrawSurface* std3D_aLoadedSurfaces[STD3D_MAX_TEXTURES];
extern GLuint std3D_aLoadedTextures[STD3D_MAX_TEXTURES];
extern size_t std3D_loadedTexturesAmt;
extern int jkPlayer_enableTextureFilter;
extern int jkPlayer_bEnableJkgm;
extern int jkPlayer_bEnableTexturePrecache;
extern int Main_bHeadless;
extern int Window_bRenderProbe;
extern int jkGuiBuildMulti_bRendering;
extern GLuint worldpal_texture;

int compare_hashstr(uint8_t *p, const char* str){
    char tmp[34];
    for(unsigned int i = 0; i < 16; ++i){
        snprintf(&tmp[i*2], 3, "%02x", p[i]);
    }
    tmp[32] = 0;

    return !strcmp(str, tmp);
}

void print_hash(uint8_t *p){
    for(unsigned int i = 0; i < 16; ++i){
        stdPlatform_Printf("%02x", p[i]);
    }
    stdPlatform_Printf("\n");
}

bool loadPngImage(const char *name, int* outWidth, int* outHeight, int* outHasAlpha, GLubyte **outData, int flip_bgr) {
    png_structp png_ptr = NULL;
    png_infop info_ptr = NULL;
    unsigned int sig_read = 0;
    int color_type = 0, interlace_type = 0;
    FILE *fp = NULL;
 
    if ((fp = fopen(name, "rb")) == NULL)
        return false;
 
    /* Create and initialize the png_struct
     * with the desired error handler
     * functions.  If you want to use the
     * default stderr and longjump method,
     * you can supply NULL for the last
     * three parameters.  We also supply the
     * the compiler header file version, so
     * that we know if the application
     * was compiled with a compatible version
     * of the library.  REQUIRED
     */
    png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING,
                                     NULL, NULL, NULL);
 
    if (png_ptr == NULL) {
        fclose(fp);
        return false;
    }
 
    /* Allocate/initialize the memory
     * for image information.  REQUIRED. */
    info_ptr = png_create_info_struct(png_ptr);
    if (info_ptr == NULL) {
        stdPlatform_Printf("Failed in png_create_info_struct\n");
        fclose(fp);
        png_destroy_read_struct(&png_ptr, NULL, NULL);
        return false;
    }
 
    /* Set error handling if you are
     * using the setjmp/longjmp method
     * (this is the normal method of
     * doing aThings with libpng).
     * REQUIRED unless you  set up
     * your own error handlers in
     * the png_create_read_struct()
     * earlier.
     */
    if (setjmp(png_jmpbuf(png_ptr))) {
        stdPlatform_Printf("Failed to read `%s`\n", name);
        /* Free all of the memory associated
         * with the png_ptr and info_ptr */
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        fclose(fp);
        /* If we get here, we had a
         * problem reading the file */
        return false;
    }
 
    /* Set up the output control if
     * you are using standard C streams */
    png_init_io(png_ptr, fp);
    //printf("png_init_io\n");
 
    /* If we have already
     * read some of the signature */
    png_set_sig_bytes(png_ptr, sig_read);
    //printf("png_set_sig_bytes\n");
 
    /*
     * If you have enough memory to read
     * in the entire image at once, and
     * you need to specify only
     * transforms that can be controlled
     * with one of the PNG_TRANSFORM_*
     * bits (this presently excludes
     * dithering, filling, setting
     * background, and doing gamma
     * adjustment), then you can read the
     * entire image (including pixels)
     * into the info structure with this
     * call
     *
     * PNG_TRANSFORM_STRIP_16 |
     * PNG_TRANSFORM_PACKING  forces 8 bit
     * PNG_TRANSFORM_EXPAND forces to
     *  expand a palette into RGB
     */
    // Altered: both the GL uploads and atlas conversion consume RGB or RGBA.
    png_read_png(png_ptr, info_ptr, PNG_TRANSFORM_STRIP_16 | PNG_TRANSFORM_PACKING |
                 PNG_TRANSFORM_EXPAND | PNG_TRANSFORM_GRAY_TO_RGB |
                 (flip_bgr ? PNG_TRANSFORM_BGR : 0), NULL);
    //printf("png_read_png\n");

    png_uint_32 width = 0, height = 0;
    int bit_depth = 0;
    png_get_IHDR(png_ptr, info_ptr, &width, &height, &bit_depth, &color_type,
                 &interlace_type, NULL, NULL);
    //printf("png_get_IHDR\n");
    *outWidth = width;
    *outHeight = height;
    //printf("PNG color type %x %x\n", color_type, PNG_COLOR_MASK_ALPHA);
    *outHasAlpha = !!(color_type & PNG_COLOR_MASK_ALPHA);
 
    size_t row_bytes = png_get_rowbytes(png_ptr, info_ptr);
    *outData = (unsigned char*) jkgm_alloc_aligned(row_bytes * height);
    // Added: PNG menu background support
    if (!*outData) {
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        fclose(fp);
        return false;
    }
    //intptr_t orig_ptr = (intptr_t)*outData;
    _memset(*outData, 0, row_bytes * height);
    //*outData = (GLubyte*)(((intptr_t)(*outData)) & ~0x1F); // TODO ehhh
    //intptr_t align_ptr = (intptr_t)*outData;
    //printf("png_get_rowbytes\n");

#if 0
    std::vector<std::uint8_t*> aRowPtrs(height);
    std::uint8_t* BuffPos = reinterpret_cast<std::uint8_t*>(*outData);

    for (size_t i = 0; i < height; ++i)
    {
        aRowPtrs[i] = *outData+(row_bytes * (height-1-i));
    }

    png_read_image(png_ptr, aRowPtrs.data());
    png_read_end(png_ptr, info_ptr);
#endif

#if 1
    png_bytepp row_pointers = png_get_rows(png_ptr, info_ptr);
    //printf("png_get_rows\n");
 
    for (int i = 0; i < height; i++) {
        // note that png is ordered top to
        // bottom, but OpenGL expect it bottom to top
        // so the order or swapped
        _memcpy(*outData+(row_bytes * i), row_pointers[i], row_bytes);
    }
#endif

#if 0
    for (int i = height/2; i < height; i++) {
        uint32_t* rowout = (uint32_t*)(*outData+(row_bytes * i));
        for (int j = 0; j < row_bytes/4; j++) {
            *rowout = (i&1) ? 0x00FF0088 : 0xFF008800;
            rowout++;
        }
    }
#endif

    /* Clean up after the read,
     * and free any memory allocated */
    png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
    //printf("png_destroy_read_struct\n");
 
    /* Close the file */
    fclose(fp);

#if 0
    if (!*outHasAlpha)
    {
        GLubyte* outDataConv = (unsigned char*) jkgm_alloc_aligned(width * height * 4);
        _memset(outDataConv, 0, row_bytes * height);
        for (int i = 0; i < height; i++) {
            for (int j = 0; j < row_bytes/3; j++) {
                void* ptr = *outData+(row_bytes * i)+(j*3);
                void* ptrOut = outDataConv+(row_bytes * i)+(j*4);
                uint32_t* pDatIn = (uint32_t*)ptr;
                uint32_t* pDatOut = (uint32_t*)ptrOut;
                uint32_t val = *pDatIn & 0xFFFFFF;


                if (val) {
                    val |= 0xFF000000;
                }
                val &= ~0xFF000000;

                *pDatOut = val;
            }
        }

        jkgm_aligned_free(*outData);
        *outData = outDataConv;
        *outHasAlpha = 1;
    }
    else 
    {
        for (int i = 0; i < height; i++) {
            for (int j = 0; j < row_bytes/4; j++) {
                void* ptr = *outData+(row_bytes * i)+(j*4);
                void* ptrOut = *outData+(row_bytes * i)+(j*4);
                uint32_t* pDatIn = (uint32_t*)ptr;
                uint32_t* pDatOut = (uint32_t*)ptrOut;
                uint32_t val = *pDatIn;


                if (!(val & 0xFFFFFF)) {
                    val &= ~0xFF000000;
                }
                val &= ~0xFF000000;

                *pDatOut = val;
            }
        }
    }
#endif

    //memset(*outData, 0xFF, row_bytes * height);
 
    /* That's it */
    return true;
}

// Added: PNG menu background support
bool jkgm_loadPngImage(
    const char* name,
    int* outWidth,
    int* outHeight,
    int* outHasAlpha,
    unsigned char** outData,
    int flip_bgr
)
{
    return loadPngImage(
        name,
        outWidth,
        outHeight,
        outHasAlpha,
        outData,
        flip_bgr
    );
}

} // extern "C"

static std::vector<uint8_t> hex_to_bytes(const std::string& hex) {
  std::vector<uint8_t> bytes;

  for (unsigned int i = 0; i < hex.length(); i += 2) {
    std::string byteString = hex.substr(i, 2);
    uint8_t byte = (uint8_t) strtol(byteString.c_str(), NULL, 16);
    bytes.push_back(byte);
  }

  return bytes;
}

typedef struct jkgm_cache_entry_t
{
    std::string albedo_tex;
    bool constant_albedo = false;
    std::string emissive_tex;
    std::string displacement_tex;
    std::string normal_tex;
    std::string roughness_tex;
    std::string metallic_tex;
    float emissive_factor[3];
    float albedo_factor[4];
    float displacement_factor;
    float roughness_factor = 0.72f;
    float metallic_factor = 0.0f;
    bool has_pbr_factors = false;

    void* albedo_data;
    void* emissive_data;
    void* displacement_data;
    void* normal_data = NULL;
    void* roughness_data = NULL;
    void* metallic_data = NULL;

    int albedo_width;
    int albedo_height;
    int albedo_hasAlpha;

    int emissive_width;
    int emissive_height;
    int emissive_hasAlpha;

    int displacement_width;
    int displacement_height;
    int displacement_hasAlpha;

    int normal_width = 0;
    int normal_height = 0;
    int normal_hasAlpha = 0;

    int roughness_width = 0;
    int roughness_height = 0;
    int roughness_hasAlpha = 0;

    int metallic_width = 0;
    int metallic_height = 0;
    int metallic_hasAlpha = 0;
} jkgm_cache_entry_t;

static std::unordered_map<std::string, jkgm_cache_entry_t> jkgm_cache;
static std::unordered_map<std::string, jkgm_cache_entry_t> jkgm_cache_hash;
static bool jkgm_cache_once = false;
static bool jkgm_fastpath_disable = false;

#ifndef OPENJKDF2_GL_HOST_TEST
static std::unordered_map<const void*, jkgm_pbr_material_t> jkgm_pbr_surface_map;
static std::unordered_map<uint32_t, jkgm_pbr_material_t>    jkgm_pbr_texid_map;
#endif

void jkgm_startup()
{
    jkgm_cache_once = false;
    jkgm_fastpath_disable = false;

    for (auto i : jkgm_cache) {
        jkgm_free_cache_entry(&i.second);
    }
    for (auto i : jkgm_cache_hash) {
        jkgm_free_cache_entry(&i.second);
    }

    jkgm_cache.clear();
    jkgm_cache_hash.clear();
#ifndef OPENJKDF2_GL_HOST_TEST
    jkgm_pbr_surface_map.clear();
    jkgm_pbr_texid_map.clear();
#endif
}

static std::string jkgm_hash_to_str(uint8_t *p) {
    char tmp[32+2];
    char* tmp_it = tmp;
    for(unsigned int i = 0; i < 16; ++i){
        snprintf(tmp_it, 3, "%02x", p[i]);
        tmp_it += 2;
    }
    *tmp_it = 0;
    return std::string(tmp);
}

const fs::path jkgm_materials_path{ "jkgm/materials/" };

void jkgm_populate_cache()
{
    if (jkgm_cache_once) return;

    if (!fs::exists(jkgm_materials_path)) {
        jkgm_fastpath_disable = true;
        return;
    }

    for (const auto& fs_entry : fs::directory_iterator(jkgm_materials_path)) {
        if (!fs_entry.is_directory()) {
            continue;
        }
        const auto dir_iter_str = fs_entry.path().filename().string();

        std::string base_path = "jkgm/materials/" + dir_iter_str + "/";
        std::string metadata_candidates[2] = {
            base_path + "metadata.json",
            base_path + "materials.json"
        };

        for (int metaIdx = 0; metaIdx < 2; ++metaIdx)
        {
            const std::string& metadata_path = metadata_candidates[metaIdx];
            if (!fs::exists(metadata_path))
                continue;

            try
            {
                std::ifstream i(metadata_path);
                nlohmann::json jkgm_metadata;
                i >> jkgm_metadata;
                if (!jkgm_metadata.contains("materials") || !jkgm_metadata["materials"].is_array())
                    continue;

                for (auto it : jkgm_metadata["materials"])
                {
                    jkgm_cache_entry_t entry;
                    entry.emissive_tex = "";
                    entry.albedo_tex = "";
                    entry.displacement_tex = "";
                    entry.normal_tex = "";
                    entry.roughness_tex = "";
                    entry.metallic_tex = "";
                    entry.roughness_factor = 0.72f;
                    entry.metallic_factor = 0.0f;
                    entry.has_pbr_factors = false;

                    //TODO safety/bounds checks
                    if (it["emissive_factor"].type() != nlohmann::json::value_t::null) {
                        auto json_emissive_factor = it["emissive_factor"];
                        entry.emissive_factor[0] = json_emissive_factor[0];
                        entry.emissive_factor[1] = json_emissive_factor[1];
                        entry.emissive_factor[2] = json_emissive_factor[2];
                    }
                    else
                    {
                        entry.emissive_factor[0] = 0.0f;
                        entry.emissive_factor[1] = 0.0f;
                        entry.emissive_factor[2] = 0.0f;
                    }

                    entry.emissive_tex = it.value("emissive_map", "");
                    if (entry.emissive_tex != "") {
                        entry.emissive_tex = base_path + entry.emissive_tex;
                    }

                    //TODO safety/bounds checks
                    if (it["albedo_factor"].type() != nlohmann::json::value_t::null) {
                        auto json_albedo_factor = it["albedo_factor"];
                        entry.albedo_factor[0] = json_albedo_factor[0];
                        entry.albedo_factor[1] = json_albedo_factor[1];
                        entry.albedo_factor[2] = json_albedo_factor[2];
                        entry.albedo_factor[3] = json_albedo_factor[3];
                    }
                    else
                    {
                        entry.albedo_factor[0] = 1.0f;
                        entry.albedo_factor[1] = 1.0f;
                        entry.albedo_factor[2] = 1.0f;
                        entry.albedo_factor[3] = 1.0f;
                    }

                    if (it["displacement_factor"].type() != nlohmann::json::value_t::null) {
                        auto json_displacement_factor = it["displacement_factor"];
                        entry.displacement_factor = json_displacement_factor;

                        entry.displacement_tex = it.value("displacement_map", "");
                        if (entry.displacement_tex != "") {
                            entry.displacement_tex = base_path + entry.displacement_tex;
                        }
                        //printf("%s %f\n", entry.displacement_tex.c_str(), entry.displacement_factor);
                    }
                    else
                    {
                        entry.displacement_factor = 0.0f;
                        entry.displacement_tex = "";
                    }

                    // Phase 2 Extended PBR material fields (normal, roughness, metallic)
                    if (it.contains("normal_map") && it["normal_map"].is_string()) {
                        std::string nm = it["normal_map"].get<std::string>();
                        if (!nm.empty())
                            entry.normal_tex = base_path + nm;
                    }
                    if (it.contains("roughness_map") && it["roughness_map"].is_string()) {
                        std::string rm = it["roughness_map"].get<std::string>();
                        if (!rm.empty())
                            entry.roughness_tex = base_path + rm;
                    }
                    if (it.contains("metallic_map") && it["metallic_map"].is_string()) {
                        std::string mm = it["metallic_map"].get<std::string>();
                        if (!mm.empty())
                            entry.metallic_tex = base_path + mm;
                    }
                    if (it.contains("roughness_factor") && it["roughness_factor"].is_number()) {
                        float rf = it["roughness_factor"].get<float>();
                        entry.roughness_factor = rf < 0.04f ? 0.04f : (rf > 1.0f ? 1.0f : rf);
                        entry.has_pbr_factors = true;
                    }
                    if (it.contains("metallic_factor") && it["metallic_factor"].is_number()) {
                        float mf = it["metallic_factor"].get<float>();
                        entry.metallic_factor = mf < 0.0f ? 0.0f : (mf > 1.0f ? 1.0f : mf);
                        entry.has_pbr_factors = true;
                    }

                    // JKNUP lights can specify a base color and an emissive map
                    // without an albedo image. A named image must still decode.
                    entry.constant_albedo = !it.contains("albedo_map") &&
                        (!it["albedo_factor"].is_null() || !entry.emissive_tex.empty());
                    entry.albedo_tex = it.value("albedo_map", "");
                    if (!entry.albedo_tex.empty())
                        entry.albedo_tex = base_path + entry.albedo_tex;

                    entry.albedo_data = NULL;
                    entry.emissive_data = NULL;
                    entry.displacement_data = NULL;
                    entry.normal_data = NULL;
                    entry.roughness_data = NULL;
                    entry.metallic_data = NULL;

                    entry.albedo_width = 0;
                    entry.albedo_height = 0;
                    entry.albedo_hasAlpha = 0;

                    entry.emissive_width = 0;
                    entry.emissive_height = 0;
                    entry.emissive_hasAlpha = 0;

                    entry.displacement_width = 0;
                    entry.displacement_height = 0;
                    entry.displacement_hasAlpha = 0;

                    entry.normal_width = 0;
                    entry.normal_height = 0;
                    entry.normal_hasAlpha = 0;

                    entry.roughness_width = 0;
                    entry.roughness_height = 0;
                    entry.roughness_hasAlpha = 0;

                    entry.metallic_width = 0;
                    entry.metallic_height = 0;
                    entry.metallic_hasAlpha = 0;

                    if (it.contains("replaces") && it["replaces"].is_array()) {
                        for (auto repl_it : it["replaces"]) {
                            int cel_idx = repl_it["cel"];
                            std::string name = repl_it["name"];

                            jkgm_cache[name + std::to_string(cel_idx)] = entry;
                        }
                    }

                    if (it.contains("replaces_signatures") && it["replaces_signatures"].is_array()) {
                        for (auto hash_it : it["replaces_signatures"]) {
                            // Match JkGfxMod's signature map: the first material that
                            // claims a texture signature remains authoritative.
                            jkgm_register_signature(
                                jkgm_cache_hash, hash_it.get<std::string>(), entry);
                        }
                    }
                }
            }
            catch(nlohmann::json::parse_error& e)
            {
                std::cout << "Parse error while reading metadata `" << metadata_path << "`:";
                std::cout << "message: " << e.what() << '\n'
                      << "exception id: " << e.id << '\n'
                      << "byte position of error: " << e.byte << std::endl;

                //found_replace = false;
            }
            catch(nlohmann::json::exception& e)
            {
                std::cout << "Exception while parsing metadata `" << metadata_path << "`:";
                std::cout << "message: " << e.what() << '\n'
                      << "exception id: " << e.id << '\n' << std::endl;

                //found_replace = false;
            }
        }
    }
    jkgm_cache_once = true;
}

std::string jkgm_get_tex_hash(tVBuffer *vbuf, rdDDrawSurface *texture, rdMaterial* material, int is_alpha_tex)
{
    if (!vbuf || !texture || !vbuf->sdlSurface || !vbuf->sdlSurface->pixels)
        return {};

    const SDL_Surface* surface = vbuf->sdlSurface;
    if (vbuf->format.width <= 0 || vbuf->format.height <= 0 ||
        vbuf->format.width > surface->w || vbuf->format.height > surface->h ||
        surface->pitch <= 0)
        return {};

    uint32_t width = vbuf->format.width, height = vbuf->format.height;
    const bool indexed = !vbuf->format.format.is16bit;
    const size_t rowBytes = (size_t)width * (indexed ? 1 : sizeof(uint16_t));
    if (rowBytes > (size_t)surface->pitch)
        return {};

    const rdColormap* scene = indexed ? std3D_GetSceneColormap() : nullptr;
    if (indexed && !scene)
        return {};

    MD5Context ctx;
    md5Init(&ctx);
    md5Update(&ctx, (uint8_t *)&width, sizeof(uint32_t));
    md5Update(&ctx, (uint8_t *)&height, sizeof(uint32_t));

    // MATs are tightly packed on disk. SDL may pad narrow rows in memory.
    for (uint32_t y = 0; y < height; ++y)
    {
        uint8_t* row = (uint8_t*)surface->pixels + (size_t)y * surface->pitch;
        if (!indexed) {
            md5Update(&ctx, row, rowBytes);
            continue;
        }

        const uint8_t* palette = (const uint8_t*)scene->colors;
        for (uint32_t x = 0; x < width; ++x)
        {
            uint8_t val = row[x];
            uint8_t b = palette[val*3];
            uint8_t g = palette[(val*3)+1];
            uint8_t r = palette[(val*3)+2];

            if (is_alpha_tex) {
                uint16_t rgb565 = (((b >> 3) & 0x1F)<<0) | (((g >> 2) & 0x3F)<<5) | (((r >> 3) & 0x1F) << (6+5));
                md5Update(&ctx, (uint8_t*)&rgb565, sizeof(rgb565));
            }
            else
            {
                uint16_t rgb1555 = (((b >> 3) & 0x1F)<<0) | (((g >> 3) & 0x1F)<<5) | (((r >> 3) & 0x1F) << (5+5)) | ((val == 0) ? 0 : 0x8000);
                md5Update(&ctx, (uint8_t*)&rgb1555, sizeof(rgb1555));
            }
        }
    }
    md5Finalize(&ctx);

    std::string hash = jkgm_hash_to_str(ctx.digest);
    return hash;
}

void jkgm_populate_shortcuts(tVBuffer *vbuf, rdDDrawSurface *texture, rdMaterial* material, int is_alpha_tex, int mipmap_level, int cel)
{
    if (Main_bHeadless) return;
    if (texture && texture->texture_loaded) return;

    // Also preload even if we have no jkgm stuff
    if ((!jkGuiBuildMulti_bRendering && jkPlayer_bEnableTexturePrecache) && jkgm_fastpath_disable && vbuf && texture) {
        // Causes some texture confusion when returning from jkGuiBuildMulti?
        //printf("PreInit %s %x %x %p %x\n", material->mat_fpath, texture->texture_id, texture->texture_loaded, vbuf, std3D_loadedTexturesAmt);
        std3D_AddToTextureCache(vbuf, texture, is_alpha_tex, 0);
        //printf("Init %s %x %x\n", material->mat_fpath, texture->texture_id, std3D_loadedTexturesAmt);
        return;
    }

    if (!vbuf || !texture || jkgm_fastpath_disable) return;

    jkgm_populate_cache();

    // As in shimstock22's OpenJKDF2 #547, indexed identities are only
    // meaningful at upload with the right CPU colormap. Never cache a miss
    // against the previous scene's GPU staging buffer.
    if (!vbuf->format.format.is16bit && jkPlayer_bEnableJkgm && !jkgm_fastpath_disable)
    {
        texture->cache_entry = nullptr;
        texture->skip_jkgm = 0;
        if (!jkGuiBuildMulti_bRendering && jkPlayer_bEnableTexturePrecache && std3D_GetSceneColormap()) {
            if (!jkgm_std3D_AddToTextureCache(vbuf, texture, is_alpha_tex, 0, material, &material->textures[cel], cel))
                std3D_AddToTextureCache(vbuf, texture, is_alpha_tex, 0);
        }
        return;
    }

    std::string hash = jkgm_get_tex_hash(vbuf, texture, material, is_alpha_tex);

    std::string full_fpath_str = std::string(material->mat_full_fpath);
    std::string cache_key = full_fpath_str + std::to_string(cel);

    //printf("%s %s %s\n", full_fpath_str.c_str(), cache_key.c_str(), hash.c_str());

    // Prefer the JkGfxMod-compatible signature match so JK and MotS textures
    // that share a filename can still select different replacements.  The old
    // operator[] assignment always selected the path map and silently created
    // an empty entry on signature-only matches.
    texture->cache_entry = jkgm_find_cache_entry(
        jkgm_cache, cache_key, jkgm_cache_hash, hash);
    texture->skip_jkgm = texture->cache_entry == NULL;

    // Also preload non-PNG textures
    if (texture->skip_jkgm) {
        if (!jkGuiBuildMulti_bRendering && jkPlayer_bEnableTexturePrecache) {
            // Causes some texture confusion when returning from jkGuiBuildMulti?
            //printf("PreInit %s %x %x %p%x \n", material->mat_fpath, texture->texture_id, texture->texture_loaded, vbuf, std3D_loadedTexturesAmt);
            std3D_AddToTextureCache(vbuf, texture, is_alpha_tex, 0);
            //printf("Init %s %x %x\n", material->mat_fpath, texture->texture_id, std3D_loadedTexturesAmt);
        }
        return;
    }

    rdTexture *pRdTexture = &material->textures[cel];
    //pRdTexture->has_jkgm_override = 1;

    //printf("Caching %s mipmap_level=%d, cel=%d\n", material->mat_full_fpath, mipmap_level, cel);

    if (!jkGuiBuildMulti_bRendering && jkPlayer_bEnableTexturePrecache) {
        //printf("PreInit %s %x %x %p %x\n", material->mat_fpath, texture->texture_id, texture->texture_loaded, vbuf, std3D_loadedTexturesAmt);
        if (!jkgm_std3D_AddToTextureCache(vbuf, texture, is_alpha_tex, 0, material, pRdTexture, cel)) {
            //printf("PreInit2 %s %x %x %p %x\n", material->mat_fpath, texture->texture_id, texture->texture_loaded, vbuf, std3D_loadedTexturesAmt);
            std3D_AddToTextureCache(vbuf, texture, is_alpha_tex, 0);
        }
        //printf("Init %s %x %x\n", material->mat_fpath, texture->texture_id, std3D_loadedTexturesAmt);
    }
}

int jkgm_std3D_AddToTextureCache(tVBuffer *vbuf, rdDDrawSurface *texture, int is_alpha_tex, int no_alpha, rdMaterial* material, rdTexture* pRdTexture, int cel)
{
    if (Main_bHeadless) return 0;
    if (!std3D_IsReady()) return 0;
    if (texture->texture_loaded) return 1;

    // A MAT cel can refer to a different texture record, or share one.
    // Update the record that owns this surface.

    //printf("Cache %s\n", material->mat_full_fpath);

    texture->emissive_texture_id = 0;
    texture->emissive_factor[0] = 0.0f;
    texture->emissive_factor[1] = 0.0f;
    texture->emissive_factor[2] = 0.0f;
    texture->albedo_factor[0] = 1.0f;
    texture->albedo_factor[1] = 1.0f;
    texture->albedo_factor[2] = 1.0f;
    texture->albedo_factor[3] = 1.0f;
    texture->emissive_data = NULL;
    texture->displacement_texture_id = 0;
    texture->displacement_factor = 0.0;
    texture->displacement_data = NULL;
    texture->albedo_data = NULL;

    // If the player disabled Jkgm, free any textures that were loaded
    if (!jkPlayer_bEnableJkgm && texture->cache_entry) {
        pRdTexture->has_jkgm_override = 0;

        jkgm_free_cache_entry(texture->cache_entry);
        return 0;
    }

    if (!vbuf || !jkPlayer_bEnableJkgm || jkgm_fastpath_disable)
        return 0;

    jkgm_populate_cache();
    if (jkgm_fastpath_disable)
        return 0;

    const std::string cache_key = std::string(material->mat_full_fpath) + std::to_string(cel);
    // Indexed identities depend on the active palette. Opaque surfaces
    // and reordered cels may also miss the initial true-color shortcut.
    const bool indexed = !vbuf->format.format.is16bit;
    if (indexed || (!texture->cache_entry && !texture->skip_jkgm))
    {
        jkgm_cache_entry_t* previous = texture->cache_entry;
        if (!indexed || std3D_GetSceneColormap()) {
            const std::string hash = jkgm_get_tex_hash(vbuf, texture, material, is_alpha_tex);
            texture->cache_entry = jkgm_find_cache_entry(
                jkgm_cache, cache_key, jkgm_cache_hash, hash);
            texture->skip_jkgm = texture->cache_entry == nullptr;
        } else {
            // Preserve path-only packs until the signature can take precedence.
            const auto path = jkgm_cache.find(cache_key);
            texture->cache_entry = path == jkgm_cache.end() ? nullptr : &path->second;
            texture->skip_jkgm = JKGM_PENDING_PALETTE;
        }
        if (previous && previous != texture->cache_entry)
            jkgm_free_cache_entry(previous);
    }
    if (!texture->cache_entry)
        return 0;

    const size_t slot = std3D_GetTextureCacheSlot();
    if (slot >= STD3D_MAX_TEXTURES)
        return 0;

    jkgm_cache_entry_t* entry = NULL;
    std::string albedo_tex = "";
    std::string emissive_tex = "";
    std::string displacement_tex = "";
    float emissive_factor[3] = {0.0f, 0.0f, 0.0f};
    float albedo_factor[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float displacement_factor = 0.0;
    bool found_replace = false;
    bool has_emissive = false;
    bool has_displacement = false;

    if (texture->cache_entry)
    {
        //printf("Path match!\n");
        entry = texture->cache_entry;
        albedo_tex = entry->albedo_tex;
        emissive_tex = entry->emissive_tex;
        emissive_factor[0] = entry->emissive_factor[0];
        emissive_factor[1] = entry->emissive_factor[1];
        emissive_factor[2] = entry->emissive_factor[2];
        albedo_factor[0] = entry->albedo_factor[0];
        albedo_factor[1] = entry->albedo_factor[1];
        albedo_factor[2] = entry->albedo_factor[2];
        albedo_factor[3] = entry->albedo_factor[3];
        has_emissive = (emissive_tex != "");
        displacement_tex = entry->displacement_tex;
        displacement_factor = entry->displacement_factor;
        has_displacement = (displacement_tex != "");
        found_replace = true;
    }

    if (found_replace) // saberpurple0.mat
    {
        // A broken emissive-only replacement must not turn into a white
        // surface. Decode before allocating the neutral GL texture.
        if (entry->constant_albedo && has_emissive && !entry->emissive_data) {
            GLubyte* pixels = nullptr;
            if (!loadPngImage(emissive_tex.c_str(), &entry->emissive_width,
                    &entry->emissive_height, &entry->emissive_hasAlpha, &pixels, 0)) {
#if !defined(TARGET_IOS) && !defined(TARGET_ANDROID) && !defined(ARCH_WASM)
                if (Window_bRenderProbe) {
                    const nlohmann::json receipt = {
                        {"status", "decode_failed"}, {"kind", "emissive"},
                        {"material", material->mat_full_fpath}, {"cel", cel}, {"path", emissive_tex}
                    };
                    printf("RENDERPROBE_JKGM_UPLOAD %s\n", receipt.dump().c_str());
                    fflush(stdout);
                }
#endif
                return 0;
            }
            entry->emissive_data = pixels;
        }

        GLuint image_texture;
        glGenTextures(1, &image_texture);
        glActiveTexture(GL_TEXTURE0);

        glBindTexture(GL_TEXTURE_2D, image_texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

        if (jkPlayer_enableTextureFilter)
        {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        }
        else
        {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        }

        texture->emissive_texture_id = 0;
        texture->displacement_texture_id = 0;
        texture->texture_id = 0;

        {
            const char* path = albedo_tex.c_str();

            GLubyte* data = (GLubyte*)entry->albedo_data;
#if !defined(TARGET_IOS) && !defined(TARGET_ANDROID) && !defined(ARCH_WASM)
            const bool albedoWasCached = data != NULL;
#endif

            // The shader already multiplies the sample by the full RGBA
            // factor. Keep the neutral texel out of the owned PNG cache.
            const GLubyte white[3] = {255, 255, 255};
            if (entry->constant_albedo) {
                entry->albedo_width = entry->albedo_height = 1;
                entry->albedo_hasAlpha = 0;
            }

            if (entry->constant_albedo || data ||
                (!albedo_tex.empty() && loadPngImage(path, &entry->albedo_width,
                    &entry->albedo_height, &entry->albedo_hasAlpha, &data, 0)))
            {
                //printf("Loaded %s %p\n", path, data);
                //glTexStorage2D(GL_TEXTURE_2D, 1, entry->albedo_hasAlpha ? GL_RGBA8 : GL_RGB8, width, height);
                //glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, entry->albedo_hasAlpha ? GL_RGBA : GL_RGB, GL_UNSIGNED_INT_8_8_8_8_REV, data);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
                jkgm_upload_texture_2d(entry->albedo_hasAlpha ? GL_RGBA8 : GL_RGB8,
                    entry->albedo_width, entry->albedo_height,
                    entry->constant_albedo ? GL_RGB : (entry->albedo_hasAlpha ? GL_BGRA : GL_BGR),
                    entry->constant_albedo ? white : data);
#ifndef OPENJKDF2_GL_HOST_TEST
                {
                    const std3D_modernConfig_t* mcfg = std3D_modernGetActiveConfig();
                    int useMips = (!entry->constant_albedo && mcfg && mcfg->anisotropy > 0);
                    if (useMips) {
                        glModern_ApplyTextureFiltering(GL_TEXTURE_2D, jkPlayer_enableTextureFilter || mcfg->anisotropy > 0, 1, mcfg->anisotropy);
                    }
                }
#endif
                //glGetTexImage(GL_TEXTURE_2D, 0, entry->albedo_hasAlpha ? GL_BGRA : GL_BGR, GL_UNSIGNED_BYTE, data);
                //printf("%x\n", *(uint32_t*)data);
                texture->texture_id = image_texture;
                texture->albedo_data = data;
                entry->albedo_data = data;
#if !defined(TARGET_IOS) && !defined(TARGET_ANDROID) && !defined(ARCH_WASM)
                // Probe receipts use desktop texture queries, outside the GLES3.0 API.
                if (Window_bRenderProbe) {
                    GLint gpuWidth = 0, gpuHeight = 0, gpuFormat = 0;
                    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &gpuWidth);
                    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &gpuHeight);
                    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &gpuFormat);
                    const bool allocated = gpuWidth > 0 && gpuHeight > 0
                        && gpuWidth == entry->albedo_width && gpuHeight == entry->albedo_height;
                    const nlohmann::json receipt = {
                        {"status", allocated ? "uploaded" : "storage_mismatch"}, {"kind", "albedo"},
                        {"material", material->mat_full_fpath}, {"cel", cel}, {"path", path},
                        {"texture_id", image_texture}, {"cpu_cached", albedoWasCached},
                        {"constant_albedo", entry->constant_albedo},
                        {"decoded_width", entry->albedo_width}, {"decoded_height", entry->albedo_height},
                        {"has_alpha", entry->albedo_hasAlpha != 0},
                        {"gpu_width", gpuWidth}, {"gpu_height", gpuHeight}, {"gpu_internal_format", gpuFormat}
                    };
                    printf("RENDERPROBE_JKGM_UPLOAD %s\n", receipt.dump().c_str());
                    fflush(stdout);
                }
#endif
            }
            else
            {
                if (Window_bRenderProbe) {
                    const nlohmann::json receipt = {
                        {"status", "decode_failed"}, {"kind", "albedo"},
                        {"material", material->mat_full_fpath}, {"cel", cel}, {"path", path}
                    };
                    printf("RENDERPROBE_JKGM_UPLOAD %s\n", receipt.dump().c_str());
                    fflush(stdout);
                }
                texture->albedo_data = NULL;
                entry->albedo_data = NULL;
                glDeleteTextures(1, &image_texture);
                if (data) {
                    free(data);
                }

                texture->emissive_texture_id = 0;
                texture->emissive_factor[0] = 0.0f;
                texture->emissive_factor[1] = 0.0f;
                texture->emissive_factor[2] = 0.0f;
                texture->albedo_factor[0] = 1.0f;
                texture->albedo_factor[1] = 1.0f;
                texture->albedo_factor[2] = 1.0f;
                texture->albedo_factor[3] = 1.0f;
                texture->emissive_data = NULL;
                texture->displacement_texture_id = 0;
                texture->displacement_factor = 0.0;
                texture->displacement_data = NULL;
                texture->albedo_data = NULL;

                return 0;
            }
        }

        if (has_emissive)
        {
            GLuint emiss_texture;
            glGenTextures(1, &emiss_texture);
            glBindTexture(GL_TEXTURE_2D, emiss_texture);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

            if (jkPlayer_enableTextureFilter)
            {
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            }
            else
            {
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            }

            const char* path = emissive_tex.c_str();

            GLubyte* data = (GLubyte*)entry->emissive_data;

            if (data) {
                //printf("Using precached %s\n", path);
            }

            if (data || loadPngImage(path, &entry->emissive_width, &entry->emissive_height, &entry->emissive_hasAlpha, &data, 0))
            {
                //printf("Loaded %s\n", path);
                //glTexStorage2D(GL_TEXTURE_2D, 1, entry->emissive_hasAlpha ? GL_RGBA8 : GL_RGB8, width, height);
                //glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, entry->emissive_hasAlpha ? GL_RGBA : GL_RGB, GL_UNSIGNED_INT_8_8_8_8_REV, data);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
                jkgm_upload_texture_2d(entry->emissive_hasAlpha ? GL_RGBA8 : GL_RGB8,
                    entry->emissive_width, entry->emissive_height,
                    entry->emissive_hasAlpha ? GL_RGBA : GL_RGB, data);
#ifndef OPENJKDF2_GL_HOST_TEST
                {
                    const std3D_modernConfig_t* mcfg = std3D_modernGetActiveConfig();
                    if (mcfg && mcfg->anisotropy > 0) {
                        glModern_ApplyTextureFiltering(GL_TEXTURE_2D, jkPlayer_enableTextureFilter || mcfg->anisotropy > 0, 1, mcfg->anisotropy);
                    }
                }
#endif
                //glGetTexImage(GL_TEXTURE_2D, 0, entry->emissive_hasAlpha ? GL_BGRA : GL_BGR, GL_UNSIGNED_BYTE, data);
                //printf("%x\n", *(uint32_t*)data);
                texture->emissive_texture_id = emiss_texture;
                texture->emissive_data = data;
                entry->emissive_data = data;
            }
            else
            {
                texture->emissive_data = NULL;
                entry->emissive_data = NULL;
                glDeleteTextures(1, &emiss_texture);
                if (data) {
                    free(data);
                }
            }
        }

        if (has_displacement)
        {
            //printf("%s\n", displacement_tex.c_str());
            GLuint displace_texture;
            glGenTextures(1, &displace_texture);
            glBindTexture(GL_TEXTURE_2D, displace_texture);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

            if (jkPlayer_enableTextureFilter)
            {
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            }
            else
            {
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            }

            const char* path = displacement_tex.c_str();

            GLubyte* data = (GLubyte*)entry->displacement_data;

            if (data) {
                //printf("Using precached %s\n", path);
            }

            if (data || loadPngImage(path, &entry->displacement_width, &entry->displacement_height, &entry->displacement_hasAlpha, &data, 0))
            {
                //printf("Loaded %s\n", path);
                //glTexStorage2D(GL_TEXTURE_2D, 1, entry->displacement_hasAlpha ? GL_RGBA8 : GL_RGB8, width, height);
                //glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, entry->displacement_hasAlpha ? GL_RGBA : GL_RGB, GL_UNSIGNED_INT_8_8_8_8_REV, data);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
                jkgm_upload_texture_2d(entry->displacement_hasAlpha ? GL_RGBA8 : GL_RGB8,
                    entry->displacement_width, entry->displacement_height,
                    entry->displacement_hasAlpha ? GL_RGBA : GL_RGB, data);
#ifndef OPENJKDF2_GL_HOST_TEST
                {
                    const std3D_modernConfig_t* mcfg = std3D_modernGetActiveConfig();
                    if (mcfg && mcfg->anisotropy > 0) {
                        glModern_ApplyTextureFiltering(GL_TEXTURE_2D, jkPlayer_enableTextureFilter || mcfg->anisotropy > 0, 1, mcfg->anisotropy);
                    }
                }
#endif
                //glGetTexImage(GL_TEXTURE_2D, 0, entry->displacement_hasAlpha ? GL_BGRA : GL_BGR, GL_UNSIGNED_BYTE, data);
                //printf("%x\n", *(uint32_t*)data);
                texture->displacement_texture_id = displace_texture;
                texture->displacement_data = data;
                entry->displacement_data = data;
            }
            else
            {
                texture->displacement_data = NULL;
                entry->displacement_data = NULL;
                glDeleteTextures(1, &displace_texture);
                if (data) {
                    free(data);
                }
            }
        }

        texture->emissive_factor[0] = emissive_factor[0];
        texture->emissive_factor[1] = emissive_factor[1];
        texture->emissive_factor[2] = emissive_factor[2];
        texture->albedo_factor[0] = albedo_factor[0];
        texture->albedo_factor[1] = albedo_factor[1];
        texture->albedo_factor[2] = albedo_factor[2];
        texture->albedo_factor[3] = albedo_factor[3];
        texture->displacement_factor = displacement_factor;

#ifndef OPENJKDF2_GL_HOST_TEST
        // Phase 2 Extended PBR Maps (normal, roughness, metallic) uploaded into side-table
        {
            const std3D_modernConfig_t* mcfg = std3D_modernGetActiveConfig();
            int aniso = mcfg ? mcfg->anisotropy : 0;
            int linear = jkPlayer_enableTextureFilter || (aniso > 0);
            jkgm_pbr_material_t pbr;
            memset(&pbr, 0, sizeof(pbr));
            pbr.roughness_factor = entry->roughness_factor;
            pbr.metallic_factor  = entry->metallic_factor;
            pbr.has_pbr_factors  = entry->has_pbr_factors ? 1 : 0;

            auto uploadPbrMap = [&](const std::string& mapPath, void*& cachedData,
                                    int& w, int& h, int& hasAlpha, uint32_t& outTexId, int& outHas) {
                if (mapPath.empty()) return;
                GLubyte* mapPixels = (GLubyte*)cachedData;
                if (!mapPixels && !loadPngImage(mapPath.c_str(), &w, &h, &hasAlpha, &mapPixels, 0))
                    return;
                cachedData = mapPixels;
                GLuint tid = 0;
                glGenTextures(1, &tid);
                glBindTexture(GL_TEXTURE_2D, tid);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
                jkgm_upload_texture_2d(hasAlpha ? GL_RGBA8 : GL_RGB8, w, h,
                                       hasAlpha ? GL_RGBA : GL_RGB, mapPixels);
                glModern_ApplyTextureFiltering(GL_TEXTURE_2D, linear, 1, aniso > 0 ? aniso : 4);
                outTexId = tid;
                outHas = 1;
            };

            uploadPbrMap(entry->normal_tex,    entry->normal_data,    entry->normal_width,    entry->normal_height,    entry->normal_hasAlpha,    pbr.normal_texture_id,    pbr.has_normal_map);
            uploadPbrMap(entry->roughness_tex, entry->roughness_data, entry->roughness_width, entry->roughness_height, entry->roughness_hasAlpha, pbr.roughness_texture_id, pbr.has_roughness_map);
            uploadPbrMap(entry->metallic_tex,  entry->metallic_data,  entry->metallic_width,  entry->metallic_height,  entry->metallic_hasAlpha,  pbr.metallic_texture_id,  pbr.has_metallic_map);

            if (pbr.has_normal_map || pbr.has_roughness_map || pbr.has_metallic_map || pbr.has_pbr_factors)
            {
                jkgm_pbr_surface_map[(const void*)texture] = pbr;
                if (image_texture)
                    jkgm_pbr_texid_map[(uint32_t)image_texture] = pbr;
            }
        }
#endif

        std3D_aLoadedSurfaces[slot] = texture;
        std3D_aLoadedTextures[slot] = image_texture;
        if (slot == std3D_loadedTexturesAmt) ++std3D_loadedTexturesAmt;

        texture->is_16bit = 1;
        texture->texture_loaded = 1;

        glBindTexture(GL_TEXTURE_2D, worldpal_texture);

        pRdTexture->has_jkgm_override = 1;
        return 1;
    }

    texture->skip_jkgm = 1;

    stdPlatform_Printf("Cache miss, %s\n", cache_key.c_str());

    return 0;
}

// Added: capture the same decoded PNGs that GL uploaded. The albedo
// upload uses BGR plus a shader swizzle, so both inputs here are RGB(A).
// Do not lend decode buffers to the scene: another surface can purge them.
int jkgm_make_scene_maps(const rdDDrawSurface* surface, jkgm_scene_map_t* albedo,
                         jkgm_scene_map_t* emission, size_t* remaining)
{
    if (!surface || !surface->texture_loaded || !surface->texture_id ||
        !surface->cache_entry || !albedo || !emission || !remaining)
        return 0;
    const jkgm_cache_entry_t* e = surface->cache_entry;
    const uint8_t white[3] = { 255, 255, 255 };
    if (!e->constant_albedo && (!e->albedo_data || e->albedo_data != surface->albedo_data))
        return 0;
    if (surface->emissive_texture_id &&
        (!e->emissive_data || e->emissive_data != surface->emissive_data))
        return 0;
    size_t available = *remaining;
    jkgm_scene_map_t color = {}, glow = {};
    if (!jkgm_scene_map_copy(&color, e->constant_albedo ? white : (const uint8_t*)e->albedo_data,
                             e->constant_albedo ? 1 : e->albedo_width,
                             e->constant_albedo ? 1 : e->albedo_height,
                             !e->constant_albedo && e->albedo_hasAlpha, &available))
        return 0;
    if (surface->emissive_texture_id &&
        !jkgm_scene_map_copy(&glow, (const uint8_t*)e->emissive_data, e->emissive_width,
                             e->emissive_height, e->emissive_hasAlpha, &available)) {
        free(color.rgba);
        return 0;
    }
    *albedo = color;
    *emission = glow;
    *remaining = available;
    return 1;
}

void jkgm_free_cache_entry(jkgm_cache_entry_t* entry)
{
    if (!entry) return;

    if (entry->albedo_data != NULL) {
        jkgm_aligned_free(entry->albedo_data);
        entry->albedo_data = NULL;
    }

    if (entry->emissive_data != NULL) {
        jkgm_aligned_free(entry->emissive_data);
        entry->emissive_data = NULL;
    }

    if (entry->displacement_data != NULL) {
        jkgm_aligned_free(entry->displacement_data);
        entry->displacement_data = NULL;
    }

    if (entry->normal_data != NULL) {
        jkgm_aligned_free(entry->normal_data);
        entry->normal_data = NULL;
    }

    if (entry->roughness_data != NULL) {
        jkgm_aligned_free(entry->roughness_data);
        entry->roughness_data = NULL;
    }

    if (entry->metallic_data != NULL) {
        jkgm_aligned_free(entry->metallic_data);
        entry->metallic_data = NULL;
    }

    entry->albedo_width = 0;
    entry->albedo_height = 0;
    entry->albedo_hasAlpha = 0;

    entry->emissive_width = 0;
    entry->emissive_height = 0;
    entry->emissive_hasAlpha = 0;

    entry->displacement_width = 0;
    entry->displacement_height = 0;
    entry->displacement_hasAlpha = 0;

    entry->normal_width = 0;
    entry->normal_height = 0;
    entry->normal_hasAlpha = 0;

    entry->roughness_width = 0;
    entry->roughness_height = 0;
    entry->roughness_hasAlpha = 0;

    entry->metallic_width = 0;
    entry->metallic_height = 0;
    entry->metallic_hasAlpha = 0;
}

#ifndef OPENJKDF2_GL_HOST_TEST
extern "C" {

int jkgm_get_pbr_material(const rdDDrawSurface* surface, jkgm_pbr_material_t* outPbr)
{
    if (!surface || !outPbr)
        return 0;
    auto it = jkgm_pbr_surface_map.find((const void*)surface);
    if (it == jkgm_pbr_surface_map.end())
        return 0;
    *outPbr = it->second;
    return 1;
}

int jkgm_get_pbr_material_by_texid(uint32_t textureId, jkgm_pbr_material_t* outPbr)
{
    if (!textureId || !outPbr)
        return 0;
    auto it = jkgm_pbr_texid_map.find(textureId);
    if (it == jkgm_pbr_texid_map.end())
        return 0;
    *outPbr = it->second;
    return 1;
}

void jkgm_purge_pbr_surface(const rdDDrawSurface* surface)
{
    if (!surface)
        return;
    auto it = jkgm_pbr_surface_map.find((const void*)surface);
    if (it == jkgm_pbr_surface_map.end())
        return;
    const jkgm_pbr_material_t& pbr = it->second;
    if (pbr.normal_texture_id) {
        GLuint tid = pbr.normal_texture_id;
        glDeleteTextures(1, &tid);
    }
    if (pbr.roughness_texture_id) {
        GLuint tid = pbr.roughness_texture_id;
        glDeleteTextures(1, &tid);
    }
    if (pbr.metallic_texture_id) {
        GLuint tid = pbr.metallic_texture_id;
        glDeleteTextures(1, &tid);
    }
    if (surface->texture_id)
        jkgm_pbr_texid_map.erase((uint32_t)surface->texture_id);
    jkgm_pbr_surface_map.erase(it);
}

void jkgm_update_pbr_filtering(int enableLinear, int anisotropy)
{
    for (const auto& kv : jkgm_pbr_surface_map)
    {
        const jkgm_pbr_material_t& pbr = kv.second;
        if (pbr.normal_texture_id) {
            glBindTexture(GL_TEXTURE_2D, pbr.normal_texture_id);
            glModern_UpdateBoundTextureFiltering(GL_TEXTURE_2D, enableLinear, 1, anisotropy);
        }
        if (pbr.roughness_texture_id) {
            glBindTexture(GL_TEXTURE_2D, pbr.roughness_texture_id);
            glModern_UpdateBoundTextureFiltering(GL_TEXTURE_2D, enableLinear, 1, anisotropy);
        }
        if (pbr.metallic_texture_id) {
            glBindTexture(GL_TEXTURE_2D, pbr.metallic_texture_id);
            glModern_UpdateBoundTextureFiltering(GL_TEXTURE_2D, enableLinear, 1, anisotropy);
        }
    }
}

int jkgm_parse_pbr_json_string(const char* jsonText, const char* baseDir,
                               jkgm_pbr_material_t* outPbr,
                               char* outNormalPath, size_t normalPathCap,
                               char* outRoughnessPath, size_t roughnessPathCap,
                               char* outMetallicPath, size_t metallicPathCap)
{
    if (!jsonText || !outPbr)
        return 0;
    memset(outPbr, 0, sizeof(*outPbr));
    outPbr->roughness_factor = 0.72f;
    outPbr->metallic_factor = 0.0f;
    if (outNormalPath && normalPathCap > 0) outNormalPath[0] = '\0';
    if (outRoughnessPath && roughnessPathCap > 0) outRoughnessPath[0] = '\0';
    if (outMetallicPath && metallicPathCap > 0) outMetallicPath[0] = '\0';

    try
    {
        nlohmann::json root = nlohmann::json::parse(jsonText);
        nlohmann::json mat = root;
        if (root.contains("materials") && root["materials"].is_array() && !root["materials"].empty())
            mat = root["materials"][0];

        std::string prefix = baseDir ? std::string(baseDir) : std::string();
        if (!prefix.empty() && prefix.back() != '/' && prefix.back() != '\\')
            prefix.push_back('/');

        if (mat.contains("normal_map") && mat["normal_map"].is_string()) {
            std::string s = mat["normal_map"].get<std::string>();
            if (!s.empty()) {
                outPbr->has_normal_map = 1;
                if (outNormalPath && normalPathCap > 0)
                    snprintf(outNormalPath, normalPathCap, "%s%s", prefix.c_str(), s.c_str());
            }
        }
        if (mat.contains("roughness_map") && mat["roughness_map"].is_string()) {
            std::string s = mat["roughness_map"].get<std::string>();
            if (!s.empty()) {
                outPbr->has_roughness_map = 1;
                if (outRoughnessPath && roughnessPathCap > 0)
                    snprintf(outRoughnessPath, roughnessPathCap, "%s%s", prefix.c_str(), s.c_str());
            }
        }
        if (mat.contains("metallic_map") && mat["metallic_map"].is_string()) {
            std::string s = mat["metallic_map"].get<std::string>();
            if (!s.empty()) {
                outPbr->has_metallic_map = 1;
                if (outMetallicPath && metallicPathCap > 0)
                    snprintf(outMetallicPath, metallicPathCap, "%s%s", prefix.c_str(), s.c_str());
            }
        }
        if (mat.contains("roughness_factor") && mat["roughness_factor"].is_number()) {
            float rf = mat["roughness_factor"].get<float>();
            outPbr->roughness_factor = rf < 0.04f ? 0.04f : (rf > 1.0f ? 1.0f : rf);
            outPbr->has_pbr_factors = 1;
        }
        if (mat.contains("metallic_factor") && mat["metallic_factor"].is_number()) {
            float mf = mat["metallic_factor"].get<float>();
            outPbr->metallic_factor = mf < 0.0f ? 0.0f : (mf > 1.0f ? 1.0f : mf);
            outPbr->has_pbr_factors = 1;
        }
        return 1;
    }
    catch (...)
    {
        return 0;
    }
}

} // extern "C"
#endif

void jkgm_write_png(const char *pFname, int width, int height, uint8_t* paFramebuffer) 
{
    int y;

    FILE *fp = fopen(pFname, "wb");
    if(!fp) return;

    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (!png) return;

    png_infop info = png_create_info_struct(png);
    if (!info) return;

    if (setjmp(png_jmpbuf(png))) abort();

    png_init_io(png, fp);

    // Output is 8bit depth, RGBA format.
    png_set_IHDR(
        png,
        info,
        width, height,
        8,
        PNG_COLOR_TYPE_RGB,
        PNG_INTERLACE_NONE,
        PNG_COMPRESSION_TYPE_DEFAULT,
        PNG_FILTER_TYPE_DEFAULT
    );
    png_write_info(png, info);

    // To remove the alpha channel for PNG_COLOR_TYPE_RGB format,
    // Use png_set_filler().
    //png_set_filler(png, 0, PNG_FILLER_AFTER);

    for(int y = height-1; y >= 0; y--) {
        png_write_row(png, paFramebuffer+(y*width*3));
    }

    png_write_end(png, NULL);

    fclose(fp);

    png_destroy_write_struct(&png, &info);
}

#endif // TARGET_CAN_JKGM
#endif //SDL2_RENDER
