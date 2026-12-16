#ifndef OPENJKDF2_STDCAPTURE_GRAPHICS_H
#define OPENJKDF2_STDCAPTURE_GRAPHICS_H

// Include after SDL. Shared by the production window path and its graphics
// smoke test, without requiring the engine's GL loader to observe a context.
#include "Main/stdCapture.h"
#include <stdio.h>
#include <string.h>

static inline int stdCapture_InitVideoWithDriver(const char* expected, const char* label)
{
    if (expected && !SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, expected, SDL_HINT_OVERRIDE))
        return SDL_SetError("%s: cannot select requested SDL video driver", label);
    if (!SDL_Init(SDL_INIT_VIDEO)) return 0;
    const char* driver = SDL_GetCurrentVideoDriver();
    if (!driver || !*driver || (expected && strcmp(driver, expected)))
        return SDL_SetError("%s: initialized SDL driver does not match request", label);
    return 1;
}

static inline int stdCapture_InitVideo(void)
{
    if (!stdCapture_IsActive()) return SDL_SetError("capture: no active request");
    return stdCapture_InitVideoWithDriver(stdCapture_ExpectedVideoDriver(), "capture");
}

#ifdef _WIN32
#define STDCAPTURE_GL_CALL __stdcall
#else
#define STDCAPTURE_GL_CALL
#endif
typedef const unsigned char* (STDCAPTURE_GL_CALL *stdCaptureGlGetString)(unsigned int);
#undef STDCAPTURE_GL_CALL

static inline int stdCapture_QueryGraphics(SDL_Window* window, SDL_GLContext context, const char* label,
    char* sdlVersion, size_t sdlVersionCap,
    const char** outDriver, const char** outVendor, const char** outRenderer, const char** outGlVersion)
{
    if (!SDL_GL_MakeCurrent(window, context)) return 0;
    if (!context || SDL_GL_GetCurrentContext() != context)
        return SDL_SetError("%s: requested OpenGL context is not current", label);
    stdCaptureGlGetString getString = (stdCaptureGlGetString)SDL_GL_GetProcAddress("glGetString");
    if (!getString) return SDL_SetError("%s: glGetString is unavailable", label);
    int version = SDL_GetVersion();
    snprintf(sdlVersion, sdlVersionCap, "%d.%d.%d", SDL_VERSIONNUM_MAJOR(version),
             SDL_VERSIONNUM_MINOR(version), SDL_VERSIONNUM_MICRO(version));
    *outDriver = SDL_GetCurrentVideoDriver();
    *outVendor = (const char*)getString(0x1f00);
    *outRenderer = (const char*)getString(0x1f01);
    *outGlVersion = (const char*)getString(0x1f02);
    return 1;
}

static inline int stdCapture_MakeCurrent(SDL_Window* window, SDL_GLContext context)
{
    stdCapture_ClearGraphics();
    if (!stdCapture_IsActive()) return SDL_SetError("capture: no active request");
    char sdlVersion[32];
    const char *driver = NULL, *vendor = NULL, *renderer = NULL, *glVersion = NULL;
    if (!stdCapture_QueryGraphics(window, context, "capture", sdlVersion, sizeof(sdlVersion),
            &driver, &vendor, &renderer, &glVersion))
        return 0;
    if (!stdCapture_RecordGraphics(driver, sdlVersion, vendor, renderer, glVersion))
        return SDL_SetError("capture: invalid or mismatched graphics observations");
    return 1;
}

#endif
