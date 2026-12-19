#ifndef STD_HDR_DISPLAY_H
#define STD_HDR_DISPLAY_H

/* The SDL window, its GL context and the input queue remain owned by Window.c.
 * A separate flip-model child surface can present a completed scRGB frame. */
#if defined(_WIN32) && defined(SDL2_RENDER) && !defined(RENDER_GL11) && \
    defined(OPENJKDF2_VULKAN_BACKEND) && OPENJKDF2_VULKAN_BACKEND
#define STD_HDR_DISPLAY 1
int stdHdrDisplay_Begin(int width, int height);
void stdHdrDisplay_Submit(const void* rgba16f);
int stdHdrDisplay_Present(void);
void stdHdrDisplay_Hide(void);
void stdHdrDisplay_Shutdown(void);
#else
#define STD_HDR_DISPLAY 0
static inline int stdHdrDisplay_Present(void) { return 0; }
static inline void stdHdrDisplay_Hide(void) {}
static inline void stdHdrDisplay_Shutdown(void) {}
#endif

#endif
