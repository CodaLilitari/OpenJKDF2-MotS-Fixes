#include "Gui/jkGUIDisplay.h"

#include "General/stdBitmap.h"
#include "General/stdFont.h"
#include "General/stdString.h"
#include "Engine/rdMaterial.h" // TODO move tVBuffer
#include "stdPlatform.h"
#include "jk.h"
#include "Gui/jkGUIRend.h"
#include "Gui/jkGUI.h"
#include "Gui/jkGUISetup.h"
#include "World/jkPlayer.h"
#include "Win95/Window.h"
#include "Platform/std3D.h"
#include "Platform/std3D_modern.h"

#include "jk.h"

enum jkGuiDecisionButton_t
{
    GUI_GENERAL = 100,
    GUI_GAMEPLAY = 101,
    GUI_DISPLAY = 102,
    GUI_SOUND = 103,
    GUI_CONTROLS = 104,

    GUI_ADVANCED = 105,

    GUI_ADV_PRESET   = 200,
    GUI_ADV_BACKEND  = 201,
    GUI_ADV_RT       = 202,
    GUI_ADV_AF       = 205,
    GUI_ADV_TONEMAP  = 206,
    GUI_ADV_AO       = 207,
    GUI_ADV_AA       = 208,
    GUI_ADV_SHADOWS  = 209,
};

static char16_t adv_preset_text[64]   = {0};
static char16_t adv_backend_text[64]  = {0};
static char16_t adv_rt_text[64]       = {0};
static char16_t adv_upscaler_text[64] = u"Upscaling: native resolution";
static char16_t adv_hdr_text[64]      = u"Display output: SDR";
static char16_t adv_af_text[64]       = {0};
static char16_t adv_tonemap_text[64]  = {0};
static char16_t adv_ao_text[64]       = {0};
static char16_t adv_aa_text[64]       = {0};
static char16_t adv_shadows_text[64]  = {0};
static char16_t adv_hdr16_text[64]    = u"HDR 16F Pipeline + Dither";
static char16_t adv_pbr_text[64]      = u"GPU Lighting + PBR";
static char16_t adv_filt8_text[64]    = u"8-bit Modern Filtering";

static char16_t render_level[256] = {0};
static char16_t gamma_level[256] = {0};
static char16_t hud_level[256] = {0};

static char16_t slider_val_text[5] = {0};
static char16_t slider_val_text_2[5] = {0};

static int slider_images[2] = {JKGUI_BM_SLIDER_BACK, JKGUI_BM_SLIDER_THUMB};

void jkGuiDisplay_FovDraw(jkGuiElement *element, jkGuiMenu *menu, tVBuffer *vbuf, int redraw);
void jkGuiDisplay_FramelimitDraw(jkGuiElement *element, jkGuiMenu *menu, tVBuffer *vbuf, int redraw);

static jkGuiElement jkGuiDisplay_aElements[32] = {
    { ELEMENT_TEXT,        0,            0, NULL,                   3, {0, 410, 640, 20},   1, 0, NULL,                        0, 0, 0, {0}, 0},
    { ELEMENT_TEXT,        0,            6, "GUI_SETUP",            3, {20, 20, 600, 40},   1, 0, NULL,                        0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  GUI_GENERAL,  2, "GUI_GENERAL",          3, {20, 80, 120, 40},   1, 0, "GUI_GENERAL_HINT",          0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  GUI_GAMEPLAY, 2, "GUI_GAMEPLAY",         3, {140, 80, 120, 40},  1, 0, "GUI_GAMEPLAY_HINT",         0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  GUI_DISPLAY,  2, "GUI_DISPLAY",          3, {260, 80, 120, 40},  1, 0, "GUI_DISPLAY_HINT",          0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  GUI_SOUND,    2, "GUI_SOUND",            3, {380, 80, 120, 40},  1, 0, "GUI_SOUND_HINT",            0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  GUI_CONTROLS, 2, "GUI_CONTROLS",         3, {500, 80, 120, 40},  1, 0, "GUI_CONTROLS_HINT",         0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  1,            2, "GUI_OK",               3, {440, 430, 200, 40}, 1, 0, NULL,                        0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON, -1,            2, "GUI_CANCEL",           3, {0, 430, 200, 40},   1, 0, NULL,                        0, 0, 0, {0}, 0},

    // 9
    {ELEMENT_TEXT,         0,            0, "GUIEXT_FOV",                 3, {20, 130, 300, 30}, 1,  0, 0, 0, 0, 0, {0}, 0},
    {ELEMENT_SLIDER,       0,            0, (const char*)(FOV_MAX - FOV_MIN),                    0, {10, 160, 320, 30}, 1, 0, "GUIEXT_FOV_HINT", jkGuiDisplay_FovDraw, 0, slider_images, {0}, 0},
    {ELEMENT_TEXT,         0,            0, slider_val_text,        3, {20, 190, 300, 30}, 1,  0, 0, 0, 0, 0, {0}, 0},
    {ELEMENT_CHECKBOX,     0,            0, "GUIEXT_FOV_VERTICAL",    0, {20, 210, 200, 40}, 1,  0, NULL, 0, 0, 0, {0}, 0},
    {ELEMENT_CHECKBOX,     0,            0, "GUIEXT_EN_FULLSCREEN",    0, {400, 150, 200, 40}, 1,  0, NULL, 0, 0, 0, {0}, 0},
    {ELEMENT_CHECKBOX,     0,            0, "GUIEXT_EN_HIDPI",    0, {400, 180, 200, 40}, 1,  0, NULL, 0, 0, 0, {0}, 0},
    {ELEMENT_CHECKBOX,     0,            0, "GUIEXT_EN_TEXTURE_FILTERING",    0, {400, 210, 200, 40}, 1,  0, NULL, 0, 0, 0, {0}, 0},
    {ELEMENT_CHECKBOX,     0,            0, "GUIEXT_EN_SQUARE_ASPECT",    0, {20, 240, 300, 40}, 1,  0, NULL, 0, 0, 0, {0}, 0},

    // 17
    {ELEMENT_TEXT,         0,            0, "GUIEXT_FPS_LIMIT",                 3, {20, 280, 300, 30}, 1,  0, 0, 0, 0, 0, {0}, 0},
    {ELEMENT_SLIDER,       0,            0, (const char*)(FPS_LIMIT_MAX - FPS_LIMIT_MIN),                    0, {10, 310, 320, 30}, 1, 0, "GUIEXT_FPS_LIMIT_HINT", jkGuiDisplay_FramelimitDraw, 0, slider_images, {0}, 0},
    {ELEMENT_TEXT,         0,            0, slider_val_text_2,        3, {20, 340, 300, 30}, 1,  0, 0, 0, 0, 0, {0}, 0},
    {ELEMENT_CHECKBOX,     0,            0, "GUIEXT_EN_VSYNC",    0, {20, 360, 300, 40}, 1,  0, NULL, 0, 0, 0, {0}, 0},
    
    // 21
    {ELEMENT_CHECKBOX,     0,            0, "GUIEXT_EN_BLOOM",    0, {400, 240, 300, 40}, 1,  0, NULL, 0, 0, 0, {0}, 0},

    // 22
    {ELEMENT_CHECKBOX,     0,            0, "GUIEXT_EN_SSAO",    0, {400, 270, 300, 40}, 1,  0, NULL, 0, 0, 0, {0}, 0},
    
    // 23
    { ELEMENT_TEXT,        0,            0, "GUIEXT_SSAA_MULT",            2, {400, 340, 120, 20},   1, 0, NULL,                        0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBOX,      0,            0, NULL,    100, {530, 340, 80, 20}, 1,  0, NULL, 0, 0, 0, {0}, 0},
    
    // 25
    { ELEMENT_TEXT,        0,            0, "GUIEXT_GAMMA_VAL",            2, {400, 365, 120, 20},   1, 0, NULL,                        0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBOX,      0,            0, NULL,    100, {530, 365, 80, 20}, 1,  0, NULL, 0, 0, 0, {0}, 0},

    // 27
    { ELEMENT_TEXT,        0,            0, "GUIEXT_HUD_SCALE",            2, {400, 390, 120, 20},   1, 0, NULL,                        0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBOX,      0,            0, NULL,    100, {530, 390, 80, 20}, 1,  0, NULL, 0, 0, 0, {0}, 0},

    { ELEMENT_TEXTBUTTON,  GUI_ADVANCED, 2, "GUI_ADVANCED",               3, {220, 430, 200, 40}, 1, 0, NULL,                        0, 0, 0, {0}, 0},

    // 30, Added: colored saber glow, under SSAO
    {ELEMENT_CHECKBOX,     0,            0, "GUIEXT_EN_SABER_GLOW",    0, {400, 300, 300, 40}, 1,  0, "GUIEXT_EN_SABER_GLOW_HINT", 0, 0, 0, {0}, 0},

    { ELEMENT_END,         0,            0, NULL,                   0, {0},                 0, 0, NULL,                        0, 0, 0, {0}, 0},
};

static jkGuiMenu jkGuiDisplay_menu = { jkGuiDisplay_aElements, 0, 0xFF, 0xE1, 0x0F, 0, 0, jkGui_stdBitmaps, jkGui_stdFonts, 0, 0, "thermloop01.wav", "thrmlpu2.wav", 0, 0, 0, 0, 0, 0 };

#ifdef JK_HAS_LEVEL_FOG
#define ADV_IDX_FOG      11
#define ADV_IDX_MODERN   12
#else
#define ADV_IDX_MODERN   11
#endif

#define ADV_IDX_PRESET   (ADV_IDX_MODERN + 0)
#define ADV_IDX_BACKEND  (ADV_IDX_MODERN + 1)
#define ADV_IDX_RT       (ADV_IDX_MODERN + 2)
#define ADV_IDX_UPSCALER (ADV_IDX_MODERN + 3)
#define ADV_IDX_HDR      (ADV_IDX_MODERN + 4)
#define ADV_IDX_AF       (ADV_IDX_MODERN + 5)
#define ADV_IDX_TONEMAP  (ADV_IDX_MODERN + 6)
#define ADV_IDX_AO       (ADV_IDX_MODERN + 7)
#define ADV_IDX_AA       (ADV_IDX_MODERN + 8)
#define ADV_IDX_SHADOWS  (ADV_IDX_MODERN + 9)
#define ADV_IDX_HDR16    (ADV_IDX_MODERN + 10)
#define ADV_IDX_PBR      (ADV_IDX_MODERN + 11)
#define ADV_IDX_FILT8    (ADV_IDX_MODERN + 12)

static jkGuiElement jkGuiDisplay_aElementsAdvanced[32] = { 
    { ELEMENT_TEXT,        0,            0, NULL,                   3, {0, 410, 640, 20},   1, 0, NULL,                        0, 0, 0, {0}, 0},
    { ELEMENT_TEXT,        0,            6, "GUI_SETUP",            3, {20, 20, 600, 40},   1, 0, NULL,                        0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  GUI_GENERAL,  2, "GUI_GENERAL",          3, {20, 80, 120, 40},   1, 0, "GUI_GENERAL_HINT",          0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  GUI_GAMEPLAY, 2, "GUI_GAMEPLAY",         3, {140, 80, 120, 40},  1, 0, "GUI_GAMEPLAY_HINT",         0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  GUI_DISPLAY,  2, "GUI_DISPLAY",          3, {260, 80, 120, 40},  1, 0, "GUI_DISPLAY_HINT",          0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  GUI_SOUND,    2, "GUI_SOUND",            3, {380, 80, 120, 40},  1, 0, "GUI_SOUND_HINT",            0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  GUI_CONTROLS, 2, "GUI_CONTROLS",         3, {500, 80, 120, 40},  1, 0, "GUI_CONTROLS_HINT",         0, 0, 0, {0}, 0},
    
    { ELEMENT_TEXTBUTTON,  1,            2, "GUI_OK",               3, {440, 430, 200, 40}, 1, 0, NULL,                        0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON, -1,            2, "GUI_CANCEL",           3, {0, 430, 200, 40},   1, 0, NULL,                        0, 0, 0, {0}, 0},
    
    { ELEMENT_CHECKBOX,    0,            0, "GUIEXT_EN_JKGFXMOD",            0, {20, 140, 290, 30},  1, 0, "GUIEXT_EN_JKGFXMOD_HINT",          0, 0, 0, {0}, 0},
    { ELEMENT_CHECKBOX,    0,            0, "GUIEXT_EN_TEXTURE_PRECACHE",   0, {20, 170, 290, 30},  1, 0, "GUIEXT_EN_TEXTURE_PRECACHE_HINT",          0, 0, 0, {0}, 0},
#ifdef JK_HAS_LEVEL_FOG
    { ELEMENT_CHECKBOX,    0,            0, "GUIEXT_EN_LEVEL_FOG",          0, {20, 200, 290, 30},  1, 0, "GUIEXT_EN_LEVEL_FOG_HINT",          0, 0, 0, {0}, 0},
#endif
    /* Opt-in Modern Graphics Phases 1-3 controls */
    { ELEMENT_TEXTBUTTON,  GUI_ADV_PRESET,   0, NULL, 0, {20,  238, 290, 28}, 1, 0, NULL, 0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  GUI_ADV_BACKEND,  0, NULL, 0, {20,  270, 290, 28}, 1, 0, NULL, 0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  GUI_ADV_RT,       0, NULL, 0, {20,  302, 290, 28}, 1, 0, NULL, 0, 0, 0, {0}, 0},
    { ELEMENT_TEXT,        0,                0, NULL, 0, {20,  334, 290, 28}, 1, 0, NULL, 0, 0, 0, {0}, 0},
    { ELEMENT_TEXT,        0,                0, NULL, 0, {20,  366, 290, 28}, 1, 0, NULL, 0, 0, 0, {0}, 0},

    { ELEMENT_TEXTBUTTON,  GUI_ADV_AF,       0, NULL, 0, {335, 140, 285, 28}, 1, 0, NULL, 0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  GUI_ADV_TONEMAP,  0, NULL, 0, {335, 172, 285, 28}, 1, 0, NULL, 0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  GUI_ADV_AO,       0, NULL, 0, {335, 204, 285, 28}, 1, 0, NULL, 0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  GUI_ADV_AA,       0, NULL, 0, {335, 236, 285, 28}, 1, 0, NULL, 0, 0, 0, {0}, 0},
    { ELEMENT_TEXTBUTTON,  GUI_ADV_SHADOWS,  0, NULL, 0, {335, 268, 285, 28}, 1, 0, NULL, 0, 0, 0, {0}, 0},

    { ELEMENT_CHECKBOX,    0,                0, NULL, 0, {335, 304, 285, 28}, 1, 0, NULL, 0, 0, 0, {0}, 0},
    { ELEMENT_CHECKBOX,    0,                0, NULL, 0, {335, 336, 285, 28}, 1, 0, NULL, 0, 0, 0, {0}, 0},
    { ELEMENT_CHECKBOX,    0,                0, NULL, 0, {335, 368, 285, 28}, 1, 0, NULL, 0, 0, 0, {0}, 0},
    
    { ELEMENT_END,         0,            0, NULL,                   0, {0},                 0, 0, NULL,                        0, 0, 0, {0}, 0},
};

static void jkGuiDisplay_SetAdvLabel(char16_t* dst, size_t cap, const char* prefix, const char* val)
{
    char tmp[64];
    stdString_snprintf(tmp, sizeof(tmp), "%s: %s", prefix, val ? val : "off");
    stdString_CharToWchar(dst, tmp, (int)(cap - 1));
    dst[cap - 1] = 0;
}

static void jkGuiDisplay_RefreshAdvancedModernLabels(const std3D_modernConfig_t* cfg)
{
    char afBuf[16];
    if (cfg->anisotropy > 0) {
        stdString_snprintf(afBuf, sizeof(afBuf), "%dx", cfg->anisotropy);
    } else {
        stdString_SafeStrCopy(afBuf, "off", sizeof(afBuf));
    }

    jkGuiDisplay_SetAdvLabel(adv_preset_text,   64, "Preset",   std3D_modernPresetToString(cfg->preset));
#if OPENJKDF2_VULKAN_BACKEND
    jkGuiDisplay_SetAdvLabel(adv_backend_text, 64, "Renderer", std3D_modernBackendToString(cfg->rendererBackend));
    jkGuiDisplay_SetAdvLabel(adv_rt_text, 64, "RT Mode", cfg->rendererBackend == STD3D_BACKEND_VULKAN
        ? std3D_modernRtModeToString(cfg->rtMode) : "off");
#else
    jkGuiDisplay_aElementsAdvanced[ADV_IDX_BACKEND].type = ELEMENT_TEXT;
    jkGuiDisplay_aElementsAdvanced[ADV_IDX_RT].type = ELEMENT_TEXT;
    jkGuiDisplay_SetAdvLabel(adv_backend_text, 64, "Renderer", "OpenGL");
    jkGuiDisplay_SetAdvLabel(adv_rt_text, 64, "RT Mode", "Vulkan not built");
#endif
    jkGuiDisplay_SetAdvLabel(adv_af_text,       64, "Aniso",    afBuf);
    jkGuiDisplay_SetAdvLabel(adv_tonemap_text,  64, "Tonemap",  std3D_modernTonemapToString(cfg->tonemapMode));
    jkGuiDisplay_SetAdvLabel(adv_ao_text,       64, "AO",       std3D_modernAoModeToString(cfg->aoMode));
    jkGuiDisplay_SetAdvLabel(adv_aa_text,       64, "AA",       std3D_modernAaModeToString(cfg->aaMode));
    jkGuiDisplay_SetAdvLabel(adv_shadows_text,  64, "Shadows",  std3D_modernShadowsToString(cfg->shadows));

    jkGuiDisplay_aElementsAdvanced[ADV_IDX_PRESET].wstr   = adv_preset_text;
    jkGuiDisplay_aElementsAdvanced[ADV_IDX_BACKEND].wstr  = adv_backend_text;
    jkGuiDisplay_aElementsAdvanced[ADV_IDX_RT].wstr       = adv_rt_text;
    jkGuiDisplay_aElementsAdvanced[ADV_IDX_UPSCALER].wstr = adv_upscaler_text;
    jkGuiDisplay_aElementsAdvanced[ADV_IDX_HDR].wstr      = adv_hdr_text;
    jkGuiDisplay_aElementsAdvanced[ADV_IDX_AF].wstr       = adv_af_text;
    jkGuiDisplay_aElementsAdvanced[ADV_IDX_TONEMAP].wstr  = adv_tonemap_text;
    jkGuiDisplay_aElementsAdvanced[ADV_IDX_AO].wstr       = adv_ao_text;
    jkGuiDisplay_aElementsAdvanced[ADV_IDX_AA].wstr       = adv_aa_text;
    jkGuiDisplay_aElementsAdvanced[ADV_IDX_SHADOWS].wstr  = adv_shadows_text;
    jkGuiDisplay_aElementsAdvanced[ADV_IDX_HDR16].wstr    = adv_hdr16_text;
    jkGuiDisplay_aElementsAdvanced[ADV_IDX_PBR].wstr      = adv_pbr_text;
    jkGuiDisplay_aElementsAdvanced[ADV_IDX_FILT8].wstr    = adv_filt8_text;

    jkGuiDisplay_aElementsAdvanced[ADV_IDX_HDR16].selectedTextEntry = cfg->hdrPipeline ? 1 : 0;
    jkGuiDisplay_aElementsAdvanced[ADV_IDX_PBR].selectedTextEntry   = (cfg->gpuLighting || cfg->pbrMaterials) ? 1 : 0;
    jkGuiDisplay_aElementsAdvanced[ADV_IDX_FILT8].selectedTextEntry = cfg->modernFiltering8bit ? 1 : 0;
}

static jkGuiMenu jkGuiDisplay_menuAdvanced = { jkGuiDisplay_aElementsAdvanced, 0, 0xFF, 0xE1, 0x0F, 0, 0, jkGui_stdBitmaps, jkGui_stdFonts, 0, 0, "thermloop01.wav", "thrmlpu2.wav", 0, 0, 0, 0, 0, 0 };


void jkGuiDisplay_Startup()
{
    flex32_t ftmp;
    jkGui_InitMenu(&jkGuiDisplay_menu, jkGui_stdBitmaps[JKGUI_BM_BK_SETUP]);
    jkGui_InitMenu(&jkGuiDisplay_menuAdvanced, jkGui_stdBitmaps[JKGUI_BM_BK_SETUP]);
    jkGuiDisplay_RefreshAdvancedModernLabels(std3D_modernGetConfig());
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

int jkGuiDisplay_ShowAdvanced()
{
    int v0; // esi
    std3D_modernConfig_t editCfg = *std3D_modernGetConfig();

    jkGui_sub_412E20(&jkGuiDisplay_menuAdvanced, 100, 104, 100);
    jkGuiDisplay_aElementsAdvanced[9].selectedTextEntry = jkPlayer_bEnableJkgm;
    jkGuiDisplay_aElementsAdvanced[10].selectedTextEntry = jkPlayer_bEnableTexturePrecache;
#ifdef JK_HAS_LEVEL_FOG
    jkGuiDisplay_aElementsAdvanced[ADV_IDX_FOG].selectedTextEntry = jkPlayer_bEnableFog;
#endif
    jkGuiDisplay_RefreshAdvancedModernLabels(&editCfg);
    
    jkGuiRend_MenuSetReturnKeyShortcutElement(&jkGuiDisplay_menuAdvanced, &jkGuiDisplay_aElementsAdvanced[7]);
    jkGuiRend_MenuSetEscapeKeyShortcutElement(&jkGuiDisplay_menuAdvanced, &jkGuiDisplay_aElementsAdvanced[8]);
    jkGuiSetup_sub_412EF0(&jkGuiDisplay_menuAdvanced, 0);

    while (1)
    {
        v0 = jkGuiRend_DisplayAndReturnClicked(&jkGuiDisplay_menuAdvanced);

        // Combined switches change both fields only on an actual toggle.
        // Merely pressing OK must preserve independently configured cvars.
        int hdrChecked = !!jkGuiDisplay_aElementsAdvanced[ADV_IDX_HDR16].selectedTextEntry;
        if (hdrChecked != !!editCfg.hdrPipeline) {
            editCfg.hdrPipeline = editCfg.ditherOutput = hdrChecked;
        }
        int pbrChecked = !!jkGuiDisplay_aElementsAdvanced[ADV_IDX_PBR].selectedTextEntry;
        if (pbrChecked != !!(editCfg.gpuLighting || editCfg.pbrMaterials)) {
            editCfg.gpuLighting = editCfg.pbrMaterials = pbrChecked;
            if (!pbrChecked) editCfg.shadows = STD3D_SHADOWS_OFF;
        }
        editCfg.modernFiltering8bit = jkGuiDisplay_aElementsAdvanced[ADV_IDX_FILT8].selectedTextEntry ? 1 : 0;

        if (v0 == GUI_ADV_PRESET) {
            int nextPreset = (editCfg.preset + 1) % 4;
#if !OPENJKDF2_VULKAN_BACKEND
            if (nextPreset == STD3D_PRESET_PATHTRACE) nextPreset = STD3D_PRESET_CLASSIC;
#endif
            std3D_modernApplyPreset(&editCfg, (std3D_modernPreset_t)nextPreset);
            jkGuiDisplay_RefreshAdvancedModernLabels(&editCfg);
            continue;
        }
        if (v0 == GUI_ADV_BACKEND) {
            editCfg.rendererBackend = (editCfg.rendererBackend + 1) % 2;
            if (editCfg.rendererBackend == STD3D_BACKEND_OPENGL)
                editCfg.rtMode = STD3D_RT_OFF;
            jkGuiDisplay_RefreshAdvancedModernLabels(&editCfg);
            continue;
        }
        if (v0 == GUI_ADV_RT) {
            editCfg.rtMode = (editCfg.rtMode + 1) % 3;
            if (editCfg.rtMode > STD3D_RT_OFF) {
                editCfg.rendererBackend = STD3D_BACKEND_VULKAN;
            }
            jkGuiDisplay_RefreshAdvancedModernLabels(&editCfg);
            continue;
        }
        if (v0 == GUI_ADV_AF) {
            static const int afSteps[5] = { 0, 2, 4, 8, 16 };
            int idx = 0;
            for (int i = 0; i < 5; ++i) {
                if (editCfg.anisotropy == afSteps[i]) { idx = i; break; }
            }
            editCfg.anisotropy = afSteps[(idx + 1) % 5];
            jkGuiDisplay_RefreshAdvancedModernLabels(&editCfg);
            continue;
        }
        if (v0 == GUI_ADV_TONEMAP) {
            editCfg.tonemapMode = (editCfg.tonemapMode + 1) % 4;
            jkGuiDisplay_RefreshAdvancedModernLabels(&editCfg);
            continue;
        }
        if (v0 == GUI_ADV_AO) {
            editCfg.aoMode = (editCfg.aoMode + 1) % 3;
            jkGuiDisplay_RefreshAdvancedModernLabels(&editCfg);
            continue;
        }
        if (v0 == GUI_ADV_AA) {
            editCfg.aaMode = (editCfg.aaMode + 1) % 5;
            jkGuiDisplay_RefreshAdvancedModernLabels(&editCfg);
            continue;
        }
        if (v0 == GUI_ADV_SHADOWS) {
            editCfg.shadows = (editCfg.shadows + 1) % 3;
            if (editCfg.shadows > STD3D_SHADOWS_OFF) {
                editCfg.gpuLighting = 1;
            }
            jkGuiDisplay_RefreshAdvancedModernLabels(&editCfg);
            continue;
        }

        if ( v0 != -1 )
        {
            jkPlayer_bEnableJkgm = jkGuiDisplay_aElementsAdvanced[9].selectedTextEntry;
            jkPlayer_bEnableTexturePrecache = jkGuiDisplay_aElementsAdvanced[10].selectedTextEntry;
#ifdef JK_HAS_LEVEL_FOG
            jkPlayer_bEnableFog = !!jkGuiDisplay_aElementsAdvanced[ADV_IDX_FOG].selectedTextEntry;
#endif
            std3D_modernSetConfig(&editCfg);
            jkPlayer_PullModernGraphicsConfig();

            std3D_PurgeEntireTextureCache();
            std3D_UpdateSettings();

            jkPlayer_WriteConf(jkPlayer_playerShortName);
        }
        break;
    }
    return v0;
}

int jkGuiDisplay_Show()
{
    flex32_t ftmp;
    int v0; // esi

    jkGui_sub_412E20(&jkGuiDisplay_menu, 102, 104, 102);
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
    jkGuiDisplay_aElements[21].selectedTextEntry = jkPlayer_enableBloom;
    jkGuiDisplay_aElements[22].selectedTextEntry = jkPlayer_enableSSAO;
    jkGuiDisplay_aElements[30].selectedTextEntry = jkPlayer_enableSaberGlow; // Added

    ftmp = jkPlayer_ssaaMultiple;
    jk_snwprintf(render_level, 255, u"%.2f", ftmp);
    ftmp = jkPlayer_gamma;
    jk_snwprintf(gamma_level, 255, u"%.2f", ftmp);
    ftmp = jkPlayer_hudScale;
    jk_snwprintf(hud_level, 255, u"%.2f", ftmp);

continue_menu:
    v0 = jkGuiRend_DisplayAndReturnClicked(&jkGuiDisplay_menu);
    if (v0 == GUI_ADVANCED)
    {
        jkGuiDisplay_ShowAdvanced();
        goto continue_menu;
    }
    else if ( v0 != -1 )
    {
        jkPlayer_fov = FOV_MIN + jkGuiDisplay_aElements[10].selectedTextEntry;
        jkPlayer_fovIsVertical = jkGuiDisplay_aElements[12].selectedTextEntry;
        Window_SetFullscreen(jkGuiDisplay_aElements[13].selectedTextEntry);
        Window_SetHiDpi(jkGuiDisplay_aElements[14].selectedTextEntry);
        jkPlayer_enableTextureFilter = jkGuiDisplay_aElements[15].selectedTextEntry;
        jkPlayer_enableOrigAspect = jkGuiDisplay_aElements[16].selectedTextEntry;
        jkPlayer_fpslimit = FPS_LIMIT_MIN + jkGuiDisplay_aElements[18].selectedTextEntry;
        jkPlayer_enableVsync = jkGuiDisplay_aElements[20].selectedTextEntry;
        jkPlayer_enableBloom = jkGuiDisplay_aElements[21].selectedTextEntry;
        jkPlayer_enableSSAO = jkGuiDisplay_aElements[22].selectedTextEntry;
        jkPlayer_enableSaberGlow = !!jkGuiDisplay_aElements[30].selectedTextEntry; // Added

        char tmp[256];
        stdString_WcharToChar(tmp, render_level, 255);

        if(_sscanf(tmp, "%f", &ftmp) != 1) {
            jkPlayer_ssaaMultiple = 1.0;
        }
        else {
            jkPlayer_ssaaMultiple = ftmp;
        }

        stdString_WcharToChar(tmp, gamma_level, 255);
        if(_sscanf(tmp, "%f", &ftmp) != 1) {
            jkPlayer_gamma = 1.0;
        }
        else {
            jkPlayer_gamma = ftmp;
        }

        stdString_WcharToChar(tmp, hud_level, 255);
        if(_sscanf(tmp, "%f", &ftmp) != 1) {
            jkPlayer_hudScale = 1.0;
        }
        else {
            jkPlayer_hudScale = ftmp;
        }

        if (jkPlayer_hudScale > 100.0) {
            jkPlayer_hudScale = 100.0;
        }

        jkPlayer_WriteConf(jkPlayer_playerShortName);

        // Make sure filter settings get applied
        std3D_UpdateSettings();
    }
    return v0;
}

void jkGuiDisplay_sub_4149C0(){}