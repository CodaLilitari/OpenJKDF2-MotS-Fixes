#include "Gui/jkGUIDisplay.h"

#include "General/stdBitmap.h"
#include "General/stdFont.h"
#include "General/stdString.h"
#include "Engine/rdroid.h"
#include "Engine/rdMaterial.h" // TODO move tVBuffer
#include "stdPlatform.h"
#include "jk.h"
#include "Gui/jkGUIRend.h"
#include "Gui/jkGUI.h"
#include "Gui/jkGUISetup.h"
#include "World/jkPlayer.h"
#include "Win95/Window.h"
#include "Platform/std3D.h"
#include "Platform/SDL2/jkGraphicsOptions.h"
#include <math.h>

#if OPENJKDF2_VULKAN_BACKEND
#define HAS_VULKAN 1
#include "Platform/Vulkan/vk_dispatch.h"
#else
#define HAS_VULKAN 0
#endif

enum jkGuiDisplayId
{
    GUI_GENERAL = 100, GUI_GAMEPLAY, GUI_DISPLAY, GUI_SOUND, GUI_CONTROLS,
    GUI_RENDERERS, GUI_IMAGE, GUI_LIGHTING, GUI_VULKAN, GUI_SCREEN,
    GUI_PROFILE, GUI_NOTE, GUI_NOTE2, GUI_SHARPNESS, GUI_SHARPNESS_LABEL,
    GUI_JKGM, GUI_PRECACHE, GUI_FOG
};

static char16_t profileText[64];
static char16_t sharpnessText[32];
static char16_t optionText[GFX_END - GFX_CLASSIC][64];

static char16_t render_level[256] = {0};
static char16_t gamma_level[256] = {0};
static char16_t hud_level[256] = {0};

static char16_t slider_val_text[5] = {0};
static char16_t slider_val_text_2[5] = {0};

static int slider_images[2] = {JKGUI_BM_SLIDER_BACK, JKGUI_BM_SLIDER_THUMB};

void jkGuiDisplay_FovDraw(jkGuiElement *element, jkGuiMenu *menu, tVBuffer *vbuf, int redraw);
void jkGuiDisplay_FramelimitDraw(jkGuiElement *element, jkGuiMenu *menu, tVBuffer *vbuf, int redraw);

static void jkGuiDisplay_SharpnessDraw(jkGuiElement *element, jkGuiMenu *menu, tVBuffer *vbuf, int redraw);

// The original 640x480 layout has room for two columns below the page tabs.
#define TAB(id, x) { ELEMENT_TEXTBUTTON, id, 2, NULL, 3, {x, 116, 120, 32}, 1 }
#define OPTION(id, x, y) { ELEMENT_TEXTBUTTON, id, 0, NULL, 3, {x, y, 300, 30}, 1 }
#define NOTE(id, y) { ELEMENT_TEXT, id, 0, NULL, 3, {4, y, 632, 22}, 1 }

static jkGuiElement jkGuiDisplay_aElements[] = {
    { ELEMENT_TEXT,        0,            0, NULL,                   3, {0, 410, 640, 20},   1, 0, NULL,                        0, 0, 0, {0}, 0},
    { ELEMENT_TEXT,        0,            6, "GUI_SETUP",            3, {20, 20, 600, 40},   1, 0, NULL,                        0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  GUI_GENERAL,  2, "GUI_GENERAL",          3, {20, 80, 120, 40},   1, 0, "GUI_GENERAL_HINT",          0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  GUI_GAMEPLAY, 2, "GUI_GAMEPLAY",         3, {140, 80, 120, 40},  1, 0, "GUI_GAMEPLAY_HINT",         0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  GUI_DISPLAY,  2, "GUI_DISPLAY",          3, {260, 80, 120, 40},  1, 0, "GUI_DISPLAY_HINT",          0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  GUI_SOUND,    2, "GUI_SOUND",            3, {380, 80, 120, 40},  1, 0, "GUI_SOUND_HINT",            0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  GUI_CONTROLS, 2, "GUI_CONTROLS",         3, {500, 80, 120, 40},  1, 0, "GUI_CONTROLS_HINT",         0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  1,            2, "GUI_OK",               3, {440, 430, 200, 40}, 1, 0, NULL,                        0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON, -1,            2, "GUI_CANCEL",           3, {0, 430, 200, 40},   1, 0, NULL,                        0, 0, 0, {0}, 0},

    // Screen
    {ELEMENT_TEXT,     0, 0, "GUIEXT_FOV",               3, {20, 151, 300, 22}, 1},
    {ELEMENT_SLIDER,   0, 0, (const char*)(FOV_MAX - FOV_MIN), 0, {10, 174, 320, 26}, 1, 0, "GUIEXT_FOV_HINT", jkGuiDisplay_FovDraw, 0, slider_images},
    {ELEMENT_TEXT,     0, 0, NULL,                       3, {20, 199, 300, 20}, 1},
    {ELEMENT_CHECKBOX, 0, 0, "GUIEXT_FOV_VERTICAL",      0, {20, 220, 310, 28}, 1},
    {ELEMENT_CHECKBOX, 0, 0, "GUIEXT_EN_FULLSCREEN",     0, {370, 157, 260, 28}, 1},
    {ELEMENT_CHECKBOX, 0, 0, "GUIEXT_EN_HIDPI",          0, {370, 186, 260, 28}, 1},
    {ELEMENT_CHECKBOX, 0, 0, "GUIEXT_EN_TEXTURE_FILTERING", 0, {370, 215, 260, 28}, 1},
    {ELEMENT_CHECKBOX, 0, 0, "GUIEXT_EN_SQUARE_ASPECT",  0, {20, 249, 310, 28}, 1},
    {ELEMENT_TEXT,     0, 0, "GUIEXT_FPS_LIMIT",         3, {20, 280, 300, 22}, 1},
    {ELEMENT_SLIDER,   0, 0, (const char*)(FPS_LIMIT_MAX - FPS_LIMIT_MIN), 0, {10, 305, 320, 26}, 1, 0, "GUIEXT_FPS_LIMIT_HINT", jkGuiDisplay_FramelimitDraw, 0, slider_images},
    {ELEMENT_TEXT,     0, 0, NULL,                       3, {20, 332, 300, 22}, 1},
    {ELEMENT_CHECKBOX, 0, 0, "GUIEXT_EN_VSYNC",          0, {20, 358, 310, 28}, 1},
    {ELEMENT_CHECKBOX, 0, 0, "GUIEXT_EN_SABER_GLOW",     0, {370, 244, 260, 28}, 1, 0, "GUIEXT_EN_SABER_GLOW_HINT"},
    {ELEMENT_CHECKBOX, 0, 0, NULL,                       0, {370, 273, 260, 28}, 1},

    // 23
    { ELEMENT_TEXT,        0,            0, "GUIEXT_SSAA_MULT",            2, {370, 315, 145, 20},   1, 0, NULL,                        0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBOX,      0,            0, NULL,    100, {530, 315, 80, 20}, 1,  0, NULL, 0, 0, 0, {0}, 0},
    
    // 25
    { ELEMENT_TEXT,        0,            0, "GUIEXT_GAMMA_VAL",            2, {370, 344, 145, 20},   1, 0, NULL,                        0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBOX,      0,            0, NULL,    100, {530, 344, 80, 20}, 1,  0, NULL, 0, 0, 0, {0}, 0},

    // 27
    { ELEMENT_TEXT,        0,            0, "GUIEXT_HUD_SCALE",            2, {370, 373, 145, 20},   1, 0, NULL,                        0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBOX,      0,            0, NULL,    100, {530, 373, 80, 20}, 1,  0, NULL, 0, 0, 0, {0}, 0},

    TAB(GUI_SCREEN, 20), TAB(GUI_RENDERERS, 140), TAB(GUI_IMAGE, 260),
    TAB(GUI_LIGHTING, 380), TAB(GUI_VULKAN, 500),
    {ELEMENT_TEXT, GUI_PROFILE, 0, NULL, 3, {156, 430, 328, 40}, 1},
    NOTE(GUI_NOTE, 371), NOTE(GUI_NOTE2, 393),

    OPTION(GFX_CLASSIC, 15, 173), OPTION(GFX_RASTER, 325, 173),
    OPTION(GFX_MODERN, 15, 213),  OPTION(GFX_HYBRID, 325, 213),
    OPTION(GFX_ULTRA, 15, 253),   OPTION(GFX_PATH, 325, 253),
#ifdef RDRASTER_SOFTWARE_RENDERER
    OPTION(GFX_SOFTWARE, 15, 311),
#endif
    OPTION(GFX_BACKEND, 325, 311),

    OPTION(GFX_AA, 15, 157),    OPTION(GFX_TONEMAP, 325, 157),
    OPTION(GFX_AF, 15, 190),    OPTION(GFX_DITHER, 325, 190),
    OPTION(GFX_PALETTE, 15, 223), OPTION(GFX_BLOOM, 325, 223),
    OPTION(GFX_HDR, 15, 256),   OPTION(GFX_AO, 325, 256),
    {ELEMENT_TEXT, GUI_SHARPNESS_LABEL, 0, NULL, 3, {160, 298, 320, 26}, 1},
    {ELEMENT_SLIDER, GUI_SHARPNESS, 0, (const char*)100, 0, {160, 327, 320, 28}, 1, 0, NULL, jkGuiDisplay_SharpnessDraw, 0, slider_images},

    OPTION(GFX_LIGHTS, 15, 166), OPTION(GFX_SSR, 325, 166),
    OPTION(GFX_SHADOWS, 15, 203), OPTION(GFX_SSGI, 325, 203),
    OPTION(GFX_PBR, 15, 240), OPTION(GFX_VELOCITY, 325, 240),
    {ELEMENT_CHECKBOX, GUI_JKGM, 0, "GUIEXT_EN_JKGFXMOD", 0, {35, 294, 290, 30}, 1, 0, "GUIEXT_EN_JKGFXMOD_HINT"},
    {ELEMENT_CHECKBOX, GUI_PRECACHE, 0, "GUIEXT_EN_TEXTURE_PRECACHE", 0, {335, 294, 290, 30}, 1, 0, "GUIEXT_EN_TEXTURE_PRECACHE_HINT"},
#ifdef JK_HAS_LEVEL_FOG
    {ELEMENT_CHECKBOX, GUI_FOG, 0, "GUIEXT_EN_LEVEL_FOG", 0, {35, 328, 290, 30}, 1, 0, "GUIEXT_EN_LEVEL_FOG_HINT"},
#endif

    OPTION(GFX_BALANCE, 325, 328),
    OPTION(GFX_RT, 15, 155), OPTION(GFX_RASTER_TAA, 325, 155),
    OPTION(GFX_BOUNCES, 15, 194), OPTION(GFX_SAMPLES, 325, 194),
    OPTION(GFX_MICROMAPS, 15, 233), OPTION(GFX_UPSCALER, 325, 233),
    OPTION(GFX_DISPLAY, 15, 272), OPTION(GFX_WHITE, 325, 272),
    OPTION(GFX_PEAK, 325, 311),

    { ELEMENT_END,         0,            0, NULL,                   0, {0},                 0, 0, NULL,                        0, 0, 0, {0}, 0},
};

static jkGuiMenu jkGuiDisplay_menu = { jkGuiDisplay_aElements, 0, 0xFF, 0xE1, 0x0F, 0, 0, jkGui_stdBitmaps, jkGui_stdFonts, 0, 0, "thermloop01.wav", "thrmlpu2.wav", 0, 0, 0, 0, 0, 0 };

#undef TAB
#undef OPTION
#undef NOTE

static jkGuiElement *jkGuiDisplay_Find(int id)
{
    return jkGuiRend_MenuGetClickableById(&jkGuiDisplay_menu, id);
}

static void jkGuiDisplay_SharpnessDraw(jkGuiElement *element, jkGuiMenu *menu, tVBuffer *vbuf, int redraw)
{
    jkGuiElement *label = jkGuiDisplay_Find(GUI_SHARPNESS_LABEL);
    jk_snwprintf(sharpnessText, 32, u"CAS sharpness   %d%%", element->selectedTextEntry);
    label->wstr = sharpnessText;
    jkGuiRend_SliderDraw(element, menu, vbuf, redraw);
    jkGuiRend_UpdateAndDrawClickable(label, menu, 1);
}

void jkGuiDisplay_Startup()
{
    flex32_t ftmp;
    jkGui_InitMenu(&jkGuiDisplay_menu, jkGui_stdBitmaps[JKGUI_BM_BK_SETUP]);
    jkGuiDisplay_aElements[22].wstr = u"Colored Projectile Glow";
    jkGuiDisplay_Find(GUI_SCREEN)->wstr = u"Screen";
    jkGuiDisplay_Find(GUI_RENDERERS)->wstr = u"Renderers";
    jkGuiDisplay_Find(GUI_IMAGE)->wstr = u"Image";
    jkGuiDisplay_Find(GUI_LIGHTING)->wstr = u"Lighting";
    jkGuiDisplay_Find(GUI_VULKAN)->wstr = u"Vulkan";
    jkGuiDisplay_Find(GUI_PROFILE)->wstr = profileText;
    jkGuiDisplay_Find(GUI_SHARPNESS_LABEL)->wstr = sharpnessText;
    jkGuiDisplay_aElements[24].wstr = render_level;

    jkGuiDisplay_aElements[26].wstr = gamma_level;

    jkGuiDisplay_aElements[28].wstr = hud_level;

    ftmp = jkPlayer_ssaaMultiple;
    jk_snwprintf(render_level, 255, u"%.2f", ftmp);
    ftmp = jkPlayer_gamma;
    jk_snwprintf(gamma_level, 255, u"%.2f", ftmp);
    ftmp = jkPlayer_hudScale;
    jk_snwprintf(hud_level, 255, u"%.2f", ftmp);
}

void jkGuiDisplay_Shutdown()
{
    ;
}

void jkGuiDisplay_FovDraw(jkGuiElement *element, jkGuiMenu *menu, tVBuffer *vbuf, int redraw)
{
    uint32_t tmp = FOV_MIN + jkGuiDisplay_aElements[10].selectedTextEntry;
    
    jk_snwprintf(slider_val_text, 5, u"%u", tmp);
    jkGuiDisplay_aElements[11].wstr = slider_val_text;
    
    jkGuiRend_SliderDraw(element, menu, vbuf, redraw);
    
    jkGuiRend_UpdateAndDrawClickable(&jkGuiDisplay_aElements[11], menu, 1);
}

void jkGuiDisplay_FramelimitDraw(jkGuiElement *element, jkGuiMenu *menu, tVBuffer *vbuf, int redraw)
{
    uint32_t tmp = FPS_LIMIT_MIN + jkGuiDisplay_aElements[18].selectedTextEntry;
    
    if (tmp)
        jk_snwprintf(slider_val_text_2, 5, u"%u", tmp);
    else
        jk_snwprintf(slider_val_text_2, 5, u"None");

    jkGuiDisplay_aElements[19].wstr = slider_val_text_2;
    
    jkGuiRend_SliderDraw(element, menu, vbuf, redraw);
    
    jkGuiRend_UpdateAndDrawClickable(&jkGuiDisplay_aElements[19], menu, 1);
}

static const char *const presetNames[] = {
    "Classic OpenGL", "Modern OpenGL", "Ultra OpenGL",
    "Vulkan Raster", "Vulkan Hybrid", "Vulkan Path Tracing"
};

static void jkGuiDisplay_Option(int id, const char *name, const char *value)
{
    jkGuiElement *element = jkGuiDisplay_Find(id);
    char16_t *text = optionText[id - GFX_CLASSIC];
    char label[64];
    stdString_snprintf(label, sizeof(label), "%s%s%s", name, value ? "   " : "", value ? value : "");
    stdString_CharToWchar(text, label, 64);
    element->wstr = text;
}

static void jkGuiDisplay_Page(int page, const jkGraphicsDraft *draft)
{
    static const char *const aa[] = {"Off", "MSAA 4x", "MSAA 8x", "SMAA", "TAA"};
    static const char *const ao[] = {"Off", "SSAO", "GTAO"};
    static const char *const bloom[] = {"Off", "Legacy", "Dual Kawase"};
    static const char *const tone[] = {"Off", "AgX", "ACES", "Neutral"};
    static const char *const shadows[] = {"Off", "PCF", "PCSS"};
    static const char *const balance[] = {"Balanced", "Vertex", "Per pixel"};
    static const char *const fsr[] = {"Native AA", "Quality", "Balanced", "Performance"};
    static const char *const rt[] = {"Raster", "Hybrid", "Path tracing"};
    const std3D_modernConfig_t *c = &draft->config;
    int vk = HAS_VULKAN && c->rendererBackend == STD3D_BACKEND_VULKAN;
    int preset = jkGraphics_MatchingPreset(draft);
    const char *profile = preset ? presetNames[preset - GFX_CLASSIC] :
        !vk ? "Custom OpenGL" : c->rtMode == STD3D_RT_OFF ? "Custom Vulkan Raster" :
        c->rtMode == STD3D_RT_HYBRID ? "Custom Vulkan Hybrid" : "Custom Vulkan Path";
    if (!HAS_VULKAN && c->rendererBackend == STD3D_BACKEND_VULKAN)
        profile = "OpenGL fallback";
    if (draft->software) profile = "Software (CPU)";
    stdString_CharToWchar(profileText, profile, 64);

    // A single modal menu keeps the screen text fields and checkbox state
    // intact across page changes. Only visible controls receive focus.
    jkGui_sub_412E20(&jkGuiDisplay_menu, GUI_RENDERERS, GUI_SCREEN, page);
    for (jkGuiElement *e = &jkGuiDisplay_aElements[9]; e->type != ELEMENT_END; ++e) {
        int id = e->hoverId;
        if (id == 0) e->bIsVisible = page == GUI_SCREEN;
        else if (id == GFX_SOFTWARE) e->bIsVisible = page == GUI_RENDERERS;
        else if (id >= GFX_CLASSIC && id <= GFX_BACKEND)
            e->bIsVisible = page == GUI_RENDERERS && (HAS_VULKAN || id < GFX_RASTER);
        else if ((id >= GFX_AA && id <= GFX_DITHER) || id == GUI_SHARPNESS || id == GUI_SHARPNESS_LABEL)
            e->bIsVisible = page == GUI_IMAGE;
        else if (id == GFX_BALANCE || (id >= GFX_LIGHTS && id <= GFX_VELOCITY) || (id >= GUI_JKGM && id <= GUI_FOG))
            e->bIsVisible = page == GUI_LIGHTING;
        else if (id >= GFX_RT && id <= GFX_RASTER_TAA)
            e->bIsVisible = page == GUI_VULKAN && HAS_VULKAN && (vk || id == GFX_RT);
#if defined(OPENJKDF2_FFX)
        else if (id == GFX_UPSCALER) e->bIsVisible = page == GUI_VULKAN && vk;
#endif
#if defined(_WIN64)
        else if (id >= GFX_DISPLAY && id <= GFX_PEAK)
            e->bIsVisible = page == GUI_VULKAN && vk && (id == GFX_DISPLAY || c->hdrDisplay == STD3D_HDR_SCRGB);
#endif
        else if (id >= GFX_UPSCALER && id <= GFX_PEAK) e->bIsVisible = 0;
        else if (id == GUI_VULKAN) e->bIsVisible = HAS_VULKAN;
    }

    jkGuiElement *note = jkGuiDisplay_Find(GUI_NOTE);
    jkGuiElement *note2 = jkGuiDisplay_Find(GUI_NOTE2);
    note->bIsVisible = page != GUI_SCREEN;
    note2->bIsVisible = page != GUI_SCREEN || std3D_modernHasProcessOverrides();
    char value[16];
    switch (page) {
        case GUI_RENDERERS:
            for (int id = GFX_CLASSIC; id <= GFX_PATH; ++id) {
                char label[48];
                stdString_snprintf(label, sizeof(label), id == preset ? "> %s <" : "%s", presetNames[id - GFX_CLASSIC]);
                jkGuiDisplay_Option(id, label, NULL);
                jkGuiDisplay_Find(id)->textType = 2;
            }
#ifdef RDRASTER_SOFTWARE_RENDERER
            jkGuiDisplay_Option(GFX_SOFTWARE, "Software (CPU)", draft->software ? "On" : "Off");
#endif
            jkGuiDisplay_Option(GFX_BACKEND, "GPU backend", vk ? "Vulkan" : "OpenGL");
            note->wstr = u"Choose a preset to replace the advanced settings.";
            note2->wstr = HAS_VULKAN ? u"Switch the backend alone to keep custom image and lighting."
                                     : u"This build supports OpenGL only.";
            break;
        case GUI_IMAGE:
            if (vk)
                jkGuiDisplay_Option(GFX_AA, "Vulkan raster AA", c->aaMode == STD3D_AA_TAA ? "TAA" : "Off");
            else
                jkGuiDisplay_Option(GFX_AA, "Anti-aliasing", aa[c->aaMode]);
            stdString_snprintf(value, sizeof(value), "%dx", c->anisotropy);
            jkGuiDisplay_Option(GFX_AF, "Anisotropy", c->anisotropy ? value : "Off");
            jkGuiDisplay_Option(GFX_PALETTE, "8-bit filtering", c->modernFiltering8bit ? "Modern" : "Classic");
            jkGuiDisplay_Option(GFX_HDR, "HDR buffer", c->hdrPipeline ? "16-bit" : "Auto");
            jkGuiDisplay_Option(GFX_TONEMAP, "Tone mapping", tone[c->tonemapMode]);
            jkGuiDisplay_Option(GFX_DITHER, "Dithering", c->ditherOutput ? "On" : "Off");
            jkGuiDisplay_Option(GFX_BLOOM, "Bloom", bloom[jkGraphics_Bloom(draft)]);
            jkGuiDisplay_Option(GFX_AO, "Occlusion", ao[jkGraphics_AO(draft)]);
            note->wstr = u"Click an option to cycle values. Output is SDR.";
            note2->wstr = vk ? u"Vulkan uses tone mapping, dithering, CAS and raster AA."
                             : u"Modern 8-bit filtering enables anisotropy on palette textures.";
            break;
        case GUI_LIGHTING:
            jkGuiDisplay_Option(GFX_LIGHTS, "GPU lighting", c->gpuLighting ? "On" : "Off");
            jkGuiDisplay_Option(GFX_SHADOWS, "Shadows", shadows[c->shadows]);
            jkGuiDisplay_Option(GFX_PBR, "PBR materials", c->pbrMaterials ? "On" : "Off");
            jkGuiDisplay_Option(GFX_SSR, "Reflections (SSR)", c->ssrMode ? "On" : "Off");
            jkGuiDisplay_Option(GFX_SSGI, "Indirect light (SSGI)", c->ssgiMode ? "On" : "Off");
            jkGuiDisplay_Option(GFX_VELOCITY, "Motion vectors", c->motionVectors ? "On" : "Auto");
            jkGuiDisplay_Option(GFX_BALANCE, "Light blend", balance[c->lightBalance]);
            note->wstr = u"Balanced blends original vertex light with per-pixel light.";
            note2->wstr = vk ? u"Light blend also applies to Vulkan. Top three rows are OpenGL."
                             : u"OpenGL shadows require GPU lighting.";
            break;
        case GUI_VULKAN:
            jkGuiDisplay_Option(GFX_RT, vk ? "Vulkan mode" : "Select Vulkan", vk ? rt[c->rtMode] : NULL);
            jkGuiDisplay_Option(GFX_RASTER_TAA, "Raster TAA", c->aaMode == STD3D_AA_TAA ? "On" : "Off");
            stdString_snprintf(value, sizeof(value), "%d", c->rtBounces);
            jkGuiDisplay_Option(GFX_BOUNCES, "Path bounces", value);
            stdString_snprintf(value, sizeof(value), "%d", c->rtSpp);
            jkGuiDisplay_Option(GFX_SAMPLES, "Samples per pixel", value);
            jkGuiDisplay_Option(GFX_MICROMAPS, "Opacity micromaps", c->rtOpacityMicromaps ? "If supported" : "Off");
            jkGuiDisplay_Option(GFX_UPSCALER, "FSR 3.1", c->upscaler >= STD3D_UPSCALER_FSR3_NATIVE_AA
                ? fsr[c->upscaler - STD3D_UPSCALER_FSR3_NATIVE_AA] : "Off");
            jkGuiDisplay_Option(GFX_DISPLAY, "HDR output", c->hdrDisplay == STD3D_HDR_SCRGB ? "Auto scRGB" : "Off");
            stdString_snprintf(value, sizeof(value), "%.0f nits", (double)c->hdrPaperWhiteNits);
            jkGuiDisplay_Option(GFX_WHITE, "Paper white", value);
            stdString_snprintf(value, sizeof(value), "%.0f nits", (double)c->hdrPeakNits);
            jkGuiDisplay_Option(GFX_PEAK, "Peak", value);
            note->wstr = vk ? u"Only path tracing uses the bounce and sample counts."
                            : u"Select Vulkan first, then click the mode to cycle.";
            note2->wstr = u"Ray tracing needs hardware support. Fallback is raster or OpenGL.";
            if (vk && c->upscaler >= STD3D_UPSCALER_FSR3_NATIVE_AA)
                note->wstr = u"FSR replaces raster TAA. Missing runtime uses native resolution.";
#if defined(_WIN64)
            if (vk && c->hdrDisplay == STD3D_HDR_SCRGB)
                note2->wstr = u"Enable HDR in Windows. Other displays stay in SDR.";
#endif
#if HAS_VULKAN
            /* Only report a running provider, never infer it from a profile. */
            if (vk && c->upscaler >= STD3D_UPSCALER_FSR3_NATIVE_AA && vk_dispatch_is_active() &&
                c->upscaler == std3D_modernGetActiveConfig()->upscaler) {
                vk_dispatch_telemetry_t tel;
                if (vk_dispatch_get_telemetry(&tel) && tel.framesRendered)
                    note->wstr = tel.fidelityFxDllLoaded && !tel.usingBuiltinFallback
                        ? u"Last Vulkan frame used FSR 3.1."
                        : u"Last Vulkan frame used native resolution without FSR.";
            }
#endif
            break;
    }
    if (page == GUI_SCREEN && vk && !draft->software) {
        note2->bIsVisible = 1;
        note2->wstr = u"Vulkan outputs at window size with fixed scene gamma.";
    }
    if (draft->software && page != GUI_SCREEN)
        note2->wstr = u"Software is on. Choose a GPU preset to use hardware effects.";
    if (std3D_modernHasProcessOverrides())
        note2->wstr = u"Launch overrides active. OK saves your profile for later.";
}

// Keep untouched cvars at full precision even though the display rounds them.
static flex_t jkGuiDisplay_Number(const char16_t *field, flex_t original, float maximum)
{
    char16_t before[64];
    char text[256];
    char trailing;
    float parsed;
    jk_snwprintf(before, 64, u"%.2f", (double)original);
    if (!__wcscmp(before, field)) return original;
    stdString_WcharToChar(text, field, 255);
    text[255] = 0;
    if (_sscanf(text, "%f %c", &parsed, &trailing) != 1 ||
        !isfinite(parsed) || parsed <= 0.0f || parsed > maximum)
        return original;
    return parsed;
}

int jkGuiDisplay_Show()
{
    flex32_t ftmp;
    int result;

    jkGraphicsDraft draft = { *std3D_modernGetConfig(), jkPlayer_enableBloom, jkPlayer_enableSSAO, 0 };
#ifdef RDRASTER_SOFTWARE_RENDERER
    draft.software = rdroid_bSoftwareRenderer;
#endif
    std3D_modernSanitize(&draft.config);
    jkGui_sub_412E20(&jkGuiDisplay_menu, GUI_GENERAL, GUI_CONTROLS, GUI_DISPLAY);
    jkGuiRend_MenuSetReturnKeyShortcutElement(&jkGuiDisplay_menu, &jkGuiDisplay_aElements[7]);
    jkGuiRend_MenuSetEscapeKeyShortcutElement(&jkGuiDisplay_menu, &jkGuiDisplay_aElements[8]);
    jkGuiSetup_sub_412EF0(&jkGuiDisplay_menu, 0);

    jkGuiDisplay_aElements[10].selectedTextEntry = jkPlayer_fov - FOV_MIN;
    jkGuiDisplay_aElements[12].selectedTextEntry = jkPlayer_fovIsVertical;
    jkGuiDisplay_aElements[13].selectedTextEntry = Window_isFullscreen;
    jkGuiDisplay_aElements[14].selectedTextEntry = Window_isHiDpi;
    jkGuiDisplay_aElements[15].selectedTextEntry = jkPlayer_enableTextureFilter;
    jkGuiDisplay_aElements[16].selectedTextEntry = jkPlayer_enableOrigAspect;

    jkGuiDisplay_aElements[18].selectedTextEntry = jkPlayer_fpslimit - FPS_LIMIT_MIN;
    jkGuiDisplay_aElements[20].selectedTextEntry = jkPlayer_enableVsync;
    jkGuiDisplay_aElements[21].selectedTextEntry = jkPlayer_enableSaberGlow;
    jkGuiDisplay_aElements[22].selectedTextEntry = jkPlayer_enableProjectileGlow;
    jkGuiDisplay_Find(GUI_JKGM)->selectedTextEntry = jkPlayer_bEnableJkgm;
    jkGuiDisplay_Find(GUI_PRECACHE)->selectedTextEntry = jkPlayer_bEnableTexturePrecache;
#ifdef JK_HAS_LEVEL_FOG
    jkGuiDisplay_Find(GUI_FOG)->selectedTextEntry = jkPlayer_bEnableFog;
#endif

    ftmp = jkPlayer_ssaaMultiple;
    jk_snwprintf(render_level, 255, u"%.2f", ftmp);
    ftmp = jkPlayer_gamma;
    jk_snwprintf(gamma_level, 255, u"%.2f", ftmp);
    ftmp = jkPlayer_hudScale;
    jk_snwprintf(hud_level, 255, u"%.2f", ftmp);

    int page = GUI_SCREEN;
    for (;;) {
        jkGuiDisplay_Page(page, &draft);
        jkGuiElement *slider = jkGuiDisplay_Find(GUI_SHARPNESS);
        int initial = (int)(draft.config.casSharpness * 100.0f + 0.5f);
        slider->selectedTextEntry = initial;
        result = jkGuiRend_DisplayAndReturnClicked(&jkGuiDisplay_menu);
        // Preserve arbitrary cvar precision when the slider was not touched.
        if (page == GUI_IMAGE && slider->selectedTextEntry != initial)
            draft.config.casSharpness = slider->selectedTextEntry / 100.0f;
        if (result >= GUI_RENDERERS && result <= GUI_SCREEN)
            page = result;
        else if (result >= GFX_CLASSIC && result < GFX_END)
            jkGraphics_Change(&draft, result, HAS_VULKAN);
        else
            break;
    }

    if (result == 1)
    {
        jkPlayer_fov = FOV_MIN + jkGuiDisplay_aElements[10].selectedTextEntry;
        jkPlayer_fovIsVertical = jkGuiDisplay_aElements[12].selectedTextEntry;
        Window_SetFullscreen(jkGuiDisplay_aElements[13].selectedTextEntry);
        Window_SetHiDpi(jkGuiDisplay_aElements[14].selectedTextEntry);
        jkPlayer_enableTextureFilter = jkGuiDisplay_aElements[15].selectedTextEntry;
        jkPlayer_enableOrigAspect = jkGuiDisplay_aElements[16].selectedTextEntry;
        jkPlayer_fpslimit = FPS_LIMIT_MIN + jkGuiDisplay_aElements[18].selectedTextEntry;
        jkPlayer_enableVsync = jkGuiDisplay_aElements[20].selectedTextEntry;
        jkPlayer_enableBloom = draft.legacyBloom;
        jkPlayer_enableSSAO = draft.legacySsao;
        jkPlayer_enableSaberGlow = !!jkGuiDisplay_aElements[21].selectedTextEntry;
        jkPlayer_enableProjectileGlow = !!jkGuiDisplay_aElements[22].selectedTextEntry;
        int jkgmChanged = jkPlayer_bEnableJkgm != jkGuiDisplay_Find(GUI_JKGM)->selectedTextEntry;
        jkPlayer_bEnableJkgm = jkGuiDisplay_Find(GUI_JKGM)->selectedTextEntry;
        jkPlayer_bEnableTexturePrecache = jkGuiDisplay_Find(GUI_PRECACHE)->selectedTextEntry;
#ifdef JK_HAS_LEVEL_FOG
        jkPlayer_bEnableFog = !!jkGuiDisplay_Find(GUI_FOG)->selectedTextEntry;
#endif
#ifdef RDRASTER_SOFTWARE_RENDERER
        rdroid_bSoftwareRenderer = draft.software;
#endif
        std3D_modernSetConfig(&draft.config);
        jkPlayer_PullModernGraphicsConfig();

        jkPlayer_ssaaMultiple = jkGuiDisplay_Number(render_level, jkPlayer_ssaaMultiple, 8.0f);
        jkPlayer_gamma = jkGuiDisplay_Number(gamma_level, jkPlayer_gamma, 100.0f);
        jkPlayer_hudScale = jkGuiDisplay_Number(hud_level, jkPlayer_hudScale, 100.0f);

        jkPlayer_WriteConf(jkPlayer_playerShortName);

        if (jkgmChanged) std3D_PurgeEntireTextureCache();
        std3D_UpdateSettings();
    }
    return result;
}

void jkGuiDisplay_sub_4149C0(){}