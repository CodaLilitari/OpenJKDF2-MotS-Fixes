/* Vulkan writes both SDR and scRGB. Capture the actual menu/map/UI pass once,
 * then composite it onto both versions. Screenshots and a failed DXGI present
 * always have the complete SDR frame available in the original framebuffer. */
static struct {
    std3DIntermediateFbo ui, output;
    GLuint scene;
    GLint whiteUniform;
    uint16_t* pixels;
    float white;
    int active;
} stdHdrGl;

static void stdHdrCompose_Free(void)
{
    if (stdHdrGl.ui.fbo || stdHdrGl.ui.tex) std3D_deleteIntermediateFbo(&stdHdrGl.ui);
    if (stdHdrGl.output.fbo || stdHdrGl.output.tex) std3D_deleteIntermediateFbo(&stdHdrGl.output);
    if (stdHdrGl.scene) glDeleteTextures(1, &stdHdrGl.scene);
    free(stdHdrGl.pixels);
    memset(&stdHdrGl, 0, sizeof(stdHdrGl));
}

static int stdHdrCompose_Allocate(int w, int h)
{
    if (stdHdrGl.pixels && w == stdHdrGl.ui.w && h == stdHdrGl.ui.h) return 1;
    stdHdrCompose_Free();
    stdHdrGl.whiteUniform = glGetUniformLocation(std3D_texFboStage.program, "scRGBPaperWhite");
    if (stdHdrGl.whiteUniform < 0 || (size_t)w > SIZE_MAX / (size_t)h / 8u) return 0;
    stdHdrGl.pixels = (uint16_t*)malloc((size_t)w * h * 8u);
    if (!stdHdrGl.pixels) return 0;

    GLuint textures[3] = {0};
    glGenTextures(3, textures);
    stdHdrGl.ui.tex = textures[0];
    stdHdrGl.output.tex = textures[1];
    stdHdrGl.scene = textures[2];
    glActiveTexture(GL_TEXTURE0);
    for (int i = 0; i < 3; ++i) {
        glBindTexture(GL_TEXTURE_2D, textures[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, i ? GL_RGBA16F : GL_RGBA8, w, h, 0,
                     GL_RGBA, i ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE, NULL);
    }
    for (int i = 0; i < 2; ++i) {
        std3DIntermediateFbo* f = i ? &stdHdrGl.output : &stdHdrGl.ui;
        f->w = f->iw = w;
        f->h = f->ih = h;
        glGenFramebuffers(1, &f->fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, f->fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, f->tex, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE ||
            glGetError() != GL_NO_ERROR) {
            glBindFramebuffer(GL_FRAMEBUFFER, std3D_windowFbo);
            stdHdrCompose_Free();
            return 0;
        }
    }
    glBindFramebuffer(GL_FRAMEBUFFER, std3D_windowFbo);
    return 1;
}

/* RGBA16F rows are always a multiple of eight bytes. A different stride,
 * nonzero offset or bound PBO would make the tightly packed pointer invalid.
 * Decline HDR for that frame without altering another pass's pixel-store state. */
static int stdHdrCompose_TightTransfer(int pack)
{
    const GLenum fields[] = {
        pack ? GL_PIXEL_PACK_BUFFER_BINDING : GL_PIXEL_UNPACK_BUFFER_BINDING,
        pack ? GL_PACK_ROW_LENGTH : GL_UNPACK_ROW_LENGTH,
        pack ? GL_PACK_SKIP_ROWS : GL_UNPACK_SKIP_ROWS,
        pack ? GL_PACK_SKIP_PIXELS : GL_UNPACK_SKIP_PIXELS,
        pack ? GL_PACK_SWAP_BYTES : GL_UNPACK_SWAP_BYTES
    };
    for (unsigned i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
        GLint value = -1;
        glGetIntegerv(fields[i], &value);
        if (value) return 0;
    }
    return 1;
}

static void stdHdrCompose_Begin(void)
{
    int w = Window_xSize, h = Window_ySize;
    const std3D_modernConfig_t* cfg = std3D_modernGetActiveConfig();
    if (!cfg || cfg->hdrDisplay != STD3D_HDR_SCRGB || !stdHdrDisplay_Begin(w, h)) return;
    uint32_t rw = 0, rh = 0;
    if (!stdHdrCompose_TightTransfer(0) || !stdHdrCompose_Allocate(w, h) ||
        !vk_dispatch_readback_rgba16f(stdHdrGl.pixels, (size_t)w * h * 8u, &rw, &rh) ||
        rw != (uint32_t)w || rh != (uint32_t)h) return;

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, stdHdrGl.scene);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_HALF_FLOAT, stdHdrGl.pixels);
    glBindFramebuffer(GL_FRAMEBUFFER, stdHdrGl.ui.fbo);
    const GLfloat transparent[4] = {0};
    glClearBufferfv(GL_COLOR, 0, transparent);
    if (glGetError() != GL_NO_ERROR) {
        glBindFramebuffer(GL_FRAMEBUFFER, std3D_windowFbo);
        return;
    }
    stdHdrGl.white = cfg->hdrPaperWhiteNits > 0.0f ? cfg->hdrPaperWhiteNits : 200.0f;
    stdHdrGl.active = 1;
}

static void stdHdrCompose_End(void)
{
    if (!stdHdrGl.active) return;
    stdHdrGl.active = 0;
    glUseProgram(std3D_texFboStage.program);

    /* The overlay is premultiplied in display space by the game's blend modes. */
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    std3D_DrawSimpleTex(&std3D_texFboStage, &std3D_pFb->window, stdHdrGl.ui.tex, 0, 0,
                        1.0, 1.0, 1.0, 0);

    /* The shader inverts only the GL overlay. The scRGB scene arrived top-down
     * and readback returns it top-down to the DXGI upload, without a CPU flip. */
    glDisable(GL_BLEND);
    glUniform1f(stdHdrGl.whiteUniform, stdHdrGl.white);
    std3D_DrawSimpleTex(&std3D_texFboStage, &stdHdrGl.output, stdHdrGl.ui.tex, stdHdrGl.scene, 0,
                        1.0, 1.0, 1.0, 0);
    glUniform1f(stdHdrGl.whiteUniform, 0.0f);
    if (stdHdrCompose_TightTransfer(1)) {
        glReadPixels(0, 0, stdHdrGl.output.w, stdHdrGl.output.h, GL_RGBA, GL_HALF_FLOAT, stdHdrGl.pixels);
        if (glGetError() == GL_NO_ERROR)
            stdHdrDisplay_Submit(stdHdrGl.pixels);
    }
    glEnable(GL_BLEND);
    glActiveTexture(GL_TEXTURE0);
    glBindFramebuffer(GL_FRAMEBUFFER, std3D_windowFbo);
}
